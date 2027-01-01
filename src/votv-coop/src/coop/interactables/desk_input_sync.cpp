// coop/interactables/desk_input_sync.cpp -- see coop/interactables/desk_input_sync.h.

#include "coop/interactables/desk_input_sync.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/comms/peer_action_feed.h"  // the busy line a refused notch says
#include "coop/interactables/desk_snd_fx.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/props/prop_sound.h"  // the deny click

#include "ue_wrap/desk/console_desk.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/facts/function_row.h"

#include <atomic>
#include <chrono>
#include <cmath>

namespace coop::desk_input_sync {
namespace {

namespace CD = ue_wrap::console_desk;
namespace sg = ue_wrap::script_gate;
using coop::net::DeskInputField;

using Clock = std::chrono::steady_clock;

std::atomic<coop::net::Session*> g_session{nullptr};

constexpr auto kPoll = std::chrono::milliseconds(250);
Clock::time_point g_nextPoll{};

// The two dials (frequency 0, polarity 1): whether this peer's own turn holds the dial's offset (OwnsDialOffset).
// `local` from this peer's own speed edge until another peer's speed arrives; `settling` from its own stop, with the
// offset it sent, until the host's stream shows it or `untilMs`.
struct DialOwn {
    bool local = false;
    bool settling = false;
    float sent = 0.f;
    uint64_t untilMs = 0;
};
DialOwn g_dial[2];

// The dial lock: one player turns a dial at a time. The host gives a free dial to the first player whose speed reaches it
// and says so (DeskInputField::DialHolder); every peer then applies only the holder's speeds and stopped offset for that
// dial, and a notch of any other player's own is put back on its desk at once, with the deny click and a line. The
// holder lets go with its stopped offset, its leave, or kDialHoldIdleMs without a notch, whatever speed the dial keeps: the
// game leaves a dial's speed as it was when a match switches its filter off, and a player who walked away must not keep it.
// A holder that leaves the session also leaves the dial at rest. The shape is MTA's object syncer: the server picks who
// syncs an element, tells the former one to stop, and the element keeps its state when the syncer leaves
// (MTA's CObjectSync: OverrideSyncer and StopSync, then the syncer's quit). A joiner is told the holders at its
// world-ready (SendDialHoldersToSlot). Game thread.
constexpr uint8_t kNoHolder = 0xFF;
constexpr uint64_t kDialHoldIdleMs = 1500;
constexpr uint64_t kDialDenyLineMs = 3000;
uint8_t g_holder[2] = {kNoHolder, kNoHolder};
uint64_t g_holderMovedAt[2] = {};   // HOST: when the holder's last notch reached the dial
float g_lastSpeedFrom[coop::players::kMaxPeers][2] = {};  // each slot's newest speed for each dial, for a put-back
uint64_t g_lastDenyLineMs = 0;
uint32_t g_sentBy[static_cast<int>(DeskInputField::Count)] = {};       // dev::Counts
uint32_t g_receivedBy[static_cast<int>(DeskInputField::Count)] = {};

// The dial drill's reds, each a default-off [dev] row that drops one half of the dial lane: the stop's handoff (no
// stopped offset is sent, and the turner lets its own offset go at the stop), the one-holder rule (the host holds no
// dial for anyone, so every player's turn applies), the idle end (a dial left turning stays its last turner's).
bool DialHandoffOff() {
    static const bool s_off = coop::config::ResolveFlag(coop::config_registry::rows::dial_handoff_off);
    return s_off;
}
bool DialHolderOff() {
    static const bool s_off = coop::config::ResolveFlag(coop::config_registry::rows::dial_holder_off);
    return s_off;
}
bool DialIdleOff() {
    static const bool s_off = coop::config::ResolveFlag(coop::config_registry::rows::dial_idle_off);
    return s_off;
}
constexpr uint64_t kDialHandoffMs = 1500;   // the longest a stopped dial waits for the host's stream to show its offset
constexpr float kFrOffsetMax = 1000.f;      // calculate_download clamps DL_FrFilterOffset to 0..1000
constexpr float kPoOffsetWrap = 360.f;      // and wraps DL_poFilterOffset modulo 360
constexpr float kDialSettleEps = 0.05f;     // a streamed offset this near the sent one shows it

uint64_t NowMs() {
    return static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now().time_since_epoch()).count());
}

float WrapPolarity(float v) {
    v = std::fmod(v, kPoOffsetWrap);
    return v < 0.f ? v + kPoOffsetWrap : v;
}

// The per-field poll baseline. Primed on first sight / adopt / every wire
// apply (field-granular) -- a wire-caused change never reads as a local edge.
CD::Scalars g_baseline;
bool g_primed = false;

