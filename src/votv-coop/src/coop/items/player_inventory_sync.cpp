// coop/items/player_inventory_sync.cpp -- see coop/items/player_inventory_sync.h.

#include "coop/items/player_inventory_sync.h"

#include "player_profile_convert.h"
#include "coop/items/player_profile_notices.h"
#include "coop/items/player_profile_stream.h"

#include "coop/net/blob_chunks.h"  // Fnv64, the identity of what a poll read
#include "coop/config/config.h"
#include "coop/config/config_registry.h"   // the seams drill's red arm
#include "coop/items/inventory_wire.h"
#include "coop/items/item_contents.h"
#include "coop/items/player_profile.h"
#include "coop/items/save_record_wire.h"  // AppI32, a poll's record counts
#include "coop/player/player_profile_store.h"
#include "coop/player/players_registry.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/props/prop_synth_key.h"  // RandomKeyString, the fresh key of a copied record
#include "coop/session/join_placement.h"  // Owed
#include "coop/session/net_pump.h"  // IsInAnnouncedWorld
#include "coop/session/player_handshake.h"
#include "coop/world/award_share.h"  // the award record keeps step with the profiles
#include "ue_wrap/actors/begin_equipment.h"  // GiveFromClass, the starter-kit probe
#include "ue_wrap/actors/container_inventory.h"  // the deep read of a carried container
#include "ue_wrap/actors/effects.h"  // ResetOnSaveObject, the host's effects out of the joiner's save
#include "ue_wrap/engine/engine.h"      // SetSaveObjectReadyHook, the pre-materialise apply point
#include "ue_wrap/actors/inventory.h"
#include "ue_wrap/actors/puppet.h"  // ReadCharacterIsFalling
#include "ue_wrap/actors/vitals.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/hot_path_guard.h"  // UE_ASSERT_GAME_THREAD
#include "ue_wrap/core/sdk_profile_names.h"  // the start point
#include "ue_wrap/engine/save_capture.h"  // the moment the world is gathered into the save object
#include "ue_wrap/engine/save_to_slot_hook.h"  // the moment the host's world is saved

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cwchar>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace coop::player_inventory_sync {
namespace {

namespace CI = ue_wrap::container_inventory;

using Clock = std::chrono::steady_clock;

namespace PST = coop::player_profile_stream;
namespace PN  = coop::player_profile_notices;

std::atomic<coop::net::Session*> g_session{nullptr};

// Client: the poll's state. What was sent and is owed again is the stream's (player_profile_stream).
uint64_t          g_saidHash = 0;      // the items of the last profile said as streamed
uint64_t          g_oversizeHash = 0;  // the state already reported as too large to send
uint32_t          g_polls = 0, g_sends = 0;  // StreamReadout: the reads decided on, and the streams queued
uint64_t          g_polledHash = 0;          // the items of the last read
Clock::time_point g_lastPoll{};
Clock::time_point g_lastHostTick{};

// Host: the two counts a reader waits on rising (ProfilesReceived, WorldSavesWritten). Game thread.
uint32_t g_profilesReceived  = 0;
uint32_t g_worldSavesWritten = 0;
// Host: since when each slot's stored profile has waited for its conversion, and whether that was said.
struct Waiting {
    Clock::time_point since{};
    bool said = false;
};
Waiting g_waiting[coop::net::kMaxPeers];

// The consumers of the received profiles (SubscribeProfileArrived); added once at install, game thread.
// Unbounded, as the object index keeps its listeners (Source's entity list, entitylist.h:82): a fixed table refuses its
// next consumer at boot.
std::vector<ProfileArrivedFn> g_arrivedSubs;

constexpr auto kClientPoll  = std::chrono::seconds(1);
// The vitals drain every second and the player walks, so they would re-send the whole profile
// at the poll rate. They ride a change of the items at once, and on their own at VitalsCadence,
// never more often than this; that cadence is the most a crash or a kill of the client can cost them.
constexpr auto kVitalsCadence = std::chrono::seconds(30);
constexpr size_t kVitalsBytesPerSecond = 16 * 1024;
size_t g_sentBytes = 0;  // client: the size of the last profile queued

// Client: how long a send for the vitals or the pose alone waits. Each one re-sends the whole profile, so a large one
// goes less often: a second for each 16 KiB of the last one sent.
std::chrono::seconds VitalsCadence() {
    const std::chrono::seconds bySize((g_sentBytes + kVitalsBytesPerSecond - 1) / kVitalsBytesPerSecond);
    return bySize > kVitalsCadence ? bySize : kVitalsCadence;
}

// The live per-player apply on join. The host pushes each joiner its profile (the one the store
// holds, else coop_players/<slot>/<guid>.json, coop/player/player_profile_store); the client buffers it and the
// pre-materialise save-object hook substitutes it into the freshly loaded save object before the
// native load builds the live world from it, so the joiner gets their own items, not the host's. The loaded save object
// is a capture of the HOST's, so what it carries is never this player's: with no blob the hook
// empties it rather than keep it.

// Client: the host's on-join apply blob.
coop::player_profile::Profile g_pendingApply;
// Client: where the join's world appearance puts this player, and the pose for a ProfilePose; the
// placement reads both once (TakeJoinPlacement).
coop::player_profile::Pose g_joinPose;
JoinPlacement g_joinPlacement = JoinPlacement::StartPoint;

bool JoinStaysAtHost() {
    static const bool s = coop::config::ResolveFlag(::coop::config_registry::rows::join_at_host);
    return s;
}
// The apply of a join's inventory. The equipment drill's red (equip_blank_zeroed) then writes the empty equipment slots
// zeroed, as the apply wrote them before it took the game's own.
bool ApplyJoinInventory(void* saveSlot, const ue_wrap::inventory::PlayerInventory& inv, bool* whole = nullptr) {
    static const bool zeroed = coop::config::ResolveFlag(::coop::config_registry::rows::equip_blank_zeroed);
    return ue_wrap::inventory::ApplyToSaveObject(saveSlot, inv, whole) &&
           (!zeroed || ue_wrap::inventory::ZeroEmptyEquipment(saveSlot));
}
std::atomic<bool> g_hasPendingApply{false};
// Client: this session's world was built from a host profile. The stream to the host is gated on
// it, because a world that came up without one carries nothing of the player's, and streaming that
// would overwrite the good profile on the host with an empty one.
bool g_profileApplied = false;
// Client: the next save object to come ready is a JOIN's. Set by the join boot on its own thread
// right before it loads a world, consumed by the hook. Without it the hook cannot tell a join from
// any other load in this process: the session's role outlives a stopped session, so "I am a
// client" stayed true through a later Host-with-save, whose load the hook would then have emptied.
std::atomic<bool> g_joinApplyArmed{false};

// Client: the last place the local player was standing (see player_profile::Pose). Sampled at
// the poll, kept while the player drives, falls or lies ragdolled.
coop::player_profile::Pose g_standingPose;

void SampleStandingPose() {
    void* pawn = coop::players::Registry::Get().Local();
    // Until the join has placed the body, it stands at the gate and not where its player does.
    if (!pawn || coop::join_placement::Owed() || !coop::net_pump::IsInAnnouncedWorld(pawn)) return;
    bool ragdoll = false, dead = false;
    void* seat = nullptr;
    if (!ue_wrap::engine::ReadMainPlayerRagdollState(pawn, ragdoll, dead) || ragdoll || dead) return;
    if (!ue_wrap::engine::ReadMainPlayerSittingOn(pawn, seat) || seat) return;
    if (ue_wrap::puppet::ReadCharacterIsFalling(pawn)) return;
    ue_wrap::FVector at{};
    ue_wrap::FRotator rot{};   // unread: the last standing pose stays
    if (!ue_wrap::engine::TryGetActorLocation(pawn, at) || !ue_wrap::engine::TryGetActorRotation(pawn, rot)) return;
    g_standingPose = {at.X, at.Y, at.Z, rot.Yaw, true};
}

// The first bound a deep read met.
void Meet(CI::NestRead& met, CI::NestRead got) {
    if (met == CI::NestRead::Whole) met = got;
}

// The red arms of the carried drill (never set): the contents left where their index names them, and the hands' bags
// hashed as they stand, ahead of their contents.
bool RedContentsOff() {
    static const bool off = coop::config::ResolveFlag(::coop::config_registry::rows::carried_contents_off);
    return off;
}
bool RedHandFlat() {
    static const bool flat = coop::config::ResolveFlag(::coop::config_registry::rows::carried_hand_off);
    return flat;
}

CI::NestRead Attach(ue_wrap::save_record::SaveRecord& r) {
    return RedContentsOff() ? CI::NestRead::Whole : CI::AttachNested(r);
}

// Client: one poll's read. The hands' containers are read whole, since a bag in the hand opens; for every other
// container the record count of its slot stands for its contents (a nail taken out of a pocketed one changes it).
// `hash` is the identity of what was read, `met` what the hands' bags met.
bool ReadPoll(ue_wrap::inventory::PlayerInventory& items, uint64_t& hash, CI::NestRead& met) {
    if (!ue_wrap::inventory::ReadAll(items)) return false;
    met = CI::NestRead::Whole;
    std::vector<uint8_t> counts;
    const auto count = [&counts](const ue_wrap::save_record::SaveRecord& r) {
        int32_t index = -1, n = 0;
        if (CI::ContainerStackIndex(r, index) && index >= CI::kPersonalSlots && CI::ReadStackCount(index, n))
            coop::save_record_wire::AppI32(counts, n);
    };
    for (const auto& r : items.inventory) count(r);
    for (const auto& e : items.equipment) count(e.data);
    std::vector<uint8_t> state;
    if (RedHandFlat()) state = coop::inventory_wire::SerializeItems(items);
    for (auto& e : items.hold) Meet(met, Attach(e.data));
    if (!RedHandFlat()) state = coop::inventory_wire::SerializeItems(items);
    state.insert(state.end(), counts.begin(), counts.end());
    hash = coop::blob_chunks::Fnv64(state);
    return true;
}

// Client: the other containers of a poll's read, read whole for a send.
void ReadWhole(ue_wrap::inventory::PlayerInventory& items, CI::NestRead& met) {
    const Clock::time_point t0 = Clock::now();
    for (auto& r : items.inventory) Meet(met, Attach(r));
    for (auto& e : items.equipment) Meet(met, Attach(e.data));
    const auto us = std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - t0).count();
    if (us > 2000)
        UE_LOGI("player_inventory[client]: reading the containers for a send took %lld us", static_cast<long long>(us));
}

// Client: a state of the items the profile cannot carry whole. Nothing is sent and the host keeps the last whole one;
// said once per state, and not read again while the items stand as they are.
bool Refuse(uint64_t itemsHash, const char* why) {
    PN::OweSaveStopped();
    if (itemsHash != g_oversizeHash) {
        g_oversizeHash = itemsHash;
        UE_LOGE("player_inventory[client]: the profile is NOT sent: %s; the host keeps the last one that fitted", why);
    }
    return false;
}

// Client: send one poll's read -- its containers read whole, then the vitals and the pose -- to the host. True when
// a stream took it, and `ended`, when given, then runs once that stream ends. The caller owns the poll and whether the
// state is due; this owns the bounds.
static bool SendProfile(ue_wrap::inventory::PlayerInventory& items, uint64_t itemsHash, CI::NestRead met,
                        std::function<void(bool)> ended) {
    ReadWhole(items, met);
    if (!PST::CompleteOutgoing(items)) return false;  // a hand-over's kept pack joins here, after the live read
    if (met == CI::NestRead::TooMany) return Refuse(itemsHash, "a container holds more records than a profile carries");
    if (met == CI::NestRead::TooDeep) return Refuse(itemsHash, "containers lie inside one another too deep");
    if (coop::inventory_wire::NestedCount(items) > coop::inventory_wire::kMaxNestedRecords)
        return Refuse(itemsHash, "its containers hold more records together than a profile carries");
    std::vector<uint8_t> blob = coop::inventory_wire::SerializeItems(items);
    const size_t carried = items.inventory.size();
    // The vitals not reading (a field the game renamed) must not stop the ITEMS from being stored:
    // the profile then goes without them and is applied with the game's defaults.
    ue_wrap::vitals::Snapshot vitals;
    const bool haveVitals = ue_wrap::vitals::ReadSnapshot(vitals);
    if (!haveVitals) {
        static bool s_said = false;
        if (!s_said) {
            s_said = true;
            UE_LOGE("player_inventory[client]: the vitals do not read -- the profile is streamed "
                    "WITHOUT them and a rejoin starts from the game's defaults");
        }
    }
    coop::inventory_wire::AppendState(blob, haveVitals ? &vitals : nullptr, g_standingPose);
    // Past the transfer's bound it cannot cross, and a profile is not a list whose tail may be dropped.
    const size_t bytes = blob.size();
    if (bytes > coop::inventory_wire::kMaxProfileBytes) return Refuse(itemsHash, "it is past the transfer's bound");
    if (!PST::SendToHost(std::move(blob), itemsHash, std::move(ended))) return false;
    ++g_sends;
    g_sentBytes = bytes;
    PN::SaveTaken();
    g_oversizeHash = 0;  // a return to the refused state is refused, and said, again
    // Logged for a change of the items only: the vitals cadence is steady state, not an event.
    if (itemsHash != g_saidHash)
        UE_LOGI("player_inventory[client]: streamed profile (%zu bytes, %zu carried) to host", bytes, carried);
    g_saidHash = itemsHash;
    return true;
}

// Client: poll the carried, worn and held items at 1 Hz and stream the profile to the host. A change of the items goes
// at once; the vitals and the pose alone go at VitalsCadence, and are not even read on a poll that will not send.
void ClientStreamTick() {
    const Clock::time_point now = Clock::now();
    if (now - g_lastPoll < kClientPoll) return;
    g_lastPoll = now;
    PN::Tick();
    if (!g_profileApplied) return;  // this world holds no profile of ours to report
    ue_wrap::inventory::PlayerInventory items;
    uint64_t itemsHash = 0;
    CI::NestRead met{};
    if (!ReadPoll(items, itemsHash, met)) return;  // world not up yet
    ++g_polls;
    g_polledHash = itemsHash;
    SampleStandingPose();
    if (itemsHash == g_oversizeHash) return;  // refused as it stands
    if (!PST::Due(itemsHash, VitalsCadence())) return;
    SendProfile(items, itemsHash, met, {});
}

// Host: push each newly connected joiner its per-player apply blob once (the pre-world connect edge). Nothing is
// written to disk from here: the store is cut when the host's world is saved, and only then.
void HostPersistTick(coop::net::Session* s) {
    const Clock::time_point now = Clock::now();
    if (now - g_lastHostTick < std::chrono::seconds(1)) return;
    g_lastHostTick = now;
    // Added here, on the game thread, ahead of the first conversion.
    static const bool s_worlds =
        coop::player_profile_store::SubscribeWorldChanged(&coop::player_profile_convert::ForgetWorld);
    (void)s_worlds;
    for (int slot = 1; slot < coop::net::kMaxPeers; ++slot) {
        // The connect-edge push: once a slot is connected and its GUID has arrived (carried in the join), send it its
        // persisted inventory. The stream holds it until the joiner applies it, and owes it again when it fails; it
        // reaches the joiner during its pre-world wait, where the sink, installed before any world, keeps it for the
        // save-object hook.
        if (PST::PushOwed(slot) && s->IsSlotConnected(slot) && !coop::player_handshake::GuidForSlot(slot).empty())
            SendInventoryToSlot(slot);
    }
}

// Client: the engine's pre-materialise hook, registered in Install. Fires on the game thread
// with the freshly loaded save object, before the native load builds the world from it, the
// one window to substitute this client's inventory, and to reset the host's status effects out
// of it. Fires for every load in the process, so it acts only on the one the join boot armed
// (BeginJoinApply), once. The join boot waits for the
// blob; if it still is not here, the host's items are emptied out of the save
// object all the same -- they are the host's, not data of this player's that could be lost -- and
// the stream stays shut for the session, so the profile on the host survives for the next join.
void OnSaveObjectReady(void* saveSlotObject) {
    if (!g_joinApplyArmed.exchange(false, std::memory_order_acq_rel)) return;  // not a join's load
    // The host's status effects are records among its world's in this save object, and a player
    // joins without them: the game's own reset takes them out before the world is built, ahead of
    // both branches below (the profile branch returns early).
    // Divergence from MTA, which resets a joiner's own state at the join (Event_OnIngame ->
    // ResetStats, reference/mtasa-blue/Client/mods/deathmatch/logic/CClientGame.cpp:3452-3515) and
    // composes what a joiner receives per recipient on its server
    // (reference/mtasa-blue/Server/mods/deathmatch/logic/CGame.cpp:1436-1483). Here the records
    // are removed at the receiver: the join streams the canonical on-disk slot when the live
    // capture fails (src/votv-coop/src/coop/save/save_transfer.cpp:370,423) and the capture
    // serialises the host's own live save object
    // (src/votv-coop/src/ue_wrap/engine/save_capture.cpp:178-181), which the host must keep.
    bool gamemodeSet = false;
    const int effectsReset = ue_wrap::effects::ResetOnSaveObject(saveSlotObject, &gamemodeSet);
    if (effectsReset > 0)
        UE_LOGI("player_inventory[client]: left the host's status effects out of this player's world "
                "(%d record(s) reset; gamemode=%s)", effectsReset, gamemodeSet ? "set" : "none");
    else if (effectsReset < 0)
        UE_LOGW("player_inventory[client]: the game's effect reset did not run -- this player may "
                "start with the host's effects");
    g_profileApplied = false;
    g_joinPose = {};
    g_joinPlacement = JoinStaysAtHost() ? JoinPlacement::AtHost : JoinPlacement::StartPoint;
    if (!g_hasPendingApply.load(std::memory_order_acquire)) {
        const bool emptied = ApplyJoinInventory(
            saveSlotObject, ue_wrap::inventory::PlayerInventory{});
        ue_wrap::vitals::Snapshot fresh;
        const bool vitals = ue_wrap::vitals::ReadDefaults(fresh) &&
                            ue_wrap::vitals::ApplySnapshot(saveSlotObject, fresh);
        namespace N = ue_wrap::profile::name;
        if (g_joinPlacement == JoinPlacement::StartPoint)
            ue_wrap::vitals::WritePlayerTransform(saveSlotObject, N::kKPPSpawnX, N::kKPPSpawnY,
                                                  N::kKPPSpawnZ, 0.f);
        UE_LOGE("player_inventory[client]: SaveObjectReady with no profile from the host -- %s, "
                "vitals %s; this session plays empty-handed and reports nothing back, the profile "
                "on the host is untouched",
                emptied ? "emptied the host's items out of the save object"
                        : "the save object could not be written",
                vitals ? "fresh" : "NOT written (the host's)");
        return;
    }
    bool whole = true;
    if (!ApplyJoinInventory(saveSlotObject, g_pendingApply.items, &whole)) {
        UE_LOGE("player_inventory[client]: ApplyToSaveObject FAILED on %p -- the world comes up "
                "with the host's items and the stream stays shut", saveSlotObject);
        return;
    }
    // A player who left dead, whose numbers are not numbers, or whose profile holds no vitals starts a fresh life at the
    // start point: health 0 applied as stored would kill them again on the first frame.
    ue_wrap::vitals::Snapshot v = g_pendingApply.vitals;
    const bool alive = g_pendingApply.hasVitals && std::isfinite(v.health) &&
                       std::isfinite(v.maxHealth) && std::isfinite(v.food) &&
                       std::isfinite(v.sleep) && v.health > 0.f;
    const bool vitalsOk = (alive || ue_wrap::vitals::ReadDefaults(v)) &&
                          ue_wrap::vitals::ApplySnapshot(saveSlotObject, v);
    if (!vitalsOk)
        UE_LOGE("player_inventory[client]: the vitals were NOT written -- this player starts at "
                "the host's numbers");
    // The pose is a world position off the wire: finite and inside the bound every other world
    // position on the wire is held to (an extreme finite coordinate still asserts in the engine).
    const auto& pose = g_pendingApply.pose;
    auto inWorld = [](float c) { return std::isfinite(c) && std::fabs(c) <= coop::net::kMaxCoord; };
    if (alive && pose.valid && inWorld(pose.x) && inWorld(pose.y) && inWorld(pose.z) &&
        std::isfinite(pose.yaw))
        g_joinPose = pose;
    // Reported back until the first sample of this session: a player who leaves during the join keeps their place.
    g_standingPose = g_joinPose;
    // Where the game puts the body, and where its anti-noclip check falls back: in a join capture that is where the HOST
    // stood. No spot of the world is ready to stand on yet but the gate; coop/session/join_placement moves the body on.
    namespace N = ue_wrap::profile::name;
    if (g_joinPlacement != JoinPlacement::AtHost && g_joinPose.valid) g_joinPlacement = JoinPlacement::ProfilePose;
    bool placed = true;
    if (g_joinPlacement != JoinPlacement::AtHost)
        placed = ue_wrap::vitals::WritePlayerTransform(saveSlotObject, N::kKPPSpawnX, N::kKPPSpawnY,
                                                       N::kKPPSpawnZ, 0.f);
    // A bag that could not be filled must not be reported back empty: the stream stays shut and the stored one stays.
    g_profileApplied = whole;
    if (!whole) {
        PN::OweBagUnfilled();
        UE_LOGE("player_inventory[client]: a container's contents are missing from this world -- this session reports "
                "nothing back, the profile on the host is untouched");
    }
    UE_LOGI("player_inventory[client]: applied per-player profile to save object %p (carried=%zu "
            "equip=%zu hold=%zu | vitals %s: hp=%.0f/%.0f food=%.0f sleep=%.0f | pose %s%s)",
            saveSlotObject, g_pendingApply.items.inventory.size(),
            g_pendingApply.items.equipment.size(), g_pendingApply.items.hold.size(),
            !vitalsOk ? "NOT WRITTEN" : alive ? "restored" : "fresh", v.health, v.maxHealth, v.food,
            v.sleep,
            g_joinPlacement == JoinPlacement::AtHost        ? "the host's (join_at_host)"
            : g_joinPlacement == JoinPlacement::ProfilePose ? "restored"
                                                            : "start point",
            placed ? "" : ", playerTransform NOT written");
}

// Host: the game is gathering the world into its save object (ue_wrap/engine/save_capture: its own
// save, or a join capture). The profiles as they stand now are the ones consistent with that
// world.
bool g_gatherSeen = false;  // since the last world save
void OnWorldGather() {
    auto* s = g_session.load(std::memory_order_acquire);
    if (!s || !s->running() || s->role() != coop::net::Role::Host) return;
    g_gatherSeen = true;
    coop::player_profile_store::MarkWorldGathered();
    coop::award_share::OnWorldGathered();
}

// Host: the engine reported a world save written (ue_wrap/engine/save_to_slot_hook; the thread
// that saved, which is the game thread). Only THE world counts: the live save object, under a slot
// name of the game's own. The save-slot menu writes regenerated and copied save objects, and the
// join capture writes the live one to a zcoop_ scratch slot; neither is a moment the host's world
// on disk changed.
void OnWorldSaveWritten(void* saveObject, const wchar_t* slotName) {
    auto* s = g_session.load(std::memory_order_acquire);
    if (!s || !s->running() || s->role() != coop::net::Role::Host) return;
    if (std::wcsncmp(slotName, L"zcoop_", 6) == 0) return;
    if (void* live = ue_wrap::inventory::ResolveSaveSlot(); saveObject != live) {
        // The save-slot menu writes save objects of its own; a mismatch that is NOT that would be a
        // stale gamemode behind the resolver, and a cut skipped for it must be visible.
        UE_LOGI("player_inventory: a world save of %p to '%s' is not the hosted world's save object "
                "(%p) -- no profiles cut", saveObject, ue_wrap::log::Text(slotName).c_str(), live);
        return;
    }
    // No gather seen since the last save: either the game's event gate skipped it, and then the
    // file holds the last gather's world and what was set aside THEN is what belongs beside it --
    // or the gather watch is not standing, and then a save with no event on did gather. Only a
    // positive "no event" is that second case; "cannot ask" writes nothing newer.
    if (!g_gatherSeen && (coop::player_profile_store::AnythingPending() || coop::award_share::AnythingPending()) &&
        ue_wrap::save_capture::GameEventState() == ue_wrap::save_capture::EventState::Off) {
        UE_LOGW("player_inventory: the host's world was saved with no gather seen and no event on "
                "-- the gather watch is not standing; taking the profiles as of now");
        coop::player_profile_store::MarkWorldGathered();
        coop::award_share::OnWorldGathered();
    }
    g_gatherSeen = false;
    const Clock::time_point t0 = Clock::now();
    const size_t n = coop::player_profile_store::CutToDisk(slotName);
    coop::award_share::OnWorldSaved(slotName);
    UE_LOGI("player_inventory: the host's world was saved to '%s' -- %zu changed profile(s) cut to "
            "disk with it in %lld us", ue_wrap::log::Text(slotName).c_str(), n, static_cast<long long>(
                std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - t0).count()));
    ++g_worldSavesWritten;
}

