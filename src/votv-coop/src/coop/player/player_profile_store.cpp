// coop/player/player_profile_store.cpp -- see coop/player/player_profile_store.h.

#include "coop/player/player_profile_store.h"

#include "coop/atomic_file/atomic_file.h"
#include "coop/config/config.h"   // the seams drill's red arm
#include "coop/config/config_registry.h"
#include "coop/mod_data/legacy_note.h"
#include "coop/net/blob_chunks.h"  // Fnv64, the file's integrity hash
#include "coop/player_data/player_data_dir.h"
#include "coop/player_data/slot_lock.h"
#include "coop/player_data/slot_pass.h"  // SlotsSettled
#include "coop/save/save_transfer.h"  // HostSlot, the world the profiles belong to
#include "coop/session/player_handshake.h"  // IsValidGuid
#include "coop/text/utf8_codec.h"
#include "l10n/l10n.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/hot_path_guard.h"   // UE_ASSERT_GAME_THREAD
#include "ue_wrap/core/paths.h"
#include "player_profile_sets.h"  // co-located: Follow and Forget on named places

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cwctype>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string_view>
#include <system_error>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace coop::player_profile_store {
namespace {

namespace fs = std::filesystem;

// The newest profile per GUID this host session has been handed, and the copy of it taken the last
// time the world was gathered, which is the one a save writes.
struct Held {
    std::vector<uint8_t> blob;
    std::string          nick;
    uint64_t             hash = 0;
    bool                 changed = false;   // since the last gather
    std::vector<uint8_t> atGather;          // valid while `uncut`
    std::string          nickAtGather;
    bool                 uncut = false;     // gathered, not yet on disk
};
std::unordered_map<std::string, Held> g_held;
std::unordered_set<std::string> g_quarantined;  // stored profile unreadable and not movable: never written over
std::unordered_set<std::string> g_keepSaid;     // the copy of their old profile failed: said once

// The slot whose directory holds this world's profile set on disk: the slot the world was loaded
// from, then whichever slot a save of it was last written to. Empty while the world has no file.
std::wstring g_setSlot;

// What is held belongs to ONE loaded world. A process names the slot once per world it loads
// (save_transfer::SetHostSlot), so a new serial means another world took this one's place -- and
// that world is as old as its save, so the profiles to go with it are the files', not the ones
// held from the world before.
uint32_t g_heldForSerial = 0;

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

void DropHeldOfAnotherWorld() {
    const uint32_t serial = coop::save_transfer::HostSlotSerial();
    if (serial == g_heldForSerial) return;
    UE_ASSERT_GAME_THREAD("player_profile::DropHeldOfAnotherWorld");
    if (!g_held.empty())
        UE_LOGI("player_profile: another world was loaded to host -- %zu held profile(s) of the "
                "previous one dropped", g_held.size());
    g_held.clear();
    g_quarantined.clear();
    g_keepSaid.clear();
    g_setSlot = coop::save_transfer::HostSlot();
    g_heldForSerial = serial;
    // The seams drill's red arm (never set): the new world is not announced.
    static const bool redSkips = coop::config::ResolveEnum(coop::config_registry::rows::seams_red) == "world";
    if (redSkips) return;
    for (size_t i = 0; i < g_worldSubs.size(); ++i) g_worldSubs[i](serial);
}

constexpr const wchar_t* kFolder = L"coop_players";

// The slot name is the game's and becomes ONE path component, so a name that could be more than one is refused.
bool OneComponent(const std::wstring& slot) {
    return !slot.empty() && slot != L"." && slot != L".." &&
           slot.find_first_of(L"\\/:*?\"<>|") == std::wstring::npos;
}

// The folder of slots in the player data folder, empty while that folder cannot be used.
fs::path NewPlace() {
    std::wstring root;
    return coop::player_data::Root(root) == coop::player_data::State::Ready ? fs::path(root) / kFolder : fs::path();
}

// The one an older build wrote in the mod's folder, empty with no such folder. A second player of this PC has one place.
fs::path OldPlace() {
    if (coop::player_data::OwnOnly()) return NewPlace();
    const std::wstring base = ue_wrap::paths::ModDataDir();
    return base.empty() ? fs::path() : fs::path(base) / kFolder;
}

// The folder of one slot's set, by the root rule (coop/player_data/slot_move.h); empty if a piece is missing.
fs::path SlotDir(const std::wstring& slot) { return sets::Dir({MoveRow()}, slot); }

// <the slot's folder>/<guid>.json, empty if any piece is missing.
fs::path PlayerFilePath(const std::string& guid) {
    // Defence in depth (the wire boundary already validates): only a GUID of exactly 32 hex characters becomes a path
    // component; for any other the path is empty and every write a no-op.
    if (!coop::player_handshake::IsValidGuid(guid)) return {};
    const fs::path dir = SlotDir(g_setSlot);
    if (dir.empty()) return {};
    return dir / (std::wstring(guid.begin(), guid.end()) + L".json");
}

// The names of a kept original: <guid>.v3.json, and for a later, different profile <guid>.v3-<8 hex>.json.
constexpr std::wstring_view kKeptSuffix = L".v3.json";
constexpr std::wstring_view kKeptHashMark = L".v3-";

// Whether `name` is <32 hex> followed by `suffix`.
bool IsGuidNamed(const std::wstring& name, std::wstring_view suffix) {
    if (name.size() != 32 + suffix.size() || std::wstring_view(name).substr(32) != suffix) return false;
    std::string guid;
    for (size_t i = 0; i < 32; ++i) {
        if (name[i] > 0x7F) return false;
        guid.push_back(static_cast<char>(name[i]));
    }
    return coop::player_handshake::IsValidGuid(guid);
}

// A profile of an older version kept beside its conversion (KeepOriginal). Never read as anyone's profile.
bool IsKeptOriginal(const fs::path& file) {
    const std::wstring name = file.filename().wstring();
    if (IsGuidNamed(name, kKeptSuffix)) return true;
    constexpr size_t kHashAt = 32 + kKeptHashMark.size(), kExtAt = kHashAt + 8;
    if (name.size() != kExtAt + 5 || name.compare(32, kKeptHashMark.size(), kKeptHashMark) != 0 ||
        name.compare(kExtAt, 5, L".json") != 0)
        return false;
    for (size_t i = kHashAt; i < kExtAt; ++i)
        if (!std::iswxdigit(name[i])) return false;
    return IsGuidNamed(name.substr(0, 32), L"");
}

// Is this one of the set's files: <32 hex>.json, the .bak of one, or a kept original?
bool IsSetFile(const fs::path& file) {
    std::wstring name = file.filename().wstring();
    if (name.size() > 4 && name.compare(name.size() - 4, 4, L".bak") == 0) name.resize(name.size() - 4);
    return IsGuidNamed(name, L".json") || IsKeptOriginal(file);
}

// A profile that did not read, set aside for a person to rescue: <32 hex>.json or its .bak, then
// .unread-<digits>. It goes where the set goes, is never counted as one, written over or removed.
bool IsUnreadAside(const fs::path& file) {
    constexpr std::wstring_view kMark = L".unread-";
    const std::wstring name = file.filename().wstring();
    const size_t at = name.find(kMark);
    if (at == std::wstring::npos) return false;
    const std::wstring_view digits = std::wstring_view(name).substr(at + kMark.size());
    if (digits.empty() || digits.find_first_not_of(L"0123456789") != std::wstring_view::npos) return false;
    const std::wstring base = name.substr(0, at);
    return IsGuidNamed(base, L".json") || IsGuidNamed(base, L".json.bak");
}

// The files that go with a set: its own, and the unreadable ones set aside.
bool Travels(const fs::path& file) { return IsSetFile(file) || IsUnreadAside(file); }

// The whole of `file`. A stream iterator stops at the first read error without setting badbit, so the bytes are checked
// against the size the file system gave before the read.
bool Slurp(const fs::path& file, std::string& bytes) {
    std::error_code sizeEc;
    const std::uintmax_t size = fs::file_size(file, sizeEc);
    std::ifstream in(file, std::ios::binary);
    if (!in || sizeEc) return false;
    bytes.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    return bytes.size() == size;
}

// The files in `dir` that go with a set. False when the directory could not be read to its end: a listing
// cut short is not the set, and a caller that removes what is "not in the set" must not act on one.
bool ProfileFilesIn(const fs::path& dir, std::vector<fs::path>& out) {
    out.clear();
    bool everyEntryAnswered = true;
    std::error_code ec;
    for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
        // Its own error code: the step to the next entry writes `ec` again, and a failure left in
        // it would be gone by the time the loop is over.
        std::error_code entryEc;
        const bool regular = it->is_regular_file(entryEc);
        if (entryEc) { everyEntryAnswered = false; continue; }
        if (regular && Travels(it->path())) out.push_back(it->path());
    }
    return everyEntryAnswered && !ec;
}

