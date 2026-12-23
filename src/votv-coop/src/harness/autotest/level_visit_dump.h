// harness/autotest/level_visit_dump.h -- [dev] the level-visit drill's dump of the visited map's classes and their scripts
// (the row level_visit_dump_dir names the folder). Private to the level-visit drill.

#pragma once

#include <string>

namespace harness::autotest {

// Writes one text file per Blueprint class of the visited map into `dir`, and logs the classes.
void DumpLevelClasses(const std::string& dir);

}  // namespace harness::autotest