// HOST: the slot whose ping FSM is currently running (0 = the host itself,
// 0xFF = none). The wire delta is bookkeeping only -- rising arms this attribution
// and the desk-claim deny (device_occupancy reads PingActiveSlot()), falling
// clears it -- because the flag it carries is the run-flag of a latent tick
// machine, and writing it into a receiver would wake a phantom parallel sim there.
// The machine field is written only by the local native FSM.
uint8_t g_pingSetterSlot = 0xFF;
// HOST: a client's verdict the host's machine runs for it (desk_ping_sync), kept apart from g_pingSetterSlot, which
// that client's own deltas write: its own next ping may start before the host's run ends, so one variable would let
// the run's falling edge clear the ping's attribution. The slot is pushed at the priming and taken by the machine's
// next rising edge, and the run is that client's until the falling edge.
uint8_t g_nextPrimedSlot = 0xFF;
uint8_t g_primedRunSlot = 0xFF;

bool g_scanWidgetWarned = false;  // log-once for the spawnDirs null-guard

// What a wire apply could not do because the desk's screen widget was not assigned: a signal-view mode to draw, the
// join adopt's updRemap repaint, the cap label's repaint. The widget is assigned in the desk's own ReceiveBeginPlay
// (the Blueprint dump enters its ubergraph at 13120, the one write of `widget`), which the post watch below
// announces, so each owed apply runs there and nothing polls for it. The widget's own Construct is no substitute:
// the precondition is the desk's field, not the widget's slate. A mode applies there and only then moves the
// baseline (the desk's flag still holds the old mode until then, so the poll sees no local edge). An apply that
// still cannot run (the desk's class unresolved, or its widget unassigned) stays owed and runs at the desk's next
// event the lane watches: a local cap press, the cap label repaint of a wire apply or a module change.
bool g_visPending = false;
bool g_visPendingValue = false;
bool g_visDeferWarned = false;
bool g_remapPending = false;
bool g_capLabelPending = false;
constexpr int kTagDeskBeginPlay = 0x44534B01;  // 'DSK' 1
UE_FACT_FN(kRowDeskBeginPlay, "desk_input_sync", L"analogDScreenTest_C", L"ReceiveBeginPlay", Declared);

// The cap-label drill's reds, each a default-off [dev] row that drops one repaint.
bool CapRepaintOff() {
    static const bool s_off = coop::config::ResolveFlag(coop::config_registry::rows::cap_label_repaint_off);
    return s_off;
}
bool InstallRepaintOff() {
    static const bool s_off = coop::config::ResolveFlag(coop::config_registry::rows::cap_label_install_repaint_off);
    return s_off;
}

// The lane's start apply: a desk loaded from a save was restored by the gamemode's load (the desk's setData), which
// repaints no label and ran before this lane installed on a host, so the cap label shows the desk's defaults until
// something repaints it. At the first tick with the desk resolved after a session starts, and again after the host's
// last client leaves (OnDisconnect resets the latch there too).
bool g_installRepaintDone = false;

// Runs the applies the screen widget's absence left owed; one that cannot run yet stays owed. Game thread.
void RunOwed(const char* at) {
    if (!g_visPending && !g_remapPending && !g_capLabelPending) return;
    if (!CD::EnsureResolved()) return;
    if (g_visPending) {
        coop::desk_snd_fx::ScopedWireApply guard;  // the mode draw is wire-caused
        if (CD::ApplyVisualizerMode(g_visPendingValue)) {
            g_visPending = false;
            if (g_primed) g_baseline.visualizerMode = g_visPendingValue;
            UE_LOGI("desk_input: deferred signal-view mode %d applied (at %s)", g_visPendingValue ? 1 : 0, at);
        }
    }
    if (g_remapPending && CD::RepaintRemap()) {
        g_remapPending = false;
        UE_LOGI("desk_input: deferred remap repaint done (at %s)", at);
    }
    if (g_capLabelPending && CD::RepaintCapLevel()) {
        g_capLabelPending = false;
        UE_LOGI("desk_input: deferred cap label repaint done (at %s)", at);
    }
}

void OnDeskBeginPlayPost(const sg::Call&) { RunOwed("the desk's BeginPlay"); }

void SendDelta(coop::net::Session* s, DeskInputField field,
               float fv, int32_t iv, bool bv) {
    coop::net::DeskInputPayload p{};
    p.field = static_cast<uint8_t>(field);
    p.boolVal = bv ? 1 : 0;
    p.floatVal = fv;
    p.intVal = iv;
    if (p.field < static_cast<uint8_t>(DeskInputField::Count)) ++g_sentBy[p.field];
    if (s->role() == coop::net::Role::Host)
        s->SendReliable(coop::net::ReliableKind::DeskInput, &p, sizeof(p));
    else
        s->SendReliableToSlot(0, coop::net::ReliableKind::DeskInput, &p, sizeof(p));
}

uint8_t LocalSlot() { return coop::players::Registry::Get().LocalPeerId(); }

int DialOf(DeskInputField f) {
    if (f == DeskInputField::FrFilterSpeed || f == DeskInputField::FrFilterOffset) return 0;
    if (f == DeskInputField::PoFilterSpeed || f == DeskInputField::PoFilterOffset) return 1;
    return -1;
}

const wchar_t* DialName(int dial) { return dial == 0 ? L"the frequency dial" : L"the polarity dial"; }

// The host desk's speed of `dial`: the holder's, since the host applies every holder's speed (a joiner's replay sends it).
float HostDialSpeed(int dial) {
    CD::Scalars sc;
    if (!CD::EnsureResolved() || !CD::Instance() || !CD::ReadScalars(sc)) return 0.f;
    return dial == 0 ? sc.dlFrFilterSpeed : sc.dlPoFilterSpeed;
}