std::string Hex(const std::vector<uint8_t>& b) {
    static const char k[] = "0123456789abcdef";
    std::string s;
    s.reserve(b.size() * 2);
    for (uint8_t c : b) { s.push_back(k[c >> 4]); s.push_back(k[c & 0xF]); }
    return s;
}

// Decode a hex string of either case to bytes. False on an odd length or a non-hex digit.
bool UnHex(const std::string& s, std::vector<uint8_t>& out) {
    if (s.size() & 1) return false;
    auto nib = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    };
    out.clear();
    out.reserve(s.size() / 2);
    for (size_t i = 0; i < s.size(); i += 2) {
        const int hi = nib(s[i]), lo = nib(s[i + 1]);
        if (hi < 0 || lo < 0) return false;
        out.push_back(static_cast<uint8_t>((hi << 4) | lo));
    }
    return true;
}

// Extract the value of a string field from our flat JSON (no nesting or escapes are used).
bool JsonStr(const std::string& doc, const char* key, std::string& out) {
    std::string needle = std::string("\"") + key + "\":\"";
    const size_t k = doc.find(needle);
    if (k == std::string::npos) return false;
    const size_t v = k + needle.size();
    const size_t e = doc.find('"', v);
    if (e == std::string::npos) return false;
    out = doc.substr(v, e - v);
    return true;
}