// Host: a guest's profile arrived.
bool FromGuest(uint8_t slot, PST::Arrived& arrived) {
    const std::string& guid = coop::player_handshake::GuidForSlot(slot);
    if (guid.empty()) {
        UE_LOGW("player_inventory: a profile from slot %u but no GUID -- dropping", slot);
        return false;
    }
    // Held in memory, by GUID; the disk copy is cut with the host's world save (the store's header
    // says why no other moment will do).
    // The store takes the bytes by value: moved in, unless a subscriber is registered, whose announce below reads them after
    // the Put (a copy of the whole profile, a few KB as a rule, once per received one while a subscriber is registered).
    const std::string nickJson =
        coop::player_profile_store::NickForJson(coop::player_handshake::NicknameForSlot(slot));
    const coop::player_profile_store::PutOutcome outcome =
        !g_arrivedSubs.empty()
            ? coop::player_profile_store::Put(guid, std::vector<uint8_t>(arrived.bytes), nickJson)
            : coop::player_profile_store::Put(guid, std::move(arrived.bytes), nickJson);
    ++g_profilesReceived;
    // The seams drill's red arm (never set): the arrival is not announced.
    static const bool redSkips = coop::config::ResolveEnum(coop::config_registry::rows::seams_red) == "profile";
    if (redSkips) return true;
    for (size_t i = 0; i < g_arrivedSubs.size(); ++i)
        g_arrivedSubs[i](slot, guid, outcome, arrived.profile, arrived.bytes);
    return true;
}

