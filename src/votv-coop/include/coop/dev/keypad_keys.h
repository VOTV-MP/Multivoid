// coop/dev/keypad_keys.h -- the keys a drill presses on a password keypad, as a player's hands would: a code of digits typed
// on the numpad and the accept key after it. Shared by the drills that type a keypad's own code (keypad_drill, soltomia_drill).
// Dev only; game thread.

#pragma once

#include <cstdint>
#include <string>

namespace coop::dev::keypad_keys {

// A code the keys can enter: digits only, as the keypad's inputNumber appends. The alpha bunker's codes are letters.
bool Typeable(const std::wstring& code);

// `digits` typed through the numpad (the focused keypad's playerAnykey), or pressed on the keys as the E-press reaches them
// (the keypad's click route and its gate on the light's power) for `numpad` false. A character that is no digit is skipped.
// `player` is the presser of the keys route.
void TypeDigits(void* lock, void* player, const std::wstring& digits, bool numpad);

// `code` typed on the numpad and submitted: a code of five digits or more submits itself at its last digit, a shorter one
// by the numpad's accept key ("Add").
void TypeAccept(void* lock, const std::wstring& code);

}  // namespace coop::dev::keypad_keys
