// coop/dev/class_trip_census.h -- [dev] which Blueprint classes and functions are the same objects after a trip to the menu and back.
//
// A part of class_ready_drill=travel (coop/dev/class_ready_drill), which makes the trip. Before it, every loaded Blueprint class
// the object index lists is noted with its listing, and each function of a fixed list (those our wrappers keep a pointer to) with
// its slot and serial. After it, each class is one of: same (never unlisted), anew at its old address, anew elsewhere, or gone;
// each kept function either still is the object it was, or a kept pointer to it is dead. A class that went is looked up again by
// its short name, so of two classes with one name a gone one can read as anew. A measure: it judges nothing and calls none of
// the functions. Game thread.
#pragma once

namespace coop::dev::class_trip_census {

// Note what stands now. A second call notes anew.
void Before();

// Compare with what Before noted, and log: one line per function, the class names of each answer, and the totals.
void After();

}  // namespace coop::dev::class_trip_census
