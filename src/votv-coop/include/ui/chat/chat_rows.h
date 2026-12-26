// ui/chat/chat_rows.h -- the rows of the chat's lines (ui/chat/chat_lines): the store's lines copied, a row of widgets per line,
// and how the rows follow the store -- live rows built at once, the history a little a tick, a second box filled and swapped
// in when a line belongs before a built one. ui/chat/chat_lines owns the surface and says which boxes the rows stand in.
// GAME THREAD only.

#pragma once

#include "ui/chat_line.h"

#include <cstddef>
#include <cstdint>
#include <deque>
#include <string>
#include <vector>

namespace ui::chat_rows {

// One line of the store, copied so it can be built after the walk.
struct Data {
    uint64_t    key = 0;
    std::string text;
    uint8_t     nickBegin = 0, nickLen = 0;
    uint32_t    nickArgb = 0;
    uint32_t    bodyRgb = 0;    // 0 = the ordinary colour
    bool        live = false;
    std::string tag;            // its channel's name, empty for the main one and in the channel's own tab
};

struct Row {
    uint64_t            key = 0;
    void*               box = nullptr;      // the VerticalBox the line is built into
    ui::chat_line::Built built;
    float               height = 0.f;       // Slate units, as last read
    float               alpha = -1.f;       // last written
    bool                waiting = false;    // retired, standing with the live rows until the history holds its line
    bool                hidden = false;
    std::string         tag;                // as built
};

// Where the rows are built, and at what size.
struct Boxes {
    void* tree = nullptr;       // the outer of every piece
    void* holder = nullptr;     // the history box stands in it
    void* history = nullptr;
    void* next = nullptr;       // the box a rebuild fills
    void* live = nullptr;
    float width = 0.f;          // the chat's width, Slate units
    float textPx = 0.f;
};

extern Boxes g_boxes;
extern std::vector<Data> g_lines;        // the store at the last sync: the retained tier by key, then the live tier by birth
extern std::vector<uint64_t> g_keys;     // its keys, sorted
extern std::vector<Row> g_history;       // ascending by key
extern std::vector<Row> g_next;          // a rebuild's, ascending by key
extern std::vector<Row> g_live;          // birth order
extern std::deque<Data> g_queue;         // the history lines to build, ascending by key
extern bool g_rebuilding;
extern bool g_oldTabShown;               // the history box still holds the tab just left, until the swap
extern int g_builtPeak;                  // the most history rows one FeedQueue has built, for a drill

// The store copied into g_lines and g_keys. With tabs drawn (coop/comms/chat_tabs.h) the history lines are the open
// tab's, and so are the live ones while the bar is open (`barOpen`), with the lines to this player alone.
void CollectLines(bool barOpen);
const Data* FindLine(uint64_t key);
void FillRow(Row& row, const Data& d);
// The rows' heights read again from the engine's own layout. A row is first measured off the screen, at a layout scale of 1;
// the screen's own scale rounds the font to other pixels, so its height on the screen is another.
void ReadHeights(std::vector<Row>& rows);
// The rows of lines the store no longer holds, out of `box`. The height taken out, for a pinned view.
float DropVanished(std::vector<Row>& rows, void* box);
// A second box started and every retained line queued for it.
void StartRebuild();
// Live rows whose line retired, moved into the history or left waiting.
void RetireRows();
// The retained lines the box being filled does not have yet, queued.
void QueueRetained();
// Live rows whose line's tag the bar or a tab changed, filled again.
void RetagLiveRows();
// Live lines without a row built at once, the rows in the order the store holds their lines.
void AddLiveRows();
// The rebuilt box takes the old one's place.
void Swap();
// The next queued history rows built; true when any were.
bool FeedQueue();

}  // namespace ui::chat_rows
