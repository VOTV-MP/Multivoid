// coop/dev/class_trip_census.h -- [dev] which Blueprint classes and functions are the same objects after a trip to the menu and back.
//
// A part of class_ready_drill=travel (coop/dev/class_ready_drill), which makes the trip. Before it, every loaded Blueprint class
// the object index lists is noted with its listing, and each function of a fixed list (those our wrappers keep a pointer to) with
// its slot and serial. After it, each class is one of: same (never unlisted), anew at its old address, anew elsewhere, or gone;
// each kept function either still is the object it was, or a kept pointer to it is dead. A class that went is looked up again by
// its short name, so of two classes with one name a gone one can read as anew. The drill judges the kept functions; this only counts, and calls none of
// the functions. Game thread.
#pragma once

#include <cstddef>
#include <string>

namespace coop::dev::class_trip_census {

// The class of the reds: every new world loads it anew.
inline constexpr const wchar_t* kRedClass = L"cargoLift_C";

// Note what stands now. A second call notes anew. `keepRed` adds the red: a function of a class every new world loads anew, noted
// as if a wrapper kept it.
void Before(bool keepRed);

// Compare with what Before noted, and log: one line per function, the class names of each answer, and the totals. The number of kept
// functions that are dead, each named in `deadNames`.
size_t After(std::wstring& deadNames);

}  // namespace coop::dev::class_trip_census