// HOST: the word that dial `dial` is held by `slot` (kNoHolder: free), to every peer or to one joiner (`toSlot` >= 0).
// Its float is the holder's speed of the dial.
void SendHolder(coop::net::Session* s, int dial, uint8_t slot, float speed, int toSlot) {
    coop::net::DeskInputPayload p{};
    p.field = static_cast<uint8_t>(DeskInputField::DialHolder);
    p.boolVal = slot != kNoHolder ? 1 : 0;
    p.floatVal = speed;
    p.intVal = dial | (static_cast<int32_t>(slot) << 8);
    if (p.field < static_cast<uint8_t>(DeskInputField::Count)) ++g_sentBy[p.field];
    if (toSlot >= 0) s->SendReliableToSlot(toSlot, coop::net::ReliableKind::DeskInput, &p, sizeof(p));
    else s->SendReliable(coop::net::ReliableKind::DeskInput, &p, sizeof(p));
}

// HOST: dial `dial` goes to `slot` (kNoHolder: free), and every peer is told.
void HostSetHolder(coop::net::Session* s, int dial, uint8_t slot, float speed = 0.f) {
    if (DialHolderOff() || g_holder[dial] == slot) return;
    g_holder[dial] = slot;
    g_holderMovedAt[dial] = NowMs();
    UE_LOGI("desk_input: %ls is %s%u", DialName(dial), slot == kNoHolder ? "free" : "held by slot ",
            slot == kNoHolder ? 0u : static_cast<unsigned>(slot));
    if (s->connected()) SendHolder(s, dial, slot, speed, -1);
}

void SendScan(coop::net::Session* s, float observed) {
    coop::net::DeskScanEventPayload p{};
    p.observedCooldown = observed;
    if (s->role() == coop::net::Role::Host)
        s->SendReliable(coop::net::ReliableKind::DeskScanEvent, &p, sizeof(p));
    else
        s->SendReliableToSlot(0, coop::net::ReliableKind::DeskScanEvent, &p, sizeof(p));
}

// Patch ONE field's value into a Scalars struct (pure; no engine access).
// Shared by the wire apply and the echo-prime baseline advance.
bool PatchScalar(const coop::net::DeskInputPayload& p, CD::Scalars& sc) {
    switch (static_cast<DeskInputField>(p.field)) {
    case DeskInputField::FrFilterSpeed:   sc.dlFrFilterSpeed = p.floatVal; break;
    case DeskInputField::PoFilterSpeed:   sc.dlPoFilterSpeed = p.floatVal; break;
    case DeskInputField::FrFilterActive:  sc.dlActiveFrFilter = p.boolVal != 0; break;
    case DeskInputField::PoFilterActive:  sc.dlActivePoFilter = p.boolVal != 0; break;
    case DeskInputField::PolarityDir:     sc.dlPolarityDir = p.intVal; break;
    case DeskInputField::PlayVolume:      sc.playVolume = p.intVal; break;
    case DeskInputField::PlaySelectIndex: sc.playSelectIndex = p.intVal; break;
    case DeskInputField::CompMaxLevel:    sc.compMaxLevel = p.intVal; break;
    // CoordIsPing is deliberately absent: it is the ping FSM's run-flag, and patching
    // it into a scalar set that reaches WriteScalars would wake the phantom sim.
    // OnDeskInput intercepts it as bookkeeping before ApplyField.
    case DeskInputField::CooldownCharge:  sc.coordCooldown = p.floatVal; break;
    case DeskInputField::RemapMin:        sc.remapMin = p.floatVal; break;
    case DeskInputField::RemapMax:        sc.remapMax = p.floatVal; break;
    case DeskInputField::VisualizerMode:  sc.visualizerMode = p.boolVal != 0; break;
    case DeskInputField::FrFilterOffset:  sc.dlFrFilterOffset = p.floatVal; break;
    case DeskInputField::PoFilterOffset:  sc.dlPoFilterOffset = p.floatVal; break;
    default: return false;
    }
    return true;
}

// The painters ONE changed scalar needs, read off the verbs' bytecode (the map lives on the verb
// array in ue_wrap/desk/console_desk.cpp). Naming them per field rather than running the whole
// chain is not an optimisation: `updToggles` nulls the local player's lookAtComponent, so a verb
// dispatched for a field it does not paint rebuilds every action button under that peer's
// crosshair for nothing. `kPaintNone` is a real answer -- no verb reads coord_cooldown, and the
// input poll ships a charge delta as often as every 250 ms while a peer holds the scan.
uint32_t PaintersFor(DeskInputField f) {
    switch (f) {
    case DeskInputField::FrFilterActive:
    case DeskInputField::PoFilterActive:  return CD::kPaintToggles;
    case DeskInputField::PolarityDir:     return CD::kPaintPolarity | CD::kPaintPolarityLights;
    case DeskInputField::PlayVolume:      return CD::kPaintVolume;
    case DeskInputField::CompMaxLevel:    return CD::kPaintMaxLevelLights;
    case DeskInputField::RemapMin:
    case DeskInputField::RemapMax:        return CD::kPaintRemap;
    // Read by no painter: the filter speeds, the play index, and the cooldown charge.
    case DeskInputField::FrFilterSpeed:
    case DeskInputField::PoFilterSpeed:
    case DeskInputField::PlaySelectIndex:
    case DeskInputField::FrFilterOffset:   // painted by the desk's own tick
    case DeskInputField::PoFilterOffset:
    case DeskInputField::VisualizerMode:   // drawn by ApplyVisualizerMode
    case DeskInputField::CooldownCharge:  return CD::kPaintNone;
    default:                              return CD::kPaintNone;
    }
}

