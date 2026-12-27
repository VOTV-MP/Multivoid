// coop/skin_file/skin_library.h -- the player's own skin files: what lies in the personal folder's skins, checked, by name.
//
// The folder's top level is read, its `.mvskin` files; a link or anything that is no regular file is left out. A skin's
// name is coop/player/skin_registry's file name form, from the file's id, so two files of the same bytes are one skin.
// Nothing is read by time: a Refresh asks for a walk of the folder, and a file of the same name, size and write time is
// not read again. A file that cannot be read, is empty, is too large or fails the check is listed as refused. The
// reading and checking run on coop/skin_file/skin_worker; the calls here copy what was found, and a subscriber is told
// on the game thread when that changed and when a walk ended. A file name and a title are logged through log::Text.

#pragma once

#include "coop/skin_file/skin_shape.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace coop::skin_file::library {

inline constexpr size_t kMaxListed = 200;  // files by name; the picked skin's file besides

enum class State : uint8_t { Checking, Ready, Refused };

// Why a Refused file was refused without the check: it was not had to be judged.
enum class Unread : uint8_t { No, TooLarge, Unreadable, Empty };

struct Entry {
    std::string name;    // the skin's name; empty when the file could not be read or is too large
    std::string file;    // the file's name, UTF-8
    std::string title;   // Ready only, UTF-8
    bool adult = false;  // Ready only: the file says its body is an adult one
    State state = State::Checking;
    std::array<uint8_t, 32> id{};  // Ready only: the SHA-256 of the file's bytes
    uint32_t bytes = 0;            // Ready only: their number
    skin_file::Refusal why = skin_file::Refusal::None;  // Refused by the check: the first rule it broke
    Unread unread = Unread::No;                         // Refused without it
};

// Walks the folder again. `pick` is the player's pick: when it is a skin file's name, that file is listed past the cap
// and checked first. A Refresh during a walk runs once more after it. Game thread.
void Refresh(const std::string& pick);

// Whether a walk is under way. Any thread.
bool Walking();

// Whether the folder holds more files than are listed. Any thread.
bool More();

// The listed skins, in file-name order; two files of one skin are one entry. Any thread.
std::vector<Entry> Entries();

// A Ready skin's title; empty otherwise. Any thread.
std::string TitleOf(const std::string& name);

// What the library holds under `name`, and with `path` where its file lies. False when it holds no such skin. Any
// thread; without `path` nothing is allocated, as a body asks each tick.
bool Find(const std::string& name, State& state, std::filesystem::path* path = nullptr);

// The listed entry of `name`, whole, and with `path` where its file lies. Any thread.
bool Find(const std::string& name, Entry& out, std::filesystem::path* path = nullptr);

// What a subscriber is told. View: what Entries() or More() answers has changed; the changes of a moment are told as
// one. WalkEnd: a walk has ended, however it ended.
enum class News : uint8_t { View, WalkEnd };
using NewsFn = void (*)(News);

// `fn` is told on the game thread, in the order the subscribers were added. Once per function, at boot, at most eight of
// them: a ninth is an error line and is not told. Any thread.
void Subscribe(NewsFn fn);

// The pick the last walk looked for past the cap: a walk says nothing of a pick it was not asked for. Any thread.
std::string WalkedFor();

// The files of the folder that hold the skin `name`, as the last walk read them; empty when it knows none. A copy past
// the bound may not be read. Any thread.
std::vector<std::filesystem::path> FilesOf(const std::string& name);

// A refused file by its own name in the folder, as the walk saw it. False when the folder holds no refused file of that
// name. Any thread.
struct FileMark {
    std::filesystem::path path;
    uintmax_t size = 0;
    std::filesystem::file_time_type time{};
};
bool RefusedFile(const std::string& leaf, FileMark& out);

// The file under `name` is no longer trusted to be what was judged: the next walk reads it again. Any thread.
void Distrust(const std::string& name);

enum class Read : uint8_t { Ok, TooLarge, Unreadable };

// A skin file's bytes, at most coop::skin_file::kMaxBytes of them. Any thread.
Read ReadBytes(const std::filesystem::path& path, std::vector<uint8_t>& out);

}  // namespace coop::skin_file::library
