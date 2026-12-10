// coop/interactables/cremator_fuel.cpp -- see coop/interactables/cremator_fuel.h.
//
// 0.9.0n. cremator_C: actionOptionIndex action 4 with lookingAt_valve flips `pouring` and calls updPour; a 0.25 s timer calls
// pouringTimer, which while `pouring` calls pourOut: a sphere trace from `nozzlePour`, and on a prop_gascan_C aligned with
// `gascanAlign` its `amount` += min(gasAmount, pourRate) (clamped to its maxFuel) and isNozzleInGasCan set; then, whether a
// can was reached or not, gasAmount -= pourRate (not below 0), and updPour when the nozzle's state moved. The burn tick adds
// each burned actor's `giveFuel` to gasAmount inside ReceiveTick's ubergraph, a statement with no function of its own.

#include "coop/interactables/cremator_fuel.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/interactables/interactable_sync.h"
#include "coop/items/item_contents.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/net/wire_key_util.h"
#include "coop/props/prop_save_data.h"
#include "ue_wrap/actors/gas_can.h"
#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/devices/cremator.h"
#include "ue_wrap/engine/world_identity.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/world/world_instances.h"

#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <unordered_map>
#include <unordered_set>

namespace coop::cremator_fuel {
namespace {

namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace C  = ue_wrap::cremator;
namespace GC = ue_wrap::gas_can;
namespace sg = ue_wrap::script_gate;

// The machine's own functions. pourOut is the drain and the fill; updPour shows the valve and the stream; ReceiveTick holds
// the burn's add. pouringTimer is the 0.25 s timer's body, which a client's copy must not run.
UE_FACT_FN(kRowPourOut, "cremator_fuel", L"cremator_C", L"pourOut", Declared);
UE_FACT_FN(kRowUpdPour, "cremator_fuel", L"cremator_C", L"updPour", Declared);
UE_FACT_FN(kRowTick, "cremator_fuel", L"cremator_C", L"ReceiveTick", Declared);
UE_FACT_FN(kRowTimer, "cremator_fuel", L"cremator_C", L"pouringTimer", Declared);
constexpr int kTagPourOut = 0x43465001;  // 'CFP'
constexpr int kTagUpdPour = 0x43465002;
constexpr int kTagTick    = 0x43465003;
constexpr int kTagTimer   = 0x43465004;

// What is told when. A client's copy of the machine's fuel is a display (its gauge), so CrematorFuel goes out on an edge of the
// valve or the nozzle, when the fuel reaches zero, at the end of a burn, and every kGasStep units between. The host's count of the can the pour fills
// is the ledger's and is exact: it takes every change of the can's number (a local write). The can's RECORD is the costly send
// (a capture and a chunked blob), so it goes out on the nozzle's edge in or out, when the can reaches its maxFuel, when the
// valve shuts, when the machine's fuel reaches zero, and every kCanStep units since the last record; the last partial step
// is always sent by one of the ends.
constexpr float kGasStep = 5.f;
constexpr float kCanStep = 10.f;
constexpr size_t kMaxHeld = 64;   // CLIENT: rows held for a cremator this copy has not resolved; the host names at most the level's

N::Session* g_session = nullptr;
bool g_settled = false;

// An object by its slot and serial (the engine's weak pointer, ue_wrap::CachedObjRef's identity): a destroyed object's entry is
// never read as a new object's that took its address. 0 for an object with no slot.
uint64_t KeyOf(void* obj) {
    const int32_t idx = obj ? R::InternalIndexOf(obj) : -1;
    if (idx < 0) return 0;
    return (static_cast<uint64_t>(static_cast<uint32_t>(idx)) << 32) | static_cast<uint32_t>(R::AllocateSlotSerial(idx));
}

// HOST: what was last told of each cremator. Written only after a successful send; one world's, cleared when the world changes
// and at session end.
struct Told {
    float gas = -1.f;
    bool pouring = false;
    bool nozzle = false;
    bool wasBurning = false;   // the machine's windup was above zero at the last tick that looked: its burn is winding
    int32_t actors = 0;        // the burning-actors count (`actors`) at that tick
};
std::unordered_map<uint64_t, Told> g_toldCremator;
uint32_t g_burning = 0;        // the entries above whose wasBurning is set, so an idle machine's tick returns at one float and one count

// HOST: the can each cremator's pour last reached, and what was last noted to the ledger and published of it.
struct Pour {
    ue_wrap::CachedObjRef can;
    std::wstring canKey;
    float noted = -1.f;
    float published = -1.f;
    bool nozzle = false;
};
std::unordered_map<uint64_t, Pour> g_pour;
uint32_t g_world = 0;

// CLIENT: the latest row per cremator key whose machine this copy has not resolved yet (the level streams in after the host's
// first rows), applied by the cremator channel's per-tick hook once it resolves. Said once per key.
std::unordered_map<std::wstring, N::CrematorFuelPayload> g_held;
std::unordered_set<std::wstring> g_heldSaid;

// The can the BP's last pourOut filled is a LOCAL of that body (the dynamic cast's result), read from the frame at the POST.
R::LocalOffset g_canLocal{L"K2Node_DynamicCast_AsProp_Gascan"};
bool g_canLocalSaid = false;

uint32_t g_fuelSends = 0, g_fills = 0, g_valvesShown = 0, g_pourCancelled = 0;

bool IsHost() { return g_session && g_session->running() && g_session->role() == N::Role::Host; }
bool IsClient() { return g_session && g_session->running() && g_session->role() == N::Role::Client; }

// [dev] the reds of the cremator fuel drill, each read where it acts.
bool JoinOff() {
    static const bool off = coop::config::ResolveFlag(coop::config_registry::rows::cremator_fuel_join_off);
    return off;
}
bool BurnMarkOff() {
    static const bool off = coop::config::ResolveFlag(coop::config_registry::rows::cremator_burn_mark_off);
    return off;
}
bool FillPublishOff() {
    static const bool off = coop::config::ResolveFlag(coop::config_registry::rows::cremator_fill_publish_off);
    return off;
}

void SyncWorld() {
    const uint32_t gen = ue_wrap::world_identity::Generation();
    if (gen == g_world) return;
    g_world = gen;
    g_toldCremator.clear();
    g_burning = 0;
    g_pour.clear();
    g_held.clear();
}

bool SendCremator(const std::wstring& key, float gas, bool pouring, bool nozzle, int slot) {
    if (!g_session || !g_session->connected()) return false;
    N::CrematorFuelPayload p{};
    N::WireKeyFromString(key, p.key);
    p.gas = gas;
    p.pouring = pouring ? 1 : 0;
    p.nozzleInCan = nozzle ? 1 : 0;
    const bool ok = slot >= 0 ? g_session->SendReliableToSlot(static_cast<uint8_t>(slot), N::ReliableKind::CrematorFuel, &p, sizeof(p))
                              : g_session->SendReliable(N::ReliableKind::CrematorFuel, &p, sizeof(p));
    if (ok) ++g_fuelSends;
    return ok;
}

// HOST: one of the machine's own functions ran on `c`. What differs from what was last told of it goes to every client (see the
// steps above). With no world-ready peer nothing is built or sent: the connect snapshot gives a later joiner every cremator.
void Mark(void* c, bool burnEvent = false) {
    if (!c || !g_session->AnyWorldReadyPeer() || !C::IsCremator(c)) return;
    float gas = 0.f;
    bool pouring = false, nozzle = false;
    if (!C::ReadGasAmount(c, gas) || !C::ReadPouring(c, pouring) || !C::ReadNozzleInGasCan(c, nozzle)) return;
    SyncWorld();
    const uint64_t id = KeyOf(c);
    if (!id) return;
    Told& t = g_toldCremator[id];
    const bool same = t.pouring == pouring && t.nozzle == nozzle && std::fabs(t.gas - gas) < kGasStep && !(gas <= 0.f && t.gas > 0.f);
    if (same && !(burnEvent && gas != t.gas)) return;
    const std::wstring key = coop::interactable_sync::CrematorKey(c);
    if (key.empty()) return;
    if (t.pouring != pouring)
        UE_LOGI("cremator_fuel: HOST cremator '%ls' valve %s, fuel %.1f", key.c_str(), pouring ? "open" : "shut", gas);
    if (SendCremator(key, gas, pouring, nozzle, -1)) {
        t.gas = gas;
        t.pouring = pouring;
        t.nozzle = nozzle;
    }
}

// HOST: the can of `p` as the machine's pour left it: its number is the host's count, and its record goes to every peer, so a
// client's copy shows the fuel and a client's stale record of it is refused. Nothing is sent when that number was published.
void PublishCan(Pour& p) {
    void* const can = p.can.Get();
    float amount = 0.f;
    if (!can || p.canKey.empty() || !GC::ReadAmount(can, amount)) return;
    if (amount != p.noted) {
        coop::item_contents::NoteHostWrite(p.canKey, amount);
        p.noted = amount;
    }
    // [dev] the fill drill's red: the filled can's record is not published.
    if (FillPublishOff() || amount == p.published) return;
    if (!coop::prop_save_data::Publish(g_session, can, p.canKey)) return;
    p.published = amount;
    ++g_fills;
}

// HOST: the can the BP's pourOut reached, read from the frame at the POST. Null when its local did not resolve (said once).
void* CanOf(const sg::Call& call) {
    const int32_t off = g_canLocal.Of(call.function);
    if (off < 0 || !call.locals) {
        if (!g_canLocalSaid) {
            g_canLocalSaid = true;
            UE_LOGW("cremator_fuel: pourOut's local of the can it filled did not resolve -- a can the cremator fills is not "
                    "published (said once)");
        }
        return nullptr;
    }
    void* can = nullptr;
    std::memcpy(&can, call.locals + off, sizeof(can));
    return can;
}

// HOST: after a pourOut. The ledger takes every change of the can's number; the record goes out on the edges named above.
void FollowPour(const sg::Call& call) {
    void* const c = call.object;
    const uint64_t id = c ? KeyOf(c) : 0;
    if (!id || !C::IsCremator(c)) return;
    bool nozzle = false;
    float gas = 0.f;
    if (!C::ReadNozzleInGasCan(c, nozzle) || !C::ReadGasAmount(c, gas)) return;
    SyncWorld();
    Pour& p = g_pour[id];
    if (nozzle) {
        void* const can = CanOf(call);
        float amount = 0.f, maxFuel = 0.f;
        if (can && GC::ReadAmount(can, amount)) {
            if (can != p.can.Get()) {
                p.can.Set(can);
                p.canKey = ue_wrap::prop::GetKeyString(can);
                if (p.canKey == L"None") p.canKey.clear();
                p.noted = p.published = -1.f;
            }
            if (!p.canKey.empty() && amount != p.noted) {
                coop::item_contents::NoteHostWrite(p.canKey, amount);
                p.noted = amount;
            }
            const bool full = GC::ReadMaxFuel(can, maxFuel) && amount >= maxFuel;
            if (!p.nozzle || p.published < 0.f || (full && p.published < amount) || amount - p.published >= kCanStep) PublishCan(p);
        }
    } else if (p.nozzle) {
        PublishCan(p);   // the nozzle left the can
    }
    if (gas <= 0.f && p.nozzle) PublishCan(p);   // the machine ran dry
    p.nozzle = nozzle;
}

// ---- the watches ----

// A client's copy pours nothing: its pour timer and its own pourOut are refused; the host's fuel and nozzle reach it.
sg::Verdict OnClientPre(const sg::Call&) {
    if (!IsClient()) return sg::Verdict::Run;
    ++g_pourCancelled;
    return sg::Verdict::Cancel;
}

void OnPourOutPost(const sg::Call& call) {
    if (!IsHost()) return;
    FollowPour(call);
    Mark(call.object);
}

void OnUpdPourPost(const sg::Call& call) {
    if (!IsHost()) return;
    Mark(call.object);
    // The valve shut: the pour has ended, so the can it reached is published as it stands.
    bool pouring = true;
    if (!call.object || !C::ReadPouring(call.object, pouring) || pouring) return;
    const auto it = g_pour.find(KeyOf(call.object));
    if (it != g_pour.end()) PublishCan(it->second);
}

// The burn's add is a statement of the tick's ubergraph, so the tick is its function. Each burned object's giveFuel is added to
// gasAmount just before the object is destroyed (bytecode offset 4021 of the ubergraph, cremator.cpp); the object then leaves
// `actors`, the array the burn loop walks. The burn loop runs while `windup` is above zero, and windup STAYS at 1 while the lever
// is on (isActive clears only on a second pull), so a long burn never returns to zero: the burn's end is the list SHRINKING. A
// burn that adds under kGasStep would never be told by the steps, so when the count decreases, or windup returns to zero, the
// exact gasAmount is sent if it differs from what was told. A winding machine costs one more int read per tick; an idle one
// returns at one float and one count.
void OnTickPost(const sg::Call& call) {
    if (!IsHost()) return;
    float windup = 0.f;
    if (!C::ReadWindup(call.object, windup)) return;
    if (windup <= 0.f && g_burning == 0) return;
    // [dev] the burn drill's red: the burn's fuel is told by nothing.
    if (BurnMarkOff()) return;
    const uint64_t id = KeyOf(call.object);
    if (!id) return;
    if (windup > 0.f) {
        SyncWorld();
        Told& t = g_toldCremator[id];
        const int32_t n = C::ReadActorCount(call.object);
        if (!t.wasBurning) {
            t.wasBurning = true;
            ++g_burning;
            t.actors = n;
        }
        const bool shrank = n >= 0 && n < t.actors;
        if (n >= 0) t.actors = n;
        Mark(call.object, shrank);
        return;
    }
    const auto it = g_toldCremator.find(id);
    if (it == g_toldCremator.end() || !it->second.wasBurning) return;
    it->second.wasBurning = false;
    --g_burning;
    Mark(call.object, true);
}

struct Watch { const ue_wrap::facts::Function* row; int tag; sg::PreFn pre; sg::PostFn post; };
const Watch kWatches[] = {
    { &kRowPourOut, kTagPourOut, &OnClientPre, &OnPourOutPost },
    { &kRowUpdPour, kTagUpdPour, nullptr, &OnUpdPourPost },
    { &kRowTick, kTagTick, nullptr, &OnTickPost },
    { &kRowTimer, kTagTimer, &OnClientPre, nullptr },
};
constexpr int kWatchCount = static_cast<int>(sizeof(kWatches) / sizeof(kWatches[0]));
bool g_watched = false;

// CLIENT: a row onto the copy. The stream and its sound follow the valve, the nozzle and whether any fuel is left.
void ApplyFuel(void* c, const N::CrematorFuelPayload& p) {
    bool pouring = false, nozzle = false;
    float gas = 0.f;
    if (!C::ReadPouring(c, pouring) || !C::ReadNozzleInGasCan(c, nozzle) || !C::ReadGasAmount(c, gas)) return;
    const bool wantPour = p.pouring != 0, wantNozzle = p.nozzleInCan != 0;
    C::WriteGasAmount(c, p.gas);
    C::WritePouring(c, wantPour);
    C::WriteNozzleInGasCan(c, wantNozzle);
    if (pouring == wantPour && nozzle == wantNozzle && (gas > 0.f) == (p.gas > 0.f)) return;
    const bool ran = C::CallUpdPour(c);
    ++g_valvesShown;
    UE_LOGI("cremator_fuel: CLIENT cremator valve %s, nozzle %s, fuel %.1f, as the host's (updPour ran=%d)",
            wantPour ? "open" : "shut", wantNozzle ? "in a can" : "free", p.gas, ran ? 1 : 0);
}

}  // namespace

void Install(N::Session* session) {
    g_session = session;
    if (g_watched) return;
    g_watched = true;
    for (const Watch& w : kWatches)
        if (!sg::WatchName(*w.row, w.tag, w.pre, w.post))
            UE_LOGE("cremator_fuel: the watch on the cremator's '%ls' was refused", w.row->Name());
}

void Tick() {
    if (!g_watched || g_settled) return;
    sg::ResolvePendingNames();
    int live = 0;
    for (const Watch& w : kWatches) {
        if (!sg::NameWatchSettled(*w.row, w.tag)) return;
        if (sg::NameWatchLive(*w.row, w.tag)) ++live;
    }
    g_settled = true;
    if (live == kWatchCount) UE_LOGI("cremator_fuel: the watches on the cremator's pourOut, updPour, ReceiveTick and pouringTimer are live");
    else UE_LOGE("cremator_fuel: %d of %d watches are not live -- the cremator's fuel does not follow its own functions",
                 kWatchCount - live, kWatchCount);
}

// Divergence from MTA only in where the state rides: its entity-add packet carries a vehicle's whole state in one write
// (CPacketHandler.cpp:3472-3474), and a cremator's fuel is a kind of its own, sent right after the joiner's ready edge.
void SendJoinSnapshotForSlot(int slot) {
    if (!IsHost() || slot <= 0) return;
    void* found[64];
    const int n = ue_wrap::world_instances::Find(L"cremator_C", found, 64);
    int sent = 0;
    for (int i = 0; i < n; ++i) {
        const std::wstring key = coop::interactable_sync::CrematorKey(found[i]);
        float gas = 0.f;
        bool pouring = false, nozzle = false;
        if (key.empty() || !C::ReadGasAmount(found[i], gas) || !C::ReadPouring(found[i], pouring) ||
            !C::ReadNozzleInGasCan(found[i], nozzle))
            continue;
        // [dev] the join arm's red: the valve and the nozzle do not ride the snapshot (the fuel comes with the save).
        if (JoinOff()) pouring = nozzle = false;
        if (SendCremator(key, gas, pouring, nozzle, slot)) ++sent;
    }
    if (sent) UE_LOGI("cremator_fuel: HOST sent %d cremators to joining slot %d", sent, slot);
}

void OnCrematorFuel(const N::CrematorFuelPayload& p) {
    if (!IsClient()) return;
    SyncWorld();
    const std::wstring key = N::StringFromWireKey(p.key);
    void* const c = coop::interactable_sync::ResolveCremator(key);
    if (!c) {
        // The level streams in after the host's first rows: the latest row per key waits for its machine.
        if (g_held.size() >= kMaxHeld && !g_held.count(key)) return;
        g_held[key] = p;
        if (g_heldSaid.insert(key).second)
            UE_LOGI("cremator_fuel: CLIENT holds the host's row for cremator '%ls' until this copy resolves it (said once)", key.c_str());
        return;
    }
    g_held.erase(key);
    ApplyFuel(c, p);
}

void TickHeld() {
    if (g_held.empty()) return;
    SyncWorld();
    for (auto it = g_held.begin(); it != g_held.end();) {
        void* const c = coop::interactable_sync::ResolveCremator(it->first);
        if (!c) {
            ++it;
            continue;
        }
        ApplyFuel(c, it->second);
        it = g_held.erase(it);
    }
}

void OnDisconnect() {
    if (g_fuelSends || g_fills || g_valvesShown || g_pourCancelled)
        UE_LOGI("cremator_fuel: session end -- fuel rows sent %u, cans published %u; valves shown %u, own pours refused %u",
                g_fuelSends, g_fills, g_valvesShown, g_pourCancelled);
    g_toldCremator.clear();
    g_burning = 0;
    g_pour.clear();
    g_held.clear();
    g_heldSaid.clear();
    g_world = 0;
    g_canLocalSaid = false;
    g_fuelSends = g_fills = g_valvesShown = g_pourCancelled = 0;
}

}  // namespace coop::cremator_fuel
