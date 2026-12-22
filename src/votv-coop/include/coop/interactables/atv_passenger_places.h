// coop/interactables/atv_passenger_places.h -- where an ATV's three passenger seats are: one table of places, in the ATV root's own
// axes (X forward, Y right, Z up, a capsule centre, cm), read by the peer that sits there (atv_passenger, which spawns its sit box
// at the place). The places are the rear deck's: seat 1 the middle, seat 2 the left, seat 3 the right. A body sits in the ATV's
// heading. Every peer that shows the body (atv_seat_table::ResolveSeat) stands it
// elsewhere: the AnimBP's seat pose draws the body behind and above its actor, so BodyPlaceOf puts the drawn pelvis on the deck,
// where the game's own seated kerfur has its own.
// The witch broom has no rear deck and so no passenger seats: HasSeats is the one test of that, asked by the press on the
// rider's copy and by the host's judge. Header only. Game thread.

#pragma once

#include "ue_wrap/core/root_frame.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/devices/atv.h"

namespace coop::atv_passenger_places {

// Whether the vehicle `atv` has passenger seats at all, by its own class.
inline bool HasSeats(void* atv) { return atv && !ue_wrap::atv::IsWitchBroom(atv); }

inline constexpr int kSeats = 3;

inline constexpr ue_wrap::FVector kPlaces[kSeats] = {
    {-80.f, 0.f, 75.f},
    {-80.f, -45.f, 80.f},
    {-80.f, 45.f, 80.f},
};

// Where a shown passenger's pelvis is drawn: the seated kerfur's place (measured (-99, 0, 80)), the side seats on the deck's
// higher sides.
inline constexpr ue_wrap::FVector kBodyPelvis[kSeats] = {
    {-99.f, 0.f, 80.f},
    {-99.f, -45.f, 85.f},
    {-99.f, 45.f, 85.f},
};
// The seat pose's pelvis from its actor (measured on a remote driver: actor (74, 0, -25), pelvis (-20, 0, 79)).
inline constexpr ue_wrap::FVector kPosePelvis{-94.f, 0.f, 104.f};

// The world place and rotation of passenger seat `seat` (1..3) on an ATV whose root stands at `root` with `rootRot`: the place
// composed with the root's transform, the rotation the root's yaw alone. False for any other seat.
inline bool PlaceOf(int seat, const ue_wrap::FVector& root, const ue_wrap::FRotator& rootRot, ue_wrap::FVector& loc,
                    ue_wrap::FRotator& rot) {
    if (seat < 1 || seat > kSeats) return false;
    loc = ue_wrap::root_frame::FromRootFrame(kPlaces[seat - 1], root, rootRot);
    rot = ue_wrap::FRotator{0.f, rootRot.Yaw, 0.f};
    return true;
}

// The same for the body another peer shows in that seat: where its actor stands. It leans with the ATV, as the driver's does: an
// upright body on a slope would be drawn beside its seat.
inline bool BodyPlaceOf(int seat, const ue_wrap::FVector& root, const ue_wrap::FRotator& rootRot, ue_wrap::FVector& loc,
                        ue_wrap::FRotator& rot) {
    if (!PlaceOf(seat, root, rootRot, loc, rot)) return false;
    const ue_wrap::FVector& p = kBodyPelvis[seat - 1];
    loc = ue_wrap::root_frame::FromRootFrame({p.X - kPosePelvis.X, p.Y - kPosePelvis.Y, p.Z - kPosePelvis.Z}, root, rootRot);
    rot = rootRot;
    return true;
}

}  // namespace coop::atv_passenger_places
