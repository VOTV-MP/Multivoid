// ui/host_tools/host_tools_list_entry.h -- the look of a row in the Tools window's lists: a name at the left, a dim word at
// the right, a rule under it, the picked row filled and the pointed one lit; a folding header is the same row with its
// text in the section colour over a filled face. Also the search the lists' boxes use. Game thread only.

#pragma once

#include <string>

namespace ui::host_tools::list_entry {

struct Widgets {
    void* face = nullptr;   // the fill behind the row
    void* name = nullptr;   // a row's text
    void* head = nullptr;   // a header's text, at the list's own edge; null without `headers`
    void* side = nullptr;   // the word at the right end; null without `side`
};

enum class Look { Plain, Hovered, Picked, Header, HeaderHovered };

// The entry's widgets as the one child of `btn`, which is made flat. False when a widget did not spawn.
bool Build(void* btn, bool headers, bool side, Widgets& out);
// Which of the two texts shows, for a list with headers.
void ShowHeader(const Widgets& widgets, bool header);
void Paint(const Widgets& widgets, Look look);

// The case-insensitive substring of a search box's text in `hay`; an empty `part` is in everything.
bool ContainsNoCase(const char* hay, const std::string& part);

}  // namespace ui::host_tools::list_entry
