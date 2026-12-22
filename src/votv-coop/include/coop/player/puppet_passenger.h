// coop/player/puppet_passenger.h -- a remote passenger's body in its seat of an ATV, on every peer that is not the passenger.
//
// The ATV's seat table (coop/interactables/atv_seat_table) announces each passenger row's change; this subscriber turns a slot
// that fills a row into a seated body (puppet_seat::Set at the row's seat index) and a slot that leaves one into a released
// body (puppet_seat::Clear). puppet_seat owns the attach, the pose and the collision, and keeps the target at the body's birth,
// so a joiner whose connect stamp already names a rider seats it when the body appears. The passenger's own copy seats nothing:
// its player sits through the game (atv_passenger). Game thread only.

#pragma once

namespace coop::puppet_passenger {

// Registers the subscriber with the seat table. Idempotent. Called at the session's start.
void Install();

}  // namespace coop::puppet_passenger
