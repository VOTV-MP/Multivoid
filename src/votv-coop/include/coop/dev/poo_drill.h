// coop/dev/poo_drill.h -- [dev] what a guest's own body leaves (a poo, a kidney stone) reaches every peer
// (`[dev] poo_drill=effect|toilet|bucket` on three peers, client 1 also prop_birth_key_probe=1).
//
// Client 1 runs the game's own act: its poo effect ends, it uses the toilet, or it uses a bucket. The key, class and name of
// each prop its drain sends are told to the others, who must hold that prop. The host says PASS once it and client 2 do;
// client 1 says FAIL when its drain drops the poo as the world's own churn (the red `poo_authorship_off=1`). A wait that
// ends on no event says INVALID.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::poo_drill {

// Per frame. A latched read when the drill is off. Game thread.
void Tick(coop::net::Session* session);

}  // namespace coop::dev::poo_drill
