// coop/interactables/radar_mods_sync.cpp -- see coop/interactables/radar_mods_sync.h.

#include "coop/interactables/radar_mods_sync.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/element/intent_authority.h"
#include "coop/net/intent_bucket.h"
#include "coop/net/intent_queue.h"
#include "coop/net/protocol.h"
#include "coop/net/refusal_tally.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/roster_ledger.h"  // PerSlotState

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/facts/function_row.h"

#include <atomic>
#include <chrono>
#include <cstring>

namespace coop::radar_mods_sync {
namespace {

namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace sg = ue_wrap::script_gate;

UE_FACT_FN(kRowSetSlot, "radar_mods_sync", L"panel_radar_C", L"setUpgSlot", Declared);
UE_FACT_FN(kRowAction, "radar_mods_sync", L"panel_radar_C", L"actionOptionIndex", Declared);
UE_FACT_FN(kRowUpdModules, "radar_mods_sync", L"panel_radar_C", L"updModules", Declared);
constexpr int kTagSetSlot = 0x52444D31, kTagAction = 0x52444D32, kTagUpd = 0x52444D33;   // "RDM" 1..3

constexpr uint8_t kSlots = 4;
constexpr uint8_t kActPull = 4;
constexpr uint8_t kMaxModule = 64;   // EPhysicalModules: the radar takes 22..26
// A pull reaches as far as the use trace (mainPlayer.armLength, 200 uu): twice it, the authority adding the radar's bounds and
// the pose's lag, as the camera's press is judged.
constexpr float kReachUU = 400.f;
constexpr float kDropAheadCm = 60.f;   // a pulled module lands this far before the radar
// A pull is a press: the bound is felt only by a stalled or flooding client.
constexpr N::IntentBudget kBudget{2.0f, 2.0f};
constexpr size_t kMaxPending = 4;

std::atomic<N::Session*> g_session{nullptr};
// Each watch on its own: a refused one is said once, and the others still stand (Install).
bool g_setSlotWatch = false, g_actionWatch = false, g_updWatch = false, g_installed = false;
void* g_applying = nullptr;   // the radar a host state is written on: its updModules tells nothing
uint32_t g_sent = 0, g_applied = 0, g_pulls = 0, g_asked = 0, g_plugsCancelled = 0, g_plugsRun = 0;
uint32_t g_refused[static_cast<size_t>(Why::kCount)] = {};
ue_wrap::CachedObjRef g_radar;
N::RefusalTally g_tally{"radar_mods"};

struct Slot {
    N::IntentQueue<N::PhysModsStatePayload> queue;
};
coop::roster_ledger::PerSlotState<Slot> g_slots;

uint64_t NowMs() {
    return static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
}

// [dev] radar_mods_state_off: the host tells no client its slots, so a client's copy keeps its own (the drill's red).
bool StateOff() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::radar_mods_state_off);
    return s;
}
// [dev] radar_mods_ask_off: a client's pull runs on its own copy and asks nothing (the drill's red).
bool AskOff() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::radar_mods_ask_off);
    return s;
}
// [dev] radar_mods_plug_off: a module dropped on a client's copy plugs that copy (the drill's plug red).
bool PlugOff() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::radar_mods_plug_off);
    return s;
}

// [dev] radar_mods_reach_off: a pull is judged in reach wherever its sender stands (the drill's forged red).
bool ReachOff() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::radar_mods_reach_off);
    return s;
}
// [dev] radar_mods_snapshot_off: a joiner is sent no slots at its connect replay (the drill's join red).
bool SnapshotOff() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::radar_mods_snapshot_off);
    return s;
}

struct ByteArray {
    uint8_t* data;
    int32_t num, max;
};
R::InstanceOffset g_upgradesOff{L"upgrades"};
R::BoolOffset g_lookSlotOff{L"lookAtSlot"};
R::InstanceOffset g_lookModuleOff{L"lookAtModule"};

ByteArray* Slots(void* radar) {
    const int32_t off = radar ? g_upgradesOff.Of(radar) : -1;
    ByteArray* const a = off >= 0 ? reinterpret_cast<ByteArray*>(static_cast<char*>(radar) + off) : nullptr;
    return a && a->data && a->num == kSlots ? a : nullptr;
}

