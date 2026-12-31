// ue_wrap/core/wine_cpp_error.h -- under Wine, a failed std::thread or std::mutex call is thrown as an error.
//
// The C++ library throws std::system_error for such a call (a join of a thread that cannot be joined, say) through
// MSVCP140's std::_Throw_Cpp_error. Wine's MSVCP140, and Proton's, export it as a stub that raises a fatal exception and has
// no unwind data, so no handler runs: Wine aborts the call, and under Proton
// the game was reported to close with no crash report ("unable to dispatch exception").
// This DLL has its own library and does not import it. Under Wine only, the imports of the two binaries that are patched,
// the game's exe and UE4SS.dll, are pointed at our copy, which throws what Microsoft's does, and each call logs its code and
// the module and offset that made it. Where nobody catches the error the game still ends, now with that line.
// RadeonRays.dll in the game's Phonon folder imports it too and is not patched: whether the game loads it was not measured.
#pragma once

namespace ue_wrap::wine_cpp_error {

// True under Wine or Proton.
bool OnWine();

// Points the import of the game's exe and of UE4SS.dll at ours. Once, on the boot thread, past the last stand-down;
// nothing outside Wine.
void Install();

// [dev] Those two modules' import as it stands, for the drill: what the first calls (null when neither has one), and whether
// both that have one call ours.
struct Import {
    void (*call)(int code) = nullptr;
    bool ours = false;
};
Import FindImport();

}  // namespace ue_wrap::wine_cpp_error