// Apply ONE field onto the local desk: patch the scalar set + run that field's painters, then the
// live volume the painters do not set.
bool ApplyField(const coop::net::DeskInputPayload& p, CD::Scalars& sc) {
    if (!PatchScalar(p, sc)) return false;
    if (!CD::WriteScalars(sc, PaintersFor(static_cast<DeskInputField>(p.field)))) return false;
    if (static_cast<DeskInputField>(p.field) == DeskInputField::PlayVolume)
        CD::ApplyPlayVolumeEffects(p.intVal);
    // The cap's label is not a painter's: only the press and upgraded_pcUpgrades write it.
    if (static_cast<DeskInputField>(p.field) == DeskInputField::CompMaxLevel) RepaintCapLevelOrDefer();
    // A deferred mode is not applied yet: false keeps OnDeskInput from priming the baseline with it.
    if (static_cast<DeskInputField>(p.field) == DeskInputField::VisualizerMode &&
        !ApplyVisualizerModeOrDefer(p.boolVal != 0))
        return false;
    return true;
}

// The two dial speeds, every tick rather than at the poll: a scroll's speed edge leaves at once, and a nudge shorter
// than the poll is not lost between two reads. A stop of this peer's own turn also sends where the offset stopped,
// which the host takes, so its download and every other peer settle where this peer's dial did.
void PollDials(coop::net::Session* s) {
    CD::Scalars cur;
    if (!g_primed || !CD::ReadScalars(cur)) return;
    const float speeds[2] = {cur.dlFrFilterSpeed, cur.dlPoFilterSpeed};
    float* const base[2] = {&g_baseline.dlFrFilterSpeed, &g_baseline.dlPoFilterSpeed};
    const float offsets[2] = {cur.dlFrFilterOffset, cur.dlPoFilterOffset};
    const DeskInputField speedField[2] = {DeskInputField::FrFilterSpeed, DeskInputField::PoFilterSpeed};
    const DeskInputField offsetField[2] = {DeskInputField::FrFilterOffset, DeskInputField::PoFilterOffset};
    const uint8_t me = LocalSlot();
    const bool host = s->role() == coop::net::Role::Host;
    for (int k = 0; k < 2; ++k) {
        if (speeds[k] == *base[k] || !std::isfinite(speeds[k])) continue;
        // Another player holds this dial: this notch is put back on this desk, and nothing is sent.
        const uint8_t holder = g_holder[k];
        if (holder != kNoHolder && holder != me) {
            const float back = holder < coop::players::kMaxPeers ? g_lastSpeedFrom[holder][k] : 0.f;
            coop::net::DeskInputPayload p{};
            p.field = static_cast<uint8_t>(speedField[k]);
            p.floatVal = back;
            CD::Scalars sc = cur;
            {
                coop::desk_snd_fx::ScopedWireApply guard;
                ApplyField(p, sc);
            }
            *base[k] = back;
            g_dial[k] = DialOwn{};
            if (NowMs() >= g_lastDenyLineMs + kDialDenyLineMs) {
                g_lastDenyLineMs = NowMs();
                if (void* local = coop::players::Registry::Get().Local()) coop::prop_sound::PlayDenyClick(local);
                coop::peer_action_feed::Announce(holder, coop::peer_action_feed::Action::UsingDevice, DialName(k));
            }
            continue;
        }
        if (host && holder == kNoHolder) HostSetHolder(s, k, me, speeds[k]);
        if (host) g_holderMovedAt[k] = NowMs();
        if (me < coop::players::kMaxPeers) g_lastSpeedFrom[me][k] = speeds[k];
        SendDelta(s, speedField[k], speeds[k], 0, false);
        *base[k] = speeds[k];
        DialOwn& d = g_dial[k];
        d.local = true;
        d.settling = false;
        if (speeds[k] == 0.f && std::isfinite(offsets[k])) {
            if (!DialHandoffOff()) {
                SendDelta(s, offsetField[k], offsets[k], 0, false);
                d.settling = true;
                d.sent = offsets[k];
                d.untilMs = NowMs() + kDialHandoffMs;
            }
            if (host) HostSetHolder(s, k, kNoHolder);  // the host's own stop lets the dial go
        }
    }
}

