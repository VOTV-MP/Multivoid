// ue_wrap/core/fname_utils.h -- engine FName construction from wide strings.
//
// It lives here rather than with the prop drive state machine it was cut
// from: the conceptual home of an FName helper is engine substrate.
// Pure engine helper; no gameplay/network logic (principle 7).

#pragma once

#include "ue_wrap/core/reflection.h"

#include <string>

namespace ue_wrap::fname_utils {

// Boot, once, on the boot thread, after the object array is populated: finds the engine's FName constructor by the code under
// Conv_StringToName (the function is found through its class, KismetStringLibrary; its native thunk and the first bytes of each
// callee hold `mov r8d, 1; call <constructor>`; exactly one distinct target is accepted; a walk cut short by a byte, callee or
// split-function bound says so in the log), proves it with the boot selftest ("None" is index 0, a known name round-trips, a new
// name gives one index twice, `_<n>` splits into a number, a name in another case is the same index) and records the scan
// ledger's FNameCtor row. `msSinceProcessStart` is said in the line it logs. `redArm` refuses the
// resolve (the ledger's red for that row). False: no constructor, and the row says missed; the boot stands the mod down on it, so
// no caller of StringToFName runs on a build that refused.
// It walks once and does not wait: the boot has waited for the engine object (uobject_listeners::WaitForBirthOf) before it
// calls this, so every compiled-in class has its functions built, and a miss is the build's.
bool ResolveNative(unsigned long long msSinceProcessStart, bool redArm);

// Construct a live engine FName from a wide string by calling the engine's own constructor, FName::FName(const WIDECHAR*,
// FNAME_Add): the string is interned in the global FName pool when it is new, and an equal string gives the same index after.
// Returns NAME_None ({0,0}) for empty input (a build that refused the constructor stood the mod down at boot). Any thread: the
// engine's name pool is locked inside the constructor.
reflection::FName StringToFName(const wchar_t* s);
// The same for a std::wstring. The `const wchar_t*` form is the one a literal or a `.c_str()` takes: it builds no string.
reflection::FName StringToFName(const std::wstring& s);

// Whether the constructor was resolved at boot (ResolveNative). False until then, and for good when it was refused: every
// StringToFName gives NAME_None whatever the string, so a caller that must tell that from "this string failed" asks this. Any thread.
bool Resolved();

}  // namespace ue_wrap::fname_utils
