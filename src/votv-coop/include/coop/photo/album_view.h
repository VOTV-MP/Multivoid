// coop/photo/album_view.h -- [dev] what a drill reads of the photo album on its own peer, and the two things it does to
// one. Reading changes nothing; each of the two acts does nothing unless its config row is set. Game thread.

#pragma once

#include "coop/photo/album_host.h"  // Refusal

#include <cstdint>

namespace coop::album_view {

struct View {
    bool     ledgersEmpty = true;  // this peer owes nobody anything
    bool     tailSettled = false;  // the album is up, and no cut of its empty tail is owed
    int      arrivalsWaiting = 0;  // pictures that wait to be written
    uint64_t changesSeen = 0;      // changes of the album this peer has seen, its own and those written for others
    int32_t  entries = 0;          // the album's length, empty entries included
    uint64_t refused[static_cast<int>(coop::album_host::Refusal::kCount)] = {};
};
View Read();

// Hashes of the bytes that number holds, 0 for none: its picture and its printed copy. False past the album's end.
struct Hashes {
    uint64_t picture = 0;
    uint64_t printed = 0;
};
bool HashesOf(int32_t number, Hashes& out);

// The printed photographs of `number` standing in this world (every number's when it is below 0), and how many of them
// show a picture.
struct Prints {
    int standing = 0;
    int showing = 0;
};
Prints PrintsOf(int32_t number);

// The host: whether it holds the cut of `slot`'s save (coop/photo/album_host.h).
bool HostHoldsCut(int slot);

// Row album_hold_streams: no picture of this peer's starts while held.
void HoldStreams(bool held);
// Row album_forge_header, a guest: a picture under a number of its slot's is sent under its next unused own number
// with one value of a quantisation table changed. False when it holds no picture of its own, or the row is not set.
bool SendForged();

}  // namespace coop::album_view
