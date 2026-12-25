// coop/comms/chat_tabs.h -- the chat's tabs: the main channel's and one per channel that asks for its own, which of them
// is open, and how many lines each holds unread. A channel without a tab shows in the main one. Tabs are drawn only when
// there is more than one. This module knows no widget.

#pragma once

#include "coop/comms/chat_channels.h"

#include <array>
#include <cstdint>
#include <vector>

namespace coop::chat_tabs {

// The lines of the channel `from` go on under `to`.
struct Rename {
    uint16_t from = 0;
    uint16_t to = 0;
};

// The tabs of one table. A tab is named by its channel's id, the main tab by the main row's. A default-made one holds no
// table. Pure: the game's own is behind the functions below, a selftest makes its own.
class Model {
public:
    // Takes `table` in place of the one held. The open tab and the counts go on under the successor of each tab: the row
    // with its id, else a row of an alike name that no held row has by id. A tab whose successor has no tab of its own
    // leaves the main one open, and its count goes; after a table with one tab there was no choice to carry. Returns the
    // channels whose lines go on under another id.
    std::vector<Rename> Follow(const coop::chat_channels::Table& table);

    int Count() const { return count_; }
    bool BarOpen() const { return barOpen_; }
    bool Drawn() const { return count_ > 1; }
    // The tab `i` of 0 to Count() - 1, in the table's order, the main one first.
    uint16_t Id(int i) const { return ids_[static_cast<size_t>(i)]; }
    uint16_t Main() const { return Id(0); }
    uint16_t Open() const { return open_; }
    // Which of the tabs, 0 to Count() - 1, the lines of `channel` stand in: its own, else the main one.
    int IndexFor(uint16_t channel) const;
    uint16_t TabOf(uint16_t channel) const { return Id(IndexFor(channel)); }
    int Unread(uint16_t tab) const;

    // Nothing when `tab` is none of the tabs.
    void SetOpen(uint16_t tab);
    // The tab after the open one, the main tab after the last.
    void Next();
    // The typing bar, up or shut. The open tab has nothing unread while it is up.
    void SetBarOpen(bool open);
    // A line of `channel` was said just now: unread unless its tab is open with the bar up. Nothing with one tab.
    void Born(uint16_t channel);

private:
    int Find(uint16_t tab) const;   // its place in ids_, or -1

    coop::chat_channels::Table table_;
    std::array<uint16_t, coop::chat_channels::kMaxRows> ids_{};
    std::array<int, coop::chat_channels::kMaxRows> unread_{};
    int count_ = 0;
    uint16_t open_ = 0;
    bool barOpen_ = false;
};

// The game's own tabs: the live table's, followed before anything reads them. Game thread, as every function below but
// Reset.
const Model& Now();

// Brings the tabs to the live table (coop/comms/chat_table.h) and tells the keeper of the lines. One atomic read while
// the table stands.
void Follow();

// The one keeper of the lines, called after the tabs took another table with the channels whose lines go on under another
// id. `Now` already answers for the new table. Set before the first Follow.
void SetLineKeeper(void (*followed)(const std::vector<Rename>& renames));

void SetOpen(uint16_t tab);
void Next();
void SetBarOpen(bool open);
void Born(uint16_t channel);

// Moves with every change of the tabs, of the open one, of a count or of the table. A view compares it with the one it
// saw.
uint32_t Revision();

// A new session: the next table followed carries nothing over. Any thread.
void Reset();

// The model's rules on made-up tables. Run at each session start; prints `chat-tabs selftest: ALL PASS (N checks)` or
// one `FAIL` line per failing case.
bool RunSelftest();

}  // namespace coop::chat_tabs