// The one poll: diff the INPUT fields against the baseline; ship deltas.
void PollOnce(coop::net::Session* s) {
    CD::Scalars cur;
    if (!CD::ReadScalars(cur)) return;
    if (!g_primed) {  // first sight: prime only, never send (join-window safety)
        g_baseline = cur;
        g_primed = true;
        return;
    }

    // Discrete/int/float INPUT fields (one delta per changed field); the two dial speeds are PollDials', every tick.
    if (cur.dlActiveFrFilter != g_baseline.dlActiveFrFilter)
        SendDelta(s, DeskInputField::FrFilterActive, 0, 0, cur.dlActiveFrFilter);
    if (cur.dlActivePoFilter != g_baseline.dlActivePoFilter)
        SendDelta(s, DeskInputField::PoFilterActive, 0, 0, cur.dlActivePoFilter);
    if (cur.dlPolarityDir != g_baseline.dlPolarityDir)
        SendDelta(s, DeskInputField::PolarityDir, 0, cur.dlPolarityDir, false);
    if (cur.playVolume != g_baseline.playVolume)
        SendDelta(s, DeskInputField::PlayVolume, 0, cur.playVolume, false);
    if (cur.playSelectIndex != g_baseline.playSelectIndex)
        SendDelta(s, DeskInputField::PlaySelectIndex, 0, cur.playSelectIndex, false);
    if (cur.compMaxLevel != g_baseline.compMaxLevel) {
        SendDelta(s, DeskInputField::CompMaxLevel, 0, cur.compMaxLevel, false);
        RunOwed("a local cap press");
    }
    if (cur.remapMin != g_baseline.remapMin && std::isfinite(cur.remapMin))
        SendDelta(s, DeskInputField::RemapMin, cur.remapMin, 0, false);
    if (cur.remapMax != g_baseline.remapMax && std::isfinite(cur.remapMax))
        SendDelta(s, DeskInputField::RemapMax, cur.remapMax, 0, false);
    if (cur.visualizerMode != g_baseline.visualizerMode)
        SendDelta(s, DeskInputField::VisualizerMode, 0, 0, cur.visualizerMode);
    if (cur.coordIsPing != g_baseline.coordIsPing) {
        SendDelta(s, DeskInputField::CoordIsPing, 0, 0, cur.coordIsPing);
        if (s->role() == coop::net::Role::Host) {
            // The host's own press, or a client's verdict the host's machine runs (desk_ping_sync).
            if (cur.coordIsPing) {
                if (g_nextPrimedSlot != 0xFF) {
                    g_primedRunSlot = g_nextPrimedSlot;
                    g_nextPrimedSlot = 0xFF;
                } else {
                    g_pingSetterSlot = 0;
                }
            } else if (g_primedRunSlot != 0xFF) {
                g_primedRunSlot = 0xFF;  // the verdict's run ended
            } else if (g_pingSetterSlot == 0) {
                g_pingSetterSlot = 0xFF;  // its FSM ended
            }
        }
    }

    // COOLDOWN: only an UPWARD jump is a press charge (decay is local; all
    // charging verbs are measured cooldown<=0-gated, so downward writes don't
    // exist). The same jump classifies the SHIFT scan by its unique full-charge
    // signature (dots charge to maxCooldown/2; ping never touches it).
    if (std::isfinite(cur.coordCooldown) && cur.coordCooldown > g_baseline.coordCooldown) {
        SendDelta(s, DeskInputField::CooldownCharge, cur.coordCooldown, 0, false);
        float maxCd = 0.f;
        if (CD::ReadMaxCooldown(maxCd) && maxCd > 0.f) {
            const bool scan = cur.coordCooldown > (maxCd * 0.5f + 0.01f);
            UE_LOGI("desk_input: cooldown charge %.2f->%.2f verdict=%s (maxCd=%.2f)",
                    g_baseline.coordCooldown, cur.coordCooldown,
                    scan ? "SCAN" : "DOT", maxCd);
            if (scan) SendScan(s, cur.coordCooldown);
        } else {
            UE_LOGW("desk_input: cooldown charge %.2f->%.2f but maxCooldown unresolved -- "
                    "scan classification skipped", g_baseline.coordCooldown, cur.coordCooldown);
        }
    }

    g_baseline = cur;
}

}  // namespace

void Install(coop::net::Session* session) {
    g_session.store(session, std::memory_order_release);
    static bool s_watchTried = false;
    if (s_watchTried) return;
    s_watchTried = true;
    // A refusal is final for this game build: one attempt, the outcome said once.
    if (sg::WatchName(kRowDeskBeginPlay, kTagDeskBeginPlay, nullptr, &OnDeskBeginPlayPost))
        UE_LOGI("desk_input: the desk's BeginPlay watch is registered");
    else
        UE_LOGE("desk_input: the desk's BeginPlay watch did not register -- a cap label owed before its screen "
                "widget exists stays stale");
}

