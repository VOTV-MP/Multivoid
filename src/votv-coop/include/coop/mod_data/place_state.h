// coop/mod_data/place_state.h -- how the start of the player's folders came out (coop/mod_data/data_place.h asks
// it). A header of its own, so the steps that fill it in do not use the module that asks them.

#pragma once

#include "coop/mod_data/place_rules.h"

#include <cstdint>
#include <optional>
#include <string>

namespace coop::data_place {

// Why the player's files are not where he chose, or what the player is to be told about the choice.
enum class Trouble : uint8_t {
    None,
    BadRecord,     // the record did not read; the mod's folder is used unless its mark says the files left
    BadRow,        // this install's row holds a value that fails: no personal folder
    FilesMoved,    // the folder's mark says the files left it: no personal folder
    OutOfReach,    // the chosen folder, or its mark, is not there to be read: no personal folder
    Busy,          // another game is changing the folders: no personal folder
    ChangeFailed,  // an ordered change could not be made; the old place stays in force
};

// How the start came out.
struct State {
    std::wstring personal;    // "" = none this time: nothing of the player's is read or written
    std::wstring downloaded;  // "" = no cache this time
    Trouble      trouble = Trouble::None;
    std::wstring folder;      // the folder `trouble` is about
    bool         changeFailed = false;
    int          failedStep = 0;  // of the change: 1 check, 2 old mark, 3 copy or new mark, 4 record
    std::wstring failedPath;
    std::wstring left;           // the folder the player's files left at this start; "" when they left none
    bool         waits = false;  // a change of the player's files stays ordered, for a later start
    std::wstring waitsFor;       // that change's folder; "" when none waits
};

// The trouble in a few words, for a log line.
inline const char* Named(Trouble t) {
    switch (t) {
    case Trouble::None:         return "none";
    case Trouble::BadRecord:    return "the record did not read";
    case Trouble::BadRow:       return "this install's row in the record is bad";
    case Trouble::FilesMoved:   return "the files moved out of the folder";
    case Trouble::OutOfReach:   return "the folder is out of reach";
    case Trouble::Busy:         return "another game is changing the folders";
    case Trouble::ChangeFailed: return "the ordered change failed";
    }
    return "?";
}

// Which of the two folders an order is about.
enum class Group : uint8_t { Personal, Downloaded };

// What the player ordered for a later start, as the record holds it: the folder each sort is to go to, the
// mod's own when the order is to come back to it. Absent: nothing is ordered.
struct Ordered {
    std::optional<std::wstring> personal;
    std::optional<std::wstring> downloaded;
};

// What an order of the player's got.
struct Answer {
    bool                        taken = false;  // the record holds the order as asked
    coop::place_rules::Refusal  refusal = coop::place_rules::Refusal::None;
    bool                        replaced = false;  // an order of the group stood before
};

}  // namespace coop::data_place
