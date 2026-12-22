// coop/interactables/atv_passenger_judge.cpp -- see coop/interactables/atv_passenger_judge.h.

#include "coop/interactables/atv_passenger_judge.h"

#include "coop/dev/atv_seat_arm.h"
#include "coop/interactables/atv_authority_detail.h"
#include "coop/interactables/atv_passenger_places.h"
#include "coop/interactables/atv_seat_table.h"
#include "coop/interactables/atv_sync_internal.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/puppet_events.h"
#include "coop/player/slot_mask.h"

#include "ue_wrap/core/hot_path_guard.h"

#include <cstdint>

namespace coop::atv_passenger_judge {

namespace D = coop::atv_authority::detail;
using coop::atv_sync::AtvEntry;
using coop::net::AtvRefusal;

namespace {

// The row a sit takes: the asked one when it is free, else the first free one; 0 when all three are taken. The seat drill's red
// `reassign_off` makes a taken asked row the end of it (0), with no first free one tried.
uint8_t PickSeat(const AtvEntry& e, uint8_t asked) {
    static const bool s_redReassign = coop::dev::atv_seat_arm::Is("reassign_off");
    if (e.seatPassenger[asked - 1] == D::kNoSeat) return asked;
    if (s_redReassign) return 0;
    for (uint8_t seat = 1; seat <= coop::atv_seat_table::kPassengerSeats; ++seat)
        if (e.seatPassenger[seat - 1] == D::kNoSeat) return seat;
    return 0;
}

// The slots seen dead or fallen since the last Tick. The listeners run inside the pose receive and only record.
coop::players::SlotMask g_died;
coop::players::SlotMask g_fell;

// The seat drill's red `death_off`: a death gives up no seat by any route, and the fall a death brings is one.
bool DeathRouteOff() {
    static const bool off = coop::dev::atv_seat_arm::Is("death_off");
    return off;
}

void OnPuppetLife(uint8_t slot, bool alive) {
    if (!alive && !DeathRouteOff()) g_died.Set(slot);
}

void OnPuppetFall(uint8_t slot) {
    if (!DeathRouteOff()) g_fell.Set(slot);
}

}  // namespace

void OnSeat(const coop::net::AtvSeatPayload& p, uint8_t slot) {
    coop::net::Session* const s = coop::atv_sync::LaneSession();
    if (!s) return;
    AtvEntry* const e = D::Common(*s, slot, p.key, p.seq, p.action > 1, p.seat);
    if (!e) return;
    const coop::net::AtvAnswerPayload a = Judge(*s, slot, p, *e);
    s->SendReliableToSlot(slot, coop::net::ReliableKind::AtvAnswer, &a, sizeof(a));
}

coop::net::AtvAnswerPayload Judge(coop::net::Session& s, uint8_t slot, const coop::net::AtvSeatPayload& p, AtvEntry& e) {
    UE_ASSERT_GAME_THREAD("atv_passenger_judge::Judge");
    const uint8_t asked = p.seat;
    if (p.action == 0) {
        if (e.seatPassenger[asked - 1] != slot) return D::Verdict(slot, p.key, p.seq, AtvRefusal::NotOccupant, &e, asked);
        coop::atv_seat_table::FreeRider(slot, "leave");
        return D::Verdict(slot, p.key, p.seq, AtvRefusal::Admitted, &e, asked);
    }
    AtvRefusal why = D::LifeTest(slot);
    // The token goes before the reach read, so a flood from far away is paced like one from near.
    if (why == AtvRefusal::Admitted && !D::TakeSeatToken(slot, coop::atv_sync::NowMs())) why = AtvRefusal::SeatPaced;
    if (why == AtvRefusal::Admitted) why = D::ReachTest(s, slot, e.actor);
    // No passenger seat to give: the ATV has no driver, or its class has no rear deck, whatever the asking copy took it for.
    if (why == AtvRefusal::Admitted && (e.seatOccupant == D::kNoSeat || !coop::atv_passenger_places::HasSeats(e.actor)))
        why = AtvRefusal::NoSeat;
    if (why == AtvRefusal::Admitted && D::SeatedAnywhere(slot)) why = AtvRefusal::AlreadySeated;
    uint8_t granted = asked;
    if (why == AtvRefusal::Admitted) {
        // The seat drill's red `full_off`: the all-taken test is skipped, so the asked row is written over its rider.
        static const bool s_redFull = coop::dev::atv_seat_arm::Is("full_off");
        granted = PickSeat(e, asked);
        if (granted == 0) {
            if (!s_redFull) why = AtvRefusal::Occupied;
            granted = asked;
        }
    }
    if (why == AtvRefusal::Admitted) coop::atv_seat_table::SetPassenger(e, granted, slot, "board");
    return D::Verdict(slot, p.key, p.seq, why, &e, granted);
}

void Install() {
    static bool s_installed = false;
    if (s_installed) return;
    s_installed = true;
    coop::puppet_events::AddLifeListener(&OnPuppetLife);
    coop::puppet_events::AddFallListener(&OnPuppetFall);
}

void Tick() {
    if (g_died.None() && g_fell.None()) return;
    coop::net::Session* const s = coop::atv_sync::LaneSession();
    // The rows are the host's; a stale index holds another world's ATVs, so what was recorded waits for the next one.
    if (!s || !s->connected() || s->role() != coop::net::Role::Host || !coop::atv_sync::IndexCurrent()) return;
    UE_ASSERT_GAME_THREAD("atv_passenger_judge::Tick");
    g_died.ForEach([](int slot) { coop::atv_seat_table::FreeRider(static_cast<uint8_t>(slot), "the rider died"); });
    g_fell.ForEach([](int slot) { coop::atv_seat_table::FreeRider(static_cast<uint8_t>(slot), "the rider fell"); });
    g_died.ClearAll();
    g_fell.ClearAll();
}

void OnDisconnect() {
    g_died.ClearAll();
    g_fell.ClearAll();
}

}  // namespace coop::atv_passenger_judge
