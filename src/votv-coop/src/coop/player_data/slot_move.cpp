// coop/player_data/slot_move.cpp -- see coop/player_data/slot_move.h.

#include "coop/player_data/slot_move.h"

#include "coop/atomic_file/atomic_file.h"
#include "ue_wrap/core/log.h"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <algorithm>
#include <cstdint>
#include <cwchar>
#include <fstream>
#include <iterator>
#include <string>
#include <system_error>
#include <vector>

namespace coop::player_data {

namespace {

namespace fs = std::filesystem;

constexpr const wchar_t* kMoved = L".moved";
constexpr const wchar_t* kKept = L".kept-";
constexpr const wchar_t* kMoving = L".moving-";

std::string Shown(const fs::path& p) { return ue_wrap::log::Text(p.wstring()); }

fs::path Suffixed(const fs::path& p, const std::wstring& suffix) { return fs::path(p.native() + suffix); }

// A unit's files are named relative to it; a unit that is one file has one, the empty name.
fs::path At(const fs::path& unit, const fs::path& name) { return name.empty() ? unit : unit / name; }

// False when the unit cannot be listed to its end, or holds anything that is not a file.
bool FileNames(const fs::path& unit, bool folder, std::vector<fs::path>& out) {
    out.clear();
    std::error_code ec;
    const fs::file_type type = fs::status(unit, ec).type();
    if (type == fs::file_type::not_found) return true;
    if (type != (folder ? fs::file_type::directory : fs::file_type::regular)) return false;
    if (!folder) {
        out.emplace_back();
        return true;
    }
    for (fs::directory_iterator it(unit, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code entry;
        if (!it->is_regular_file(entry) || entry) return false;
        out.push_back(it->path().filename());
    }
    std::sort(out.begin(), out.end());
    return !ec;
}

// The whole of `file`. A stream stops at a read error without saying so, so the bytes are counted
// against the size the file system gave.
bool Slurp(const fs::path& file, std::string& bytes) {
    std::error_code ec;
    const std::uintmax_t size = fs::file_size(file, ec);
    std::ifstream in(file, std::ios::binary);
    if (ec || !in) return false;
    bytes.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    return bytes.size() == size;
}

// Both read, and they are the same bytes.
bool SameBytes(const fs::path& a, const fs::path& b) {
    std::string left, right;
    return Slurp(a, left) && Slurp(b, right) && left == right;
}

unsigned long Rename(const MoveSeams& seams, const fs::path& from, const fs::path& to) {
    return seams.rename ? seams.rename(from, to) : RenameThrough(from, to);
}

void Step(const MoveSeams& seams, char done, const fs::path& at) {
    if (seams.after) seams.after(done, at);
}

// Renames `unit` to the first free `<base>.kept-<UTC>` name, `-<n>` appended while one is taken: 0 or the
// Win32 error, `to` the name of the last try.
unsigned long RenameKept(const MoveSeams& seams, const fs::path& unit, const fs::path& base, fs::path& to) {
    SYSTEMTIME t{};
    ::GetSystemTime(&t);
    wchar_t stamp[32];
    std::swprintf(stamp, 32, L"%04u%02u%02uT%02u%02u%02u%03uZ", static_cast<unsigned>(t.wYear),
                  static_cast<unsigned>(t.wMonth), static_cast<unsigned>(t.wDay),
                  static_cast<unsigned>(t.wHour), static_cast<unsigned>(t.wMinute),
                  static_cast<unsigned>(t.wSecond), static_cast<unsigned>(t.wMilliseconds));
    const fs::path stamped = Suffixed(base, std::wstring(kKept) + stamp);
    for (unsigned n = 0; n < 100; ++n) {
        to = n == 0 ? stamped : Suffixed(stamped, L"-" + std::to_wstring(n));
        std::error_code ec;
        if (fs::exists(to, ec)) continue;
        const unsigned long error = Rename(seams, unit, to);
        if (error != ERROR_ALREADY_EXISTS && error != ERROR_FILE_EXISTS) return error;
    }
    return ERROR_ALREADY_EXISTS;
}

// What a move a dead game left half made. A file in it goes only when the source holds the same bytes
// under its name, so nothing that is nowhere else is lost; the folder goes when that empties it.
void ClearLeftovers(const MoveItem& item, const fs::path& oldUnit, const fs::path& newUnit, bool quiet) {
    const std::wstring prefix = newUnit.filename().wstring() + kMoving;
    std::vector<fs::path> left;
    std::error_code ec;
    for (fs::directory_iterator it(newUnit.parent_path(), ec), end; !ec && it != end; it.increment(ec)) {
        const std::wstring name = it->path().filename().wstring();
        if (name.size() > prefix.size() && name.compare(0, prefix.size(), prefix) == 0 &&
            name.find_first_not_of(L"0123456789", prefix.size()) == std::wstring::npos)
            left.push_back(it->path());
    }
    for (const fs::path& leftover : left) {
        if (!quiet) UE_LOGI("player_data: a move left half made is cleared: %s", Shown(leftover).c_str());
        if (item.folderOfSlots) atomic_file::RemoveLeftovers(leftover, L"*");
        std::vector<fs::path> names;
        if (!FileNames(leftover, item.folderOfSlots, names)) continue;
        for (const fs::path& name : names)
            if (SameBytes(At(leftover, name), At(oldUnit, name))) fs::remove(At(leftover, name), ec);
        if (item.folderOfSlots) fs::remove(leftover, ec);  // only an empty one goes
    }
}

// The new place of a unit that holds no content is freed for the move: an empty folder is removed, one
// that holds anything is set aside whole.
bool MakeRoom(const MoveItem& item, const fs::path& newUnit, const MoveSeams& seams, bool quiet) {
    std::error_code ec;
    if (!fs::exists(newUnit, ec)) return !ec;
    if (fs::remove(newUnit, ec)) return true;
    const fs::path aside = PutAside(item, newUnit, newUnit, seams, quiet);
    if (!quiet && !aside.empty()) UE_LOGI("player_data: set aside to make room: %s", Shown(aside).c_str());
    return !aside.empty();
}

// The new place's answer: a marked folder counts as holding a set.
Holds HoldsNew(const fs::path& unit, FileTest isContent) {
    std::error_code ec;
    if (isContent && fs::exists(unit / kSettledMark, ec)) return Holds::Yes;
    return HoldsContent(unit, isContent);
}

// The old unit beside a new one that holds content: the new one wins. An old one that holds nothing the
// new one lacks byte for byte is a moved copy not yet renamed; any other stays for good.
void SetOldAside(const MoveItem& item, const fs::path& oldUnit, const fs::path& newUnit, const MoveSeams& seams,
                 bool quiet) {
    const bool set = HoldsContent(oldUnit, item.isContent) != Holds::No;  // else only files that travel
    std::vector<fs::path> names;
    bool same = FileNames(oldUnit, item.folderOfSlots, names);
    for (const fs::path& name : names) same = same && SameBytes(At(oldUnit, name), At(newUnit, name));
    fs::path aside;
    if (same) {
        const fs::path moved = Suffixed(oldUnit, kMoved);
        if (Rename(seams, oldUnit, moved) == 0) aside = moved;
    }
    if (aside.empty()) aside = PutAside(item, oldUnit, newUnit, seams, quiet);
    if (quiet) return;
    if (aside.empty())
        UE_LOGW("player_data: %s is used; %s could not be renamed and stays, tried again at the next start",
                Shown(newUnit).c_str(), Shown(oldUnit).c_str());
    else if (set)
        UE_LOGW("player_data: two sets of saved data: %s is used, the other one is kept as %s",
                Shown(newUnit).c_str(), Shown(aside).c_str());
    else
        UE_LOGW("player_data: %s is used; what was left beside it, no set, is kept as %s", Shown(newUnit).c_str(),
                Shown(aside).c_str());
}

// The unit's files copied into `<target>.moving-<pid>`, compared with their source, and that renamed
// `target`: null, or why not. The source is left as it is.
const char* CopyInto(const MoveItem& item, const fs::path& unit, const fs::path& target, const MoveSeams& seams) {
    std::vector<fs::path> names;
    if (!FileNames(unit, item.folderOfSlots, names)) return "it cannot be listed, or holds a folder";
    const fs::path moving = Suffixed(target, kMoving + std::to_wstring(::GetCurrentProcessId()));
    std::error_code ec;
    if (item.folderOfSlots && !fs::create_directory(moving, ec)) return "the copy's folder cannot be made";
    for (const fs::path& name : names) {
        std::string bytes;
        if (!Slurp(At(unit, name), bytes)) return "a file cannot be read";
        if (!atomic_file::Write(At(moving, name), bytes, atomic_file::Mode::CreateOnly, atomic_file::Sync::ToDisk).ok())
            return "a copy cannot be written";
    }
    Step(seams, 'a', moving);
    std::vector<fs::path> now, copied;
    if (!FileNames(unit, item.folderOfSlots, now) || !FileNames(moving, item.folderOfSlots, copied) ||
        now != names || copied != names)
        return "the copy does not hold the same files";
    for (const fs::path& name : names)
        if (!SameBytes(At(unit, name), At(moving, name))) return "a copy differs from its source";
    Step(seams, 'b', moving);
    if (Rename(seams, moving, target) != 0) return "the copy cannot be renamed into place";
    Step(seams, 'c', target);
    return nullptr;
}

// Onto another drive.
void CopyAcross(const MoveItem& item, const fs::path& oldUnit, const fs::path& newUnit, const MoveSeams& seams,
                bool quiet) {
    if (const char* why = CopyInto(item, oldUnit, newUnit, seams)) {
        if (!quiet)
            UE_LOGW("player_data: %s is not moved (%s) -- it stays in use for this session",
                    Shown(oldUnit).c_str(), why);
        return;
    }
    const fs::path moved = Suffixed(oldUnit, kMoved);
    if (Rename(seams, oldUnit, moved) != 0) {
        if (!quiet)
            UE_LOGW("player_data: copied to %s, but %s cannot be renamed yet -- tried again at the next start",
                    Shown(newUnit).c_str(), Shown(oldUnit).c_str());
        return;
    }
    Step(seams, 'd', moved);
    if (!quiet) UE_LOGI("player_data: copied to %s; the source waits as %s", Shown(newUnit).c_str(), Shown(moved).c_str());
}

}  // namespace

Holds HoldsContent(const fs::path& unit, FileTest isContent) {
    std::error_code ec;
    const fs::file_type type = fs::status(unit, ec).type();
    if (type == fs::file_type::not_found) return Holds::No;
    if (type != (isContent ? fs::file_type::directory : fs::file_type::regular)) return Holds::Unknown;
    if (!isContent) return Holds::Yes;
    bool everyEntryAnswered = true;
    for (fs::directory_iterator it(unit, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code entry;
        const bool regular = it->is_regular_file(entry);
        if (entry) everyEntryAnswered = false;
        else if (regular && isContent(it->path())) return Holds::Yes;
    }
    return everyEntryAnswered && !ec ? Holds::No : Holds::Unknown;
}

fs::path RootRule(const fs::path& oldSlot, const fs::path& newSlot, FileTest isContent) {
    if (HoldsNew(newSlot, isContent) != Holds::No) return newSlot;
    return HoldsContent(oldSlot, isContent) != Holds::No ? oldSlot : newSlot;
}

bool MarkSettled(const fs::path& newSlot) {
    const atomic_file::Result r = atomic_file::Write(newSlot / kSettledMark, "settled\n",
                                                     atomic_file::Mode::CreateOnly, atomic_file::Sync::ToDisk);
    return r.ok() || atomic_file::TargetExisted(r);
}

fs::path PutAside(const MoveItem& item, const fs::path& unit, const fs::path& newUnit, const MoveSeams& seams,
                  bool quiet) {
    if (!newUnit.empty()) {
        std::error_code ec;
        fs::create_directories(newUnit.parent_path(), ec);
        fs::path to;
        const unsigned long error = RenameKept(seams, unit, newUnit, to);
        if (error == 0) return to;
        if (error == ERROR_NOT_SAME_DEVICE && !CopyInto(item, unit, to, seams)) {
            // The copy stands; the source still has to leave its name.
            fs::path here;
            if (Rename(seams, unit, Suffixed(unit, kMoved)) == 0 || RenameKept(seams, unit, unit, here) == 0) return to;
            return {};
        }
    }
    fs::path here;
    if (RenameKept(seams, unit, unit, here) != 0) return {};
    if (!quiet && unit != newUnit)
        UE_LOGW("player_data: %s is set aside in the mod's folder, where a mod update will remove it",
                Shown(here).c_str());
    return here;
}

unsigned long RenameThrough(const fs::path& from, const fs::path& to) {
    return ::MoveFileExW(from.c_str(), to.c_str(), MOVEFILE_WRITE_THROUGH) ? 0 : ::GetLastError();
}

void MoveUnit(const MoveItem& item, const fs::path& oldUnit, const fs::path& newUnit, const MoveSeams& seams,
              bool quiet) {
    const Holds old = HoldsContent(oldUnit, item.travels ? item.travels : item.isContent);
    if (old == Holds::No) return;
    const Holds there = HoldsNew(newUnit, item.isContent);
    if (old == Holds::Unknown || there == Holds::Unknown) {
        if (!quiet)
            UE_LOGW("player_data: %s is not moved: it or %s cannot be read", Shown(oldUnit).c_str(),
                    Shown(newUnit).c_str());
        return;
    }
    if (there == Holds::Yes) return SetOldAside(item, oldUnit, newUnit, seams, quiet);
    std::error_code ec;
    fs::create_directories(newUnit.parent_path(), ec);
    ClearLeftovers(item, oldUnit, newUnit, quiet);
    if (!MakeRoom(item, newUnit, seams, quiet)) {
        if (!quiet) UE_LOGW("player_data: %s is not moved: %s is in the way", Shown(oldUnit).c_str(), Shown(newUnit).c_str());
        return;
    }
    const unsigned long error = Rename(seams, oldUnit, newUnit);
    if (error == 0) {
        Step(seams, 'c', newUnit);
        if (!quiet) UE_LOGI("player_data: moved to %s", Shown(newUnit).c_str());
        return;
    }
    if (error == ERROR_NOT_SAME_DEVICE) return CopyAcross(item, oldUnit, newUnit, seams, quiet);
    if (!quiet)
        UE_LOGW("player_data: %s is not moved (Win32 %lu) -- it stays in use for this session", Shown(oldUnit).c_str(),
                error);
}

void DropMovedCopy(const MoveItem& item, const fs::path& oldUnit, const fs::path& newUnit, bool quiet) {
    const fs::path moved = Suffixed(oldUnit, kMoved);
    std::vector<fs::path> names, there;
    if (!FileNames(moved, item.folderOfSlots, names) || !FileNames(newUnit, item.folderOfSlots, there)) return;
    std::error_code ec;
    if (!fs::exists(moved, ec)) return;
    std::string bytes;
    for (const fs::path& name : there)
        if (!Slurp(At(newUnit, name), bytes)) return;
    for (const fs::path& name : names) {
        const fs::path now = At(newUnit, name);
        if (!fs::exists(now, ec)) return;
        // Saved again since the move: what stands there has to read, or the copy is the only good one.
        const bool content = !item.isContent || item.isContent(now);
        if (content && item.readsWhole && !SameBytes(At(moved, name), now) && !item.readsWhole(now)) return;
    }
    for (const fs::path& name : names) fs::remove(At(moved, name), ec);
    if (item.folderOfSlots) fs::remove(moved, ec);
    if (!quiet) UE_LOGI("player_data: the moved copy %s is removed, its files stand at the new place", Shown(moved).c_str());
}

}  // namespace coop::player_data
