// coop/dev/wine_cpp_error_drill.h -- [dev] under Wine, a failed std::thread or std::mutex call can be caught.
// At boot, with ue_wrap/core/wine_cpp_error in place, the game's import of std::_Throw_Cpp_error is called as a failed call
// would, and std::system_error must come back. The red leaves the import Wine's stub: the drill says FAIL, then calls it, and
// Wine aborts the call: the mod's boot goes no further.
// Line: "rig: VERDICT wine_cpp_error PASS|FAIL|INVALID". INVALID on Windows.
// Run: VOTVCOOP_WINE_CPP_ERROR_DRILL=fixed|red, a host alone.

#pragma once

namespace coop::dev::wine_cpp_error_drill {

// Whether the imports are to be left as they are.
bool Red();

// Boot thread, once, after the install; one config read when off.
void Run();

}  // namespace coop::dev::wine_cpp_error_drill
