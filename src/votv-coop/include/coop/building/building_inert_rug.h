// coop/building/building_inert_rug.h -- a client's own lay, take-up and picker of a rug are cancelled until the host
// performs them for it.
// A laid rug (rug_C, rug_c_C) is a building piece: the host decides it, and every client copy is a record of it. A roll
// (prop_rug_C, prop_rug_c_C) is a prop that lays the rug and destroys itself in the same body, so a client's own lay would
// leave the rug on that client alone and take the roll from everyone. On a client during a session the bodies that would
// make or end a piece are cancelled at the script gate, before they run (building_inert::ClientMustCancel; the apply's own
// calls pass): a rug's take (action 7) and picker (action 4), a roll's lay action (4), a roll laid from the hand (LMB), and
// a roll laid on the floor (placeOnGround). The first four are a player's act and are answered with building_inert's one
// hint; placeOnGround cancels in silence, since the player's route is answered before it and what is left is the host's
// published toolgun flag. A custom roll overrides both lay bodies and calls its parent's, which is the body the rows watch.
// Mid-join: the rows hold no state, they test the session at each call. Game thread.

#pragma once

#include <cstdint>

namespace coop::building_inert_rug {

// Registers the rows, once. Idempotent. Called where the subsystems are wired.
void InstallWatches();

// How many cancels each row answered, for the building state drill.
enum class RugRow : uint8_t { TakeUp, Picker, RollAct, PlaceHand, PlaceGround, Count };
uint32_t Cancelled(RugRow row);

}  // namespace coop::building_inert_rug
