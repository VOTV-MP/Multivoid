// ui/skins_screen/convert_list.h -- the models the player has chosen to make skins of: one row a model, with its name,
// its mark and what came of it. The rows live as long as the process, so a page that goes down loses nothing. A link or
// a subst drive of this PC that leads to another computer is followed, since the player made it. Game thread.

#pragma once

#include "coop/skin_import/skin_import.h"

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace ui::convert_list {

inline constexpr int kMostRows = 100;
inline constexpr int kMostLooked = 2000;   // entries of folders looked at by one Add

enum class State : uint8_t { Waiting, Converting, Answered };

struct Row {
    uint32_t id = 0;              // of this row for good: an answer finds its row by it
    std::filesystem::path mdl;
    std::string title;            // UTF-8, starts as skin_import::TitleOfModel
    bool adult = false;
    State state = State::Waiting;
    coop::skin_import::Outcome outcome;   // with Answered
};

// Its skin stands in the folder: made now, or held before.
bool Made(const Row& row);

// What the last Add has to tell besides its rows.
enum class Said : uint8_t {
    Nothing,
    NoModel,   // it brought no model
    Network,   // a path on another computer was left out
    Full,      // a model was left out at kMostRows rows
    Unread,    // a folder could not be read, or not to its end
    Large,     // a folder was read up to kMostLooked entries, and there is more
};

struct Counts {
    int ready = 0;       // made
    int notMade = 0;     // every other row
    int toConvert = 0;   // the rows Convert would send
};
Counts CountsOf(const std::vector<Row>& rows);

const std::vector<Row>& Rows();
Said LastSaid();

// Paths of models and of folders, as Windows' window returns them or as typed (quotes round a path go). A folder gives
// its `.mdl` files, one level deep, and its rows come later, from the skin worker. `<name>T.mdl` and `<name>NN.mdl` of a
// listed or chosen model get no row, a listed path gets no second one, and a path on another computer is not looked at.
void Add(const std::vector<std::wstring>& paths);

// Nothing for a row whose order runs or whose skin is made: both are inside the file.
void SetTitle(uint32_t id, std::string title);
void SetAdult(uint32_t id, bool adult);
// Nothing for a row whose order runs.
void Remove(uint32_t id);

// Every row with a name that is neither made nor being made is given to skin_import, in the list's order.
void Convert();

// Boot, once: the list hears the skin library. A made row whose skin is gone from it waits again, so that it can be
// made anew; a file copied into the folder turns no row Ready.
void Install();

// `changed` is called after every change of the rows or of LastSaid, on the game thread. One entry each.
using ListenFn = void (*)();
void Subscribe(ListenFn changed);

// The boot selftest (once per process). Logs `convert_list selftest: N/N PASS` or the first failing case.
bool RunSelftest();

}  // namespace ui::convert_list
