// coop/world/skullzone_sync.cpp -- see coop/world/skullzone_sync.h.

#include "coop/world/skullzone_sync.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"  // skullzone_off, skullzone_join_off: the skull ritual drill's reds
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/death_revive.h"  // NoteSubLevelTravelRefused: the black screen of a fall cut short
#include "coop/player/players_registry.h"

#include "ue_wrap/actors/skullzone.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/facts/function_row.h"

#include <windows.h>

#include <atomic>
#include <cmath>
#include <cstdint>

namespace coop::skullzone_sync {
namespace {

namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace sg = ue_wrap::script_gate;
namespace SZ = ue_wrap::skullzone;

UE_FACT_FN(kRowTick, "skullzone_sync", L"skullzone_C", L"ReceiveTick", Declared);
UE_FACT_FN(kRowActivate, "skullzone_sync", L"skullzone_C", L"Activate", Declared);
UE_FACT_FN(kRowBhole, "skullzone_sync", L"skullzone_C", L"bhole", Declared);
UE_FACT_FN(kRowSuccIn, "skullzone_sync", L"skullzone_C", L"succIn", Declared);
UE_FACT_FN(kRowFinish, "skullzone_sync", L"skullzone_C", L"void__FinishedFunc", Declared);
UE_FACT_FN(kRowFall, "skullzone_sync", L"skullzone_C",
           L"BndEvt__dest_K2Node_ComponentBoundEvent_2_ComponentBeginOverlapSignature__DelegateSignature", Declared);
constexpr int kTagTick = 0x534B5A30;      // 'SKZ0'
constexpr int kTagActivate = 0x534B5A31;  // 'SKZ1'
constexpr int kTagBhole = 0x534B5A32;     // 'SKZ2'
constexpr int kTagSuccIn = 0x534B5A33;    // 'SKZ3'
constexpr int kTagFinish = 0x534B5A34;    // 'SKZ4'
constexpr int kTagFall = 0x534B5A35;      // 'SKZ5'
constexpr uint64_t kWaitMs = 20000;       // a cue owed while the zone is not here, kept this long

// The zone's states in order, each a cue: kCueSkullzoneActive + state - 1.
constexpr uint8_t kActive = 1, kPortal = 2, kClosing = 3, kEnded = 4;
static_assert(kCueSkullzonePortal == kCueSkullzoneActive + 1 && kCueSkullzoneClosing == kCueSkullzoneActive + 2 &&
              kCueSkullzoneEnd == kCueSkullzoneActive + 3, "the four cue ids stand in state order");
constexpr const char* kStateName[] = {"", "ritual activated", "portal opened", "zone closing", "zone ended"};

std::atomic<N::Session*> g_session{nullptr};
bool g_watchedTried = false;
bool g_applying = false;    // CLIENT: the zone's own edges run for the host's cue
ue_wrap::CachedObjRef g_zone;  // the zone the next four speak of
bool g_rampSpent = false;   // CLIENT: the portal stands and the zone's tick only damps
bool g_fell = false;        // this machine's own player fell into the portal
uint8_t g_hostState = 0;    // HOST: the state last sent of this zone, 0 none
uint8_t g_hereState = 0;    // CLIENT: the state the host's cues have run on this zone
uint8_t g_owed = 0;         // CLIENT: the state a cue named while the zone was not here
uint64_t g_owedUntil = 0;
uint32_t g_sent = 0, g_ran = 0, g_refused = 0, g_kept = 0;

N::Session* Running() {
    N::Session* const s = g_session.load(std::memory_order_acquire);
    return s && s->running() ? s : nullptr;
}
bool IsClient() { N::Session* s = Running(); return s && s->role() == N::Role::Client; }

// A world load stands a zone of its own, which begins from nothing. A dying zone keeps what was said of it.
void SpeakOf(void* zone) {
    if (!zone || g_zone.Is(zone) || !R::IsLive(zone)) return;
    g_zone.Set(zone);
    g_rampSpent = g_fell = false;
    g_hostState = g_hereState = 0;
}

// The fall is a chain of waits on the zone itself: a black screen, then the trip, whose refusal clears it
// (coop/player/run_end_travel). The zone's end cuts the chain, so the screen is cleared here.
void ClearCutFall() {
    if (g_fell) coop::death_revive::NoteSubLevelTravelRefused();
    g_fell = false;
}

void Send(N::Session& s, void* zone, uint8_t state, int slot) {
    ue_wrap::FVector at{};
    if (!zone || !ue_wrap::engine::TryGetActorLocation(zone, at)) return;
    for (uint8_t st = slot < 0 ? state : kActive; st <= state; ++st) {   // a joiner takes the activation before the portal
        N::EventCuePayload p{};
        p.cueId = kCueSkullzoneActive + st - 1;
        p.x = at.X;
        p.y = at.Y;
        p.z = at.Z;
        const bool ok = slot < 0 ? s.SendReliable(N::ReliableKind::EventCue, &p, sizeof(p))
                                 : s.SendReliableToSlot(slot, N::ReliableKind::EventCue, &p, sizeof(p));
        if (ok) ++g_sent;
    }
}

sg::Verdict Refuse() {
    if (++g_refused == 1) UE_LOGI("skullzone_sync: this client's own skull ritual refused -- the host's zone decides");
    return sg::Verdict::Cancel;
}

// CLIENT: the zone here decides nothing; the host's cues run it. Once the portal stands here its tick only damps.
sg::Verdict OnClientPre(const sg::Call& c) {
    if (!IsClient() || g_applying) return sg::Verdict::Run;
    SpeakOf(c.object);
    if (c.tag == kTagTick && g_rampSpent) return sg::Verdict::Run;
    return Refuse();
}

// The fall into the portal is each player's own, on the player's own machine: the body ends whatever else comes in that is
// no offering, so a puppet is kept from it on every peer. CLIENT: anything else in it is the host's to take or end.
sg::Verdict OnFallPre(const sg::Call& c) {
    if (!Running()) return sg::Verdict::Run;
    static R::ParamOffset sOther{L"OtherActor"};
    const int32_t off = sOther.Of(c.function);
    void* const other = off >= 0 && c.locals ? *reinterpret_cast<void* const*>(c.locals + off) : nullptr;
    auto& players = coop::players::Registry::Get();
    if (other && other == players.Local()) {
        SpeakOf(c.object);
        g_fell = true;
        return sg::Verdict::Run;
    }
    if (IsClient()) return Refuse();
    if (!other || !players.IsPuppetBody(other)) return sg::Verdict::Run;
    if (++g_kept == 1) UE_LOGI("skullzone_sync: a guest's body came into the portal -- its fall is its own machine's");
    return sg::Verdict::Cancel;
}

void OnHostPost(const sg::Call& c) {
    N::Session* const s = Running();
    if (!s || s->role() != N::Role::Host) return;
    const uint8_t state = c.tag == kTagBhole ? kPortal : c.tag == kTagSuccIn ? kClosing : c.tag == kTagFinish ? kEnded : kActive;
    SpeakOf(c.object);
    if (state <= g_hostState) return;
    g_hostState = state;
    if (!s->connected()) return;   // a joiner takes it from SendJoin
    if (state == kEnded) ClearCutFall();
    Send(*s, c.object, state, -1);
    UE_LOGI("skullzone_sync: the host's %s -- sent to every client", kStateName[state]);
}

// CLIENT: the zone's own edges up to `state`, each once; the end alone runs no edge before it. False while the zone is not
// here.
bool RunHere(uint8_t state) {
    void* const zone = SZ::Find();
    if (!zone) return false;
    SpeakOf(zone);
    g_applying = true;
    if (state == kEnded) {
        ClearCutFall();
        SZ::EndWithoutReward(zone);
    } else {
        if (g_hereState < kActive) {
            if (!SZ::IsActive(zone)) SZ::CallActivate(zone);
            UE_LOGI("skullzone_sync: %d skulls in the sphere held as the activation holds them", SZ::HoldSkulls(zone));
        }
        if (state >= kPortal && g_hereState < kPortal) {
            SZ::CallBhole(zone);
            g_rampSpent = SZ::SpendRamp(zone);
        }
        if (state >= kClosing && g_hereState < kClosing) SZ::CallSuccIn(zone);
    }
    g_applying = false;
    if (state > g_hereState) {
        g_hereState = state;
        ++g_ran;
        UE_LOGI("skullzone_sync: the host's %s here", kStateName[state]);
    }
    return true;
}

}  // namespace

void Install(N::Session* session) {
    g_session.store(session, std::memory_order_release);
    if (g_watchedTried) return;
    g_watchedTried = true;
    // [dev] skullzone_off, the skull ritual drill's red: no watch, so every copy decides its own ritual as before.
    if (coop::config::ResolveFlag(coop::config_registry::rows::skullzone_off)) {
        UE_LOGI("skullzone_sync: off (skullzone_off) -- every copy decides its own ritual");
        return;
    }
    // A refusal is final for this game build: one attempt, the outcome said once.
    if (!sg::WatchName(kRowTick, kTagTick, &OnClientPre, nullptr) ||
        !sg::WatchName(kRowActivate, kTagActivate, &OnClientPre, &OnHostPost) ||
        !sg::WatchName(kRowBhole, kTagBhole, &OnClientPre, &OnHostPost) ||
        !sg::WatchName(kRowSuccIn, kTagSuccIn, &OnClientPre, &OnHostPost) ||
        !sg::WatchName(kRowFinish, kTagFinish, &OnClientPre, &OnHostPost) ||
        !sg::WatchName(kRowFall, kTagFall, &OnFallPre, nullptr))
        UE_LOGE("skullzone_sync: a watch on skullzone_C was refused -- the skull ritual stays each copy's own");
}

void Tick() {
    if (!g_owed || !IsClient()) return;
    if (RunHere(g_owed)) {
        g_owed = 0;
    } else if (::GetTickCount64() > g_owedUntil) {
        UE_LOGI("skullzone_sync: zone not here -- the host's %s dropped", kStateName[g_owed]);
        g_owed = 0;
    }
}

bool OnCue(const N::EventCuePayload& p) {
    if (p.cueId < kCueSkullzoneActive || p.cueId > kCueSkullzoneEnd) return false;
    if (!IsClient() || !std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z)) return true;
    const uint8_t state = static_cast<uint8_t>(p.cueId - kCueSkullzoneActive + 1);
    if (!RunHere(state) && state > g_owed) {
        g_owed = state;
        g_owedUntil = ::GetTickCount64() + kWaitMs;
    }
    return true;
}

