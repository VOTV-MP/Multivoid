// coop/items/fishing_sync.cpp -- the host runs each cast and streams its display state.

#include "coop/items/fishing_sync.h"

#include "coop/element/element.h"
#include "coop/element/intent_authority.h"
#include "coop/net/intent_bucket.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/net/wire_key_util.h"
#include "coop/player/hand_item.h"
#include "coop/player/hand_record_sync.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/props/prop_echo_suppress.h"
#include "coop/props/prop_element_tracker.h"
#include "coop/props/active_drive.h"

#include "ue_wrap/actors/fishing_rod.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/facts/function_row.h"

#include <atomic>
#include <cmath>
#include <cstring>
#include <deque>
#include <string>

namespace coop::fishing_sync {
namespace {
namespace FR = ue_wrap::fishing_rod;
namespace E = ue_wrap::engine;
namespace GT = ue_wrap::game_thread;
namespace sg = ue_wrap::script_gate;

UE_FACT_FN(kRowLmb, "fishing_sync", L"prop_fishingRod_C", L"playerHandUse_LMB", Declared);
UE_FACT_FN(kRowRmb, "fishing_sync", L"prop_fishingRod_C", L"playerHandUse_RMB", Declared);
UE_FACT_FN(kRowBind, "fishing_sync", L"prop_fishingRod_C", L"bind", Declared);
UE_FACT_FN(kRowWheel, "fishing_sync", nullptr, L"playerHandMouseWheel", AnyClass);
UE_FACT_FN(kRowUp, "fishing_sync", L"prop_fishingRod_C", L"Up", Declared);
UE_FACT_FN(kRowDown, "fishing_sync", L"prop_fishingRod_C", L"Down", Declared);
UE_FACT_FN(kRowStringTick, "fishing_sync", L"fishingRodString_C", L"ReceiveTick", Declared);
UE_FACT_FN(kRowDrops, "fishing_sync", L"fishingRodString_C", L"processDrops", Declared);
UE_FACT_FN(kRowGetMainPlayer, "fishing_sync", L"lib_C", L"getMainPlayer", Declared);

constexpr int kLmbTag = 1, kRmbTag = 2, kBindTag = 3, kWheelTag = 4, kUpTag = 5,
              kDownTag = 6, kTickTag = 7, kDropsTag = 8, kPlayerTag = 9;
constexpr coop::net::IntentBudget kIntentBudget{6.f, 8.f};
constexpr size_t kMaxQueue = 8;
constexpr uint64_t kPollMs = 50;
constexpr uint64_t kKeepaliveMs = 2000;
constexpr float kMoveEps = 2.f;
constexpr float kAngleEps = 1.5f;

std::atomic<coop::net::Session*> g_session{nullptr};
bool g_watchesRegistered = false;
uint16_t g_nextSeq = 0;

struct IntentQueue {
    coop::net::IntentBucket budget;
    std::deque<coop::net::FishingIntentPayload> pending;
};
IntentQueue g_intents[coop::net::kMaxPeers];

struct HostCast {
    ue_wrap::CachedObjRef string;
    uint16_t seq = 0;
    uint64_t lastPoll = 0;
    uint64_t lastSend = 0;
    coop::net::FishingStatePayload last{};
    bool sent = false;
};
HostCast g_hostCasts[coop::net::kMaxPeers];

struct HeldRodWatch {
    void* actor = nullptr;
    std::wstring bait;
    bool initialized = false;
};
HeldRodWatch g_heldRods[coop::net::kMaxPeers];

struct ClientMirror {
    ue_wrap::CachedObjRef string;
    ue_wrap::CachedObjRef lastRod;
    bool cableAttached = false;
    uint16_t seq = 0;
    uint64_t lastDrive = 0;
    std::wstring bait;
    coop::net::FishingStatePayload state{};
};
ClientMirror g_mirrors[coop::net::kMaxPeers];

struct MainPlayerSubstitution {
    void* rod = nullptr;
    void* holder = nullptr;
    bool active = false;
};
MainPlayerSubstitution g_substitution;

bool IsClient(coop::net::Session* session) {
    return session && session->connected() && session->role() != coop::net::Role::Host;
}

bool IsHost(coop::net::Session* session) {
    return session && session->connected() && session->role() == coop::net::Role::Host;
}

void* RodForSlot(uint8_t slot) {
    if (slot == coop::players::Registry::Get().LocalPeerId()) {
        void* actor = coop::hand_item::LocalHandActor();
        return actor && FR::IsFishingRod(actor) ? actor : nullptr;
    }
    void* actor = coop::hand_item::MirrorActorForSlot(slot);
    return actor && FR::IsFishingRod(actor) ? actor : nullptr;
}

void SendIntent(coop::net::Session& session, uint8_t op) {
    void* local = coop::players::Registry::Get().Local();
    void* rod = coop::hand_item::LocalHandActor();
    if (!local || !rod || !FR::IsFishingRod(rod)) return;
    coop::hand_item::AnnounceHeldNow(session, local, rod);

    ue_wrap::FVector start{}, end{};
    if (!E::ReadMainPlayerArm(local, start, end)) {
        if (!E::TryGetActorLocation(local, start)) return;
        const ue_wrap::FVector forward = E::GetActorForwardVector(local);
        end = {start.X + forward.X * 150.f, start.Y + forward.Y * 150.f, start.Z + forward.Z * 150.f};
    }
    ue_wrap::FVector forward{end.X - start.X, end.Y - start.Y, end.Z - start.Z};
    const float length = std::sqrt(forward.X * forward.X + forward.Y * forward.Y + forward.Z * forward.Z);
    if (length > 1e-4f) {
        forward.X /= length; forward.Y /= length; forward.Z /= length;
    } else {
        forward = E::GetActorForwardVector(local);
    }
    coop::net::FishingIntentPayload payload{};
    payload.op = op;
    payload.aimStart[0] = start.X; payload.aimStart[1] = start.Y; payload.aimStart[2] = start.Z;
    payload.aimEnd[0] = end.X; payload.aimEnd[1] = end.Y; payload.aimEnd[2] = end.Z;
    payload.fwd[0] = forward.X; payload.fwd[1] = forward.Y; payload.fwd[2] = forward.Z;
    session.SendReliable(coop::net::ReliableKind::FishingIntent, &payload, sizeof(payload));
}

sg::Verdict OnLmb(const sg::Call& call) {
    auto* session = g_session.load(std::memory_order_acquire);
    if (!IsClient(session) || call.fromOurCode || !FR::IsFishingRod(call.object)) return sg::Verdict::Run;
    SendIntent(*session, coop::net::fishing_op::kLmb);
    return sg::Verdict::Cancel;
}

sg::Verdict OnRmb(const sg::Call& call) {
    auto* session = g_session.load(std::memory_order_acquire);
    if (!IsClient(session) || call.fromOurCode || !FR::IsFishingRod(call.object)) return sg::Verdict::Run;
    SendIntent(*session, coop::net::fishing_op::kRmb);
    return sg::Verdict::Cancel;
}

sg::Verdict OnBind(const sg::Call& call) {
    auto* session = g_session.load(std::memory_order_acquire);
    if (!session || !session->connected() || !FR::IsFishingRod(call.object)) return sg::Verdict::Run;
    if (session->role() != coop::net::Role::Host || call.object != coop::hand_item::LocalHandActor())
        return sg::Verdict::Cancel;
    return sg::Verdict::Run;
}

sg::Verdict OnWheel(const sg::Call& call) {
    auto* session = g_session.load(std::memory_order_acquire);
    if (!IsClient(session) || call.fromOurCode || !FR::IsFishingRod(call.object)) return sg::Verdict::Run;
    float delta = 0.f;
    if (!FR::ReadWheelDelta(call.function, call.locals, delta)) return sg::Verdict::Run;
    if (!std::isfinite(delta)) return sg::Verdict::Cancel;
    if (delta > 0.f) SendIntent(*session, coop::net::fishing_op::kScrollUp);
    else if (delta < 0.f) SendIntent(*session, coop::net::fishing_op::kScrollDown);
    return sg::Verdict::Cancel;
}

sg::Verdict OnUp(const sg::Call& call) {
    auto* session = g_session.load(std::memory_order_acquire);
    if (!IsClient(session) || call.fromOurCode || !FR::IsFishingRod(call.object)) return sg::Verdict::Run;
    SendIntent(*session, coop::net::fishing_op::kScrollUp);
    return sg::Verdict::Cancel;
}

sg::Verdict OnDown(const sg::Call& call) {
    auto* session = g_session.load(std::memory_order_acquire);
    if (!IsClient(session) || call.fromOurCode || !FR::IsFishingRod(call.object)) return sg::Verdict::Run;
    SendIntent(*session, coop::net::fishing_op::kScrollDown);
    return sg::Verdict::Cancel;
}

sg::Verdict OnStringTick(const sg::Call& call) {
    auto* session = g_session.load(std::memory_order_acquire);
    return IsClient(session) && FR::IsFishingString(call.object) ? sg::Verdict::Cancel : sg::Verdict::Run;
}

sg::Verdict OnDrops(const sg::Call& call) { return OnStringTick(call); }

sg::Verdict OnGetMainPlayer(const sg::Call& call) {
    if (!g_substitution.active || !g_substitution.holder ||
        (call.callerObject != g_substitution.rod && !FR::IsFishingString(call.callerObject)))
        return sg::Verdict::Run;
    const int32_t offset = FR::GetMainPlayerOutParamOffset(call.function);
    uint8_t* output = offset >= 0 ? sg::OutParamPtr(call, offset) : nullptr;
    if (!output) return sg::Verdict::Run;
    std::memcpy(output, &g_substitution.holder, sizeof(g_substitution.holder));
    return sg::Verdict::Cancel;
}

bool FiniteWorld(float value) {
    return std::isfinite(value) && std::fabs(value) <= coop::net::kMaxCoord;
}

bool ValidIntent(const coop::net::FishingIntentPayload& payload) {
    if (payload.op > coop::net::fishing_op::kMax || payload._pad[0] || payload._pad[1] || payload._pad[2]) return false;
    const float values[] = {payload.aimStart[0], payload.aimStart[1], payload.aimStart[2],
                            payload.aimEnd[0], payload.aimEnd[1], payload.aimEnd[2],
                            payload.fwd[0], payload.fwd[1], payload.fwd[2]};
    for (float value : values) if (!FiniteWorld(value)) return false;
    const float dx = payload.aimEnd[0] - payload.aimStart[0];
    const float dy = payload.aimEnd[1] - payload.aimStart[1];
    const float dz = payload.aimEnd[2] - payload.aimStart[2];
    const float distance = std::sqrt(dx * dx + dy * dy + dz * dz);
    const float fwdLength = std::sqrt(payload.fwd[0] * payload.fwd[0] +
                                      payload.fwd[1] * payload.fwd[1] + payload.fwd[2] * payload.fwd[2]);
    return std::isfinite(distance) && distance <= coop::net::kMaxCoord &&
           std::isfinite(fwdLength) && std::fabs(fwdLength - 1.f) <= 0.05f;
}

coop::net::FishingStatePayload MakeState(uint8_t slot, uint16_t seq, const FR::RodState& rod,
                                         const FR::StringState& line) {
    coop::net::FishingStatePayload payload{};
    payload.ownerSlot = slot;
    payload.seq = seq;
    payload.length = rod.length;
    payload.buoyLoc[0] = line.buoyLoc.X; payload.buoyLoc[1] = line.buoyLoc.Y; payload.buoyLoc[2] = line.buoyLoc.Z;
    payload.buoyRot[0] = line.buoyRot.Pitch; payload.buoyRot[1] = line.buoyRot.Yaw; payload.buoyRot[2] = line.buoyRot.Roll;
    payload.hookLoc[0] = line.hookLoc.X; payload.hookLoc[1] = line.hookLoc.Y; payload.hookLoc[2] = line.hookLoc.Z;
    payload.hookRot[0] = line.hookRot.Pitch; payload.hookRot[1] = line.hookRot.Yaw; payload.hookRot[2] = line.hookRot.Roll;
    if (!line.bait.empty()) {
        payload.flags |= coop::net::kFishingFlagHasBait;
        coop::net::WireKeyFromString(line.bait, payload.bait);
    }
    if (line.catchedActor) {
        const auto id = coop::prop_element_tracker::GetPropElementIdForActor(line.catchedActor);
        if (id != coop::element::kInvalidId) {
            payload.flags |= coop::net::kFishingFlagHasCatch;
            payload.catchedEid = static_cast<uint32_t>(id);
        }
    }
    return payload;
}

bool Changed(const coop::net::FishingStatePayload& a, const coop::net::FishingStatePayload& b) {
    if (a.flags != b.flags || a.catchedEid != b.catchedEid || a.bait.len != b.bait.len ||
        std::memcmp(a.bait.data, b.bait.data, sizeof(a.bait.data)) != 0 || std::fabs(a.length - b.length) > 0.5f)
        return true;
    for (int i = 0; i < 3; ++i) {
        if (std::fabs(a.buoyLoc[i] - b.buoyLoc[i]) > kMoveEps ||
            std::fabs(a.hookLoc[i] - b.hookLoc[i]) > kMoveEps ||
            std::fabs(a.buoyRot[i] - b.buoyRot[i]) > kAngleEps ||
            std::fabs(a.hookRot[i] - b.hookRot[i]) > kAngleEps) return true;
    }
    return false;
}

void SendDestroy(coop::net::Session& session, uint8_t owner, uint16_t seq) {
    coop::net::FishingDestroyPayload payload{};
    payload.ownerSlot = owner;
    payload.seq = seq;
    session.SendReliable(coop::net::ReliableKind::FishingDestroy, &payload, sizeof(payload));
}

void RunIntent(coop::net::Session& session, uint8_t slot, const coop::net::FishingIntentPayload& payload) {
    void* rod = RodForSlot(slot);
    coop::RemotePlayer* remote = coop::players::Registry::Get().Puppet(slot);
    void* holder = remote && remote->valid() ? remote->GetActor() : nullptr;
    if (!rod || !holder) return;
    const auto target = coop::element::IntentTarget::ForClientIntent(session, slot, 300.f);
    const auto reach = target.AuthorizeSegment(
        {payload.aimStart[0], payload.aimStart[1], payload.aimStart[2]},
        {payload.aimEnd[0], payload.aimEnd[1], payload.aimEnd[2]});
    if (!reach) return;

    FR::WriteRodHolder(rod, holder);
    g_substitution = {rod, holder, true};
    switch (payload.op) {
    case coop::net::fishing_op::kLmb: FR::CallHandUseLmb(rod, holder); break;
    case coop::net::fishing_op::kRmb: FR::CallHandUseRmb(rod, holder); break;
    case coop::net::fishing_op::kScrollUp: FR::CallScrollUp(rod); break;
    case coop::net::fishing_op::kScrollDown: FR::CallScrollDown(rod); break;
    default: break;
    }
    g_substitution = {};
    // Keep the puppet as the rod's holder. Later rod verbs and destruction callbacks use this field.
    if (payload.op == coop::net::fishing_op::kRmb) coop::hand_record_sync::NoteHeldItemChanged(rod);
}

void TickHost(coop::net::Session& session, uint64_t now) {
    for (uint8_t slot = 1; slot < coop::net::kMaxPeers; ++slot) {
        IntentQueue& queue = g_intents[slot];
        if (!queue.pending.empty() && queue.budget.Take(kIntentBudget, now)) {
            const auto payload = queue.pending.front();
            queue.pending.pop_front();
            RunIntent(session, slot, payload);
        }
    }
    for (uint8_t slot = 0; slot < coop::net::kMaxPeers; ++slot) {
        HostCast& cast = g_hostCasts[slot];
        FR::RodState rodState{};
        void* rod = RodForSlot(slot);
        const bool hasRod = rod && FR::ReadRodState(rod, rodState);
        if (slot == coop::players::Registry::Get().LocalPeerId()) {
            HeldRodWatch& watch = g_heldRods[slot];
            if (!hasRod) watch = {};
            else if (!watch.initialized || watch.actor != rod) {
                watch.actor = rod;
                watch.bait = rodState.bait;
                watch.initialized = true;
            } else if (watch.bait != rodState.bait) {
                coop::hand_record_sync::NoteHeldItemChanged(rod);
                watch.bait = rodState.bait;
            }
        }
        void* line = hasRod ? rodState.stringActor : nullptr;
        if (!line) {
            if (cast.seq) SendDestroy(session, slot, cast.seq);
            cast = {};
            continue;
        }
        if (cast.string.Get() != line) {
            if (cast.seq) SendDestroy(session, slot, cast.seq);
            cast = {};
            cast.string.Set(line);
            if (++g_nextSeq == 0) ++g_nextSeq;
            cast.seq = g_nextSeq;
        }
        if (now - cast.lastPoll < kPollMs) continue;
        cast.lastPoll = now;
        FR::StringState lineState{};
        if (!FR::ReadStringState(line, lineState)) continue;
        const auto payload = MakeState(slot, cast.seq, rodState, lineState);
        if (!cast.sent || Changed(cast.last, payload) || now - cast.lastSend >= kKeepaliveMs) {
            session.SendReliable(coop::net::ReliableKind::FishingState, &payload, sizeof(payload));
            cast.last = payload;
            cast.lastSend = now;
            cast.sent = true;
        }
    }
}

void TickClient() {
    const uint64_t now = coop::active_drive::NowMs();
    for (uint8_t slot = 0; slot < coop::net::kMaxPeers; ++slot) {
        ClientMirror& mirror = g_mirrors[slot];
        if (!mirror.string.Alive()) { DestroyMirror(mirror); continue; }
        if (now - mirror.lastDrive < kPollMs) continue;
        void* rod = RodForSlot(slot);
        if (rod != mirror.lastRod.Get()) {
            mirror.lastRod.Set(rod);
            mirror.cableAttached = false;
        }
        const auto& state = mirror.state;
        const bool cableReady = FR::DriveStringMirror(mirror.string.Get(), rod, state.length,
            {state.buoyLoc[0], state.buoyLoc[1], state.buoyLoc[2]},
            {state.buoyRot[0], state.buoyRot[1], state.buoyRot[2]},
            {state.hookLoc[0], state.hookLoc[1], state.hookLoc[2]},
            {state.hookRot[0], state.hookRot[1], state.hookRot[2]}, mirror.bait,
            (state.flags & coop::net::kFishingFlagHasBait) != 0, !mirror.cableAttached);
        if (cableReady) mirror.cableAttached = true;
        mirror.lastDrive = now;
    }
}

void DestroyMirror(ClientMirror& mirror) {
    if (void* actor = mirror.string.Get()) {
        coop::prop_echo_suppress::MarkIncomingDestroy(actor);
        E::DestroyActor(actor);
    }
    mirror = {};
}

bool ValidState(const coop::net::FishingStatePayload& payload) {
    if (payload.ownerSlot >= coop::net::kMaxPeers || payload.seq == 0 ||
        (payload.flags & ~(coop::net::kFishingFlagHasBait | coop::net::kFishingFlagHasCatch)) ||
        !std::isfinite(payload.length) || payload.length < 0.f || payload.length > coop::net::kMaxCoord ||
        payload.bait.len > sizeof(payload.bait.data) ||
        ((payload.flags & coop::net::kFishingFlagHasBait) != 0 && payload.bait.len == 0) ||
        ((payload.flags & coop::net::kFishingFlagHasBait) == 0 && payload.bait.len != 0)) return false;
    if ((payload.flags & coop::net::kFishingFlagHasCatch) == 0 && payload.catchedEid != 0) return false;
    for (uint8_t i = 0; i < payload.bait.len; ++i)
        if (static_cast<unsigned char>(payload.bait.data[i]) < 0x20) return false;
    for (uint8_t i = payload.bait.len; i < sizeof(payload.bait.data); ++i)
        if (payload.bait.data[i] != 0) return false;
    const float* values[] = {payload.buoyLoc, payload.buoyRot, payload.hookLoc, payload.hookRot};
    for (const float* row : values) {
        const int count = row == payload.buoyLoc || row == payload.hookLoc ? 3 : 3;
        for (int i = 0; i < count; ++i) {
            if (!std::isfinite(row[i])) return false;
            if ((row == payload.buoyLoc || row == payload.hookLoc) && std::fabs(row[i]) > coop::net::kMaxCoord)
                return false;
            if ((row == payload.buoyRot || row == payload.hookRot) && std::fabs(row[i]) > 360000.f)
                return false;
        }
    }
    return true;
}
}  // namespace

void Install(coop::net::Session* session) {
    if (!GT::IsGameThread()) return;
    g_session.store(session, std::memory_order_release);
    FR::EnsureResolved();
    if (g_watchesRegistered) return;
    sg::WatchName(kRowLmb, kLmbTag, &OnLmb, nullptr);
    sg::WatchName(kRowRmb, kRmbTag, &OnRmb, nullptr);
    sg::WatchName(kRowBind, kBindTag, &OnBind, nullptr);
    sg::WatchName(kRowWheel, kWheelTag, &OnWheel, nullptr);
    sg::WatchName(kRowUp, kUpTag, &OnUp, nullptr);
    sg::WatchName(kRowDown, kDownTag, &OnDown, nullptr);
    sg::WatchName(kRowStringTick, kTickTag, &OnStringTick, nullptr);
    sg::WatchName(kRowDrops, kDropsTag, &OnDrops, nullptr);
    sg::WatchName(kRowGetMainPlayer, kPlayerTag, &OnGetMainPlayer, nullptr);
    sg::ResolvePendingNames();
    g_watchesRegistered = true;
}

void Tick(coop::net::Session& session) {
    if (!GT::IsGameThread() || !session.connected() || !FR::EnsureResolved()) return;
    if (session.role() == coop::net::Role::Host) TickHost(session, coop::active_drive::NowMs());
    else TickClient();
}

void OnIntent(coop::net::Session& session, const coop::net::FishingIntentPayload& payload, uint8_t senderSlot) {
    if (!GT::IsGameThread() || session.role() != coop::net::Role::Host || senderSlot == 0 ||
        senderSlot >= coop::net::kMaxPeers || !ValidIntent(payload)) return;
    auto& pending = g_intents[senderSlot].pending;
    if (pending.size() < kMaxQueue) pending.push_back(payload);
}

void OnStateMsg(const coop::net::FishingStatePayload& payload, int senderPeerSlot) {
    if (!GT::IsGameThread() || senderPeerSlot != 0 || !ValidState(payload)) return;
    auto* session = g_session.load(std::memory_order_acquire);
    if (!session || !session->connected() || session->role() == coop::net::Role::Host || !FR::EnsureResolved()) return;
    ClientMirror& mirror = g_mirrors[payload.ownerSlot];
    void* rod = RodForSlot(payload.ownerSlot);
    if (!mirror.string.Alive() || mirror.seq != payload.seq) {
        DestroyMirror(mirror);
        std::wstring bait;
        if (payload.flags & coop::net::kFishingFlagHasBait)
            for (uint8_t i = 0; i < payload.bait.len; ++i)
                bait.push_back(static_cast<unsigned char>(payload.bait.data[i]));
        void* actor = nullptr;
        {
            coop::prop_echo_suppress::ScopedMirrorSpawn scope;
            actor = FR::SpawnStringMirror(rod, bait,
                {payload.buoyLoc[0], payload.buoyLoc[1], payload.buoyLoc[2]},
                {payload.buoyRot[0], payload.buoyRot[1], payload.buoyRot[2]});
        }
        if (!actor) return;
        coop::prop_echo_suppress::MarkMirrorSpawn(actor);
        mirror.string.Set(actor);
        mirror.seq = payload.seq;
        mirror.bait = bait;
    }
    if (payload.flags & coop::net::kFishingFlagHasBait) {
        mirror.bait.clear();
        for (uint8_t i = 0; i < payload.bait.len; ++i)
            mirror.bait.push_back(static_cast<unsigned char>(payload.bait.data[i]));
    } else {
        mirror.bait.clear();
    }
    mirror.state = payload;
    if (rod != mirror.lastRod.Get()) {
        mirror.lastRod.Set(rod);
        mirror.cableAttached = false;
    }
    const bool cableReady = FR::DriveStringMirror(mirror.string.Get(), rod, payload.length,
        {payload.buoyLoc[0], payload.buoyLoc[1], payload.buoyLoc[2]},
        {payload.buoyRot[0], payload.buoyRot[1], payload.buoyRot[2]},
        {payload.hookLoc[0], payload.hookLoc[1], payload.hookLoc[2]},
        {payload.hookRot[0], payload.hookRot[1], payload.hookRot[2]}, mirror.bait,
        (payload.flags & coop::net::kFishingFlagHasBait) != 0, !mirror.cableAttached);
    if (cableReady) mirror.cableAttached = true;
    mirror.lastDrive = coop::active_drive::NowMs();
}

void OnDestroyMsg(const coop::net::FishingDestroyPayload& payload, int senderPeerSlot) {
    if (!GT::IsGameThread() || senderPeerSlot != 0 || payload.ownerSlot >= coop::net::kMaxPeers || payload._pad)
        return;
    ClientMirror& mirror = g_mirrors[payload.ownerSlot];
    if (payload.seq && mirror.seq != payload.seq) return;
    DestroyMirror(mirror);
}

void ReplayToSlot(int slot) {
    auto* session = g_session.load(std::memory_order_acquire);
    if (!session || session->role() != coop::net::Role::Host || slot < 1 || slot >= coop::net::kMaxPeers) return;
    for (uint8_t owner = 0; owner < coop::net::kMaxPeers; ++owner) {
        const HostCast& cast = g_hostCasts[owner];
        void* line = cast.string.Get();
        void* rod = RodForSlot(owner);
        FR::RodState rodState{};
        FR::StringState lineState{};
        if (!line || !rod || !cast.seq || !FR::ReadRodState(rod, rodState) ||
            !FR::ReadStringState(line, lineState)) continue;
        const auto payload = MakeState(owner, cast.seq, rodState, lineState);
        session->SendReliableToSlot(slot, coop::net::ReliableKind::FishingState, &payload, sizeof(payload));
    }
}

void OnPeerLeft(uint8_t slot) {
    if (slot >= coop::net::kMaxPeers) return;
    g_intents[slot] = {};
    if (auto* session = g_session.load(std::memory_order_acquire); IsHost(session) && g_hostCasts[slot].seq)
        SendDestroy(*session, slot, g_hostCasts[slot].seq);
    if (void* line = g_hostCasts[slot].string.Get()) E::DestroyActor(line);
    g_hostCasts[slot] = {};
    g_heldRods[slot] = {};
    DestroyMirror(g_mirrors[slot]);
}

void OnDisconnect() {
    g_session.store(nullptr, std::memory_order_release);
    g_substitution = {};
    const bool gameThread = GT::IsGameThread();
    const uint8_t localSlot = coop::players::Registry::Get().LocalPeerId();
    for (uint8_t slot = 0; slot < coop::net::kMaxPeers; ++slot) {
        g_intents[slot] = {};
        if (gameThread) {
            if (slot != localSlot)
                if (void* line = g_hostCasts[slot].string.Get()) E::DestroyActor(line);
            DestroyMirror(g_mirrors[slot]);
        }
        if (slot != localSlot) g_hostCasts[slot] = {};
        g_heldRods[slot] = {};
        g_mirrors[slot] = {};
    }
    FR::ResetCache();
}
}  // namespace coop::fishing_sync
