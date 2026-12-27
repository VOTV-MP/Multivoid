// coop/skin_import/skin_import.h -- a player's model file made into a skin of their own folder (coop/skin_file), and such
// a skin renamed and removed. The orders are taken one after another, each whole: the next starts when the one before it
// has been answered, so two orders of one model give one file. The reading and writing run on the skin worker. Every
// answer comes on the game thread, after the folder has been walked again when its files moved, so the caller can wear
// the skin at once. No file the player has is written over, and one is removed only while it is still the file asked
// about.

#pragma once

#include "coop/skin_convert/skin_convert.h"
#include "coop/skin_file/skin_shape.h"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>

namespace coop::skin_import {

struct Order {
    std::filesystem::path mdl;  // the model; `<name>T.mdl` beside it is read when the model holds no pictures
    std::string title;          // UTF-8, cleaned here by the converter's rule
    bool adult = false;
};

enum class End : uint8_t {
    Made,         // done: the file is written, renamed or removed
    Held,         // the folder holds these bytes already: nothing was written
    Refused,      // the model or the file is not a skin; `why` and `check` say by which rule
    CannotRead,   // there is no such file to read, or it is a link or no regular file, or no longer the one asked about
    CannotWrite,  // the folder took no file, a file to be removed stays, or a rename's new file is gone before the old go
    OldStays,     // a rename: the new file stands, an old one stays (in use, or the new skin could not be worn)
    NoMemory,     // not enough memory, or no answer from the check
    Stopped,      // the process is ending
};

struct Outcome {
    End end = End::NoMemory;
    skin_convert::Refusal why = skin_convert::Refusal::None;  // with Refused
    skin_file::Refusal check = skin_file::Refusal::None;      // with why == Check
    bool ofTextures = false;    // the refusal, or the file that could not be read, is `<name>T.mdl`
    bool tooLarge = false;      // with why == Size: the file is over skin_convert::kModelBytesMax, not too short
    skin_convert::Notes notes;  // of a conversion
    std::string skin;           // the skin's name (coop::skins::FileSkinName): an import or a rename, Made, Held or OldStays
    std::string file;           // its file's name, UTF-8
    bool pastList = false;      // it lies past the library's bound and is not listed
};

using DoneFn = std::function<void(const Outcome&)>;

// Once, at boot: answers that wait for a walk of the folder hear of its end.
void Install();

// The four orders below are taken in the order given; a `done` may give the next one.

// The model made into a skin file of the folder, named after its title. Game thread.
void Import(Order order, DoneFn done);

// The skin `skin` given another title: a new file, the pick moved to it when the old one is worn, then every file of the
// old skin removed. The same title is Held and nothing is touched. A failure before the removal leaves the old files.
// Game thread.
void Rename(const std::string& skin, const std::string& title, DoneFn done);

// Every file of the skin `skin` removed; when it is worn as the order starts, the backup is picked first. Made only when
// every one went. Game thread.
void Remove(const std::string& skin, DoneFn done);

// A file the library refuses, by its name in the folder; nothing is done for any other name. Game thread.
void RemoveFile(const std::string& leaf, DoneFn done);

// The first title offered for a model: its file's name without the extension, cleaned. Any thread.
std::string TitleOfModel(const std::filesystem::path& mdl);

// The boot selftest, once per process: the file names made of titles, and a title replaced in a skin file's bytes.
bool RunSelftest();

}  // namespace coop::skin_import