// Client: the host's apply blob arrived.
bool FromHost(PST::Arrived& arrived, uint8_t emptied) {
    g_pendingApply = std::move(arrived.profile);
    PN::OweBagsEmptied(emptied);
    g_hasPendingApply.store(true, std::memory_order_release);
    UE_LOGI("player_inventory[client]: received per-player apply blob from host (%zu bytes, "
            "inventory=%zu equip=%zu hold=%zu, containers left empty=%u)", arrived.bytes.size(),
            g_pendingApply.items.inventory.size(), g_pendingApply.items.equipment.size(),
            g_pendingApply.items.hold.size(), static_cast<unsigned>(emptied));
    return true;
}

}  // namespace

void Install(coop::net::Session* session) {
    g_session.store(session, std::memory_order_release);
    PST::Install(session, PST::Handlers{&FromGuest, &FromHost});
    ue_wrap::save_to_slot_hook::AddWritten(&OnWorldSaveWritten);
    ue_wrap::save_capture::SetWorldGatherHook(&OnWorldGather);
    // Arm the engine's pre-materialise apply point (a no-op until a client join has a pending
    // blob). Re-arming across stop and start is harmless.
    ue_wrap::engine::SetSaveObjectReadyHook(&OnSaveObjectReady);
}

void Tick() {
    auto* s = g_session.load(std::memory_order_acquire);
    // Host: the game's own saves have to be seen from the first one, with or without a client
    // connected. 1 Hz until it stands; the classes it stands on load with the world, and the
    // wrapper makes a failure that cannot heal final.
    if (s && s->running() && s->role() == coop::net::Role::Host) {
        static bool s_gatherWatch = false;
        static Clock::time_point s_nextTry{};
        if (!s_gatherWatch) {
            const Clock::time_point now = Clock::now();
            if (now >= s_nextTry) {
                s_nextTry = now + std::chrono::seconds(1);
                s_gatherWatch = ue_wrap::save_capture::InstallGatherWatch();
            }
        }
    }
    if (s && s->connected()) {
        if (s->role() == coop::net::Role::Client) ClientStreamTick();
        else                                      HostPersistTick(s);
    }

    // The read-verify selftest (ini inventory_selftest=1). One-shot; a dev diagnostic.
    static const bool s_selftest = ::coop::config::ResolveFlag(::coop::config_registry::rows::inventory_selftest);
    if (!s_selftest) return;
    static bool s_done = false;
    if (s_done) return;
    static int s_ticks = 0;
    if (++s_ticks < 600) return;  // ~5s settle (world up + saveSlot resolvable)
    coop::player_profile::Profile mine;
    if (!ue_wrap::inventory::ReadAll(mine.items)) return;  // world not up yet -> retry next tick
    s_done = true;
    mine.hasVitals = ue_wrap::vitals::ReadSnapshot(mine.vitals);
    mine.pose = g_standingPose;
    const auto& inv = mine.items;
    UE_LOGI("inventory[selftest]: read local saveSlot -- inventory=%zu equipment=%zu hold=%zu",
            inv.inventory.size(), inv.equipment.size(), inv.hold.size());
    {   // DIAG: name what the LOCAL player actually has post-spawn (find flashlight/glasses/compass).
        // Explicit, because the implicit iterator copy this replaced both warned (C4244) and
        // silently mangled every non-ASCII character into whatever its low byte happened to be.
        // These are engine class and key leaves, ASCII in practice -- so a surprising name must be
        // VISIBLE in the log as '?' rather than quietly become a different name.
        auto narrow = [](const std::wstring& w) {
            std::string s;
            s.reserve(w.size());
            for (const wchar_t c : w) s.push_back((c >= 0x20 && c < 0x7F) ? static_cast<char>(c) : '?');
            return s;
        };
        for (size_t i = 0; i < inv.inventory.size(); ++i)
            UE_LOGI("  selftest inv[%zu]: className='%s' key='%s'", i,
                    narrow(inv.inventory[i].className).c_str(), narrow(inv.inventory[i].key).c_str());
        for (size_t i = 0; i < inv.equipment.size(); ++i)
            UE_LOGI("  selftest eq[%zu]: propName='%s' className='%s'", i,
                    narrow(inv.equipment[i].propName).c_str(), narrow(inv.equipment[i].data.className).c_str());
        for (size_t i = 0; i < inv.hold.size(); ++i)
            UE_LOGI("  selftest hold[%zu]: propName='%s' className='%s'", i,
                    narrow(inv.hold[i].propName).c_str(), narrow(inv.hold[i].data.className).c_str());
    }
    const std::vector<uint8_t> blob1 = coop::inventory_wire::Serialize(mine);
    coop::player_profile::Profile back;
    const bool de = coop::inventory_wire::Deserialize(blob1, back);
    const auto& inv2 = back.items;
    std::vector<uint8_t> blob2;
    if (de) blob2 = coop::inventory_wire::Serialize(back);
    const bool roundtrip = de && blob1 == blob2;
    UE_LOGI("inventory[selftest]: serialize=%zu bytes, deserialize=%d, ROUND-TRIP %s "
            "(inv2: inventory=%zu equip=%zu hold=%zu)",
            blob1.size(), de ? 1 : 0, roundtrip ? "OK" : "MISMATCH",
            inv2.inventory.size(), inv2.equipment.size(), inv2.hold.size());

    // A dev probe (ini starterkit_test=1): equip the three starters through the game's own
    // add-equipment path and re-read, confirming the canonical equip path adds them. One-shot,
    // riding the selftest.
    if (::coop::config::ResolveFlag(::coop::config_registry::rows::starterkit_test)) {
        for (const wchar_t* c : {L"prop_equipment_flashlight_C", L"prop_equipment_glasses_C",
                                 L"prop_equipment_compass_C"})
            ue_wrap::begin_equipment::GiveFromClass(c);
        ue_wrap::inventory::PlayerInventory after;
        if (ue_wrap::inventory::ReadAll(after))
            UE_LOGI("starterkit[probe]: after AddEquipment x3 -- inventory=%zu equip=%zu hold=%zu "
                    "(was %zu/%zu/%zu)", after.inventory.size(), after.equipment.size(),
                    after.hold.size(), inv.inventory.size(), inv.equipment.size(), inv.hold.size());
    }
}