// The base's one radar panel, found by its class once and kept while it lives (a world change ends it).
void* Radar() {
    if (void* r = g_radar.Get()) return r;
    for (void* r : R::FindObjectsByClass(L"panel_radar_C"))
        if (r && R::IsLive(r) && !R::NameStartsWith(R::NameOf(r), L"Default__")) {
            g_radar.Set(r);
            return r;
        }
    return nullptr;
}

N::Session* Linked() {
    N::Session* const s = g_session.load(std::memory_order_acquire);
    return s && s->connected() ? s : nullptr;
}
bool IsRole(N::Role role) {
    N::Session* const s = Linked();
    return s && s->role() == role;
}

void Run0(void* o, const wchar_t* fn) {
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(o), fn));
    if (f.valid()) ue_wrap::Call(o, f);
}

void Sound(void* radar, bool in) {
    ue_wrap::FVector at{};
    if (!E::TryGetActorLocation(radar, at)) return;
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(radar), L"soundPlugModule"));
    if (f.valid() && f.SetRaw(L"location", &at, sizeof(at)) && f.Set<bool>(L"in", in)) ue_wrap::Call(radar, f);
}

// HOST: the radar's slots, to every client or to one.
void SendState(void* radar, int onlySlot) {
    N::Session* const s = Linked();
    const ByteArray* const a = Slots(radar);
    if (!s || !a || StateOff()) return;
    N::PhysModsStatePayload p{};
    p.op = kOpRadarState;
    std::memcpy(p.bytes, a->data, kSlots);
    const bool ok = onlySlot > 0 ? s->SendReliableToSlot(onlySlot, N::ReliableKind::PhysModsState, &p, sizeof(p))
                                 : s->SendReliable(N::ReliableKind::PhysModsState, &p, sizeof(p));
    if (ok) ++g_sent;
    if (ok && g_sent <= 5)
        UE_LOGI("radar_mods: HOST the radar's slots %u,%u,%u,%u sent%s", p.bytes[0], p.bytes[1], p.bytes[2], p.bytes[3],
                onlySlot > 0 ? " to one client" : "");
}

void Refuse(uint8_t slot, Why why) {
    ++g_refused[static_cast<size_t>(why)];
    g_tally.Note(slot, WhyName(why), std::chrono::steady_clock::now());
}

// ---- the watches ----

// A module dropped on a slot of a client's copy: the host's copy, where it lands too, plugs it.
sg::Verdict PreSetSlot(const sg::Call&) {
    if (!IsRole(N::Role::Client)) return sg::Verdict::Run;
    if (PlugOff()) {
        ++g_plugsRun;
        return sg::Verdict::Run;
    }
    ++g_plugsCancelled;
    return sg::Verdict::Cancel;
}

// A client's pull: action 4 on a looked-at slot that holds a module, asked with that module.
sg::Verdict PreAction(const sg::Call& c) {
    static R::ParamOffset sAction{L"action"};
    N::Session* const s = Linked();
    if (!s || s->role() != N::Role::Client || AskOff() || !c.object || !c.function || !c.locals || sAction.Of(c.function) < 0)
        return sg::Verdict::Run;
    if (*reinterpret_cast<const uint8_t*>(c.locals + sAction.Of(c.function)) != kActPull) return sg::Verdict::Run;
    int32_t off = -1;
    uint8_t mask = 0;
    if (!g_lookSlotOff.Of(c.object, off, mask) || off < 0 || !(static_cast<const uint8_t*>(c.object)[off] & mask))
        return sg::Verdict::Run;   // the lever or the screen: the game's own
    const int32_t mo = g_lookModuleOff.Of(c.object);
    const uint8_t module = mo >= 0 ? static_cast<const uint8_t*>(c.object)[mo] : 0;
    if (module == 0) return sg::Verdict::Run;   // the game's own "slot is empty" hint
    N::PhysModsStatePayload p{};
    p.op = kOpRadarPull;
    p.byte = module;
    const bool ok = s->SendReliableToSlot(0, N::ReliableKind::PhysModsState, &p, sizeof(p));
    if (ok) ++g_asked;
    UE_LOGI("radar_mods: CLIENT the pull of module %u from the radar asked of the host (sent=%d)", static_cast<unsigned>(module),
            ok ? 1 : 0);
    return sg::Verdict::Cancel;
}

