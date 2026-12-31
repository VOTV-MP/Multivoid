// coop/mod_data/place_move.h -- the player's files as they lie in one folder, and the file operations a change
// of place is made of. Win32 only: no engine, no state; any thread. The steps of a change are places.h's.
//
// The group, with what its owners make beside them: multivoid.ini (coop/config), content_servers.txt
// (coop/content_policy/server_memory), multivoid-players.txt (coop/moderation/seen_players),
// multivoid-lightning.txt (coop/moderation/lightning_list),
// multivoid_identity* (coop/net/identity_key_file: the key, an account's own key, .foreign-<time> set asides),
// multivoid_servers\** (coop/server_profile and what it holds), coop_players\** (coop/player: .json, .json.bak,
// .v3*.json, .unread-<time>, .kept-<time> folders), skins\*.mvskin (coop/skin_file; never skins\built).
// A temporary (*.tmp) is never of the group, and neither is anything under a moved-<date> folder of its own.

#pragma once

#include "coop/mod_data/place_mark.h"

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace coop::place_move {

struct File {
    std::wstring rel;  // from the folder, `\` between
    uint64_t     bytes = 0;
    bool         key = false;  // a multivoid_identity* file: written under the private list
};

// What JudgeRefused answers for a key file that will not open; the selftest names files as another's.
using AnothersKey = std::function<bool(const std::wstring& path)>;

struct Listing {
    bool                      ok = true;
    std::vector<File>         files;    // of the group, this account's to move
    std::vector<std::wstring> anothers; // key files another account holds: they stay, and are not counted
    std::wstring              failed;   // what stopped the listing: a link, or a file that will not open
    unsigned long             error = 0;
};

// The group in `folder`. It fails on a link or junction inside the group, and on a file that does not open
// unless it is a key file of another account. `user` is this account's SID bytes.
Listing List(const std::wstring& folder, const std::vector<uint8_t>& user, const AnothersKey& anothers);

// The key file of a folder, and this account's own beside it.
inline constexpr const wchar_t* kKeyFile = L"multivoid_identity.key";

struct Look {
    bool              ok = true;
    bool              files = false;  // it holds files of the group
    place_mark::Says  mark = place_mark::Says::Nothing;
    bool              key = false;  // a key this account opens
    uint32_t          count = 0;
    uint64_t          bytes = 0;
};
Look LookAt(const std::wstring& folder, const std::vector<uint8_t>& user, const AnothersKey& anothers);

std::wstring Join(const std::wstring& folder, const std::wstring& rel);
bool ReadWhole(const std::wstring& path, std::string& out, unsigned long& error);
// Makes `folder` and what is missing above it; the made ones are added to `made`, outermost first.
bool MakeFolders(const std::wstring& folder, std::vector<std::wstring>* made);
// A `moved-<yyyymmdd-hhmmss>[-n]` folder of `folder` that does not exist yet.
std::wstring AsideFolder(const std::wstring& folder);
bool IsFolder(const std::wstring& path);
bool DriveThere(const std::wstring& path);  // the root of an `X:\` path answers
bool SameFolder(const std::wstring& a, const std::wstring& b);  // one folder on disk, whatever it is called
// Whether `folder` lies in one of the group's trees of `of`, by their names: a move would take it along.
bool InTrees(const std::wstring& folder, const std::wstring& of);
bool InTreeForms(const std::wstring& at, const std::wstring& base);  // the same over two compare forms, no disk
uint64_t FreeBytes(const std::wstring& folder);                 // 0 when it cannot be asked

}  // namespace coop::place_move