bool SendProfileNow(coop::net::Session* s, std::function<void(bool)> ended) {
    if (!s || !s->connected() || !g_profileApplied) return false;
    ue_wrap::inventory::PlayerInventory items;
    uint64_t itemsHash = 0;
    CI::NestRead met{};
    if (!ReadPoll(items, itemsHash, met)) return false;
    SampleStandingPose();
    // Not asked whether it is due: the caller has just changed the vitals the profile carries.
    return SendProfile(items, itemsHash, met, std::move(ended));
}

bool ProfileReported() { return g_profileApplied && g_oversizeHash == 0; }
uint32_t ProfilesReceived() { return g_profilesReceived; }

StreamState StreamReadout() { return {g_polls, g_sends, PST::Applied(g_polledHash)}; }

bool SubscribeProfileArrived(ProfileArrivedFn fn) {
    UE_ASSERT_GAME_THREAD("player_inventory::SubscribeProfileArrived");
    if (!fn) return false;
    for (size_t i = 0; i < g_arrivedSubs.size(); ++i)
        if (g_arrivedSubs[i] == fn) return true;
    g_arrivedSubs.push_back(fn);
    return true;
}

uint32_t WorldSavesWritten() { return g_worldSavesWritten; }

// The single-player starter items: the game's begin-equipment logic gives exactly these three
// at New Game, and the host save retains them across play.
int StarterIndex(const std::wstring& className) {
    if (className == L"prop_equipment_flashlight_C") return 0;
    if (className == L"prop_equipment_glasses_C")    return 1;
    if (className == L"prop_equipment_compass_C")    return 2;
    return -1;
}

