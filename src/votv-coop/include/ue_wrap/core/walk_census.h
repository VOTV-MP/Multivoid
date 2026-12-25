// ue_wrap/core/walk_census.h -- how often the reflection finders walk the whole object array, and from
// where. Every finder that scans GUObjectArray end to end (ChildObjectsOf, FindObject with no class, and
// FindClass, FindObject, FindObjectByClass, FindObjectsByClass and CountObjectsByClass where the object
// index cannot answer them, reflection.h) notes its caller's return address here; the perf probe prints
// the rate and, every ten seconds, the six call sites most of the window's walks came from, as module+RVA
// the payload's linker map resolves. A finder a finder calls (FindClassDefaultObject calls FindObject)
// names that finder; object_index::InstancesWhere notes the walk it falls back to. FindFunction reads a
// class's own list.
// A loop written by hand over NumObjects and ObjectAt calls no finder and is not counted.
// Each walk is timed too, so a frame of ours that ran long can say how much of it was walks and whose
// (ThisFramesWalks, printed on the [HITCH-SRC] line of ue_wrap/core/game_thread.cpp).
// Lock-free, any thread. Engine-wrapper layer (principle 7).

#pragma once

#include <chrono>

namespace ue_wrap::walk_census {

// The call-site table's slots: the six finders have about 620 call sites in the source, and the
// first table, of 64, was full of boot-time sites within seconds, so every later site went uncounted.
inline constexpr int kSiteSlots = 4096;

// One whole-array walk, made on behalf of the code at `callSite` (the finder's _ReturnAddress()):
// counted as it starts, timed as the scope ends. A finder makes one before its loop.
class ArrayWalk {
public:
    explicit ArrayWalk(void* callSite);
    ~ArrayWalk();
    ArrayWalk(const ArrayWalk&) = delete;
    ArrayWalk& operator=(const ArrayWalk&) = delete;

private:
    void* site_;
    std::chrono::steady_clock::time_point t0_;
};

// The calling thread's walks since its last BeginFrame: how many, their time, and the site that took
// the most of it. A site past the ledger's sixteenth is in the totals alone.
struct FrameWalks {
    int       walks = 0;
    long long us = 0;
    void*     topSite = nullptr;
    int       topWalks = 0;
    long long topUs = 0;
};
void BeginFrame();
FrameWalks ThisFramesWalks();

// Every walk noted since boot, read as a rate.
unsigned long long ArrayWalkCountTotal();

// The walks whose site found the table full: in the total, and attributed to no site.
unsigned long long ArrayWalkUnattributedTotal();

// Slot i of the call-site table: its site (null while unused) and its cumulative walks; false past the
// table.
bool ArrayWalkSiteAt(int i, void** outSite, unsigned long long* outCount);

}  // namespace ue_wrap::walk_census