void Tick() {
    auto* s = g_session.load(std::memory_order_acquire);
    if (!s || !s->running()) return;
    if (s->connected() && CD::EnsureResolved() && CD::Instance()) PollDials(s);
    // HOST: a holder whose last notch is kDialHoldIdleMs old lets the dial go, the host's own hold too. A holder that LEFT is
    // released by OnPeerLeft, the event: a poll of the puppet's presence read a joiner whose puppet was not bound yet as
    // gone, and freed the dial in the middle of its turn.
    if (s->role() == coop::net::Role::Host) {
        for (int k = 0; k < 2; ++k) {
            if (g_holder[k] == kNoHolder || NowMs() < g_holderMovedAt[k] + kDialHoldIdleMs) continue;
            if (!DialIdleOff() || HostDialSpeed(k) == 0.f) HostSetHolder(s, k, kNoHolder);
        }
    }
    const auto now = Clock::now();
    if (now < g_nextPoll) return;
    g_nextPoll = now + kPoll;
    if (!CD::EnsureResolved() || !CD::Instance()) return;
    if (!g_installRepaintDone) {
        g_installRepaintDone = true;
        // A repaint that cannot run yet stays owed, and the desk's next watched event runs it.
        if (!InstallRepaintOff() && RepaintCapLevelOrDefer()) UE_LOGI("desk_input: the cap label repainted at install (the first tick of a session or after the last peer left)");
    }
    if (!s->connected()) {
        // Keep the baseline current while unwired so a (re)connect never
        // bursts stale diffs.
        CD::Scalars cur;
        if (CD::ReadScalars(cur)) { g_baseline = cur; g_primed = true; }
        return;
    }
    PollOnce(s);
}

void OnDeskInput(const coop::net::DeskInputPayload& wire, uint8_t senderSlot) {
    auto* s = g_session.load(std::memory_order_acquire);
    if (!s) return;
    if (wire.field >= static_cast<uint8_t>(DeskInputField::Count)) return;
    if (!std::isfinite(wire.floatVal)) return;
    ++g_receivedBy[wire.field];
    const bool host = s->role() == coop::net::Role::Host;
    // The dial lock's word is the host's alone: a client takes it from slot 0, the host takes none.
    if (wire.field == static_cast<uint8_t>(DeskInputField::DialHolder)) {
        const int dial = wire.intVal & 0xFF;
        const uint8_t slot = wire.boolVal ? static_cast<uint8_t>((wire.intVal >> 8) & 0xFF) : kNoHolder;
        if (host || senderSlot != 0 || dial > 1) return;
        if (slot != kNoHolder && slot >= coop::players::kMaxPeers) return;
        g_holder[dial] = slot;
        // The word carries the host desk's speed of the dial, the holder's: a put-back of this peer's own notch
        // writes it, and a joiner that never heard the holder's own speeds has it from here.
        if (slot != kNoHolder) g_lastSpeedFrom[slot][dial] = wire.floatVal;
        // Another player has it: this peer's own turn of it is over, and its desk takes the holder's speed.
        if (slot != kNoHolder && slot != LocalSlot()) {
            g_dial[dial] = DialOwn{};
            if (CD::EnsureResolved() && CD::Instance()) {
                CD::Scalars sc;
                if (CD::ReadScalars(sc)) {
                    coop::net::DeskInputPayload p{};
                    p.field = static_cast<uint8_t>(dial == 0 ? DeskInputField::FrFilterSpeed : DeskInputField::PoFilterSpeed);
                    p.floatVal = slot < coop::players::kMaxPeers ? g_lastSpeedFrom[slot][dial] : 0.f;
                    coop::desk_snd_fx::ScopedWireApply guard;
                    if (ApplyField(p, sc) && g_primed) PatchScalar(p, g_baseline);
                }
            }
        }
        return;
    }
    const int dial = DialOf(static_cast<DeskInputField>(wire.field));
    if (dial >= 0) {
        const bool speed = wire.field == static_cast<uint8_t>(DeskInputField::FrFilterSpeed) ||
                           wire.field == static_cast<uint8_t>(DeskInputField::PoFilterSpeed);
        if (speed && senderSlot < coop::players::kMaxPeers) g_lastSpeedFrom[senderSlot][dial] = wire.floatVal;
        if (host && senderSlot != 0 && !DialHolderOff()) {
            // The host's arbitration: a free dial goes to the first player whose speed reaches it.
            if (g_holder[dial] == kNoHolder && speed) HostSetHolder(s, dial, senderSlot, wire.floatVal);
            if (g_holder[dial] != senderSlot) {
                UE_LOGI("desk_input: slot %u's %s on %ls refused -- slot %u holds it", static_cast<unsigned>(senderSlot),
                        speed ? "speed" : "stop", DialName(dial), static_cast<unsigned>(g_holder[dial]));
                return;
            }
            if (speed) g_holderMovedAt[dial] = NowMs();
        } else if (g_holder[dial] != kNoHolder && g_holder[dial] != senderSlot) {
            return;  // a client: another player's turn of a dial someone else holds is not shown
        }
    }
    // The remap bounds are clamped to the range updRemap clamps to (the way a wire codec clamps a field
    // to its range): the echo-prime below then stores what the desk will hold, and a peer's out-of-range
    // value cannot read as a local edge on the next poll and bounce back through the host.
    coop::net::DeskInputPayload p = wire;
    if (p.field == static_cast<uint8_t>(DeskInputField::RemapMin) ||
        p.field == static_cast<uint8_t>(DeskInputField::RemapMax))
        p.floatVal = CD::ClampRemap(p.floatVal);
    // A dial's stopped offset is held to the range the desk's own tick holds it to.
    if (p.field == static_cast<uint8_t>(DeskInputField::FrFilterOffset))
        p.floatVal = p.floatVal < 0.f ? 0.f : (p.floatVal > kFrOffsetMax ? kFrOffsetMax : p.floatVal);
    if (p.field == static_cast<uint8_t>(DeskInputField::PoFilterOffset)) p.floatVal = WrapPolarity(p.floatVal);
    // Another peer turning a dial owns it from here: this peer's own turn of it is over.
    if (p.field == static_cast<uint8_t>(DeskInputField::FrFilterSpeed)) g_dial[0] = DialOwn{};
    if (p.field == static_cast<uint8_t>(DeskInputField::PoFilterSpeed)) g_dial[1] = DialOwn{};

    // CoordIsPing is NEVER applied to the machine. The native ping FSM is a latent
    // tick machine gated on that flag, so a raw write here woke a phantom parallel sim
    // on every observer -- divergent verdicts, double coordLog authorship. The delta
    // is bookkeeping only: the ping attribution for the leaver clear, and the
    // desk-claim deny.
    if (static_cast<DeskInputField>(p.field) == DeskInputField::CoordIsPing) {
        if (s->role() == coop::net::Role::Host) {
            if (p.boolVal) g_pingSetterSlot = senderSlot;
            else if (g_pingSetterSlot == senderSlot) g_pingSetterSlot = 0xFF;
        }
        return;
    }

    if (!CD::EnsureResolved() || !CD::Instance()) return;  // inherited residual: dropped at unresolved desk
    CD::Scalars sc;
    if (!CD::ReadScalars(sc)) return;
    {
        // Wire-caused engine writes hold the audio-seam echo guard -- any sound a setter
        // side effect plays must not re-forward.
        coop::desk_snd_fx::ScopedWireApply guard;
        if (!ApplyField(p, sc)) return;
    }
    // ECHO-PRIME: the applied field (and only it) advances the baseline in the
    // same GT task -- the next poll never reads this apply as a local edge.
    if (g_primed) PatchScalar(p, g_baseline);
    else { g_baseline = sc; g_primed = true; }
    // HOST: the holder's stopped offset ends its turn, and the dial is free.
    if (host && dial >= 0 && senderSlot != 0 && g_holder[dial] == senderSlot &&
        (p.field == static_cast<uint8_t>(DeskInputField::FrFilterOffset) ||
         p.field == static_cast<uint8_t>(DeskInputField::PoFilterOffset)))
        HostSetHolder(s, dial, kNoHolder);
}

