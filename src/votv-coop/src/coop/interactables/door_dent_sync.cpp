// coop/interactables/door_dent_sync.cpp -- see coop/interactables/door_dent_sync.h.
//
// 0.9.0n. door_C::addDamage returns at once while `isMoving`, or for a damage of 1 or less, or a `damageProtected` door;
// else it moves `door_r_root` toward -opendoor and `door_l_root` toward +opendoor by a step of the damage, and calls
// doorOpen(true) once the right leaf is more than 90 cm from opendoor and the door is not open. doorOpen's swing starts
// from where the leaves stand (lerpA_r, lerpA_l).
//
// A dent is the door's REST pose. Any swing ends at a fixed pose and the jam's shake lerps from (0,0,0), so a swing or a
// shake erases a dent, and a door that is moving holds none. The host therefore sends a dent only for a door at rest,
// forgets it at the swing's end (every copy ran the same swing) and sends the rest pose again at the shake's end (a
// jammed doorOpen sends no DoorState, so a client's copy never shakes). A client writes a dent at once when its copy
// rests, else holds it, one per door, until the copy's own rest edge. A dent for a door the door index does not hold
// yet waits for the channel's indexed event, which also writes every other held dent whose copy rests. A DoorState
// received for the door after the dent erases the held dent: the ordered channel makes receipt the order.

#include "coop/interactables/door_dent_sync.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/interactables/interactable_sync.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/net/wire_key_util.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/devices/door.h"
#include "ue_wrap/engine/engine_component.h"
#include "ue_wrap/facts/function_row.h"

#include <cmath>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>
#include <utility>

