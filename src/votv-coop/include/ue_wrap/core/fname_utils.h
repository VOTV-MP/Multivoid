// ue_wrap/core/fname_utils.h -- engine FName construction from wide strings.
//
// It lives here rather than with the prop drive state machine it was cut
// from: the conceptual home of an FName helper is engine substrate.
// Pure engine helper; no gameplay/network logic (principle 7).

#pragma once

#include "ue_wrap/core/reflection.h"

#include <string>

namespace ue_wrap::fname_utils {

// Construct a live engine FName from a wide string by dispatching
// UKismetStringLibrary::Conv_StringToName(FString) -> FName via ProcessEvent.
// Returns NAME_None ({0,0}) on failure or empty input. The string is
// interned in the global FName pool with a fresh local index; subsequent
// FName equality compares against the same string will hit this index.
//
// Lazy-resolves the Kismet CDO + UFunction + param-name on first call.
// Game-thread only (ProcessEvent dispatch invariant).
reflection::FName StringToFName(const std::wstring& s);

// Boot, once, on the boot thread, after the object array is populated: finds the engine's FName constructor by the code under
// Conv_StringToName (its native thunk and the first bytes of each callee hold `mov r8d, 1; call <constructor>`; exactly one
// distinct target is accepted), proves it with the boot selftest ("None" is index 0, a known name round-trips, a new name gives one
// index twice) and records the scan ledger's FNameCtor row. `msSinceProcessStart` is said in the line it logs. `redArm` refuses the
// resolve (the ledger's red for that row). False: no constructor, and the row says missed.
bool ResolveNative(unsigned long long msSinceProcessStart, bool redArm);

// Whether the string library is found in this process, resolving it as StringToFName does. Until it
// is, every StringToFName returns NAME_None whatever the string, so a caller that must tell "not
// yet" from "this string failed" asks this first. Game thread.
bool Resolved();

}  // namespace ue_wrap::fname_utils