// Build the first-join starter kit (flashlight, glasses, compass) by reading the host's own
// live inventory and keeping only those three, one per class: valid, complete save records
// with no hardcoded struct layout and none of the host's other items. The worn-equipment
// array shape is preserved (non-starter and duplicate slots cleared) so the kit keeps the
// New Game layout. False if no starter item is present (the host dropped them, or the save
// slot is unresolvable), and the caller sends empty. Game thread. Every copied record gets a
// fresh key: the game's key index holds one object per key (lib::assignKey overwrites), so a copy
// under its source's key aliases the host's item the moment either one is dropped into the world.
bool BuildFirstJoinStarterKit(ue_wrap::inventory::PlayerInventory& out) {
    ue_wrap::inventory::PlayerInventory host;
    if (!ue_wrap::inventory::ReadAll(host)) return false;
    bool got[3] = {false, false, false};
    for (const auto& r : host.inventory) {
        const int k = StarterIndex(r.className);
        if (k >= 0 && !got[k]) {
            got[k] = true;
            out.inventory.push_back(r);
            out.inventory.back().key = coop::prop_synth_key::RandomKeyString();
        }
    }
    auto rekey = [](ue_wrap::inventory::EquipRecord& e) {
        e.propKey = coop::prop_synth_key::RandomKeyString();
        e.data.key = e.propKey;
    };
    out.equipment = host.equipment;  // keep the worn-slot array shape
    for (auto& e : out.equipment) {
        const int k = StarterIndex(e.data.className);
        if (k < 0 || got[k]) e = ue_wrap::inventory::EquipRecord{};  // clear non-starter / dup slot
        else { got[k] = true; rekey(e); }
    }
    out.hold = host.hold;
    for (auto& e : out.hold) {
        const int k = StarterIndex(e.data.className);
        if (k < 0 || got[k]) e = ue_wrap::inventory::EquipRecord{};
        else { got[k] = true; rekey(e); }
    }
    return got[0] || got[1] || got[2];
}

