// coop/interactables/atv_seat_table.cpp -- see coop/interactables/atv_seat_table.h. The one writer of an ATV entry's
// seat, syncer, rider and passenger rows, and its subscriber list.

#include "coop/interactables/atv_seat_table.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/atv_riders_arm.h"
#include "coop/dev/atv_seat_arm.h"
#include "coop/interactables/atv_drill_events.h"
#include "coop/interactables/atv_index_internal.h"
#include "coop/interactables/atv_passenger_places.h"
#include "coop/interactables/atv_rider_watch.h"
#include "coop/interactables/atv_sync_internal.h"
#include "coop/net/session.h"
#include "coop/player/slot_count.h"

#include "ue_wrap/core/hot_path_guard.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/devices/atv.h"

#include <cstring>
#include <vector>

namespace coop::atv_seat_table {

static_assert(kPassengerSeats == coop::atv_passenger_places::kSeats, "one place for each passenger row");

namespace R = ue_wrap::reflection;
using coop::atv_sync::AtvEntry;

namespace {

// Unbounded, as the object index keeps its listeners (Source's entity list, entitylist.h:82): a fixed table refuses its
// next consumer at boot.
std::vector<Subscriber> g_subscribers;

bool IsHost() {
    const coop::net::Session* s = coop::atv_sync::LaneSession();
    return s && s->role() == coop::net::Role::Host;
}

// Subscribers run in registration order. A nested change made by one of them is delivered in full from inside this
// loop, so the count is read at each step. The record of the change (the riders drill's) follows the loop, with how many
// subscribers ran. The riders drill's red `seat_announce_off` writes the change and calls none. The record packs the
// driver's seat, so a passenger row's change leaves no record: the riders drill would read it as an occupant change.
void Announce(const Change& c) {
    static const bool s_redAnnounce = coop::dev::atv_riders_arm::Is("seat_announce_off");
    int ran = 0;
    if (!s_redAnnounce)
        for (size_t i = 0; i < g_subscribers.size(); ++i, ++ran) g_subscribers[i](c);
    namespace DE = coop::atv_drill_events;
    if (DE::On() && c.kind == Kind::Driver)
        DE::Note(DE::kSeatChange, (c.occupantBefore << 8) | c.occupantAfter, static_cast<int32_t>(c.riderAfter), ran,
                 static_cast<float>(c.riderBefore), 0.f, 0.f, DE::KeyTag(*c.key));
}

}  // namespace

bool OnChange(Subscriber fn) {
    UE_ASSERT_GAME_THREAD("atv_seat_table::OnChange");
    if (!fn) return false;
    for (size_t i = 0; i < g_subscribers.size(); ++i)
        if (g_subscribers[i] == fn) return true;
    g_subscribers.push_back(fn);
    return true;
}

// MTA's server changes its occupant table in the in/out handlers (SetOccupant / SetOccupiedVehicle,
// reference/mtasa-blue/Server/mods/deathmatch/logic/CGame.cpp:3152-3594), at a death (:2102-2103, :2162-2163) and at an
// element's removal (CVehicle.cpp:143-170, CPed.cpp:102-114), and sends each as a CVehicleInOutPacket. Ours keeps the ATV
// lane's one table and announces its changes in-process, here, whichever path wrote them.
void SetSeat(AtvEntry& e, uint8_t occupant, uint8_t syncer, const char* why, bool forgetHorn) {
    const uint8_t occupantBefore = e.seatOccupant;
    const uint8_t syncerBefore = e.seatSyncer;
    e.seatOccupant = occupant;
    e.seatSyncer = syncer;
    // The horn's last level replayed was the previous syncer's.
    if (forgetHorn || syncerBefore != syncer) coop::atv_sync::ForgetHorn(e);
    if (occupantBefore == occupant && syncerBefore == syncer) return;
    if (IsHost()) e.stampDue = true;
    Announce(Change{&e.key, e.actor, e.idx, occupantBefore, occupant, syncerBefore, syncer, e.seatRider, e.seatRider,
                    e.seatRiderActor, why});
    // The seat drill's red `driver_leave_clears`: the driver's seat becoming free, by any route, frees the passenger rows too.
    static const bool s_redLeaveClears = coop::dev::atv_seat_arm::Is("driver_leave_clears");
    if (s_redLeaveClears && occupantBefore != 0xFF && occupant == 0xFF)
        for (uint8_t seat = 1; seat <= kPassengerSeats; ++seat) SetPassenger(e, seat, 0xFF, why);
}

void SetRider(AtvEntry& e, uint32_t eid, void* actor, const char* why) {
    const uint32_t riderBefore = e.seatRider;
    void* const riderActorBefore = e.seatRiderActor;
    const bool host = IsHost();
    e.seatRider = eid;
    if (host) e.seatRiderActor = actor;
    if (riderBefore == eid) return;
    if (host) e.stampDue = true;
    Announce(Change{&e.key, e.actor, e.idx, e.seatOccupant, e.seatOccupant, e.seatSyncer, e.seatSyncer, riderBefore, eid,
                    riderActorBefore, why});
}

// A passenger row is one more seat of the ATV's table, written and announced here like the driver's. MTA keeps a vehicle's
// occupants in one array by seat index, the driver's seat 0 beside the others
// (reference/mtasa-blue/Server/mods/deathmatch/logic/CVehicle.cpp:619).
void SetPassenger(AtvEntry& e, uint8_t seat, uint8_t slot, const char* why) {
    if (seat < 1 || seat > kPassengerSeats) return;
    const uint8_t before = e.seatPassenger[seat - 1];
    e.seatPassenger[seat - 1] = slot;
    if (before == slot) return;
    if (IsHost()) e.stampDue = true;
    Change c{&e.key, e.actor, e.idx, e.seatOccupant, e.seatOccupant, e.seatSyncer, e.seatSyncer, e.seatRider, e.seatRider,
             e.seatRiderActor, why};
    c.kind = Kind::Passenger;
    c.seat = seat;
    c.passengerBefore = before;
    c.passengerAfter = slot;
    Announce(c);
}

void Exit(AtvEntry& e, const char* why) {
    coop::atv_rider_watch::ForgetSeedWait(e.key);   // the seed's wait for this entry ends with it, red or not
    static const bool s_redExit = coop::dev::atv_riders_arm::Is("exit_seat_off");   // the riders drill's red: no exit is announced
    if (s_redExit) return;
    // The seat drill's red `retire_off`: the entry's end frees the driver's seat and the rider, and keeps the passenger rows.
    static const bool s_redRetire = coop::dev::atv_seat_arm::Is("retire_off");
    if (!s_redRetire)
        for (uint8_t seat = 1; seat <= kPassengerSeats; ++seat) SetPassenger(e, seat, 0xFF, why);
    SetSeat(e, 0xFF, 0, why, false);
    SetRider(e, 0, nullptr, why);
    namespace DE = coop::atv_drill_events;
    if (DE::On()) {
        const bool erased = std::strcmp(why, "entry erased") == 0, pruned = std::strcmp(why, "index prune") == 0,
                   successor = std::strcmp(why, "successor actor") == 0;
        DE::Note(DE::kRetired, DE::KeyTag(e.key), erased ? 1 : pruned ? 2 : successor ? 3 : 4);
    }
}

int FreeRider(uint8_t slot, const char* why) {
    if (slot == 0xFF) return 0;
    int freed = 0;
    for (auto& kv : coop::atv_sync::detail::g_atvs)
        for (uint8_t seat = 1; seat <= kPassengerSeats; ++seat)
            if (kv.second.seatPassenger[seat - 1] == slot) {
                SetPassenger(kv.second, seat, 0xFF, why);
                ++freed;
            }
    return freed;
}

bool PassengerRowsValid(const uint8_t (&rows)[kPassengerSeats], uint8_t occupantSlot) {
    for (int i = 0; i < kPassengerSeats; ++i) {
        if (rows[i] == 0xFF) continue;
        if (rows[i] >= coop::players::kMaxPeers || rows[i] == occupantSlot) return false;
        for (int j = 0; j < i; ++j)
            if (rows[j] == rows[i]) return false;
    }
    return true;
}

bool PassengerRows(const std::wstring& key, uint8_t (&rows)[kPassengerSeats]) {
    const AtvEntry* e = coop::atv_sync::FindEntry(key);
    if (!e) return false;
    for (int i = 0; i < kPassengerSeats; ++i) rows[i] = e->seatPassenger[i];
    return true;
}

bool HasRider(const AtvEntry& e) {
    for (int i = 0; i < kPassengerSeats; ++i)
        if (e.seatPassenger[i] != 0xFF) return true;
    return false;
}

bool PassengerAnywhere(uint8_t slot) {
    if (slot == 0xFF) return false;   // 0xFF is the free row, never a slot
    for (const auto& kv : coop::atv_sync::detail::g_atvs) {
        const AtvEntry& e = kv.second;
        if (!R::IsLiveByIndex(e.actor, e.idx)) continue;
        for (int i = 0; i < kPassengerSeats; ++i)
            if (e.seatPassenger[i] == slot) return true;
    }
    return false;
}

void* ResolveAtv(const std::wstring& key, int32_t& atvIdx) {
    const AtvEntry* e = coop::atv_sync::FindEntry(key);
    if (!e || !R::IsLiveByIndex(e->actor, e->idx)) return nullptr;
    atvIdx = e->idx;
    return e->actor;
}

bool ResolveSeat(const std::wstring& key, uint8_t seatIndex, void*& atv, int32_t& atvIdx, ue_wrap::FVector& loc,
                 ue_wrap::FRotator& rot) {
    if (seatIndex > kPassengerSeats) return false;
    void* actor = ResolveAtv(key, atvIdx);
    if (!actor) return false;
    if (seatIndex == 0) {
        // The red `atv_driver_seat_playerhit` seats the body where the game parks its hidden player, over the kerfur's place.
        static const bool s_playerHit = coop::config::ResolveFlag(coop::config_registry::rows::atv_driver_seat_playerhit);
        if (!(s_playerHit ? ue_wrap::atv::GetPlayerHitTransform(actor, loc, rot)
                          : ue_wrap::atv::GetSeatTransform(actor, loc, rot)))
            return false;
    } else {
        // A passenger's body stands where its seat pose draws it on the deck, turned as the ATV is. The seat drill's red
        // `body_eye_place` stands it at the rider's own place, where it is drawn a metre above the deck.
        static const bool s_eyePlace = coop::dev::atv_seat_arm::Is("body_eye_place");
        ue_wrap::FVector root{};
        ue_wrap::FRotator rootRot{};
        if (!ue_wrap::atv::GetRootTransform(actor, root, rootRot) ||
            !(s_eyePlace ? coop::atv_passenger_places::PlaceOf(seatIndex, root, rootRot, loc, rot)
                         : coop::atv_passenger_places::BodyPlaceOf(seatIndex, root, rootRot, loc, rot)))
            return false;
    }
    atv = actor;
    return true;
}

}  // namespace coop::atv_seat_table
