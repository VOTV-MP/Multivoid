// coop/player/player_profile_sets.cpp -- see player_profile_sets.h.

#include "player_profile_sets.h"
#include "player_profile_files.h"   // co-located: what a profile file is
#include "player_profile_record.h"  // co-located: what a folder says about itself

#include "coop/atomic_file/atomic_file.h"
#include "ue_wrap/core/log.h"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <algorithm>
#include <chrono>
#include <cwchar>
#include <mutex>
#include <system_error>
#include <vector>

namespace coop::player_profile_store::sets {
namespace {

namespace fs = std::filesystem;
using files::IsKeptOriginal;
using files::IsProfile;
using files::IsSaveRecord;
using files::IsUnreadAside;
using files::Keep;
using files::KeepOriginalIn;
using files::ParseBlobFile;
using files::ProfileFilesIn;
using files::Slurp;
using record::Folder;
using record::IsSet;
using record::Kind;
using record::Look;
using record::Record;

// The slot name is the game's and becomes ONE path component, so a name that could be more than one is refused.
bool OneComponent(const std::wstring& slot) {
    return !slot.empty() && slot != L"." && slot != L".." &&
           slot.find_first_of(L"\\/:*?\"<>|") == std::wstring::npos;
}

// The folders a new save could neither mark nor clear: an older world's files may stand in them, so this process reads
// and writes nothing there.
std::mutex g_leftMutex;
std::vector<std::wstring> g_left;

bool IsLeft(const fs::path& dir) {
    std::lock_guard<std::mutex> hold(g_leftMutex);
    for (const std::wstring& left : g_left)
        if (::_wcsicmp(left.c_str(), dir.c_str()) == 0) return true;
    return false;
}

// Records what a new save's clearing of `dir` came to. True when the folder has just become one left alone.
bool SetLeft(const fs::path& dir, bool stayed) {
    std::lock_guard<std::mutex> hold(g_leftMutex);
    for (auto it = g_left.begin(); it != g_left.end(); ++it) {
        if (::_wcsicmp(it->c_str(), dir.c_str()) != 0) continue;
        if (!stayed) g_left.erase(it);
        return false;
    }
    if (stayed) g_left.push_back(dir.native());
    return stayed;
}

// A folder beside `dir` under a name no folder has: `<dir>.kept-<seconds>`, `-<n>` appended while that name is taken.
fs::path MakeKeptFolder(const fs::path& dir) {
    const std::wstring stamped = dir.native() + L".kept-" + std::to_wstring(
        std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count());
    for (unsigned n = 0; n < 100; ++n) {
        const fs::path to = n == 0 ? fs::path(stamped) : fs::path(stamped + L"-" + std::to_wstring(n));
        std::error_code ec;
        if (fs::create_directory(to, ec)) return to;
        if (ec) break;
    }
    return {};
}

// Whether `file` can be renamed now: nothing holds it against that.
bool Movable(const fs::path& file) {
    const HANDLE h = ::CreateFileW(file.c_str(), DELETE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                                   OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    ::CloseHandle(h);
    return true;
}

// Moves `files` of `dir` into one new kept folder, file by file, trying every one. True when all went. With none that
// can move no folder is made, so a try made again and again leaves no empty ones behind. What moved is always said;
// `quiet` keeps a failure that was already said from being said again.
bool SetAside(const fs::path& dir, const std::vector<fs::path>& files, bool quiet, size_t* moved = nullptr) {
    if (moved) *moved = 0;
    if (files.empty()) return true;
    bool any = false;
    for (const fs::path& file : files) any = any || Movable(file);
    if (!any) {
        if (!quiet)
            UE_LOGW("player_profile: the files of '%s' are held by another program and cannot be moved aside",
                    ue_wrap::log::Text(dir.wstring()).c_str());
        return false;
    }
    const fs::path kept = MakeKeptFolder(dir);
    if (kept.empty()) return false;
    size_t went = 0;
    for (const fs::path& file : files) {
        std::error_code ec;
        fs::rename(file, kept / file.filename(), ec);
        if (!ec) ++went;
        else if (!quiet)
            UE_LOGW("player_profile: '%s' could not be moved aside (%s)", ue_wrap::log::Text(file.wstring()).c_str(),
                    ec.message().c_str());
    }
    if (went)
        UE_LOGI("player_profile: %zu file(s) of '%s' are kept in '%s'", went, ue_wrap::log::Text(dir.wstring()).c_str(),
                ue_wrap::log::Text(kept.wstring()).c_str());
    if (moved) *moved = went;
    return went == files.size();
}

const fs::path* Namesake(const std::vector<fs::path>& set, const fs::path& file) {
    const std::wstring name = file.filename().wstring();
    for (const fs::path& one : set)
        if (::_wcsicmp(one.filename().c_str(), name.c_str()) == 0) return &one;
    return nullptr;
}

bool SameBytes(const fs::path& a, const fs::path& b) {
    std::string left, right;
    return Slurp(a, left) && Slurp(b, right) && left == right;
}

// One file of a set into `toDir`, byte for byte and on disk when this returns true. A kept original and an unread one are
// never written over; an unread one that cannot be copied stays where it is and holds back no set.
bool CopyOne(const Slots& at, const fs::path& file, const fs::path& toDir) {
    const fs::path to = toDir / file.filename();
    std::string bytes, there, why = "could not read";
    if (Slurp(file, bytes)) {
        if (Slurp(to, there) && there == bytes) return true;
        why.clear();
        std::vector<uint8_t> blob;
        if (IsKeptOriginal(file) && ParseBlobFile(file, blob)) {
            const std::wstring name = file.filename().wstring();  // 32 hex digits first (IsKeptOriginal)
            std::string guid;
            for (size_t i = 0; i < 32; ++i) guid.push_back(static_cast<char>(name[i]));
            fs::path kept;
            const Keep done = KeepOriginalIn(toDir, guid, bytes, blob, kept, why);
            // Both names taken there: the save goes on, and the folder it came from still holds this one.
            if (done == Keep::Other && !at.quiet)
                UE_LOGW("player_profile: '%s' stays in its own folder only (%s)", ue_wrap::log::Text(file.wstring()).c_str(),
                        why.c_str());
            if (done != Keep::Failed) why.clear();
        } else {
            const bool keeps = IsKeptOriginal(file) || IsUnreadAside(file);
            const atomic_file::Result r = atomic_file::Write(
                to, bytes, keeps ? atomic_file::Mode::CreateOnly : atomic_file::Mode::Replace, atomic_file::Sync::ToDisk);
            if (!r.ok() && !(keeps && atomic_file::TargetExisted(r))) why = atomic_file::Describe(r);
        }
    }
    if (why.empty()) return true;
    if (!at.quiet)
        UE_LOGW("player_profile: copying '%s' to '%s' failed (%s)", ue_wrap::log::Text(file.wstring()).c_str(),
                ue_wrap::log::Text(toDir.wstring()).c_str(), why.c_str());
    return IsUnreadAside(file);
}

// A save that has no set of its own takes one: of the whole folders of the same main save that hold a profile and whose
// save file stands, the newest that is not newer than this slot's file, else the oldest of the newer ones. With none the
// folder is recorded whole and empty. A listing cut short, or a folder or file that does not answer, is a failure and
// not "none".
Resolved Adopt(const Slots& at, const std::wstring& slot) {
    std::error_code ec;
    fs::file_time_type mine = (fs::file_time_type::max)();
    if (!at.saves.empty()) {
        const fs::path ownSave = at.saves / (slot + L".sav");
        const fs::file_type ownIs = fs::status(ownSave, ec).type();
        if (ownIs == fs::file_type::regular) {
            mine = fs::last_write_time(ownSave, ec);
            if (ec) return Resolved::Failed;
        } else if (ownIs != fs::file_type::not_found) {
            return Resolved::Failed;
        }
    }
    std::wstring older, newer;
    fs::file_time_type olderAt{}, newerAt{};
    const fs::file_type rootIs = fs::status(at.folder, ec).type();
    if (rootIs != fs::file_type::directory && rootIs != fs::file_type::not_found) return Resolved::Failed;
    if (rootIs == fs::file_type::directory) {
        const std::wstring main = MainOf(slot);
        std::error_code walk;
        for (fs::directory_iterator it(at.folder, walk), end; !walk && it != end; it.increment(walk)) {
            std::error_code entry;
            const bool isDir = it->is_directory(entry);
            if (entry) return Resolved::Failed;
            const std::wstring name = it->path().filename().wstring();
            if (!isDir || SameSlot(name, slot) || !SameSlot(MainOf(name), main) || IsLeft(it->path())) continue;
            const Folder folder = Look(it->path(), at.quiet);
            if (folder.kind == Kind::Unanswered) return Resolved::Failed;
            if (!IsSet(folder.kind)) continue;
            std::vector<fs::path> held;
            if (!ProfileFilesIn(it->path(), held)) return Resolved::Failed;
            bool profile = false;
            for (const fs::path& file : held) profile = profile || IsProfile(file);
            if (!profile) continue;
            if (at.saves.empty()) return Resolved::Failed;  // there is a set to take, and no way to ask which
            const fs::path save = at.saves / (name + L".sav");
            const fs::file_type saveIs = fs::status(save, entry).type();
            if (saveIs == fs::file_type::not_found) continue;
            if (saveIs != fs::file_type::regular) return Resolved::Failed;
            const fs::file_time_type time = fs::last_write_time(save, entry);
            if (entry) return Resolved::Failed;
            if (time <= mine) {
                if (older.empty() || time > olderAt) { older = name; olderAt = time; }
            } else if (newer.empty() || time < newerAt) {
                newer = name;
                newerAt = time;
            }
        }
        if (walk) return Resolved::Failed;
    }
    const std::wstring& from = older.empty() ? newer : older;
    if (!Bring(at, from, slot, from.empty() ? How::Follow : How::Adoption, {})) return Resolved::Failed;
    if (!from.empty())
        UE_LOGI("player_profile: the save '%s' had no stored inventories of its own -- they were taken from '%s'",
                ue_wrap::log::Text(slot).c_str(), ue_wrap::log::Text(from).c_str());
    return Resolved::Ready;
}

// Moves every stored file of `dir` aside (profiles, kept originals and unread ones) and records the folder whole and
// empty. True when the folder now stands so.
bool ClearForNewWorld(const Slots& at, const fs::path& dir, size_t* moved) {
    std::vector<fs::path> held;
    const bool listed = ProfileFilesIn(dir, held);  // a listing cut short still names files that are there
    const bool gone = SetAside(dir, held, at.quiet, moved);
    return listed && gone && record::Write(dir, record::NewWhole(), at.quiet);
}

}  // namespace

bool SameSlot(const std::wstring& a, const std::wstring& b) { return ::_wcsicmp(a.c_str(), b.c_str()) == 0; }

std::wstring MainOf(const std::wstring& slot) {
    size_t digits = slot.size();
    while (digits > 0 && slot[digits - 1] >= L'0' && slot[digits - 1] <= L'9') --digits;
    constexpr size_t kMark = 5;  // _SUB_
    if (digits == slot.size() || digits <= kMark || ::_wcsnicmp(slot.c_str() + digits - kMark, L"_SUB_", kMark) != 0)
        return slot;
    return slot.substr(0, digits - kMark);
}

fs::path Dir(const Slots& at, const std::wstring& slot) {
    if (!OneComponent(slot) || at.folder.empty()) return {};
    fs::path dir = at.folder / slot;
    if (IsLeft(dir)) return {};
    return dir;
}

bool LeftAlone(const Slots& at, const std::wstring& slot) {
    return OneComponent(slot) && !at.folder.empty() && IsLeft(at.folder / slot);
}

// A save name's file now holds THIS world, so the folder beside it has to hold this world's set and nothing else. The
// record says `behind` from before the first file is touched until the last one is on disk, so a failure or a kill at any
// point leaves a folder that is read as nobody's set, and the same steps run again.
bool Bring(const Slots& at, const std::wstring& from, const std::wstring& to, How how, const std::string& ownCut) {
    if (SameSlot(from, to)) return true;
    if (!OneComponent(to) || at.folder.empty() || (!from.empty() && !OneComponent(from))) return false;
    const fs::path toDir = at.folder / to;
    if (IsLeft(toDir)) return false;
    const Folder was = Look(toDir, at.quiet);
    if (was.kind == Kind::Unanswered) return false;
    fs::path fromDir;
    Folder source;
    if (!from.empty()) {
        fromDir = at.folder / from;
        if (IsLeft(fromDir)) return false;
        source = Look(fromDir, at.quiet);
        if (source.kind == Kind::Legacy) {
            source.record = record::NewWhole();
            if (!record::Write(fromDir, source.record, at.quiet)) return false;
        } else if (source.kind != Kind::Whole) {
            return false;
        }
    }

    // 1: the folder says where its set comes from.
    std::error_code ec;
    fs::create_directories(toDir, ec);
    if (ec) {
        if (!at.quiet)
            UE_LOGW("player_profile: the profile directory of the slot '%s' could not be made (%s)",
                    ue_wrap::log::Text(to).c_str(), ec.message().c_str());
        return false;
    }
    Record behind;
    behind.state = Kind::Behind;
    behind.from = from;
    behind.cut = source.record.cut;
    behind.adopt = how == How::Adoption;
    if (!record::Write(toDir, behind, at.quiet) || at.stopAfter == 1) return false;

    // 2: both listings, whole or not at all.
    std::vector<fs::path> set, there;
    if ((!from.empty() && !ProfileFilesIn(fromDir, set)) || !ProfileFilesIn(toDir, there)) {
        if (!at.quiet)
            UE_LOGW("player_profile: the profiles under '%s' or '%s' could not be listed",
                    ue_wrap::log::Text(from).c_str(), ue_wrap::log::Text(to).c_str());
        return false;
    }
    if (at.stopAfter == 2) return false;
    // An adoption takes no save record: the other save's may name awards this balance never got.
    if (how == How::Adoption) set.erase(std::remove_if(set.begin(), set.end(), &IsSaveRecord), set.end());

    // 3: every profile and save record there that is not the set's own is moved aside.
    const bool replace = !ownCut.empty() && was.kind == Kind::Whole && was.record.cut == ownCut;
    std::vector<fs::path> others;
    for (const fs::path& file : there) {
        if (!IsProfile(file) && !IsSaveRecord(file)) continue;
        const fs::path* const same = Namesake(set, file);
        if (same && (replace || SameBytes(*same, file))) continue;
        others.push_back(file);
    }
    if (!SetAside(toDir, others, at.quiet) || at.stopAfter == 3) return false;

    // 4: the set's files.
    for (const fs::path& file : set)
        if (!CopyOne(at, file, toDir)) return false;
    if (at.stopAfter == 4) return false;

    // 5: the folder is a set.
    Record whole = record::NewWhole();
    if (how == How::Adoption) whole.adopted = from;
    else if (!source.record.told) whole.adopted = source.record.adopted;  // an adoption not told yet goes with its set
    if (!record::Write(toDir, whole, at.quiet)) return false;
    UE_LOGI("player_profile: the profiles stored under '%s' now stand under '%s' too -- %zu file(s) of the set, %zu "
            "of another state moved aside", ue_wrap::log::Text(from).c_str(), ue_wrap::log::Text(to).c_str(),
            set.size(), others.size());
    return true;
}

Resolved Resolve(const Slots& at, const std::wstring& slot) {
    if (!OneComponent(slot) || at.folder.empty()) return Resolved::NoSet;
    const fs::path dir = at.folder / slot;
    const Folder folder = Look(dir, at.quiet);
    if (folder.kind == Kind::Unanswered) return Resolved::Failed;
    if (folder.kind == Kind::Strangers) {
        const bool cleared = ClearForNewWorld(at, dir, nullptr);
        if (SetLeft(dir, !cleared))
            UE_LOGW("player_profile: '%s' holds the files of another world and they cannot be moved aside -- this run of "
                    "the game reads and writes nothing there", ue_wrap::log::Text(dir.wstring()).c_str());
        return cleared ? Resolved::Ready : Resolved::NoSet;
    }
    if (IsLeft(dir)) return Resolved::NoSet;
    if (IsSet(folder.kind)) return Resolved::Ready;
    if (folder.kind == Kind::Behind) {
        const Record& r = folder.record;
        bool same = r.from.empty();  // an empty set does not move on
        if (!same && OneComponent(r.from) && !IsLeft(at.folder / r.from)) {
            const Folder source = Look(at.folder / r.from, at.quiet);
            if (source.kind == Kind::Unanswered) return Resolved::Failed;
            same = source.kind == Kind::Whole && source.record.cut == r.cut;
        }
        if (same)
            return Bring(at, r.from, slot, r.adopt ? How::Adoption : How::Follow, {}) ? Resolved::Ready
                                                                                        : Resolved::Failed;
    }
    return Adopt(at, slot);
}

bool Duplicate(const Slots& at, const std::wstring& from, const std::wstring& to) {
    return Resolve(at, from) == Resolved::Ready && Bring(at, from, to, How::Follow, /*ownCut=*/{});
}

record::Record LineFor(const Slots& at, const std::wstring& source) {
    Record line;
    line.state = Kind::Behind;
    line.from = source;
    if (!OneComponent(source) || at.folder.empty() || IsLeft(at.folder / source)) return line;
    const Folder own = Look(at.folder / source, at.quiet);
    if (own.kind == Kind::Behind) return own.record;
    if (own.kind == Kind::Whole) {
        line.cut = own.record.cut;
    } else if (own.kind == Kind::Legacy) {  // gets its record first, as a source does (Bring)
        const Record whole = record::NewWhole();
        if (record::Write(at.folder / source, whole, at.quiet)) line.cut = whole.cut;
    }
    return line;
}

bool Mark(const Slots& at, const std::wstring& written, const record::Record& line, const std::wstring& source) {
    if (!OneComponent(written) || at.folder.empty()) return false;
    const fs::path toDir = at.folder / written;
    if (IsLeft(toDir)) return false;
    const Folder there = Look(toDir, at.quiet);
    if (there.kind == Kind::Unanswered) return false;
    Record said = line;
    if (SameSlot(line.from, written)) {
        // The line names the written slot: its folder holds that set only while it is whole under that id.
        if (there.kind == Kind::Whole && there.record.cut == line.cut) return true;
        said.from = source;
        said.cut.clear();
    }
    // A line already there is not traded for one that could not read its source's id.
    if (there.kind == Kind::Behind && SameSlot(there.record.from, said.from) &&
        (said.cut.empty() || there.record.cut == said.cut))
        return true;
    std::error_code ec;
    fs::create_directories(toDir, ec);
    return !ec && record::Write(toDir, said, at.quiet);
}

bool BeginCut(const Slots& at, const std::wstring& slot, bool writesProfiles) {
    const fs::path dir = Dir(at, slot);
    if (dir.empty()) return false;
    const Folder folder = Look(dir, at.quiet);
    if (folder.kind == Kind::Behind || folder.kind == Kind::Strangers || folder.kind == Kind::Unanswered) return false;
    std::error_code ec;
    fs::create_directories(dir, ec);
    if (ec) return false;
    if (!writesProfiles && folder.kind == Kind::Whole) return true;
    Record whole = record::NewWhole();
    if (folder.kind == Kind::Whole) {
        whole.adopted = folder.record.adopted;
        whole.told = folder.record.told;
    }
    return record::Write(dir, whole, at.quiet);
}

std::wstring Untold(const Slots& at, const std::wstring& slot) {
    const Folder folder = Look(Dir(at, slot), at.quiet);
    return folder.kind == Kind::Whole && !folder.record.told ? folder.record.adopted : std::wstring();
}

void Told(const Slots& at, const std::wstring& slot) {
    const fs::path dir = Dir(at, slot);
    Folder folder = Look(dir, at.quiet);
    if (folder.kind != Kind::Whole || folder.record.told || folder.record.adopted.empty()) return;
    folder.record.told = true;  // the id stays: the set is the same
    record::Write(dir, folder.record, at.quiet);
}

size_t Forget(const Slots& at, const std::wstring& slot) {
    if (!OneComponent(slot) || at.folder.empty()) return 0;
    const fs::path dir = at.folder / slot;  // not Dir(): a folder left alone is tried again by the next new save
    std::error_code ec;
    fs::create_directories(dir, ec);
    size_t moved = 0;
    bool cleared = false;
    if (!ec) {
        Record strangers;
        strangers.state = Kind::Strangers;
        record::Write(dir, strangers, at.quiet);  // a kill from here on leaves a folder nobody reads
        cleared = ClearForNewWorld(at, dir, &moved);
    }
    if (moved)
        UE_LOGI("player_profile: the save '%s' is new -- %zu stored file(s) a deleted save of that name had left beside "
                "it moved aside", ue_wrap::log::Text(slot).c_str(), moved);
    if (SetLeft(dir, !cleared))
        UE_LOGW("player_profile: the save '%s' is new, and what an older save of that name left could be neither marked "
                "nor moved aside (%s) -- this run of the game reads and writes no stored inventories under that name",
                ue_wrap::log::Text(slot).c_str(), ue_wrap::log::Text(dir.wstring()).c_str());
    return moved;
}

bool ForBackup(const Slots& at, const std::wstring& slot, std::vector<SetFiles>& out) {
    out.clear();
    std::vector<std::wstring> names{slot};
    if (const std::wstring main = MainOf(slot); !SameSlot(main, slot)) names.push_back(main);
    bool whole = true;
    for (const std::wstring& name : names) {
        const fs::path dir = Dir(at, name);
        std::error_code ec;
        if (dir.empty() || fs::status(dir, ec).type() == fs::file_type::not_found) continue;
        SetFiles set{name, {}};
        whole = files::ProfileFilesIn(dir, set.files) && whole;
        const fs::path noted = dir / record::kFileName;
        if (fs::exists(noted, ec)) set.files.push_back(noted);
        else if (ec) whole = false;
        if (!set.files.empty()) out.push_back(std::move(set));
    }
    return whole;
}

}  // namespace coop::player_profile_store::sets
