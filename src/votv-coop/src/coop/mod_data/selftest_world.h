// coop/mod_data/selftest_world.h -- a made-up install for the selftest's starts: a mod folder, two folders a
// player could choose and records of its own, all under one scratch folder. Private to coop/mod_data.

#pragma once

#include "places.h"
#include "selftest_checks.h"

#include <filesystem>
#include <map>
#include <memory>
#include <string>

namespace coop::data_place::selftest {

// The files of one seeded set, each holding `<set>:<name>`: the key, the settings, the bans, the guests.
void Seed(const std::wstring& folder, const std::string& set);
// What a move must leave where it is: built skins, a file nobody knows, a temporary.
void SeedOthers(const std::wstring& folder);
// Whether `folder` holds every file of a seeded set, one set, byte for byte.
bool Complete(const std::wstring& folder);

// Every file of `folder` outside its moved-<date> folders, by name from it.
std::map<std::wstring, std::string> Live(const std::wstring& folder);
// Whether every file of set `set` lies somewhere under `root`, moved-<date> folders included.
bool Kept(const std::filesystem::path& root, const std::string& set);

struct World {
    std::filesystem::path root;
    std::wstring          mod, chosen, third;  // chosen and third do not exist until a start or a seed makes them
    std::vector<uint8_t>  user;
    std::wstring          mutex;  // of this process: the real record's is never taken

    explicit World(const std::filesystem::path& at);
    void Clear() const;  // every folder and record gone, the mod folder made again, empty
    mutable bool stuck = false;  // a Clear could not remove something: a case left a mark held
    // An environment of this install, with the record `records\<record>.json`.
    Env Of(const wchar_t* record = L"ours") const;
};

// What a start left behind, its locks released.
struct Run {
    State state;
    int   writes = 0;
};
Run Start(const Env& env);
// A start, then one order in the same process, as a running game gives it.
Answer Order(const Env& env, const std::wstring& to, coop::place_record::How how);
// Writes the row of an install outright: what an older run of another install would have left.
void PutRow(const Env& env, const coop::place_record::Row& row);
coop::place_record::Reading RecordOf(const Env& env);
coop::place_mark::Says MarkOf(const std::wstring& folder);
// Writes `folder`'s mark, the folder made when it is not there.
void SetMark(const std::wstring& folder, coop::place_mark::Says says, const std::wstring& named = {});
// A list with no entry, so that its owner too is refused a read; `shut` false gives the file its folder's again.
bool Shut(const std::wstring& file, bool shut);

}  // namespace coop::data_place::selftest