// Parse one stored file into `outBlob`. Defensive against a hand edit: requires the magic, a
// parseable hex blob and a matching FNV. False on any failure (the caller tries the .bak); never
// throws, never returns unverified bytes.
bool ParseBlobFile(const fs::path& file, std::vector<uint8_t>& outBlob) {
    std::error_code ec;
    if (file.empty() || !fs::exists(file, ec)) return false;
    std::ifstream f(file, std::ios::binary);
    if (!f) return false;
    std::string doc((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    std::string magic;
    if (!JsonStr(doc, "magic", magic) || magic != "VCPI") {
        UE_LOGW("player_profile: '%ls' missing/bad magic -- treating as corrupt", file.c_str());
        return false;
    }
    std::string blobHex, fnvHex;
    if (!JsonStr(doc, "blob", blobHex) || !JsonStr(doc, "fnv", fnvHex)) return false;
    std::vector<uint8_t> blob;
    if (!UnHex(blobHex, blob)) {
        UE_LOGW("player_profile: '%ls' blob hex unparseable -- corrupt", file.c_str());
        return false;
    }
    char want[17] = {};
    std::snprintf(want, sizeof(want), "%016llx",
                  static_cast<unsigned long long>(coop::blob_chunks::Fnv64(blob)));
    if (fnvHex != want) {
        UE_LOGW("player_profile: '%ls' FNV mismatch (have %s, stored %s) -- corrupt/tampered",
                file.c_str(), want, fnvHex.c_str());
        return false;
    }
    outBlob = std::move(blob);
    return true;
}

// A profile file reads: its magic, its hex and its hash.
bool ReadsAsProfile(const fs::path& file) {
    std::vector<uint8_t> blob;
    return ParseBlobFile(file, blob);
}

bool ReadFile(const std::string& guid, std::vector<uint8_t>& outBlob) {
    const fs::path file = PlayerFilePath(guid);
    if (file.empty()) return false;
    if (ParseBlobFile(file, outBlob)) return true;
    const fs::path bak = fs::path(file).concat(L".bak");
    if (ParseBlobFile(bak, outBlob)) {
        UE_LOGW("player_profile: recovered guid=%s inventory from .bak (primary corrupt)",
                guid.c_str());
        return true;
    }
    return false;
}

// The text of a profile file holding `blob`.
std::string FileText(const std::vector<uint8_t>& blob, const std::string& nickJson) {
    const uint64_t fnv = coop::blob_chunks::Fnv64(blob);
    const long long epoch = std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
    char fnvhex[17] = {};
    std::snprintf(fnvhex, sizeof(fnvhex), "%016llx", static_cast<unsigned long long>(fnv));
    std::string json = "{\"magic\":\"VCPI\",\"ver\":1,\"fnv\":\"";
    json += fnvhex;
    json += "\",\"nick\":\"";
    json += nickJson;
    json += "\",\"lastSeen\":";
    json += std::to_string(epoch);
    json += ",\"blob\":\"";
    json += Hex(blob);
    json += "\"}\n";
    return json;
}

bool WriteFile(const std::string& guid, const std::vector<uint8_t>& blob, const std::string& nickJson) {
    const fs::path file = PlayerFilePath(guid);
    if (file.empty()) return false;
    std::error_code ec;
    // Keep the last good file as .bak before overwriting: a primary that does not read (this profile came from the .bak)
    // must not take the good copy's place.
    if (std::vector<uint8_t> good; ParseBlobFile(file, good))
        fs::copy_file(file, fs::path(file).concat(L".bak"), fs::copy_options::overwrite_existing, ec);
    const std::string json = FileText(blob, nickJson);
    const atomic_file::Result r =
        atomic_file::Write(file, json, atomic_file::Mode::Replace, atomic_file::Sync::ToDisk);
    if (!r.ok()) {
        UE_LOGE("player_profile: write of '%ls' failed (%s)", file.c_str(),
                atomic_file::Describe(r).c_str());
        return false;
    }
    return true;
}

enum class Keep { Written, Already, Other, Failed };

// Writes `text`, a profile file holding `blob`, as `kept`, never over a file that is there. Already: the file there holds
// that blob. Other: it holds another, or does not read. Failed: the write failed. `why` says the last two.
Keep KeepAs(const fs::path& kept, const std::string& text, const std::vector<uint8_t>& blob, std::string& why) {
    const atomic_file::Result r =
        atomic_file::Write(kept, text, atomic_file::Mode::CreateOnly, atomic_file::Sync::ToDisk);
    if (r.ok()) return Keep::Written;
    if (!atomic_file::TargetExisted(r)) {
        why = atomic_file::Describe(r);
        return Keep::Failed;
    }
    std::vector<uint8_t> there;
    if (ParseBlobFile(kept, there) && there == blob) return Keep::Already;
    why = "its name holds another profile, or a file that does not read";
    return Keep::Other;
}

// Keeps the older profile `blob` (`text` is its whole file) of `guid` in `dir` for good: as <guid>.v3.json, or beside a
// different one there as <guid>.v3-<hash>.json. `kept` is the name it stands under, or was refused under.
Keep KeepOriginalIn(const fs::path& dir, const std::string& guid, const std::string& text, const std::vector<uint8_t>& blob,
                    fs::path& kept, std::string& why) {
    const std::wstring stem(guid.begin(), guid.end());
    kept = dir / (stem + std::wstring(kKeptSuffix));
    const Keep done = KeepAs(kept, text, blob, why);
    if (done != Keep::Other) return done;
    char hex[9] = {};
    std::snprintf(hex, sizeof(hex), "%08x", static_cast<unsigned>(coop::blob_chunks::Fnv64(blob) >> 32));
    kept = dir / (stem + std::wstring(kKeptHashMark) + std::wstring(hex, hex + 8) + L".json");
    return KeepAs(kept, text, blob, why);
}

// The set goes where the world was saved (sets::Follow), and stands there from then on.
bool FollowWrittenSlot(const std::wstring& written) {
    if (!sets::Follow({MoveRow()}, g_setSlot, written)) return false;
    g_setSlot = written;
    return true;
}

}  // namespace

namespace sets {

fs::path Dir(const Places& at, const std::wstring& slot) {
    const fs::path& old = at.row.oldPlace;
    if (!OneComponent(slot) || old.empty()) return {};
    return at.row.newPlace.empty()
               ? old / slot
               : coop::player_data::RootRule(old / slot, at.row.newPlace / slot, at.row.isContent);
}

// A save of this world written under another name than the set's: a quicksave names a new <main>_SUB_<n>
// file, and a plain save made after loading a subsave names the main slot (saveSlot_C::saveToSlot). That
// file now holds THIS world, so the folder beside it has to hold this world's set and nothing else: what
// stood there belonged to the world the file held before, and a player of that world would come back
// carrying items this one still has on the floor. The set is copied byte for byte -- a file that does not
// read stays as it is there too -- and into the player data folder: the game gives a deleted subsave's
// name out again, and a set left under it in the mod's folder would be taken for this world's.
//
// Nothing is removed before every copy has landed, and nothing on an answer that is not an answer: a
// folder that cannot be asked about is not an absent one, and a listing cut short is not the set. With no
// slot known for this world (a process never told which file it came from) the lineage is unknown, so the
// folder the root rule names is taken as it stands.
bool Follow(const Places& at, const std::wstring& setSlot, const std::wstring& written) {
    if (written == setSlot) return true;
    fs::path to = Dir(at, written);
    const bool inNew = !setSlot.empty() && !to.empty() && !at.row.newPlace.empty();
    if (inNew) to = at.row.newPlace / written;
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
    // What the mod's folder holds under the name belonged to another world. Where the two places are one
    // there is no such thing.
    const fs::path older = at.row.oldPlace / written;
    bool haveOlder = false;
    if (inNew) {
        std::error_code asked;
        const bool there = fs::status(older, asked).type() != fs::file_type::not_found;
        haveOlder = there && !fs::equivalent(at.row.oldPlace, at.row.newPlace, asked);
    }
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
    if (haveOlder) {
        const fs::path kept = coop::player_data::PutAside(at.row, older, to, at.seams, at.quiet);
        if (kept.empty()) {
            // The set stands in the player data folder all the same. With nothing in it, the root rule
            // would answer the mod's folder again, so the name is marked.
            const bool held = std::any_of(set.begin(), set.end(), IsSetFile) || coop::player_data::MarkSettled(to);
            if (!at.quiet)
                UE_LOGW("player_profile: what the mod's folder holds under '%s' could not be set aside -- %s",
                        ue_wrap::log::Text(written).c_str(),
                        held ? "it is left there and not read" : "and the name could not be marked against it");
        } else if (!at.quiet) {
            UE_LOGI("player_profile: what the mod's folder held under '%s' is kept as %s",
                    ue_wrap::log::Text(written).c_str(), ue_wrap::log::Text(kept.wstring()).c_str());
        }
    }
    if (!at.quiet)
        UE_LOGI("player_profile: the world was saved to '%s', its profiles stood under '%s' -- %zu "
                "file(s) of the set copied beside the new file, %zu left by the world that slot held "
                "before removed", ue_wrap::log::Text(written).c_str(), ue_wrap::log::Text(setSlot).c_str(),
                set.size(), removed);
    return true;
}

size_t Forget(const Places& at, const std::wstring& slot, uint32_t waitMs) {
    if (!OneComponent(slot)) return 0;
    const fs::path old = at.row.oldPlace.empty() ? fs::path() : at.row.oldPlace / slot;
    const fs::path there = at.row.newPlace.empty() ? fs::path() : at.row.newPlace / slot;
    coop::player_data::SlotLock lock;
    std::error_code ec;
    if (!lock.Acquire(at.lockScope, slot, waitMs)) {
        // Another game hosts this save: nothing is deleted, the folders leave the name instead.
        std::string left;
        bool oldStuck = false, newStuck = false;
        for (const fs::path* dir : {&there, &old}) {
            if (dir->empty() || fs::status(*dir, ec).type() == fs::file_type::not_found) continue;
            const fs::path kept = coop::player_data::PutAside(at.row, *dir, there, at.seams, at.quiet);
            if (kept.empty()) {
                left += (left.empty() ? "" : ", ") + ue_wrap::log::Text(dir->wstring());
                (dir == &there ? newStuck : oldStuck) = true;
            } else if (!at.quiet) {
                UE_LOGI("player_profile: the save '%s' is new and its files are held elsewhere -- %s is kept as %s",
                        ue_wrap::log::Text(slot).c_str(), ue_wrap::log::Text(dir->wstring()).c_str(),
                        ue_wrap::log::Text(kept.wstring()).c_str());
            }
        }
        const char* read = "";
        if (oldStuck && !newStuck && !there.empty()) {
            // With nothing of this name in the player data folder the root rule would answer the mod's folder,
            // and the new save would read the old set: the name is marked, as a set following a save marks it.
            fs::create_directories(there, ec);
            read = coop::player_data::MarkSettled(there) ? " -- it is left there and not read"
                                                         : " -- and the name could not be marked against it";
        }
        if (!left.empty() && !at.quiet)
            UE_LOGW("player_profile: the save '%s' is new, and what an older save of that name left could not "
                    "be set aside: %s%s", ue_wrap::log::Text(slot).c_str(), left.c_str(), read);
        return 0;
    }
    size_t removed = 0;
    // The name is cleared at both places a set may stand.
    for (const fs::path& dir : {old, there}) {
        // A listing cut short still names files that are there, and every one of them is a stranger
        // to a save that was just created: what it did list goes, but for an unread one, left for its rescue.
        std::vector<fs::path> files;
        if (!dir.empty() && fs::is_directory(dir, ec)) ProfileFilesIn(dir, files);
        for (const fs::path& file : files)
            if (!IsUnreadAside(file) && fs::remove(file, ec)) ++removed;
    }
    // A mark goes with the folder it stands in.
    if (!there.empty() && fs::remove(there / coop::player_data::kSettledMark, ec)) fs::remove(there, ec);
    if (removed && !at.quiet)
        UE_LOGI("player_profile: the save '%s' is new -- %zu profile file(s) a deleted save of that "
                "name had left beside it removed", ue_wrap::log::Text(slot).c_str(), removed);
    return removed;
}

}  // namespace sets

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
    DropHeldOfAnotherWorld();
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
    DropHeldOfAnotherWorld();
    const auto it = g_held.find(guid);
    if (it != g_held.end()) {
        outBlob = it->second.blob;
        Amended(guid, outBlob);
        return Found::Yes;
    }
    if (ReadFile(guid, outBlob)) {
        Amended(guid, outBlob);
        return Found::Yes;
    }
    const fs::path file = PlayerFilePath(guid);
    std::error_code ec;
    const bool onDisk = !file.empty() &&
                        (fs::exists(file, ec) || fs::exists(fs::path(file).concat(L".bak"), ec));
    return onDisk ? Found::Unreadable : Found::Absent;
}