bool OwnsDialOffset(int dial, float hostOffset) {
    if (dial < 0 || dial > 1) return false;
    DialOwn& d = g_dial[dial];
    if (!d.local) return false;
    const float speed = dial == 0 ? g_baseline.dlFrFilterSpeed : g_baseline.dlPoFilterSpeed;
    if (speed != 0.f) return true;   // turning: this peer's own integration is the dial
    if (!d.settling) {
        d.local = false;
        return false;
    }
    float gap = std::fabs(hostOffset - d.sent);
    if (dial == 1 && gap > kPoOffsetWrap * 0.5f) gap = kPoOffsetWrap - gap;   // across the polarity's wrap
    if (gap <= kDialSettleEps || NowMs() >= d.untilMs) {
        d = DialOwn{};   // the host's stream shows where this peer stopped, or it waited long enough
        return false;
    }
    return true;
}

bool ApplyVisualizerModeOrDefer(bool spectrogram) {
    if (CD::ApplyVisualizerMode(spectrogram)) {
        g_visPending = false;  // a newer apply supersedes a deferred one
        return true;
    }
    g_visPending = true;
    g_visPendingValue = spectrogram;
    if (!g_visDeferWarned) {
        g_visDeferWarned = true;
        UE_LOGW("desk_input: signal-view mode %d deferred -- desk screen widget not live yet "
                "(applied when the desk's BeginPlay assigns it; log-once)", spectrogram ? 1 : 0);
    }
    return false;
}

bool RepaintRemapOrDefer() {
    if (CD::RepaintRemap()) {
        g_remapPending = false;
        return true;
    }
    g_remapPending = true;
    return false;
}

bool RepaintCapLevelOrDefer() {
    // The cap-label drill's red: no repaint runs, as before the lane.
    if (CapRepaintOff()) return false;
    const bool ran = CD::RepaintCapLevel();
    g_capLabelPending = !ran;
    if (ran) RunOwed("a cap label repaint");  // the widget stands: what else was owed can run
    return ran;
}

void OnDeskScan(const coop::net::DeskScanEventPayload& p, uint8_t senderSlot) {
    (void)p; (void)senderSlot;
    auto* s = g_session.load(std::memory_order_acquire);
    if (!s) return;
    if (!CD::EnsureResolved() || !CD::Instance()) return;
    coop::desk_snd_fx::ScopedWireApply guard;  // the spawnDirs replay is wire-caused
    if (!CD::PlayScanEffects()) {
        if (!g_scanWidgetWarned) {
            g_scanWidgetWarned = true;
            UE_LOGW("desk_input: scan replay skipped -- desk screen widget not live yet (log-once)");
        }
        return;
    }
    UE_LOGI("desk_input: scan replayed (spawnDirs visual; the beep rides DeskSndFx)");
}

