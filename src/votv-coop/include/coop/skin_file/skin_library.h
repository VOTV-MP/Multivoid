// coop/skin_file/skin_library.h -- the player's own skin files: what lies in ModDataDir()/skins, checked, by name.
//
// The folder's top level is read, its `.mvskin` files; a link or anything that is no regular file is left out. A skin's
// name is coop/player/skin_registry's file name form, from the file's id, so two files of the same bytes are one skin.
// Nothing is read by time: a Refresh asks for a walk of the folder, and a file of the same name, size and write time is
// not read again. A file that cannot be read, is empty, is too large or fails the check is listed as refused. The
// reading and checking run on coop/skin_file/skin_worker; the calls here copy what was found. A file name and a title are
// logged through log::Text.

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace coop::skin_file::library {

inline constexpr size_t kMaxListed = 200;  // files by name; the picked skin's file besides

enum class State : uint8_t { Checking, Ready, Refused };

struct Entry {
    std::string name;    // the skin's name; empty when the file could not be read or is too large
    std::string file;    // the file's name, UTF-8
    std::string title;   // Ready only, UTF-8
    bool adult = false;  // Ready only: the file says its body is an adult one
    State state = State::Checking;
    std::array<uint8_t, 32> id{};  // Ready only: the SHA-256 of the file's bytes
    uint32_t bytes = 0;            // Ready only: their number
};

// Walks the folder again. `pick` is the player's pick: when it is a skin file's name, that file is listed past the cap
// and checked first. A Refresh during a walk runs once more after it. Game thread.
void Refresh(const std::string& pick);

// Moves with every change of what Entries answers. Any thread.
uint32_t Serial();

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

// `fn` is called on the game thread after each walk has ended, however it ended. One function, set at boot.
using WalkEndFn = void (*)();
void OnWalkEnd(WalkEndFn fn);

// The file under `name` is no longer trusted to be what was judged: the next walk reads it again. Any thread.
void Distrust(const std::string& name);

enum class Read : uint8_t { Ok, TooLarge, Unreadable };

// A skin file's bytes, at most coop::skin_file::kMaxBytes of them. Any thread.
Read ReadBytes(const std::filesystem::path& path, std::vector<uint8_t>& out);

}  // namespace coop::skin_file::library
