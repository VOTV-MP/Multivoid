// coop/player/player_profile_store.cpp -- see coop/player/player_profile_store.h.

#include "coop/player/player_profile_store.h"

#include "coop/config/config.h"   // the seams drill's red arm
#include "coop/config/config_registry.h"
#include "coop/mod_data/data_place.h"
#include "coop/mod_data/legacy_note.h"
#include "coop/net/blob_chunks.h"  // Fnv64, the file's integrity hash
#include "coop/save/world_lineage.h"  // the save file the live world stands in
#include "coop/session/player_handshake.h"  // IsValidGuid
#include "coop/text/utf8_codec.h"
#include "l10n/l10n.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/hot_path_guard.h"   // UE_ASSERT_GAME_THREAD
#include "ue_wrap/engine/save_browser.h"   // SaveGamesDir, whose files' times pick a set to take
#include "player_profile_sets.h"  // co-located: a set meeting a save name, on a named folder
#include "player_profile_files.h"  // co-located: what a profile file is
#include "player_profile_record.h"  // co-located: the record's file name
#include "player_profile_owed.h"   // co-located: what a save froze that did not reach its file

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <system_error>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace coop::player_profile_store {
namespace {

namespace fs = std::filesystem;
namespace lineage = coop::world_lineage;
using Clock = std::chrono::steady_clock;
using files::FileText;
using files::Keep;
using files::KeepOriginalIn;
using files::Slurp;

// The newest profile per GUID this host session has been handed, and the copy of it taken the last
// time the world was gathered, which is the one a save writes.
struct Held {
    std::vector<uint8_t> blob;
    std::string          nick;
    uint64_t             hash = 0;
    bool                 changed = false;   // since the last gather
    std::vector<uint8_t> atGather;          // valid while `uncut`
    std::string          nickAtGather;
    bool                 uncut = false;     // gathered, no save has taken it yet
};
std::unordered_map<std::string, Held> g_held;
std::unordered_map<std::string, Why> g_quarantined;  // held back (HoldBack): never written over
std::unordered_set<std::string> g_keepSaid;     // the copy of their old profile failed: said once

// What the store knows of the world it keeps. What is held belongs to ONE loaded world: a new serial of the lineage means
// another world took this one's place, and that world is as old as its save, so the profiles to go with it are the
// files', not the ones held from the world before.
struct World {
    uint32_t serial = 0;       // the lineage's serial of this world
    std::wstring loaded;       // the slot it was loaded from, "" for a world with no file yet
    std::wstring last;         // the slot it was loaded from, then the one it was last written to
    std::wstring setSlot;      // where its whole set stands: the loaded slot, then each save's that the set reached
    bool resolved = false;     // the loaded slot's set has been made sure of; nothing is read or written before
    bool tried = false;
    bool followOwed = false;   // the set did not reach the file last written
    bool followHasSet = false; // and there are stored profiles that did not go with it
    Clock::time_point nextTry{};
    std::vector<std::wstring> mine;  // the folders this world brought or cut: their namesakes are its own to replace
    std::wstring news;               // the save the set was taken from, not yet told to the host
};
World g_world;
bool g_liveOurs = false;  // the world seen last is this process's own, not a mirror of another's

// What a counted save froze that has not reached its file: it outlives its world, being that file's.
owed::Book g_owed;
Clock::time_point g_nextOwedTry{};

// Storing as the host is told of it: a run of failures, whether it lost anything, and the line not yet taken.
bool g_failing = false;
bool g_lost = false;
Storage g_storage = Storage::Quiet;

// A try that failed is made again after this long.
constexpr auto kRetryAfter = std::chrono::seconds(2);

// The consumers of a new world (SubscribeWorldChanged); added once at install, game thread.
// Unbounded, as the object index keeps its listeners (Source's entity list, entitylist.h:82): a fixed table refuses its
// next consumer at boot.
std::vector<WorldChangedFn> g_worldSubs;

// The amender (SetAmender), applied at the places bytes leave the store.
AmendFn g_amender = nullptr;

// A copy of `blob` as it leaves the store: amended when an amender is set and the GUID is one the store may hold.
void Amended(const std::string& guid, std::vector<uint8_t>& blob) {
    if (!g_amender || g_quarantined.count(guid) || !coop::player_handshake::IsValidGuid(guid)) return;
    g_amender(guid, blob);
}

// What the host is told of a player held back; %1$s is the player's name.
const char* HeldBackLine(Why why) {
    switch (why) {
    case Why::CannotOpen:
        return l10n::T("The saved items of %1$s could not be opened. They start again, and nothing they carry will be "
                       "saved in this session. The stored file is untouched.");
    case Why::Newer:
        return l10n::T("The saved items of %1$s were written by a newer Multivoid. They start again, and nothing they "
                       "carry will be saved in this session. Update Multivoid to get the items back.");
    case Why::NotSetAside: break;
    }
    return l10n::T("The saved items of %1$s could not be read, and the old file could not be set aside. They start "
                   "again, and nothing they carry will be saved in this session.");
}

// Whether the live world is one the store keeps sets for (not a mirror of another's). The first call that sees a new
// world drops what was held of the one before and announces it.
bool See() {
    UE_ASSERT_GAME_THREAD("player_profile::See");
    const lineage::State& live = lineage::Observe();
    g_liveOurs = live.ours;
    if (!live.ours) return false;
    if (live.serial == g_world.serial) return true;
    if (!g_held.empty())
        UE_LOGI("player_profile: another world was loaded -- %zu held profile(s) of the previous one dropped",
                g_held.size());
    g_held.clear();
    g_quarantined.clear();
    g_keepSaid.clear();
    // That world's set is left to its records: this run did not store it.
    if (g_world.followOwed && g_world.followHasSet) g_lost = true;
    g_world = World{};
    g_world.serial = live.serial;
    g_world.loaded = live.slot;
    g_world.last = live.slot;
    if (!live.slot.empty()) g_owed.Adopt(live.slot, live.serial);  // what is owed to the loaded file is this world's
    // The seams drill's red arm (never set): the new world is not announced.
    static const bool redSkips = coop::config::ResolveEnum(coop::config_registry::rows::seams_red) == "world";
    if (redSkips) return true;
    for (size_t i = 0; i < g_worldSubs.size(); ++i) g_worldSubs[i](live.serial);
    return true;
}

constexpr const wchar_t* kFolder = L"coop_players";

// The stored sets: a folder of slots in the personal folder, none while there is no folder.
sets::Slots Stored(bool quiet = false) {
    const std::wstring& base = coop::data_place::PersonalDir();
    sets::Slots at;
    at.quiet = quiet;
    if (!base.empty()) at.folder = fs::path(base) / kFolder;
    return at;
}

// The same with the game's save folder, by whose files' times a set to take is picked.
sets::Slots StoredBySaves(bool quiet) {
    sets::Slots at = Stored(quiet);
    if (!at.folder.empty()) at.saves = fs::path(ue_wrap::save_browser::SaveGamesDir());
    return at;
}

bool IsMine(const std::wstring& slot) {
    for (const std::wstring& one : g_world.mine)
        if (sets::SameSlot(one, slot)) return true;
    return false;
}

void AddMine(const std::wstring& slot) {
    if (!IsMine(slot)) g_world.mine.push_back(slot);
}

// The name's folder is no longer this world's own: its namesakes are moved aside, not replaced, from here on.
void DropMine(const std::wstring& slot) {
    for (auto it = g_world.mine.begin(); it != g_world.mine.end();) {
        if (sets::SameSlot(*it, slot)) it = g_world.mine.erase(it);
        else ++it;
    }
}

// Whether the loaded slot's set is made sure of (sets::Resolve), tried the first time it is asked for and then when the
// retry is due, or at once when `now`. False: nothing is read or written for this world yet.
bool Ready(bool now) {
    if (g_world.resolved) return true;
    const Clock::time_point t = Clock::now();
    if (!now && g_world.tried && t < g_world.nextTry) return false;
    const bool again = g_world.tried;
    g_world.tried = true;
    g_world.nextTry = t + kRetryAfter;
    if (!g_world.loaded.empty()) {
        const sets::Resolved done = sets::Resolve(StoredBySaves(again), g_world.loaded);
        if (done == sets::Resolved::Failed) {
            if (!again)
                UE_LOGW("player_profile: the stored inventories of the save '%s' are not reachable yet -- nothing is "
                        "read or written for it, tried again", ue_wrap::log::Text(g_world.loaded).c_str());
            return false;
        }
        if (done == sets::Resolved::Ready) {
            g_world.setSlot = g_world.loaded;
            AddMine(g_world.loaded);
            g_world.news = sets::Untold(Stored(), g_world.loaded);
        }
    }
    g_world.resolved = true;
    return true;
}

// The folder of one slot's set, empty if a piece is missing.
fs::path SlotDir(const std::wstring& slot) { return sets::Dir(Stored(), slot); }

// <the slot's folder>/<guid>.json, empty if any piece is missing.
fs::path PlayerFilePath(const std::string& guid) {
    // Defence in depth (the wire boundary already validates): only a GUID of exactly 32 hex characters becomes a path
    // component; for any other the path is empty and every write a no-op.
    if (!coop::player_handshake::IsValidGuid(guid)) return {};
    if (!g_world.resolved) return {};
    const fs::path dir = SlotDir(g_world.setSlot);
    if (dir.empty()) return {};
    return dir / (std::wstring(guid.begin(), guid.end()) + L".json");
}

files::Read ReadFile(const std::string& guid, std::vector<uint8_t>& outBlob) {
    const fs::path file = PlayerFilePath(guid);
    fs::path from;
    const files::Read read = files::ReadProfile(file, outBlob, &from);
    if (read == files::Read::Ok && from != file)
        UE_LOGW("player_profile: recovered guid=%s inventory from .bak (the primary is bad or gone)", guid.c_str());
    return read;
}

// The set goes where the world was saved (sets::Bring), and stands there from then on. Two names: `written` is the file
// last written, setSlot moves to it only when the whole set is there.
bool Follow(const std::wstring& written, bool quiet) {
    if (!sets::SameSlot(written, g_world.setSlot)) {
        if (!sets::Bring(Stored(quiet), g_world.setSlot, written, sets::How::Follow, IsMine(written))) {
            g_world.followOwed = true;
            return false;
        }
        g_world.setSlot = written;
        AddMine(written);
    }
    g_world.followOwed = false;
    return true;
}

// Whether the folder of `slot` holds a profile.
bool HoldsProfiles(const std::wstring& slot) {
    const fs::path dir = SlotDir(slot);
    if (dir.empty()) return false;
    std::vector<fs::path> found;
    files::ProfileFilesIn(dir, found);  // a listing cut short still names files that are there
    for (const fs::path& file : found)
        if (files::IsProfile(file)) return true;
    return false;
}

// What the host has to be told of storing, after a save or a try: once when a run of failures begins, once when nothing is
// owed any more and all of it was written.
void Settle() {
    const bool owing = !g_owed.Empty() || (g_world.followOwed && g_world.followHasSet);
    if (owing && !g_failing) {
        g_failing = true;
        g_storage = Storage::NotStored;
    } else if (!owing && g_failing) {
        g_failing = false;
        g_storage = g_lost ? Storage::Quiet : Storage::Stored;
        g_lost = false;
    }
}

// One try at what did not reach a saved file: the live world's follow, then what is owed.
void RetryOwed() {
    g_nextOwedTry = Clock::now() + kRetryAfter;
    if (g_liveOurs && g_world.followOwed && g_world.resolved) Follow(g_world.last, /*quiet=*/true);
    if (!g_owed.Empty()) {
        owed::Now now;
        if (g_liveOurs) {
            now.live = g_world.last;
            now.ready = g_world.resolved && !g_world.followOwed;
        }
        if (g_owed.Retry(StoredBySaves(/*quiet=*/true), now).ended) g_lost = true;
    }
    Settle();
}

// What a counted save owes the written name: the bytes set aside at the gather, as they leave the store (the host's
// numbers, the held bytes untouched).
void Freeze(const std::wstring& previous, const std::wstring& written) {
    const uint32_t serial = g_world.serial;
    if (const size_t ended = g_owed.Claim(written, serial)) {
        g_lost = true;
        UE_LOGW("player_profile: the save '%s' is written by another world -- %zu profile(s) an earlier one owed it are "
                "given up", ue_wrap::log::Text(written).c_str(), ended);
    }
    for (auto it = g_held.begin(); it != g_held.end();) {
        Held& h = it->second;
        if (h.uncut) {
            std::vector<uint8_t> cut = std::move(h.atGather);
            Amended(it->first, cut);
            g_owed.Freeze(written, serial, it->first, std::move(cut), h.nickAtGather);
            h.uncut = false;
            h.atGather = {};
        }
        // What is frozen and unchanged since is owed or on disk, and Get gives it back from there, so it need not be held:
        // a host meets new identities for as long as its world lives.
        if (!h.changed) it = g_held.erase(it);
        else ++it;
    }
    if (!previous.empty()) g_owed.Carry(previous, written, serial);
}

}  // namespace

// Encoding is the codec's job; escaping is this site's, because the container is JSON. Raw UTF-8
// is valid inside a JSON string, only the two structural metacharacters have to go, and they
// cannot appear inside a multi-byte sequence (continuation bytes are all above 0x7F), so dropping
// them cannot corrupt one.
std::string NickForJson(const std::wstring& nick) {
    std::string s = coop::text::CapUtf8Bytes(coop::text::ToUtf8(nick), coop::text::kNickMaxBytes);
    s.erase(std::remove_if(s.begin(), s.end(),
                           [](char c) { return c == '"' || c == '\\'; }),
            s.end());
    return s;
}

bool SubscribeWorldChanged(WorldChangedFn fn) {
    UE_ASSERT_GAME_THREAD("player_profile::SubscribeWorldChanged");
    if (!fn) return false;
    for (size_t i = 0; i < g_worldSubs.size(); ++i)
        if (g_worldSubs[i] == fn) return true;
    g_worldSubs.push_back(fn);
    return true;
}

PutOutcome Put(const std::string& guid, std::vector<uint8_t> blob, const std::string& nickJson) {
    if (!coop::player_handshake::IsValidGuid(guid)) return PutOutcome::InvalidGuid;
    See();
    if (g_quarantined.count(guid)) return PutOutcome::Quarantined;
    const uint64_t hash = coop::blob_chunks::Fnv64(blob);
    Held& h = g_held[guid];
    if (h.hash == hash && h.blob == blob) return PutOutcome::Same;
    h.blob = std::move(blob);
    h.nick = nickJson;
    h.hash = hash;
    h.changed = true;
    return PutOutcome::Stored;
}

bool SetAmender(AmendFn fn) {
    UE_ASSERT_GAME_THREAD("player_profile::SetAmender");
    if (!fn) return false;
    if (g_amender && g_amender != fn) {
        UE_LOGW("player_profile: the store already has an amender -- a second one is refused");
        return false;
    }
    g_amender = fn;
    return true;
}

Found Get(const std::string& guid, std::vector<uint8_t>& outBlob) {
    const bool ours = See();
    if (g_quarantined.count(guid)) return Found::HeldBack;
    const auto it = g_held.find(guid);
    if (it != g_held.end()) {
        outBlob = it->second.blob;
        Amended(guid, outBlob);
        return Found::Yes;
    }
    if (!ours) return Found::Absent;  // a mirror of another's world has no set here
    if (const std::vector<uint8_t>* const owedBytes = g_owed.Find(g_world.last, guid)) {  // newer than its file
        outBlob = *owedBytes;
        Amended(guid, outBlob);
        return Found::Yes;
    }
    if (!Ready(false)) return Found::Busy;
    switch (ReadFile(guid, outBlob)) {
    case files::Read::Ok: Amended(guid, outBlob); return Found::Yes;
    case files::Read::CannotOpen: return Found::Busy;
    case files::Read::Bad: return Found::Unreadable;
    case files::Read::Absent: break;
    }
    return Found::Absent;
}

const char* HoldBack(const std::string& guid, Why why) {
    See();
    g_held.erase(guid);
    const auto [held, first] = g_quarantined.emplace(guid, why);
    if (first)
        UE_LOGE("player_profile: guid=%s is held back for the rest of this hosted world (%s) -- nothing of this player "
                "is held or written; its files stay as they are", guid.c_str(),
                why == Why::Newer ? "a newer version wrote its profile"
                : why == Why::CannotOpen ? "its stored profile cannot be opened"
                                         : "its stored profile did not read and could not be moved aside");
    return HeldBackLine(held->second);
}

const char* Quarantine(const std::string& guid) {
    See();
    if (const auto held = g_quarantined.find(guid); held != g_quarantined.end()) return HeldBackLine(held->second);
    g_held.erase(guid);
    const fs::path file = PlayerFilePath(guid);
    if (!file.empty()) {
        // The name no longer ends in .json or .bak, so the set's copies and removals leave the files alone.
        const std::wstring aside = L".unread-" + std::to_wstring(
            std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count());
        // Both or neither: a .bak left alone under its name would be read as the profile at a later world load.
        const fs::path bak = fs::path(file).concat(L".bak");
        std::error_code ec;
        fs::rename(file, fs::path(file).concat(aside), ec);
        const bool primaryRenamed = !ec;
        bool moved = primaryRenamed || ec == std::errc::no_such_file_or_directory;
        if (moved) {
            fs::rename(bak, fs::path(bak).concat(aside), ec);
            moved = !ec || ec == std::errc::no_such_file_or_directory;
            if (!moved && primaryRenamed) {
                fs::rename(fs::path(file).concat(aside), file, ec);
                if (ec)
                    UE_LOGE("player_profile: '%s' could not take its name back (%s)",
                            ue_wrap::log::Text(file.wstring()).c_str(), ec.message().c_str());
            }
        }
        if (moved) {
            UE_LOGE("player_profile: the stored profile of guid=%s did NOT read -- its files are kept beside the "
                    "set as '*%s' for recovery, and this player starts a new profile", guid.c_str(),
                    ue_wrap::log::Text(aside).c_str());
            return l10n::T("The saved items of %1$s could not be read, so they start again. The old file is kept in "
                           "the Multivoid folder.");
        }
    }
    return HoldBack(guid, Why::NotSetAside);
}

bool KeepOriginal(const std::string& guid) {
    if (See() && !Ready(false)) return false;  // nothing may replace a profile that cannot be kept yet
    if (g_world.setSlot.empty()) return true;  // a world with no file (a New Game not saved yet) has no profile file
    const fs::path file = PlayerFilePath(guid);
    std::vector<uint8_t> blob;
    std::string text, why = "no profile file that reads";
    const auto held = g_held.find(guid);
    if (held != g_held.end()) {
        blob = held->second.blob;
        text = FileText(blob, held->second.nick);
    } else {
        // The file that reads, as it stands (files::ReadProfile).
        fs::path source;
        if (files::ReadProfile(file, blob, &source) == files::Read::Ok && !Slurp(source, text)) text.clear();
    }
    if (!file.empty() && !text.empty()) {
        fs::path kept;
        std::error_code ec;
        fs::create_directories(file.parent_path(), ec);
        const Keep done = KeepOriginalIn(file.parent_path(), guid, text, blob, kept, why);
        if (done == Keep::Written || done == Keep::Already) {
            UE_LOGI("player_profile: the old profile of guid=%s is kept as '%s'%s", guid.c_str(),
                    ue_wrap::log::Text(kept.wstring()).c_str(), done == Keep::Written ? "" : " (it was already there)");
            return true;
        }
    }
    if (g_keepSaid.insert(guid).second)
        UE_LOGW("player_profile: the old profile of guid=%s could NOT be kept (%s) -- it is not replaced, tried again",
                guid.c_str(), why.c_str());
    return false;
}

void NoteLegacyFolder() {
    coop::legacy_note::Once(coop::legacy_note::LegacyFile::CoopPlayers, L"coop_players");
}

std::wstring ProfileDirOf(const std::wstring& slot) { return SlotDir(slot).wstring(); }

bool SetsForBackup(const std::wstring& slot, std::vector<SetFiles>& out) {
    out.clear();
    std::vector<std::wstring> names{slot};
    if (const std::wstring main = sets::MainOf(slot); !sets::SameSlot(main, slot)) names.push_back(main);
    bool whole = true;
    for (const std::wstring& name : names) {
        const fs::path dir = SlotDir(name);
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

size_t ForgetSlot(const std::wstring& slot) {
    if (const size_t ended = g_owed.Forget(slot)) {
        g_lost = true;
        UE_LOGW("player_profile: the save '%s' is new -- %zu profile(s) a deleted save of the name was owed are given up",
                ue_wrap::log::Text(slot).c_str(), ended);
    }
    const size_t moved = sets::Forget(Stored(), slot);
    DropMine(slot);
    return moved;
}

void DuplicateSlot(const std::wstring& from, const std::wstring& to) {
    UE_ASSERT_GAME_THREAD("player_profile::DuplicateSlot");
    if (Stored().folder.empty()) return;  // the mod has no folder
    DropMine(to);
    if (!sets::Duplicate(StoredBySaves(/*quiet=*/false), from, to))
        UE_LOGW("player_profile: the stored inventories of the save '%s' did not go beside its copy '%s'",
                ue_wrap::log::Text(from).c_str(), ue_wrap::log::Text(to).c_str());
}

void Tick() {
    if (See() && !g_world.resolved) Ready(false);
    if (g_owed.Empty() && !g_world.followOwed) {
        if (g_failing) Settle();  // what was owed ended without a try: a new save took its name, or its world is gone
        return;
    }
    if (Clock::now() >= g_nextOwedTry) RetryOwed();
}

void Flush() {
    if (!g_owed.Empty() || g_world.followOwed) RetryOwed();
}

Storage TakeStorageNews() {
    const Storage news = g_storage;
    g_storage = Storage::Quiet;
    return news;
}

bool HasAdoptionNews() { return !g_world.news.empty(); }

bool TakeAdoptionNews(std::wstring& from) {
    if (g_world.news.empty()) return false;
    from = std::move(g_world.news);
    g_world.news.clear();
    sets::Told(Stored(), g_world.setSlot);
    sets::Told(Stored(), g_world.loaded);
    return true;
}

bool AnythingPending() {
    See();
    for (const auto& [guid, h] : g_held)
        if (h.changed || h.uncut) return true;
    return false;
}

void MarkWorldGathered() {
    See();
    for (auto& [guid, h] : g_held) {
        if (!h.changed) continue;
        h.atGather = h.blob;
        h.nickAtGather = h.nick;
        h.uncut = true;
        h.changed = false;
    }
}

size_t CutToDisk(const std::wstring& writtenSlot) {
    if (!See()) return 0;
    const bool ready = Ready(true);  // before the name moves: the set to make sure of is the loaded slot's
    const std::wstring previous = g_world.last;
    lineage::NoteWritten(writtenSlot);
    g_world.last = writtenSlot;
    if (Stored().folder.empty()) return 0;  // the mod has no folder: what is held stays held
    Freeze(previous, writtenSlot);
    size_t written = 0;
    if (!ready) {
        sets::MarkBehind(Stored(), g_world.loaded, writtenSlot);
        g_world.followOwed = true;  // the set goes there once it is resolved
        g_world.followHasSet = HoldsProfiles(g_world.loaded);
        g_nextOwedTry = Clock::now() + kRetryAfter;
    } else if (!Follow(writtenSlot, /*quiet=*/false)) {
        g_world.followHasSet = HoldsProfiles(g_world.setSlot);
        g_nextOwedTry = Clock::now() + kRetryAfter;
    } else {
        // The folder's record stands beside every counted save, one with nothing to cut among them; profiles go under a
        // new id, so no state of the folder passes for the one before.
        const bool due = g_owed.Owes(writtenSlot);
        if (due) written = g_owed.Drain(Stored(), writtenSlot);
        const bool recorded = due ? !g_owed.Owes(writtenSlot) : sets::BeginCut(Stored(), g_world.setSlot, false);
        if (recorded || written) AddMine(g_world.setSlot);
        if (!recorded) {
            g_nextOwedTry = Clock::now() + kRetryAfter;
            if (!SlotDir(g_world.setSlot).empty())
                UE_LOGW("player_profile: the profile directory of '%s' could not be written whole%s",
                        ue_wrap::log::Text(g_world.setSlot).c_str(), due ? " -- what is owed there is tried again" : "");
        }
    }
    Settle();
    return written;
}

}  // namespace coop::player_profile_store