void PrimeBaselines() {
    CD::Scalars cur;
    if (CD::EnsureResolved() && CD::Instance() && CD::ReadScalars(cur)) {
        g_baseline = cur;
        g_primed = true;
    }
}

uint8_t PingActiveSlot() { return g_pingSetterSlot != 0xFF ? g_pingSetterSlot : g_primedRunSlot; }

void AttributePrimedRun(uint8_t slot) { g_nextPrimedSlot = slot; }

void SeedPingAttributionFromMachine() {
    auto* s = g_session.load(std::memory_order_acquire);
    if (!s || s->role() != coop::net::Role::Host) return;
    if (g_pingSetterSlot != 0xFF || g_primedRunSlot != 0xFF || g_nextPrimedSlot != 0xFF)
        return;  // a live attribution wins
    CD::Scalars sc;
    if (!CD::EnsureResolved() || !CD::Instance() || !CD::ReadScalars(sc)) return;
    if (!sc.coordIsPing) return;
    // Only the host's own FSM can be running here: no peer was connected to author a
    // delta, and receivers never write the machine field.
    g_pingSetterSlot = 0;
    UE_LOGI("desk_input: ping attribution seeded from machine ground truth "
            "(solo-host ping caught at the connect edge)");
}

void OnPeerLeft(int slot) {
    auto* s = g_session.load(std::memory_order_acquire);
    if (!s || s->role() != coop::net::Role::Host) return;
    const uint8_t leaver = static_cast<uint8_t>(slot);
    // A dial the leaver held goes free and is left at rest: its last speed would stay on every desk, and no peer would
    // send an edge for it. The host's own poll sends the rest and where the dial stands.
    for (int k = 0; k < 2; ++k) {
        if (g_holder[k] != leaver) continue;
        HostSetHolder(s, k, kNoHolder);
        CD::Scalars sc;
        if (CD::EnsureResolved() && CD::Instance() && CD::ReadScalars(sc)) {
            float& speed = k == 0 ? sc.dlFrFilterSpeed : sc.dlPoFilterSpeed;
            if (speed != 0.f) {
                speed = 0.f;
                CD::WriteScalars(sc, CD::kPaintNone);
            }
        }
    }
    if (leaver < coop::players::kMaxPeers) g_lastSpeedFrom[leaver][0] = g_lastSpeedFrom[leaver][1] = 0.f;
    // A verdict the host's machine runs for the leaver finishes as the host machine's own run: the desk stays held,
    // by the host, until the machine's falling edge.
    if (g_nextPrimedSlot == leaver) g_nextPrimedSlot = 0;
    if (g_primedRunSlot == leaver) g_primedRunSlot = 0;
    if (g_pingSetterSlot != leaver) return;
    // No machine-field clear: no receiver wire-writes the ping flag, so no peer's
    // machine can hold a leaver's dangling TRUE. Only the attribution -- the
    // desk-claim deny's input -- needs clearing; the leaver's own machine died with
    // its session.
    g_pingSetterSlot = 0xFF;
    UE_LOGI("desk_input: ping attribution cleared -- setter slot %d left mid-ping", slot);
}

namespace dev {
void Counts(uint32_t* sent, uint32_t* received) {
    for (int i = 0; i < static_cast<int>(DeskInputField::Count); ++i) {
        if (sent) sent[i] = g_sentBy[i];
        if (received) received[i] = g_receivedBy[i];
    }
}
}  // namespace dev

void SendDialHoldersToSlot(int slot) {
    auto* s = g_session.load(std::memory_order_acquire);
    if (!s || s->role() != coop::net::Role::Host || DialHolderOff()) return;
    for (int k = 0; k < 2; ++k)
        if (g_holder[k] != kNoHolder) SendHolder(s, k, g_holder[k], HostDialSpeed(k), slot);
}

void OnDisconnect() {
    for (DialOwn& d : g_dial) d = DialOwn{};
    // The lock belongs to one session: a holder kept past it would put every notch of the next session back.
    for (int k = 0; k < 2; ++k) {
        g_holder[k] = kNoHolder;
        g_holderMovedAt[k] = 0;
    }
    for (auto& perSlot : g_lastSpeedFrom) perSlot[0] = perSlot[1] = 0.f;
    g_lastDenyLineMs = 0;
    // No session-end machine clear either: nothing wire-writes the flag, and a local
    // organic ping ends itself natively.
    g_baseline = {};
    g_primed = false;
    g_pingSetterSlot = 0xFF;
    g_nextPrimedSlot = 0xFF;
    g_primedRunSlot = 0xFF;
    g_scanWidgetWarned = false;
    g_visPending = false;
    g_visPendingValue = false;
    g_visDeferWarned = false;
    g_remapPending = false;
    g_capLabelPending = false;
    g_installRepaintDone = false;
    g_nextPoll = {};
}

}  // namespace coop::desk_input_sync
