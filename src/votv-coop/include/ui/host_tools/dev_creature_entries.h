// ui/host_tools/dev_creature_entries.h -- the creature entries a developer tool adds. The product lists (the Tools window's
// Creatures tab and the F1 pane) name no drill module; a dev tool that wants a button there registers it from its own
// install, while its dev row is on.

#pragma once

#include <string>
#include <utility>
#include <vector>

namespace ui::host_tools::dev_creatures {

// Adds an entry labelled `label`, shown as given (a developer entry is not translated), which runs `spawn` on click.
// Idempotent for the same label. Any thread.
void AddDevEntry(const char* label, void (*spawn)());

// The entries added so far, copied out. Any thread.
std::vector<std::pair<std::string, void (*)()>> DevEntries();

}  // namespace ui::host_tools::dev_creatures
