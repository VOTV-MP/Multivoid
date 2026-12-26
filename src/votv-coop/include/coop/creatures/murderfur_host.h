// coop/creatures/murderfur_host.h -- the host's murder kerfur streams as a driven prop: its brain runs on the host alone
// (a guest's copy has it off, coop/creatures/family_prop), so its walking reaches the guests by the prop drive, which the
// host claims after each of its ticks, as the Kerfus's (coop/creatures/kerfus_state). Coop layer; game thread.

#pragma once

namespace coop::net {
class Session;
}  // namespace coop::net

namespace coop::murderfur_host {

// Register the host's tick watch and take the session. Idempotent; safe every tick.
void Install(coop::net::Session* session);

}  // namespace coop::murderfur_host
