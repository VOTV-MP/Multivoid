// coop/comms/chat_channels.h -- the table of the chat's channels: one to six rows the host arranges, its checks, its
// presets and the numbers that name a channel. The first row is the main channel, where a plain line goes. A SERVER
// RULE: the host's, the same for every player. Pure; any thread.
//
// MTA has its chat kinds in code, each with its own receivers (reference/mtasa-blue/Server/mods/deathmatch/logic/
// CConsoleCommands.cpp); here the kinds are rows the host writes.

#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace coop::chat_channels {

inline constexpr int kMaxRows = 6;
inline constexpr size_t kMaxNameBytes = 30;  // 15 Cyrillic letters, 30 Latin
inline constexpr uint16_t kMaxMetres = 1000;
inline constexpr uint16_t kNearbyMetres = 15;              // where a preset's nearby talk starts
inline constexpr std::string_view kSigns = "!#$%&*+=~";    // what may stand before a line to pick its channel

// A preset's channel name, which each player reads in their own language.
enum class Word : uint8_t { None, Everyone, Nearby, OutOfCharacter };

struct Channel {
    uint16_t    id = 0;          // what names the channel while the host's session lasts; 0 is none (see Renumber)
    Word        word = Word::None;
    std::string name;            // the host's own name, UTF-8; a row has a word or a name, never both
    uint16_t    metres = 0;      // who hears: players within this many metres, 0 = everyone
    char        sign = 0;        // one of kSigns, 0 = none
    bool        tab = false;     // a tab of its own; tabs are drawn when any row has one
    bool        overhead = false;  // its lines stand over the speaker's head
};

struct Table {
    std::vector<Channel> rows;
};

enum class Why : uint8_t {
    None,          // nothing is wrong
    NoRows,        // no row, so no main channel
    TooManyRows,
    NoName,        // neither a word nor a name
    WordAndName,
    NameTooLong,
    NameUnclean,   // not what the name filter and a trim leave of it
    NameBadChar,   // one of [ ] < > : /
    NameTwice,     // alike with a row above, without regard to case
    MetresTooFar,
    BadSign,
    SignTwice,
    MainSign,      // the main channel has a sign
    MainTab,       // the main channel asks for a tab of its own; its tab is the main one
    Unwritable,    // neither a sign nor a tab, so no line can be written to it
};

struct Refusal {
    int row = 0;  // counted from 1; 0 when the fault is the table's as a whole
    Why why = Why::None;
    bool ok() const { return why == Why::None; }
};

// The first fault of the table, rows in order.
Refusal Check(const Table& table);

// The fault in English, for a log line.
const char* Describe(Why why);

enum class Preset : uint8_t { OneForEveryone, NearbyAndEveryone, RolePlay, RussianAndEnglish, Own };

// The rows of a preset, without ids. Own has none of its own: the table is the host's.
Table RowsOf(Preset preset);

// Whether two rows' names could be taken for one another, without regard to case; a preset's word counts as its English.
bool Alike(const Channel& a, const Channel& b);

// Whether two tables hold the same channels in the same order, ids aside.
bool SameRows(const Table& a, const Table& b);

// The preset whose rows `table` holds, ids aside; Own when it holds none of theirs.
Preset PresetOf(const Table& table);

// Gives every row of `after` its id. A row that carries an id of `before` and reaches the same hearers keeps it; a row
// without one takes that of an unclaimed row of `before` with the same hearers and an alike name; any other row gets
// `next++`, so no id is given twice and a change of who hears always makes a new one. `next` is 1 while no id is
// given, 2 while the only table is the default one with id 1 (coop/comms/chat_table.h), and 0 once every id is given.
// False when the ids are used up: `after` and `next` stay as they were.
bool Renumber(const Table& before, Table& after, uint16_t& next);

// The table's checks, the presets and the ids on made-up rows. Run at each session start; prints
// `chat-channels selftest: ALL PASS (N checks)` or one `FAIL` line per failing case.
bool RunSelftest();

}  // namespace coop::chat_channels