// HOST: its updModules ran (its own plug or pull, a client's dropped module, a pull it ran for a client): the slots are told.
void PostUpd(const sg::Call& c) {
    if (IsRole(N::Role::Host) && c.object && c.object != g_applying) SendState(c.object, -1);
}

// ---- the host's pull for a client ----

void* ModuleClass(void* radar, uint8_t module) {
    void* const lib = R::FindClassDefaultObject(L"lib_C");
    ue_wrap::ParamFrame f(lib ? R::FindDispatchFunctionCached(R::ClassOf(lib), L"physModToActor") : nullptr);
    if (!f.valid() || !f.Set<uint8_t>(L"physMod", module) || !f.Set<void*>(L"__WorldContext", radar) || !ue_wrap::Call(lib, f))
        return nullptr;
    return f.Get<void*>(L"actor");
}

// False keeps the pull at its sender's queue head: the host has no body for the sender yet, so its reach cannot be measured.
bool HostPull(N::Session& s, uint8_t slot, uint8_t module) {
    if (coop::players::Registry::Get().LifeOf(slot) == coop::players::PuppetLife::Dead) {
        Refuse(slot, Why::Dead);
        SendState(Radar(), slot);
        return true;
    }
    void* const radar = Radar();
    ByteArray* const a = Slots(radar);
    ue_wrap::FVector at{};
    if (!a || !E::TryGetActorLocation(radar, at)) {
        Refuse(slot, Why::NoRadar);
        return true;
    }
    const coop::element::IntentSubject sub = coop::element::IntentTarget::ForClientIntent(s, slot, kReachUU).Authorize(radar);
    if (sub.outcome == coop::element::IntentOutcome::NoBody) return false;
    Why why = Why::kCount;
    int index = -1;
    if (!sub && !ReachOff()) why = Why::OutOfReach;
    else
        for (uint8_t i = 0; i < kSlots && index < 0; ++i)
            if (a->data[i] == module) index = i;
    if (why == Why::kCount && index < 0) why = Why::Emptied;
    if (why != Why::kCount) {
        Refuse(slot, why);
        SendState(radar, slot);   // the asker's copy takes the host's slots again
        return true;
    }
    const ue_wrap::FVector fwd = E::GetActorForwardVector(radar);
    void* const cls = ModuleClass(radar, module);
    void* const spawned =
        cls ? E::SpawnActor(cls, ue_wrap::FVector{at.X + fwd.X * kDropAheadCm, at.Y + fwd.Y * kDropAheadCm, at.Z + 40.f}) : nullptr;
    a->data[index] = 0;
    Run0(radar, L"updModules");   // its POST tells every client the slots
    if (!g_updWatch) SendState(radar, -1);   // that POST is not watched here: told at once instead
    Sound(radar, false);
    ++g_pulls;
    UE_LOGI("radar_mods: HOST slot %u pulled module %u from the radar's slot %d (dropped=%d)", static_cast<unsigned>(slot),
            static_cast<unsigned>(module), index, spawned ? 1 : 0);
    return true;
}

// CLIENT: the host's slots written on this copy, and its updModules run.
void Apply(const uint8_t* bytes) {
    void* const radar = Radar();
    ByteArray* const a = Slots(radar);
    if (!a) return;
    if (std::memcmp(a->data, bytes, kSlots) == 0) {
        ++g_applied;   // the copy already shows them: a refusal's answer to a copy that never moved
        return;
    }
    bool plugged = false;
    for (uint8_t i = 0; i < kSlots; ++i)
        if (bytes[i] && !a->data[i]) plugged = true;
    std::memcpy(a->data, bytes, kSlots);
    g_applying = radar;
    Run0(radar, L"updModules");
    g_applying = nullptr;
    Sound(radar, plugged);
    if (++g_applied <= 5) UE_LOGI("radar_mods: CLIENT the host's slots %u,%u,%u,%u written", bytes[0], bytes[1], bytes[2], bytes[3]);
}

}  // namespace

const char* WhyName(Why why) {
    switch (why) {
    case Why::Dead: return "the sender is dead";
    case Why::NoRadar: return "no radar here";
    case Why::NoModule: return "no such module";
    case Why::OutOfReach: return "out of reach";
    case Why::Emptied: return "the slot was emptied first";
    case Why::QueueFull: return "the sender's queue is full";
    default: return "?";
    }
}