namespace coop::door_dent_sync {
namespace {

namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace sg = ue_wrap::script_gate;

UE_FACT_FN(kRowAddDamage, "door_dent_sync", L"door_C", L"addDamage", Declared);
// The two rest edges, each of which erases a dent: the swing's end and the jam shake's end. A timeline named `move`
// gives other classes a move__FinishedFunc too, so each callback gates on the door class. A forced swing
// (ue_wrap/devices/door ForceTo) calls move__FinishedFunc itself, which the script gate sees like any other call.
UE_FACT_FN(kRowMoveFinished, "door_dent_sync", nullptr, L"move__FinishedFunc", AnyClass);
UE_FACT_FN(kRowJamFinished, "door_dent_sync", nullptr, L"openJammed__FinishedFunc", AnyClass);
constexpr int kTag = 0x44445301;      // 'DDS'
constexpr int kTagMove = 0x44445302;  // 'DDS' + 1
constexpr int kTagJam = 0x44445303;   // 'DDS' + 2
constexpr float kMovedCm = 0.5f;

N::Session* g_session = nullptr;
bool g_watched = false, g_settled = false;
struct Leaves {
    float r[3], l[3];
};
// HOST: each door's dent as last sent, for the live dedup only (a join replay reads the doors, not this).
std::unordered_map<std::wstring, Leaves> g_sent;
std::unordered_map<std::wstring, Leaves> g_held;  // CLIENT: each door's latest dent its copy could not take yet
uint32_t g_states = 0, g_applied = 0, g_heldPending = 0;

bool IsHost() { return g_session && g_session->running() && g_session->role() == N::Role::Host; }
bool IsClient() { return g_session && g_session->running() && g_session->role() == N::Role::Client; }

void* Field(void* o, const wchar_t* name) {
    const int32_t off = o ? R::FindPropertyOffset(R::ClassOf(o), name) : -1;
    return off >= 0 ? *reinterpret_cast<void**>(static_cast<char*>(o) + off) : nullptr;
}

bool Moving(void* door) {
    const int32_t off = door ? R::FindPropertyOffset(R::ClassOf(door), L"isMoving") : -1;
    return off >= 0 && *(static_cast<const uint8_t*>(door) + off) != 0;
}

bool Read(void* door, Leaves& out) {
    void* const r = Field(door, L"door_r_root");
    void* const l = Field(door, L"door_l_root");
    if (!r || !l) return false;
    const ue_wrap::FVector a = ue_wrap::engine::GetComponentRelativeLocation(r);
    const ue_wrap::FVector b = ue_wrap::engine::GetComponentRelativeLocation(l);
    out = {{a.X, a.Y, a.Z}, {b.X, b.Y, b.Z}};
    return true;
}

void SetRelLoc(void* comp, const float v[3]) {
    static void* fn = nullptr;
    if (!fn)
        if (void* const sc = R::FindClass(L"SceneComponent")) fn = R::FindFunction(sc, L"K2_SetRelativeLocation");
    ue_wrap::ParamFrame f(fn);
    if (!f.valid()) return;
    f.Set<ue_wrap::FVector>(L"NewLocation", ue_wrap::FVector{v[0], v[1], v[2]});
    f.Set<bool>(L"bTeleport", true);
    ue_wrap::Call(comp, f);
}

bool Differs(const Leaves& a, const Leaves& b) {
    for (int i = 0; i < 3; ++i)
        if (std::fabs(a.r[i] - b.r[i]) > kMovedCm || std::fabs(a.l[i] - b.l[i]) > kMovedCm) return true;
    return false;
}

void Send(const std::wstring& key, const Leaves& v, int slot) {
    N::DoorDentStatePayload p{};
    N::WireKeyFromString(key, p.key);
    for (int i = 0; i < 3; ++i) {
        p.right[i] = v.r[i];
        p.left[i] = v.l[i];
    }
    const bool ok = slot >= 0
        ? g_session->SendReliableToSlot(static_cast<uint8_t>(slot), N::ReliableKind::DoorDentState, &p, sizeof(p))
        : g_session->SendReliable(N::ReliableKind::DoorDentState, &p, sizeof(p));
    if (ok) ++g_states;
}

// HOST. A hit that left its door moving started a swing or a jam (addDamage returns at once on a moving door, so only
// this hit's doorOpen set isMoving): that swing erases the dent on every copy, so the door has none to send.
void OnAddDamagePost(const sg::Call& call) {
    if (!IsHost() || !call.object) return;
    const std::wstring key = coop::interactable_sync::DoorKey(call.object);
    if (key.empty()) return;
    if (Moving(call.object)) {
        g_sent.erase(key);
        return;
    }
    Leaves now{};
    if (!Read(call.object, now)) return;
    const auto it = g_sent.find(key);
    if (it != g_sent.end() && !Differs(it->second, now)) return;
    g_sent[key] = now;
    // Red arm: the host keeps its dent and sends none.
    static const bool sendOff = coop::config::ResolveFlag(::coop::config_registry::rows::door_dent_send_off);
    if (sendOff) {
        UE_LOGW("door_dent_sync: door_dent_send_off -- HOST door '%ls' dent not sent", key.c_str());
        return;
    }
    Send(key, now, -1);
    UE_LOGI("door_dent_sync: HOST door '%ls' leaves at R(%.0f,%.0f,%.0f) L(%.0f,%.0f,%.0f)", key.c_str(), now.r[0],
            now.r[1], now.r[2], now.l[0], now.l[1], now.l[2]);
}

void WriteLeaves(void* door, const Leaves& v) {
    void* const r = Field(door, L"door_r_root");
    void* const l = Field(door, L"door_l_root");
    if (!r || !l) return;
    SetRelLoc(r, v.r);
    SetRelLoc(l, v.l);
    ++g_applied;
}

// CLIENT, a rest edge of `door`'s copy: the dent it waited for is written now.
void ApplyHeldAt(void* door) {
    if (g_held.empty()) return;
    const std::wstring key = coop::interactable_sync::DoorKey(door);
    const auto it = key.empty() ? g_held.end() : g_held.find(key);
    if (it == g_held.end() || Moving(door)) return;
    WriteLeaves(door, it->second);
    UE_LOGI("door_dent_sync: CLIENT door '%ls' leaves set to the held dent at its rest edge", key.c_str());
    g_held.erase(it);
}

void OnMoveFinishedPost(const sg::Call& call) {
    if (!call.object || !ue_wrap::door::IsDoor(call.object)) return;
    if (IsClient()) {
        ApplyHeldAt(call.object);
        return;
    }
    if (!IsHost()) return;
    const std::wstring key = coop::interactable_sync::DoorKey(call.object);
    if (!key.empty()) g_sent.erase(key);
}

// HOST: the shake ends on a pose no copy ran, so every copy is sent it.
void OnJamFinishedPost(const sg::Call& call) {
    if (!call.object || !ue_wrap::door::IsDoor(call.object)) return;
    if (IsClient()) {
        ApplyHeldAt(call.object);
        return;
    }
    if (!IsHost()) return;
    const std::wstring key = coop::interactable_sync::DoorKey(call.object);
    Leaves now{};
    if (key.empty() || !Read(call.object, now)) return;
    g_sent[key] = now;
    Send(key, now, -1);
}

// CLIENT, after each rebuild of the door index: a door that was not indexed when its dent came is now, and a held dent
// whose copy came to rest between rest edges is written too.
void OnDoorIndexed() {
    if (!IsClient() || g_held.empty()) return;
    for (auto it = g_held.begin(); it != g_held.end();) {
        void* const door = coop::interactable_sync::ResolveDoor(it->first);
        if (door && !Moving(door)) {
            WriteLeaves(door, it->second);
            UE_LOGI("door_dent_sync: CLIENT door '%ls' leaves set to the held dent at the door index", it->first.c_str());
            it = g_held.erase(it);
        } else {
            ++it;
        }
    }
}

}  // namespace

void Install(N::Session* session) {
    g_session = session;
    if (g_watched) return;
    g_watched = true;
    if (!sg::WatchName(kRowAddDamage, kTag, nullptr, &OnAddDamagePost))
        UE_LOGE("door_dent_sync: the watch on the door's addDamage was refused");
    if (!sg::WatchName(kRowMoveFinished, kTagMove, nullptr, &OnMoveFinishedPost) ||
        !sg::WatchName(kRowJamFinished, kTagJam, nullptr, &OnJamFinishedPost))
        UE_LOGE("door_dent_sync: a watch on a door's rest edge was refused");
    coop::interactable_sync::SetDoorIndexedListener(&OnDoorIndexed);
}

void Tick() {
    if (!g_watched || g_settled) return;
    sg::ResolvePendingNames();
    if (!sg::NameWatchSettled(kRowAddDamage, kTag) || !sg::NameWatchSettled(kRowMoveFinished, kTagMove) ||
        !sg::NameWatchSettled(kRowJamFinished, kTagJam))
        return;
    g_settled = true;
    if (sg::NameWatchLive(kRowAddDamage, kTag) && sg::NameWatchLive(kRowMoveFinished, kTagMove) &&
        sg::NameWatchLive(kRowJamFinished, kTagJam))
        UE_LOGI("door_dent_sync: the watches on the door's addDamage and rest edges are live");
    else UE_LOGE("door_dent_sync: a watch is not live -- a hit door's leaves are not kept in step");
}

void OnState(const N::DoorDentStatePayload& p) {
    if (!IsClient()) return;
    for (int i = 0; i < 3; ++i)
        if (!std::isfinite(p.right[i]) || !std::isfinite(p.left[i])) return;
    const std::wstring key = N::StringFromWireKey(p.key);
    if (key.empty()) return;
    Leaves v{};
    for (int i = 0; i < 3; ++i) {
        v.r[i] = p.right[i];
        v.l[i] = p.left[i];
    }
    void* const door = coop::interactable_sync::ResolveDoor(key);
    if (door && !Moving(door)) {
        WriteLeaves(door, v);
        g_held.erase(key);
        UE_LOGI("door_dent_sync: CLIENT door '%ls' leaves set to the host's", key.c_str());
        return;
    }
    ++g_heldPending;  // the dev counter: a dent that found no copy at rest, held or dropped
    // Red arm: the drop this hold replaced -- a dent that finds no door, or a copy mid-swing, is lost.
    static const bool pendingOff = coop::config::ResolveFlag(::coop::config_registry::rows::door_dent_pending_off);
    if (pendingOff) {
        UE_LOGW("door_dent_sync: door_dent_pending_off -- CLIENT door '%ls' %s, the dent is dropped", key.c_str(),
                door ? "swings" : "is not here");
        return;
    }
    g_held[key] = v;
    UE_LOGI("door_dent_sync: CLIENT door '%ls' dent held pending (%s); %u held so far", key.c_str(),
            door ? "its copy swings" : "no copy indexed yet", g_heldPending);
}

void OnDoorStateReceived(const std::wstring& key) {
    if (IsClient()) g_held.erase(key);
}

uint32_t HeldPendingCount() { return g_heldPending; }

uint32_t HeldNow() { return static_cast<uint32_t>(g_held.size()); }

void SendJoinSnapshotForSlot(int slot) {
    if (!IsHost() || slot <= 0) return;
    // Red arm: the replay sends a joiner nothing.
    static const bool replayOff = coop::config::ResolveFlag(::coop::config_registry::rows::door_dent_replay_off);
    if (replayOff) {
        static bool said = false;
        if (!std::exchange(said, true))
            UE_LOGW("door_dent_sync: door_dent_replay_off -- the join replay sends no dent");
        return;
    }
    // The world, not g_sent: the session that ends with the last client clears g_sent, and a joiner of the next one is
    // owed every dent the host's doors still hold. A dent exists only on a closed door at rest, so each indexed door at
    // rest and shut whose leaves stand off the closed pose is sent.
    static constexpr Leaves kClosed{{0, 0, 0}, {0, 0, 0}};
    std::vector<std::pair<std::wstring, void*>> doors;
    coop::interactable_sync::LiveDoors(doors);
    for (const auto& kv : doors) {
        bool open = false;
        Leaves now{};
        if (Moving(kv.second) || !ue_wrap::door::TryReadOpen(kv.second, open) || open || !Read(kv.second, now)) continue;
        if (Differs(kClosed, now)) Send(kv.first, now, slot);
    }
}

void OnDisconnect() {
    if (g_states || g_applied)
        UE_LOGI("door_dent_sync: session end -- host states sent %u, client states applied %u", g_states, g_applied);
    g_sent.clear();
    g_held.clear();
    g_states = g_applied = g_heldPending = 0;
}

}  // namespace coop::door_dent_sync