bool SendInventoryToSlot(int peerSlot) {
    auto* s = g_session.load(std::memory_order_acquire);
    if (!s || s->role() != coop::net::Role::Host) return false;  // host pushes; clients receive
    if (peerSlot < 1 || peerSlot >= coop::net::kMaxPeers) return false;
    // [dev] hold_profile_blob: every joiner's inventory is kept back, so a joiner's wait for it can be driven.
    // Not sent -> the caller does not latch and asks again next tick; said once.
    static const bool sHold = coop::config::ResolveFlag(::coop::config_registry::rows::hold_profile_blob);
    if (sHold) {
        static bool sSaid = false;
        if (!sSaid) UE_LOGW("player_inventory: [dev] hold_profile_blob is keeping slot %d's apply blob back", peerSlot);
        sSaid = true;
        return false;
    }
    const std::string& guid = coop::player_handshake::GuidForSlot(peerSlot);
    if (guid.empty()) {
        UE_LOGI("player_inventory: slot %d has no GUID yet -- not sending an apply blob this edge",
                peerSlot);
        return false;  // not sent -> caller does not latch; retries when the GUID lands
    }
    std::vector<uint8_t> blob;
    namespace PS = coop::player_profile_store;
    namespace PC = coop::player_profile_convert;
    const PS::Found found = PS::Get(guid, blob);
    bool usable = false;
    if (found == PS::Found::Yes) {
        int emptied = 0;
        switch (PC::BringUp(guid, blob, emptied)) {
        case PC::Stored::NotYet: {
            Waiting& w = g_waiting[peerSlot];
            const Clock::time_point now = Clock::now();
            if (w.since == Clock::time_point{}) w.since = now;
            if (!w.said && now - w.since >= std::chrono::seconds(10)) {
                w.said = true;
                UE_LOGW("player_inventory: slot %d guid=%s -- its stored profile is still not converted after 10 s (the "
                        "world's containers are not listed, or the old file could not be kept)", peerSlot, guid.c_str());
            }
            return false;  // asked again next tick
        }
        case PC::Stored::Current:
            usable = true;
            break;
        case PC::Stored::Converted: {
            // Stored, then read back, so the amender rewrites the version it can read.
            const PS::PutOutcome put = PS::Put(
                guid, std::move(blob), PS::NickForJson(coop::player_handshake::NicknameForSlot(peerSlot)));
            if (put != PS::PutOutcome::Stored && put != PS::PutOutcome::Same) {
                UE_LOGW("player_inventory: slot %d guid=%s -- the store did not take its converted profile (%s)",
                        peerSlot, guid.c_str(), put == PS::PutOutcome::Quarantined ? "Quarantined" : "InvalidGuid");
                break;
            }
            usable = PS::Get(guid, blob) == PS::Found::Yes;
            UE_LOGI("player_inventory: slot %d guid=%s -- its stored profile converted, %d container(s) empty",
                    peerSlot, guid.c_str(), emptied);
            break;
        }
        case PC::Stored::Unreadable:
            break;
        }
    }
    // A profile that is there and does not read (a corrupt or locked file, a blob of a build this
    // one cannot parse) is a RETURNING player: they get the kit, the store sets the file aside when
    // it can, and the host is told which of the two happened.
    if (!usable && found != PS::Found::Absent) PN::SayUnread(peerSlot, PS::Quarantine(guid));
    if (!usable) {
        // First join (nothing held and no stored file), or the quarantined case above: seed the starter kit so the
        // player is not dropped into the host's world empty-handed (a loaded coop save runs no
        // begin-equipment, so they would be). Read off the host's own live inventory, filtered to
        // the three starter classes; if the kit is absent, degrade to empty, never to the host's
        // other items or another player's. The vitals are the game's own defaults, never the
        // host's numbers, and there is no pose: a first join appears at the start point.
        coop::player_profile::Profile first;
        const bool kit = BuildFirstJoinStarterKit(first.items);
        if (!kit) first.items = {};
        first.hasVitals = ue_wrap::vitals::ReadDefaults(first.vitals);  // else the joiner reads its own
        blob = coop::inventory_wire::Serialize(first);
        UE_LOGI("player_inventory: slot %d guid=%s -- first join, %s (inventory=%zu equip-slots=%zu)",
                peerSlot, guid.c_str(), kit ? "seeding the starter kit" : "starter kit unavailable, EMPTY",
                first.items.inventory.size(), first.items.equipment.size());
    } else {
        // The bytes the joiner is handed are the host's own (the store's, amended): what they count is the host's to start from.
        coop::item_contents::SeedFromStoredProfile(static_cast<uint8_t>(peerSlot), guid, blob);
    }
    const size_t bytes = blob.size();
    // The count of emptied containers stays owed until a push of it is applied.
    if (PST::PushToSlot(peerSlot, std::move(blob), PC::Untold(guid), [guid = std::string(guid)] { PC::Told(guid); })) {
        UE_LOGI("player_inventory: sent slot %d guid=%s its per-player inventory (%zu-byte blob)",
                peerSlot, guid.c_str(), bytes);
        return true;
    }
    UE_LOGW("player_inventory: no stream for slot %d's inventory -- will RETRY next tick", peerSlot);
    return false;
}

