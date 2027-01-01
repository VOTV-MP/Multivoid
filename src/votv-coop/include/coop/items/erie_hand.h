// coop/items/erie_hand.h -- Erie's severed hand goes back to a bed (HOST).
//
// prop_hook_erie_C counts the minutes no player stood within 50 m of it, and after six of them puts itself on the bed
// nearest player 0, if one lies within 50 m of that player. Every machine counted for its own copy and asked for its own
// player's bed, so the hand moved on some machines alone. A client's count is refused (coop/world/spawn_authority); the
// host's looks for the bed of the player nearest the hand, and the move goes out on the prop stream.

#pragma once

namespace coop::net { class Session; }

namespace coop::erie_hand {

// Store the session and register the watch, once. After served_player::Install. Game thread.
void Install(coop::net::Session* session);

}  // namespace coop::erie_hand