const char* Quarantine(const std::string& guid) {
    DropHeldOfAnotherWorld();
    g_held.erase(guid);
    const fs::path file = PlayerFilePath(guid);
    if (!file.empty() && !g_quarantined.count(guid)) {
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
            const fs::path slot = file.parent_path(), place = NewPlace();
            if (place.empty() || slot.parent_path() != place)
                return l10n::T("The saved items of %1$s could not be read, so they start again. The old file is kept in "
                               "the Multivoid folder.");
            // With its last set file set aside the root rule would answer the mod's folder: another world's set.
            if (!coop::player_data::MarkSettled(slot))
                UE_LOGW("player_profile: '%s' could not be marked as in use", ue_wrap::log::Text(slot.wstring()).c_str());
            return l10n::T("The saved items of %1$s could not be read, so they start again. The old file is kept in "
                           "SaveGames\\multivoid.");
        }
    }
    if (g_quarantined.insert(guid).second)
        UE_LOGE("player_profile: the stored profile of guid=%s did NOT read and could not be moved aside -- "
                "nothing of this player is held or written for the rest of this hosted world; its files stay "
                "for recovery", guid.c_str());
    return l10n::T("The saved items of %1$s could not be read, and the old file could not be set aside. They start "
                   "again, and nothing they carry will be saved in this session.");
}

