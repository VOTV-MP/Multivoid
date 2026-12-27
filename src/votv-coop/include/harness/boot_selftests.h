// harness/boot_selftests.h -- the module selftests the process boot runs, before the player's key is read.

#pragma once

namespace harness::boot_selftests {

// The pure and scratch-folder selftests of the boot, in their order. Once, on the boot's timeline thread, after the
// master list and the nickname are read.
void Run();

}  // namespace harness::boot_selftests
