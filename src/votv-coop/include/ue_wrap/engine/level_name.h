// ue_wrap/engine/level_name.h -- the name of the level the game is running, as the game's own menu test reads it.
//
// UGameplayStatics::GetCurrentLevelName(WorldContext, bRemovePrefixString) is what the game's mainGamemode asks to tell the
// main menu ("menu") from a level, so a caller that must agree with that test asks the same function. A static native on the
// GameplayStatics default object, called through ProcessEvent. Engine-wrapper layer (principle 7): no gameplay, no coop
// state. Game thread only.

#pragma once

#include <string>

namespace ue_wrap::engine {

// The current level's name with the streaming prefix removed (the engine's own default), read at the call; empty when the
// GameplayStatics default object, the function or a world context does not resolve. Game thread.
std::wstring CurrentLevelName();

}  // namespace ue_wrap::engine