bool HasPendingApply() { return g_hasPendingApply.load(std::memory_order_acquire); }

void BeginJoinApply() { g_joinApplyArmed.store(true, std::memory_order_release); }

JoinPlacement TakeJoinPlacement(float& x, float& y, float& z, float& yaw) {
    const JoinPlacement at = g_joinPlacement;
    if (at == JoinPlacement::ProfilePose) {
        x = g_joinPose.x; y = g_joinPose.y; z = g_joinPose.z; yaw = g_joinPose.yaw;
    }
    // The join's appearance only: a later body in this session is a respawn.
    g_joinPlacement = JoinPlacement::StartPoint;
    g_joinPose = {};
    return at;
}

void OnDisconnectForSlot(int peerSlot) {
    auto* s = g_session.load(std::memory_order_acquire);
    if (!s || s->role() != coop::net::Role::Host) return;
    // The leaver's profile stays held by GUID: a rejoin gets it back, and the next save of the
    // host's world cuts it to disk with everyone else's.
    PST::OnDisconnectForSlot(peerSlot);  // a rejoin is pushed the apply blob again
    if (peerSlot >= 0 && peerSlot < coop::net::kMaxPeers) g_waiting[peerSlot] = {};
}

void OnDisconnect() {
    // Host: nothing to do. This edge is "the last client left", not "the hosted world ended": what
    // is held stays for a rejoin and for the next save (the store drops it when another world is
    // loaded to host).
    // Client: forget what was sent so a reconnect re-streams, and drop any pending apply blob, so a rejoin waits for a
    // fresh host push and never applies a stale inventory to a new world.
    PST::OnDisconnect();
    g_saidHash = 0;
    g_sentBytes = 0;
    PN::Reset();
    g_joinPose = {};
    g_joinPlacement = JoinPlacement::StartPoint;
    g_standingPose = {};
    g_oversizeHash = 0;
    g_lastPoll = Clock::time_point{};
    g_hasPendingApply.store(false, std::memory_order_release);
    g_joinApplyArmed.store(false, std::memory_order_release);
    g_profileApplied = false;
    g_pendingApply = coop::player_profile::Profile{};
}

}  // namespace coop::player_inventory_sync
