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
#include "player_profile_record.h"  // co-located: the name of a set's record
#include "player_profile_world.h"  // co-located: the store's world, its set and what it is owed

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <optional>
#include <system_error>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace coop::player_profile_store {
namespace {

namespace fs = std::filesystem;
namespace lineage = coop::world_lineage;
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
    std::optional<std::string> moneyAtGather;  // the host's count as it stood at that gather
    bool                 uncut = false;     // gathered, no save has taken it yet
};
std::unordered_map<std::string, Held> g_held;
// The host's count beside each player's profile (SetMoney), for the loaded world: it outlives a held copy.
std::unordered_map<std::string, std::string> g_money;

std::optional<std::string> MoneyOf(const std::string& guid) {
    const auto it = g_money.find(guid);
    return it == g_money.end() ? std::nullopt : std::optional<std::string>(it->second);
}
std::unordered_set<std::string> g_keepSaid;     // the copy of their old profile failed: said once
bool g_holdRecordBusy = false;   // [dev] a drill's hold on the save's record

// The world kept: what is held belongs to ONE loaded world, and a new serial of the lineage means another world took
// this one's place, as old as its save, so the profiles to go with it are the files', not the ones held before.
world::World g_world;
bool g_liveOurs = false;  // the world seen last is this process's own, not a mirror of another's

// The consumers of a new world (SubscribeWorldChanged); added once at install, game thread.
// Unbounded, as the object index keeps its listeners (Source's entity list, entitylist.h:82): a fixed table refuses its
// next consumer at boot.
std::vector<WorldChangedFn> g_worldSubs;

// The amender (SetAmender), applied at the places bytes leave the store.
AmendFn g_amender = nullptr;