// Each watch is made on its own. The client's two refusals are the script gate's own PREs on the radar's bodies, so a
// refused one has no other hook to cancel the body from: it is said as an error, once, naming what then stays this
// machine's own. The host's updModules POST is its tell; without it the host tells its slots at each pull it runs and
// at a joiner's replay, and its own plugs reach no client until the next of those.
void Install(N::Session* session) {
    g_session.store(session, std::memory_order_release);
    if (g_installed) return;
    g_installed = true;
    g_setSlotWatch = sg::WatchName(kRowSetSlot, kTagSetSlot, &PreSetSlot, nullptr);
    g_actionWatch = sg::WatchName(kRowAction, kTagAction, &PreAction, nullptr);
    g_updWatch = sg::WatchName(kRowUpdModules, kTagUpd, nullptr, &PostUpd);
    if (!g_setSlotWatch) UE_LOGE("radar_mods: the setUpgSlot watch was refused -- a client's dropped module plugs its copy alone");
    if (!g_actionWatch) UE_LOGE("radar_mods: the actionOptionIndex watch was refused -- a client's pull empties its copy alone");
    if (!g_updWatch) UE_LOGE("radar_mods: the updModules watch was refused -- the host tells its slots only at a pull and a join");
}

void Tick() {
    if (g_setSlotWatch || g_actionWatch || g_updWatch) sg::ResolvePendingNames();
    g_tally.Flush(std::chrono::steady_clock::now());
    N::Session* const s = Linked();
    if (!s || s->role() != N::Role::Host) return;
    for (uint8_t slot = 1; slot < N::kMaxPeers; ++slot)
        g_slots[slot].queue.Serve(kBudget, NowMs, [&](const N::PhysModsStatePayload& p) {
            return HostPull(*s, slot, p.byte) ? N::Served::Done : N::Served::Wait;
        });
}

void OnPayload(const N::PhysModsStatePayload& p, uint8_t senderSlot) {
    N::Session* const s = Linked();
    if (!s || senderSlot >= N::kMaxPeers) return;
    if (p.op == kOpRadarState) {
        if (s->role() != N::Role::Client || senderSlot != 0) return;
        for (uint8_t i = 0; i < kSlots; ++i)
            if (p.bytes[i] > kMaxModule) return;
        Apply(p.bytes);
        return;
    }
    if (p.op != kOpRadarPull || s->role() != N::Role::Host || senderSlot == 0) return;
    if (p.byte == 0 || p.byte > kMaxModule) return Refuse(senderSlot, Why::NoModule);
    N::PhysModsStatePayload q = p;
    if (!g_slots[senderSlot].queue.Push(std::move(q), kMaxPending)) Refuse(senderSlot, Why::QueueFull);
}

void SendTo(int slot) {
    if (IsRole(N::Role::Host) && slot > 0 && !SnapshotOff()) SendState(Radar(), slot);
}

void OnDisconnect() {
    uint32_t refused = 0;
    for (uint32_t n : g_refused) refused += n;
    if (g_sent || g_applied || g_pulls || refused)
        UE_LOGI("radar_mods: session end -- slots sent %u, written %u, pulls %u (refused %u)", g_sent, g_applied, g_pulls, refused);
    g_sent = g_applied = g_pulls = g_asked = g_plugsCancelled = g_plugsRun = 0;
    for (uint32_t& n : g_refused) n = 0;
    g_tally.Clear();
    g_applying = nullptr;
    g_radar.Reset();
    g_session.store(nullptr, std::memory_order_release);
}

namespace dev {
bool ReadSlots(uint8_t (&out)[4]) {
    const ByteArray* const a = Slots(Radar());
    if (!a) return false;
    std::memcpy(out, a->data, kSlots);
    return true;
}
uint32_t PullsRun() { return g_pulls; }
bool Queued(uint8_t slot) { return slot < N::kMaxPeers && g_slots[slot].queue.size() > 0; }
uint32_t Refused(Why why) { return why < Why::kCount ? g_refused[static_cast<size_t>(why)] : 0; }

uint32_t PullsAsked() { return g_asked; }
uint32_t PlugsCancelled() { return g_plugsCancelled; }
uint32_t PlugsRun() { return g_plugsRun; }
uint32_t StatesSent() { return g_sent; }
}  // namespace dev

}  // namespace coop::radar_mods_sync
