// coop/player/player_profile_sets.cpp -- see player_profile_sets.h.

#include "player_profile_sets.h"
#include "player_profile_files.h"  // co-located: what a profile file is

#include "coop/atomic_file/atomic_file.h"
#include "coop/save/slot_lock.h"
#include "ue_wrap/core/log.h"

#include <chrono>
#include <cwchar>
#include <mutex>
#include <system_error>
#include <unordered_set>
#include <vector>

namespace coop::player_profile_store::sets {
namespace {

namespace fs = std::filesystem;
using files::IsKeptOriginal;
using files::IsUnreadAside;
using files::Keep;
using files::KeepOriginalIn;
using files::ParseBlobFile;
using files::ProfileFilesIn;
using files::Slurp;

// The slot name is the game's and becomes ONE path component, so a name that could be more than one is refused.
bool OneComponent(const std::wstring& slot) {
    return !slot.empty() && slot != L"." && slot != L".." &&
           slot.find_first_of(L"\\/:*?\"<>|") == std::wstring::npos;
}

// Takes `dir` out from under its name and deletes nothing: renamed `<dir>.kept-<seconds>`, `-<n>` appended
// while that name is taken. The new name, empty when the folder stays.
fs::path PutAside(const fs::path& dir) {
    const std::wstring stamped = dir.native() + L".kept-" + std::to_wstring(
        std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count());
    for (unsigned n = 0; n < 100; ++n) {
        const fs::path to = n == 0 ? fs::path(stamped) : fs::path(stamped + L"-" + std::to_wstring(n));
        std::error_code ec;
        if (fs::exists(to, ec)) continue;
        fs::rename(dir, to, ec);
        return ec ? fs::path() : to;
    }
    return {};
}

// The folders a new save could neither empty nor set aside: an older world's files may stand in them, so this
// process reads and writes nothing there.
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

}  // namespace

fs::path Dir(const Slots& at, const std::wstring& slot) {
    if (!OneComponent(slot) || at.folder.empty()) return {};
    fs::path dir = at.folder / slot;
    if (IsLeft(dir)) return {};
    return dir;
}

bool LeftAlone(const Slots& at, const std::wstring& slot) {
    return OneComponent(slot) && !at.folder.empty() && IsLeft(at.folder / slot);
}

// A save of this world written under another name than the set's: a quicksave names a new <main>_SUB_<n>
// file, and a plain save made after loading a subsave names the main slot (saveSlot_C::saveToSlot). That
// file now holds THIS world, so the folder beside it has to hold this world's set and nothing else: what
// stood there belonged to the world the file held before, and a player of that world would come back
// carrying items this one still has on the floor. The set is copied byte for byte -- a file that does not
// read stays as it is there too.
//
// Nothing is removed before every copy has landed, and nothing on an answer that is not an answer: a
// folder that cannot be asked about is not an absent one, and a listing cut short is not the set. With no
// slot known for this world (a process never told which file it came from) the lineage is unknown, so the
// folder beside the written file is taken as it stands.
bool Follow(const Slots& at, const std::wstring& setSlot, const std::wstring& written) {
    if (written == setSlot) return true;
    if (LeftAlone(at, written)) return false;  // said once, by the new save that could not clear it
    const fs::path to = Dir(at, written);
    std::error_code ec;
    if (!to.empty()) fs::create_directories(to, ec);
    if (to.empty() || ec) {
        if (!at.quiet)
            UE_LOGW("player_profile: the profile directory of the slot '%s' could not be made (%s) -- "
                    "nothing cut, everything stays for the next save", ue_wrap::log::Text(written).c_str(),
                    to.empty() ? "not a name for one directory, or no data folder" : ec.message().c_str());
        return false;
    }
    if (setSlot.empty()) {
        if (!at.quiet)
            UE_LOGI("player_profile: the world was saved to '%s' and no slot was known for it -- its "
                    "profiles stand there from now on, the directory taken as it is",
                    ue_wrap::log::Text(written).c_str());
        return true;
    }
    const fs::path from = Dir(at, setSlot);
    const fs::file_type fromIs = from.empty() ? fs::file_type::not_found : fs::status(from, ec).type();
    if (fromIs != fs::file_type::directory && fromIs != fs::file_type::not_found) {
        if (!at.quiet)
            UE_LOGE("player_profile: '%s' could not be asked about (%s) -- nothing cut, everything "
                    "stays for the next save", ue_wrap::log::Text(from.wstring()).c_str(), ec.message().c_str());
        return false;
    }
    const bool haveFrom = fromIs == fs::file_type::directory;
    if (haveFrom && fs::equivalent(from, to, ec)) return true;  // one directory under two spellings
    std::vector<fs::path> set, there;
    if ((haveFrom && !ProfileFilesIn(from, set)) || !ProfileFilesIn(to, there)) {
        if (!at.quiet)
            UE_LOGE("player_profile: the profiles under '%s' or '%s' could not be listed -- nothing "
                    "cut, everything stays for the next save", ue_wrap::log::Text(setSlot).c_str(),
                    ue_wrap::log::Text(written).c_str());
        return false;
    }
    // Names compared the way the file system compares them: one file under two spellings of its
    // hex would otherwise be copied and then removed as a stranger.
    auto folded = [](const fs::path& file) {
        std::wstring name = file.filename().wstring();
        for (wchar_t& c : name)
            if (c >= L'A' && c <= L'Z') c = static_cast<wchar_t>(c - L'A' + L'a');
        return name;
    };
    std::unordered_set<std::wstring> names;
    for (const fs::path& file : set) {
        // Cached: the old slot keeps the intact set, so a power cut just after the copy can cost
        // the new slot's copy and never the old one. A kept original is never written over.
        std::string bytes;
        std::string why = "could not read";
        if (Slurp(file, bytes)) {
            why.clear();
            std::vector<uint8_t> blob;
            if (IsKeptOriginal(file) && ParseBlobFile(file, blob)) {
                const std::wstring name = file.filename().wstring();  // 32 hex digits first (IsKeptOriginal)
                std::string guid;
                for (size_t i = 0; i < 32; ++i) guid.push_back(static_cast<char>(name[i]));
                fs::path kept;
                const Keep done = KeepOriginalIn(to, guid, bytes, blob, kept, why);
                // Both names taken there: the save goes on, and the slot it came from still holds this one.
                if (done == Keep::Other && !at.quiet)
                    UE_LOGW("player_profile: '%s' stays beside the slot '%s' only (%s)",
                            ue_wrap::log::Text(file.wstring()).c_str(), ue_wrap::log::Text(setSlot).c_str(), why.c_str());
                if (done != Keep::Failed) why.clear();
            } else {
                // A kept original that does not read, or an unread one: copied where nothing stands.
                const bool keeps = IsKeptOriginal(file) || IsUnreadAside(file);
                const atomic_file::Result r = atomic_file::Write(
                    to / file.filename(), bytes, keeps ? atomic_file::Mode::CreateOnly : atomic_file::Mode::Replace,
                    atomic_file::Sync::Cached);
                if (!r.ok() && !(keeps && atomic_file::TargetExisted(r))) why = atomic_file::Describe(r);
            }
        }
        // An unread one that cannot be copied stays where it is: it holds back no set.
        if (!why.empty() && IsUnreadAside(file)) {
            if (!at.quiet)
                UE_LOGW("player_profile: '%s' stays beside the slot '%s' only (%s)",
                        ue_wrap::log::Text(file.wstring()).c_str(), ue_wrap::log::Text(setSlot).c_str(), why.c_str());
            why.clear();
        }
        if (!why.empty()) {
            if (!at.quiet)
                UE_LOGE("player_profile: copying '%s' beside the slot '%s' failed (%s) -- nothing "
                        "removed there, nothing cut, everything stays for the next save",
                        ue_wrap::log::Text(file.wstring()).c_str(), ue_wrap::log::Text(written).c_str(), why.c_str());
            return false;
        }
        names.insert(folded(file));
    }
    size_t removed = 0;
    for (const fs::path& stale : there)
        if (!names.count(folded(stale)) && !IsKeptOriginal(stale) && !IsUnreadAside(stale) && fs::remove(stale, ec))
            ++removed;
    if (!at.quiet)
        UE_LOGI("player_profile: the world was saved to '%s', its profiles stood under '%s' -- %zu "
                "file(s) of the set copied beside the new file, %zu left by the world that slot held "
                "before removed", ue_wrap::log::Text(written).c_str(), ue_wrap::log::Text(setSlot).c_str(),
                set.size(), removed);
    return true;
}

size_t Forget(const Slots& at, const std::wstring& slot) {
    if (!OneComponent(slot) || at.folder.empty()) return 0;
    const fs::path dir = at.folder / slot;  // not Dir(): a folder left alone is tried again by the next new save
    coop::slot_lock::SlotLock lock;
    std::error_code ec;
    size_t removed = 0;
    bool stayed = false;
    if (!lock.Acquire(at.lockScope, slot, 0)) {
        // Another game hosts this save: nothing is deleted, the folder leaves the name instead.
        if (fs::status(dir, ec).type() != fs::file_type::not_found) {
            const fs::path kept = PutAside(dir);
            stayed = kept.empty();
            if (!stayed && !at.quiet)
                UE_LOGI("player_profile: the save '%s' is new and its files are held elsewhere -- %s is kept as %s",
                        ue_wrap::log::Text(slot).c_str(), ue_wrap::log::Text(dir.wstring()).c_str(),
                        ue_wrap::log::Text(kept.wstring()).c_str());
        }
    } else {
        // A listing cut short still names files that are there, and every one of them is a stranger
        // to a save that was just created: what it did list goes, but for an unread one, left for its rescue.
        std::vector<fs::path> files;
        const fs::file_type is = fs::status(dir, ec).type();
        if (is == fs::file_type::directory) stayed = !ProfileFilesIn(dir, files);
        else stayed = is != fs::file_type::not_found;
        for (const fs::path& file : files) {
            if (IsUnreadAside(file)) continue;
            if (fs::remove(file, ec)) ++removed;
            else if (ec) stayed = true;
        }
        if (removed && !at.quiet)
            UE_LOGI("player_profile: the save '%s' is new -- %zu profile file(s) a deleted save of that "
                    "name had left beside it removed", ue_wrap::log::Text(slot).c_str(), removed);
    }
    if (SetLeft(dir, stayed) && !at.quiet)
        UE_LOGW("player_profile: the save '%s' is new, and what an older save of that name left could be neither "
                "removed nor set aside (%s) -- this run of the game reads and writes no stored inventories under "
                "that name", ue_wrap::log::Text(slot).c_str(), ue_wrap::log::Text(dir.wstring()).c_str());
    return removed;
}

}  // namespace coop::player_profile_store::sets
