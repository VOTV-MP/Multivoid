// ue_wrap/core/loaded_object.h -- whether the engine holds an object in memory, by its full path name.
//
// A saved object reference is a path, and the game's own save loader resolves it by finding the object in memory (the
// engine's StaticFindObject), never by loading anything, so a reference to an object of a level that is not loaded reads
// back as null. StaticFindObject is not a reflected function and cannot be dispatched; this answers the same question by a
// walk of the object array, comparing each candidate's full path name, built from its outer chain as the engine's
// GetPathName builds it (a '.' after the package, a ':' for the first level below a package's own object, a '.' for each
// level under that; ue_wrap/core/object_path writes a ':' for every level, which is not that name for a deeper object).
// Nothing is loaded as a side effect. A walk of every object: for a dev check that asks once per path, never a steady-state
// call. Engine read only. Game thread.

#pragma once

#include <string>

namespace ue_wrap::loaded_object {

// True when a live object's full path name equals `path`, without regard to case. A leading class name and space, as the
// engine prints a full name, is ignored.
bool IsHeld(const std::wstring& path);

}  // namespace ue_wrap::loaded_object
