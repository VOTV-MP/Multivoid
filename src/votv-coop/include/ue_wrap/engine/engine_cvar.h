// ue_wrap/engine/engine_cvar.h -- a console variable's current value. Engine-wrapper layer (principle 7): one reflected call, no
// gameplay, network or coop state. Game thread. Implementation: src/ue_wrap/engine/engine_cvar.cpp.

#pragma once

namespace ue_wrap::engine {

// UKismetSystemLibrary::GetConsoleVariableFloatValue on the CDO: `name`'s value as a float (an int variable reads as its number).
// False, `out` untouched, when the function does not resolve or does not run. The engine answers 0 for a name that is no variable, so
// a caller reads only names it knows exist (t.MaxFPS, r.VSync).
bool ReadConsoleVariableFloat(const wchar_t* name, float& out);

}  // namespace ue_wrap::engine