void SendJoin(int slot) {
    N::Session* const s = Running();
    if (!s || s->role() != N::Role::Host || slot < 1 || slot >= static_cast<int>(N::kMaxPeers)) return;
    // The state is read off the host's zone, not remembered: a world load starts a zone of its own.
    void* const zone = SZ::Find();
    const uint8_t state = !zone ? 0 : SZ::PortalOpen(zone) ? kPortal : SZ::IsActive(zone) ? kActive : 0;
    if (!state) return;
    // [dev] skullzone_join_off, the drill's join red: the joiner is sent nothing and its zone stays idle.
    static const bool off = coop::config::ResolveFlag(coop::config_registry::rows::skullzone_join_off);
    if (off) return;
    Send(*s, zone, state, slot);
    UE_LOGI("skullzone_sync: slot %d's world is ready -- the ritual's state %u sent to it", slot, static_cast<unsigned>(state));
}

void OnDisconnect() {
    if (g_sent || g_ran || g_refused || g_kept)
        UE_LOGI("skullzone_sync: session end -- cues sent %u, run here %u, own runs refused %u, guests' bodies kept %u", g_sent, g_ran,
                g_refused, g_kept);
    g_sent = g_ran = g_refused = g_kept = 0;
    g_hostState = g_hereState = g_owed = 0;
    g_applying = g_rampSpent = g_fell = false;
    g_zone.Reset();
}

}  // namespace coop::skullzone_sync
