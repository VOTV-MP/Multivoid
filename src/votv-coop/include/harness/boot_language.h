// harness/boot_language.h -- the language the game runs in, asked at boot for the mod's own.
//
// `ui.language=auto` follows the game, and the engine answers on the game thread only, while the catalogue is built on the
// boot thread before anything reads it. So the boot thread asks through game_thread::RunAndWait; the game thread never
// waits for the boot thread, so neither can hold the other.
#pragma once

#include <string>

namespace harness::boot_language {

// The engine's current language ("ru", "de", "zh"), or "" when it did not say: the call failed or faulted. It returns
// when the game thread has answered, however long its first drain takes. Boot thread only, after game_thread::Install.
std::string Ask();

}  // namespace harness::boot_language
