// coop/save/new_save_forget.h -- a save the game's own New game creates starts with no players' profiles beside it.
//
// The name of a deleted save is free again, and the profile files such a save left (coop/player/player_profile_store) belong to no
// world: a returning player would own items the new world never held. The game's Start game screen creates a save in its
// create-confirm handler; this module observes that one handler, before and after, and calls ForgetSlot only for a save that did
// not exist before the call and does after it. A refused name (one already taken, an illegal one) therefore forgets nothing.
// Hosting is the game's own Play now, so no host path creates a save and this is the one place a new save is named to the store.

#pragma once

namespace coop::new_save_forget {

// Registers the observers once the game's slot screen class is loaded (a class_ready group, so no class lookup per tick), and
// again for a later listing of the class. A latched read after the first call. Game thread.
void Install();

}  // namespace coop::new_save_forget
