// harness/autotest/level_visit_dump.h -- [dev] the level-visit drill's readings of the visited map: the dump of its classes
// and their scripts (the row level_visit_dump_dir names the folder), and what a joiner holds inside it. Private to the
// level-visit drill.

#pragma once

#include <string>

namespace harness::autotest {

// Writes one text file per Blueprint class of the visited map into `dir`, and logs the classes.
void DumpLevelClasses(const std::string& dir);

// On a peer that joined while another is in a map: logs, by class, the NPC mirrors and the keyed props that stand below
// the visit floor here, where the visited map is (`level-visit: MEASURE`). A reading, not a check.
void LogVisitedMapCopies();

}  // namespace harness::autotest