// A copy of `blob` as it leaves the store: amended when an amender is set and the GUID is a player's the store may hold.
void Amended(const std::string& guid, std::vector<uint8_t>& blob) {
    if (!g_amender || guid == kPaidAwardsId || g_world.HeldBack(guid) || !coop::player_handshake::IsValidGuid(guid)) return;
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
    case Why::NotKept:
        return l10n::T("The saved items of %1$s come from an older Multivoid, and the old file could not be copied first. "
                       "They start again, and nothing they carry will be saved in this session. The stored file is "
                       "untouched.");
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
    if (live.serial == g_world.Serial()) return true;
    if (!g_held.empty())
        UE_LOGI("player_profile: another world was loaded -- %zu held profile(s) of the previous one dropped",
                g_held.size());
    g_held.clear();
    g_money.clear();
    g_keepSaid.clear();
    g_world.Enter(live.serial, live.slot);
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

// The folder of one slot's set, empty if a piece is missing.
fs::path SlotDir(const std::wstring& slot) { return sets::Dir(Stored(), slot); }

// What a counted save takes of what was set aside at the gather, as it leaves the store (the host's numbers, the held
// bytes untouched).
std::vector<world::Frozen> TakeCuts() {
    std::vector<world::Frozen> cuts;
    for (auto it = g_held.begin(); it != g_held.end();) {
        Held& h = it->second;
        if (h.uncut) {
            std::vector<uint8_t> cut = std::move(h.atGather);
            Amended(it->first, cut);
            cuts.push_back(world::Frozen{it->first, std::move(cut), h.nickAtGather, std::move(h.moneyAtGather)});
            h.uncut = false;
            h.atGather = {};
        }
        // What is frozen and unchanged since is owed or on disk, and Get gives it back from there, so it need not be held:
        // a host meets new identities for as long as its world lives.
        if (!h.changed) it = g_held.erase(it);
        else ++it;
    }
    return cuts;
}

// Ready on the store's own folders.
bool Ready(bool now) { return g_world.Resolved() || g_world.Ready(StoredBySaves(/*quiet=*/false), now); }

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
    if (g_world.HeldBack(guid)) return PutOutcome::Quarantined;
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

Found Get(const std::string& guid, std::vector<uint8_t>& outBlob, std::optional<std::string>* outMoney) {
    const bool ours = See();
    if (outMoney) outMoney->reset();
    if (g_holdRecordBusy && guid == kPaidAwardsId) return Found::Busy;
    const auto it = g_held.find(guid);
    const std::vector<uint8_t>* const held = it != g_held.end() ? &it->second.blob : nullptr;
    const Found found = g_world.Get(StoredBySaves(/*quiet=*/false), ours, guid, held, outBlob, outMoney);
    if (found == Found::Yes) {
        Amended(guid, outBlob);
        if (outMoney && g_money.count(guid)) *outMoney = MoneyOf(guid);  // this world's own is newer than any stored one
    }
    return found;
}

void SetMoney(const std::string& guid, const std::string& money, const std::string& nickJson) {
    if (!coop::player_handshake::IsValidGuid(guid) || guid == kPaidAwardsId) return;
    const bool ours = See();
    if (g_world.HeldBack(guid)) return;
    g_money[guid] = money;
    auto it = g_held.find(guid);
    if (it == g_held.end()) {
        // Not held, as after a save cut it: made from what is owed or on disk, so the next save writes the new count. With no
        // stored profile at all the next Put makes one, and the count is here for it.
        std::vector<uint8_t> blob;
        if (g_world.Get(StoredBySaves(/*quiet=*/false), ours, guid, nullptr, blob) != Found::Yes) return;
        it = g_held.emplace(guid, Held{}).first;
        it->second.hash = coop::blob_chunks::Fnv64(blob);
        it->second.blob = std::move(blob);
        it->second.nick = nickJson;
    }
    it->second.changed = true;
}

const char* HoldBack(const std::string& guid, Why why) {
    See();
    g_held.erase(guid);
    g_money.erase(guid);
    const auto [held, first] = g_world.HoldBack(guid, why);
    if (first)
        UE_LOGE("player_profile: guid=%s is held back for the rest of this hosted world (%s) -- nothing of this player "
                "is held or written; its files stay as they are", guid.c_str(),
                why == Why::Newer ? "a newer version wrote its profile"
                : why == Why::CannotOpen ? "its stored profile cannot be opened"
                : why == Why::NotKept ? "its old profile could not be copied"
                                         : "its stored profile did not read and could not be moved aside");
    return HeldBackLine(held);
}

const char* Quarantine(const std::string& guid) {
    See();
    if (const auto why = g_world.HeldBack(guid)) return HeldBackLine(*why);
    g_held.erase(guid);
    g_money.erase(guid);
    const fs::path file = g_world.FilePath(Stored(), guid);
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
    // No folder holds this world's set (no save file yet, or another save took its name): no profile file either.
    if (g_world.SetSlot().empty()) return true;
    const fs::path file = g_world.FilePath(Stored(), guid);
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

void SeeWorld() { See(); }

namespace dev {

bool ReadFile(const std::string& id, std::vector<uint8_t>& out, bool* setStands) {
    See();
    const fs::path file = g_world.FilePath(Stored(), id);
    if (setStands) {
        std::error_code ec;
        *setStands = !file.empty() && fs::exists(file.parent_path() / record::kFileName, ec);
    }
    return !file.empty() && files::ReadBlobFile(file, out) == files::Read::Ok;
}

bool DropHeld(const std::string& id) {
    See();
    const auto it = g_held.find(id);
    if (g_world.Owed(id) || (it != g_held.end() && (it->second.changed || it->second.uncut))) return false;
    if (it != g_held.end()) g_held.erase(it);
    return true;
}

void HoldRecordBusy(bool on) { g_holdRecordBusy = on; }

}  // namespace dev

bool SetsForBackup(const std::wstring& slot, std::vector<SetFiles>& out) {
    return sets::ForBackup(Stored(), slot, out);
}

size_t ForgetSlot(const std::wstring& slot) { return g_world.Forget(Stored(), slot); }

void DuplicateSlot(const std::wstring& from, const std::wstring& to) {
    UE_ASSERT_GAME_THREAD("player_profile::DuplicateSlot");
    if (Stored().folder.empty()) return;  // the mod has no folder
    g_world.Duplicate(StoredBySaves(/*quiet=*/false), from, to, g_liveOurs);
}

void Tick() {
    const bool ours = See();
    if (g_world.Due(ours)) g_world.Tick(StoredBySaves(/*quiet=*/false), ours);
}

void Flush() {
    if (g_world.Pending()) g_world.Retry(StoredBySaves(/*quiet=*/true), g_liveOurs);
}

Storage TakeStorageNews() { return g_world.TakeStorageNews(); }

bool HasAdoptionNews() { return g_world.HasAdoptionNews(); }

bool TakeAdoptionNews(std::wstring& from) {
    return g_world.HasAdoptionNews() && g_world.TakeAdoptionNews(Stored(), from);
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
        h.moneyAtGather = MoneyOf(guid);
        h.uncut = true;
        h.changed = false;
    }
}

size_t CutToDisk(const std::wstring& writtenSlot) {
    if (!See()) return 0;
    lineage::NoteWritten(writtenSlot);
    const sets::Slots at = StoredBySaves(/*quiet=*/false);
    if (at.folder.empty()) return 0;  // the mod has no folder: what is held stays held
    return g_world.Cut(at, writtenSlot, TakeCuts());
}

}  // namespace coop::player_profile_store