bool KeepOriginal(const std::string& guid) {
    DropHeldOfAnotherWorld();
    if (g_setSlot.empty()) return true;  // a world with no file (a New Game not saved yet) has no profile file
    const fs::path file = PlayerFilePath(guid);
    std::vector<uint8_t> blob;
    std::string text, why = "no profile file that reads";
    const auto held = g_held.find(guid);
    if (held != g_held.end()) {
        blob = held->second.blob;
        text = FileText(blob, held->second.nick);
    } else {
        // The file that reads, as it stands: the primary, else its .bak.
        fs::path source = file;
        if (!ParseBlobFile(source, blob) && !ParseBlobFile(source.concat(L".bak"), blob)) source.clear();
        if (!source.empty() && !Slurp(source, text)) text.clear();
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

coop::player_data::MoveItem MoveRow() {
    return {kFolder, OldPlace(), NewPlace(), true, &IsSetFile, &ReadsAsProfile, &Travels};
}

size_t ForgetSlot(const std::wstring& slot) {
    // While the pass runs it may be moving this slot: its turn is waited for, so no file arrives behind the
    // removal. After it, one try: a lock held then is a hosting game's, and this may be the game thread.
    return sets::Forget({MoveRow()}, slot, coop::player_data::SlotsSettled() ? 0 : 5000);
}

bool AnythingPending() {
    DropHeldOfAnotherWorld();
    for (const auto& [guid, h] : g_held)
        if (h.changed || h.uncut) return true;
    return false;
}

void MarkWorldGathered() {
    DropHeldOfAnotherWorld();
    for (auto& [guid, h] : g_held) {
        if (!h.changed) continue;
        h.atGather = h.blob;
        h.nickAtGather = h.nick;
        h.uncut = true;
        h.changed = false;
    }
}

size_t CutToDisk(const std::wstring& writtenSlot) {
    DropHeldOfAnotherWorld();
    if (!FollowWrittenSlot(writtenSlot)) return 0;
    size_t written = 0;
    bool dirReady = false;
    for (auto it = g_held.begin(); it != g_held.end();) {
        Held& h = it->second;
        if (h.uncut) {
            if (!dirReady) {  // one directory for every profile of this world
                const fs::path dir = SlotDir(g_setSlot);
                std::error_code ec;
                if (!dir.empty()) fs::create_directories(dir, ec);
                if (dir.empty() || ec) {
                    UE_LOGW("player_profile: the profile directory could not be made (%s) -- "
                            "nothing cut, everything stays for the next save",
                            dir.empty() ? "no data folder" : ec.message().c_str());
                    return 0;
                }
                dirReady = true;
            }
            std::vector<uint8_t> cut = h.atGather;   // the copy that leaves: the host's numbers, the held bytes untouched
            Amended(it->first, cut);
            if (WriteFile(it->first, cut, h.nickAtGather)) {
                h.uncut = false;
                h.atGather = {};
                ++written;
            }  // else: stays for the next cut
        }
        // What is on disk and unchanged since is the file's to give back (Get reads it), so it
        // need not be held: a host meets new identities for as long as its world lives.
        if (!h.uncut && !h.changed) it = g_held.erase(it);
        else ++it;
    }
    return written;
}

}  // namespace coop::player_profile_store
