// coop/dev/class_load_probe.h -- [dev] a measure of a class's life, from the host's boot to its world (the class_load_probe row).
// It records, for every class the object index lists, when it was listed, when it first read loaded, when its default object
// appeared and when its first instance did, and says the distributions and ten named classes' four times in `class-load-probe:`
// lines at the world-ready and again 60 s later. Reads only, nothing on the wire. The end is `rig: VERDICT classload-probe DONE`
// after the second summary, or the contract's INVALID when the world never readies; a measure has no PASS or FAIL.
#pragma once

namespace coop::dev::class_load_probe {

// The frame tail's entry (harness::pump::TickFrameTail), in a session or out of one. A latched read when off. Game thread.
void Tick();

}  // namespace coop::dev::class_load_probe
