// ue_wrap/core/wine_cpp_error.h -- under Wine, a failed std::thread or std::mutex call throws, as on Windows.
//
// The C++ library throws std::system_error for such a call (a join of a thread that cannot be joined, say) through
// MSVCP140's std::_Throw_Cpp_error. Wine's MSVCP140, and Proton's, export it as a stub that raises a fatal exception and has
// no unwind data, so no handler runs: Wine aborts the call, and under Proton
// the game was reported to close with no crash report ("unable to dispatch exception").
// On Windows the same call is an ordinary C++ exception. The game and UE4SS import it; this DLL has its own library and does
// not. Under Wine only, those imports are pointed at our copy, which throws what Microsoft's does, and each call logs its code
// and the module and offset that made it.
#pragma once

namespace ue_wrap::wine_cpp_error {

// True under Wine or Proton.
bool OnWine();

// Points every loaded module's import at ours. Once, on the boot thread, past the last stand-down; nothing outside Wine.
void Install();

// [dev] A loaded module's import as it stands, for the drill: what it calls (null when no module has one), and whether that is
// ours.
struct Import {
    void (*call)(int code) = nullptr;
    bool ours = false;
};
Import FindImport();

}  // namespace ue_wrap::wine_cpp_error
