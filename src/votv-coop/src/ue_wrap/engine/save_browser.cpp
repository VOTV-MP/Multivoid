// ue_wrap/engine/save_browser.cpp -- see ue_wrap/engine/save_browser.h.

#include "ue_wrap/engine/save_browser.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/engine/engine.h"        // GetSavePrefix / DeriveModeFromSlot
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/engine/gvas_meta.h"     // worker-thread .sav metadata reads (no LoadGameFromSlot)
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/world/game_mode.h"
#include "ue_wrap/world/game_rules.h"

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cwctype>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace ue_wrap::save_browser {
namespace {

namespace R = reflection;
namespace GT = game_thread;
namespace P = profile;

std::wstring FStrToW(const R::FString& s) {
    // FString::Num counts the null terminator.
    if (s.Data && s.Num > 1) return std::wstring(s.Data, s.Data + (s.Num - 1));
    return std::wstring();
}

// Build an FString that ALIASES `buf` (no copy) to pass into a UFunction. `buf` must
// outlive the call. UE reads it (const FString&) and does not take ownership.
R::FString MakeFStr(std::wstring& buf) {
    R::FString fs{};
    fs.Data = buf.data();
    fs.Num  = static_cast<int32_t>(buf.size()) + 1;  // counts the null
    fs.Max  = fs.Num;
    return fs;
}

// ---- GameplayStatics save UFunctions (CreateSaveGameObject / SaveGameToSlot /
//      LoadGameFromSlot / DoesSaveGameExist), resolved once on the CDO. ----------
void* g_gsCdo        = nullptr;
void* g_createFn     = nullptr;
void* g_saveToSlotFn = nullptr;
void* g_loadSlotFn   = nullptr;
void* g_doesExistFn  = nullptr;

bool ResolveGs() {
    if (!g_gsCdo) g_gsCdo = R::FindClassDefaultObject(L"GameplayStatics");
    if (g_gsCdo) {
        void* c = R::ClassOf(g_gsCdo);
        if (c && !g_createFn)     g_createFn     = R::FindFunction(c, L"CreateSaveGameObject");
        if (c && !g_saveToSlotFn) g_saveToSlotFn = R::FindFunction(c, L"SaveGameToSlot");
        if (c && !g_loadSlotFn)   g_loadSlotFn   = R::FindFunction(c, P::name::LoadGameFromSlotFn);
        if (c && !g_doesExistFn)  g_doesExistFn  = R::FindFunction(c, L"DoesSaveGameExist");
    }
    return g_gsCdo && g_createFn && g_saveToSlotFn && g_doesExistFn;
}

// ---- saveSlot_C metadata offsets (reflection-resolved, recook-safe; cached). -----
struct SlotOffsets {
    int32_t savedtime = -1, points = -1, health = -1, maxHealth = -1, version = -1, lastDate = -1;
    bool tried = false;
};
SlotOffsets g_off;

void ResolveSlotOffsets() {
    if (g_off.tried) return;
    void* cls = R::FindClass(L"saveSlot_C");
    if (!cls) return;  // not loaded yet -- retry next call (tried stays false)
    // The row's DAY is savedtime.Z + 1 (uicomp_saveSlot::upd). `savedtime` is an FIntVector
    // {h, m, day}; the float `Day` property is the raw elapsed-time accumulator and is not it.
    g_off.savedtime = R::FindPropertyOffset(cls, L"savedtime");
    g_off.points    = R::FindPropertyOffset(cls, L"Points");
    g_off.health    = R::FindPropertyOffset(cls, L"health");
    g_off.maxHealth = R::FindPropertyOffset(cls, L"maxHealth");
    g_off.version   = R::FindPropertyOffset(cls, L"Version");
    g_off.lastDate  = R::FindPropertyOffset(cls, L"lastDate");
    // Latch only once every field resolved, so a recook that renames one does not stick the rest
    // at -1 and read 0 forever; until then each call retries.
    const bool all = g_off.savedtime >= 0 && g_off.points >= 0 && g_off.health >= 0 &&
                     g_off.maxHealth >= 0 && g_off.version >= 0 && g_off.lastDate >= 0;
    if (all) {
        g_off.tried = true;
        UE_LOGI("save_browser: saveSlot_C offsets savedtime=%d Points=%d health=%d maxHealth=%d Version=%d lastDate=%d",
                g_off.savedtime, g_off.points, g_off.health, g_off.maxHealth, g_off.version, g_off.lastDate);
    } else {
        UE_LOGW("save_browser: saveSlot_C offsets incomplete savedtime=%d Points=%d health=%d maxHealth=%d "
                "Version=%d lastDate=%d -- will retry", g_off.savedtime, g_off.points, g_off.health,
                g_off.maxHealth, g_off.version, g_off.lastDate);
    }
}

// The dev observer of the rules write (SetRulesWriteProbe): game thread only, set and read there.
RulesWrittenFn g_rulesWritten = nullptr;
int            g_pointsDelta  = 0;

// What a write that took or failed tells the observer, and the non-rule change a red arm asks for just
// before the save: Points moved by the probe's delta.
void ProbeBeforeSave(void* save) {
    if (g_pointsDelta == 0 || !save) return;
    ResolveSlotOffsets();
    if (g_off.points < 0) { UE_LOGW("save_browser: probe -- Points unresolved, not moved"); return; }
    *reinterpret_cast<int32_t*>(reinterpret_cast<uint8_t*>(save) + g_off.points) += g_pointsDelta;
    UE_LOGW("save_browser: [dev] probe -- Points moved by %d before the save", g_pointsDelta);
}
void ProbeAfterSave(const std::wstring& slot, bool saved) {
    if (g_rulesWritten) g_rulesWritten(slot, saved);
}

template <class T>
T ReadField(void* obj, int32_t off, T fallback = T{}) {
    if (!obj || off < 0) return fallback;
    return *reinterpret_cast<T*>(reinterpret_cast<uint8_t*>(obj) + off);
}

// ---- the scan pipeline ------------------------------------------------------------
// The game's own loadSlots deserializes every .sav on the game thread; this scan reads the
// few scalars a row needs instead, in two stages. STAGE A (game thread) resolves the
// SaveGames dir, lists *.sav, tells subsaves apart through the game's own classifier and reads the
// saveSlot_C CDO defaults. STAGE B (worker) tag-walks each file for its metadata, caches by
// mtime, groups each backup under its main and sorts newest-first. Slot names are never filtered
// by hand: the mode prefixes come from the game's getSavePrefix.

// lib_C::gameVersion(prefix, suffix) with both empty: the project version, the string the game's
// slot menu stamps on a new save and compares a loaded one against. The body is pure and never
// reads __WorldContext, so the CDO is a valid target and `context` only fills the pin. The out
// FString is minted engine-side and handed to the caller, who owns it. Game thread.
bool CallGameVersion(void* context, R::FString& out) {
    out = R::FString{};
    void* libCdo = R::FindClassDefaultObject(L"lib_C");
    void* libCls = libCdo ? R::ClassOf(libCdo) : nullptr;
    // The CXX dump renders GameVersion, the asset dump gameVersion. FindFunction compares
    // insensitively, so one lookup answers whichever spelling this process interned first.
    void* verFn = libCls ? R::FindFunction(libCls, L"GameVersion") : nullptr;
    if (!verFn) return false;
    ParamFrame f(verFn);
    f.Set<void*>(L"__WorldContext", context ? context : libCdo);
    if (!Call(libCdo, f)) return false;
    return f.GetRaw(L"Version", &out, static_cast<int32_t>(sizeof(out))) && out.Data;
}

// The running game's version, resolved once per process on the game thread and kept for readers
// on any thread (GameVersion).
std::mutex   g_versionMu;
std::wstring g_gameVersion;

std::wstring ResolveGameVersion() {
    {
        std::lock_guard<std::mutex> lk(g_versionMu);
        if (!g_gameVersion.empty()) return g_gameVersion;
    }
    R::FString ver{};
    if (!CallGameVersion(nullptr, ver)) {
        UE_LOGW("save_browser: lib_C.gameVersion unresolved -- no save is flagged as a version conflict");
        return {};
    }
    const std::wstring out = FStrToW(ver);
    R::EngineFree(ver.Data);  // ours: read once, kept as a copy
    UE_LOGI("save_browser: the running game's version is '%ls'", out.c_str());
    std::lock_guard<std::mutex> lk(g_versionMu);
    g_gameVersion = out;
    return out;
}

struct ScanItem {
    SaveInfo     base;   // slot/mode/modeLabel/displayName pre-filled (stage A)
    std::wstring path;   // full path to the .sav
};

// saveSlot_C CDO defaults for properties the delta serializer omitted.
struct SlotCdoDefaults {
    bool    valid = false;
    int32_t savedTimeZ = 0;
    int32_t points = 0;
    float   health = 0.f;
    float   maxHealth = 0.f;
    std::wstring version;
    std::wstring gameVersion;  // the running game's, for each row's conflict flag; empty = unresolved
};

// Resolve <ProjectSavedDir>/SaveGames/ once through the native UFunction, which honors
// -saveddirsuffix; never rebuild it from the environment. The returned FString's engine-side
// buffer is read once and pinned.
// The engine's answer is asked once, on the game thread, and kept: any thread reads the kept answer (the bulk worker that
// stages a received save does), and a thread that is not the game thread before the answer exists gets an empty one. A
// failed ask is final and said once, so nothing walks the object array again on every call.
std::mutex g_dirLock;
std::wstring g_dir;          // the kept answer, under g_dirLock
bool g_dirFailed = false;    // the ask failed for good, under g_dirLock

std::wstring ResolveSaveGamesDir() {
    {
        std::lock_guard<std::mutex> hold(g_dirLock);
        if (!g_dir.empty()) return g_dir;
        if (g_dirFailed) return {};
    }
    if (!GT::IsGameThread()) return {};
    const auto fail = [](const char* why) {
        std::lock_guard<std::mutex> hold(g_dirLock);
        g_dirFailed = true;
        UE_LOGW("save_browser: the SaveGames directory is out of reach (%s); said once, not asked again", why);
        return std::wstring();
    };
    void* ksl = R::FindClassDefaultObject(L"KismetSystemLibrary");
    void* fn  = ksl ? R::FindFunction(R::ClassOf(ksl), L"GetProjectSavedDirectory") : nullptr;
    if (!fn) return fail("GetProjectSavedDirectory did not resolve");
    ParamFrame f(fn);
    if (!Call(ksl, f)) return fail("its dispatch failed");
    R::FString ret{};
    f.GetRaw(L"ReturnValue", &ret, static_cast<int32_t>(sizeof(ret)));
    std::wstring dir = FStrToW(ret);
    if (dir.empty()) return fail("it returned an empty path");
    if (dir.back() != L'/' && dir.back() != L'\\') dir += L'/';
    dir += L"SaveGames/";
    {
        std::lock_guard<std::mutex> hold(g_dirLock);
        g_dir = dir;
    }
    UE_LOGI("save_browser: SaveGames dir = '%ls'", dir.c_str());
    return dir;
}

// VOTV's own subsave classifier (lib_C::processSaveNameIntoSubsave; lib_C CDO; pure string logic).
// True for a backup/subsave slot, and then `outMainSlot` is the parent slot name. False on resolve
// failure = list as a main save rather than hide. The out mainSaveName FString is engine-minted
// into the frame; it is copied and freed here. A UFunction call: STAGE A only (BuildScanList), never
// the worker's ParseScanList.
bool ClassifySubsave(const std::wstring& slot, std::wstring& outMainSlot) {
    outMainSlot.clear();
    static void* s_lib = nullptr;
    static void* s_fn  = nullptr;
    if (!s_lib) s_lib = R::FindClassDefaultObject(L"lib_C");
    if (s_lib && !s_fn) s_fn = R::FindFunction(R::ClassOf(s_lib), L"processSaveNameIntoSubsave");
    if (!s_lib || !s_fn) return false;
    std::wstring buf = slot;
    R::FString fs = MakeFStr(buf);
    ParamFrame f(s_fn);
    f.SetRaw(L"saveSlotName", &fs, static_cast<int32_t>(sizeof(fs)));
    f.Set<void*>(L"__WorldContext", s_lib);
    if (!Call(s_lib, f)) return false;
    const bool isSub = f.Get<bool>(L"isSubsave");
    if (isSub) {
        R::FString mainFs{};
        if (f.GetRaw(L"mainSaveName", &mainFs, static_cast<int32_t>(sizeof(mainFs))) && mainFs.Data) {
            outMainSlot = FStrToW(mainFs);
            R::EngineFree(mainFs.Data);
        }
    }
    return isSub;
}

// STAGE A. Game thread. False = save system not resolvable yet (retry later).
bool BuildScanList(std::vector<ScanItem>& items, SlotCdoDefaults& def) {
    items.clear();
    const std::wstring dir = ResolveSaveGamesDir();
    if (dir.empty()) return false;

    ResolveSlotOffsets();
    void* cdo = R::FindClassDefaultObject(L"saveSlot_C");
    if (!cdo || g_off.savedtime < 0) {
        UE_LOGW("save_browser: saveSlot_C CDO/offsets unresolved -- cannot scan yet");
        return false;
    }
    def.valid      = true;
    def.savedTimeZ = ReadField<int32_t>(cdo, g_off.savedtime + 8);
    def.points     = ReadField<int32_t>(cdo, g_off.points);
    def.health     = ReadField<float>(cdo, g_off.health);
    def.maxHealth  = ReadField<float>(cdo, g_off.maxHealth);
    def.version    = FStrToW(ReadField<R::FString>(cdo, g_off.version));
    def.gameVersion = ResolveGameVersion();

    std::error_code ec;
    for (std::filesystem::directory_iterator it{std::filesystem::path(dir), ec}, end;
         !ec && it != end; it.increment(ec)) {
        if (!it->is_regular_file(ec)) continue;
        std::wstring ext = it->path().extension().wstring();
        for (wchar_t& c : ext) c = static_cast<wchar_t>(::towlower(c));
        if (ext != L".sav") continue;
        const std::wstring slot = it->path().stem().wstring();
        if (slot.empty()) continue;

        std::wstring mainName;
        const bool isSub = ClassifySubsave(slot, mainName);

        ScanItem item;
        item.path = it->path().wstring();
        item.base.slot = slot;
        item.base.mode = engine::DeriveModeFromSlot(slot.c_str());
        const wchar_t* label = ue_wrap::game_mode::Name(item.base.mode);
        item.base.modeLabel = label ? label : L"";
        item.base.isBackup = isSub;
        std::wstring prefix;  // displayName = slot minus the mode prefix (cosmetic)
        if (item.base.mode >= 0 &&
            engine::GetSavePrefix(static_cast<uint8_t>(item.base.mode), prefix) &&
            !prefix.empty() && slot.rfind(prefix, 0) == 0) {
            item.base.displayName = slot.substr(prefix.size());
        } else {
            item.base.displayName = slot;
        }

        // The game's classifier names the main slot whole, mode prefix included (Left of the first
        // "_SUB_" of the slot name, lib_C::processSaveNameIntoSubsave), so it is the key a main save's
        // slot matches as it stands. A backup row is called its slot name past the mode prefix, which is
        // displayName. That is a deliberate divergence from the game's row text: the game cuts a fixed two
        // characters (RightChop(slotName, 2), uicomp_saveSlot.cpp::upd, past Label_1649), which reads
        // "OOKY_name_SUB_1" for a SPOOKY_ save; ours cuts the prefix getSavePrefix names, so every mode reads whole.
        if (isSub) item.base.parentSlot = mainName;

        items.push_back(std::move(item));
    }
    if (ec) {
        UE_LOGW("save_browser: SaveGames listing failed (%s)", ec.message().c_str());
        return false;
    }
    return true;
}

// ---- async cache (render thread reads; stage B fills) ---------------------------
std::mutex g_mu;
std::vector<SaveInfo> g_cache;
uint64_t g_rev = 0;
std::string g_status = "No save scan yet";
std::atomic<bool> g_scanning{false};

// mtime-keyed per-slot metadata cache: an unchanged file's row is reused without
// re-opening it, so re-opening the picker is ~free. Guarded by g_metaMu (stage B
// runs on a worker; the synchronous EnumerateSaves path runs on the game thread).
struct CachedMeta {
    int64_t  mtime = 0;
    uint64_t size = 0;
    SaveInfo info;
};
std::mutex g_metaMu;
std::map<std::wstring, CachedMeta> g_metaCache;

std::wstring FoldCase(std::wstring s) {
    for (wchar_t& c : s) c = static_cast<wchar_t>(::towlower(c));
    return s;
}

// The game's folder order of two rows (see FolderRows): undated first, then newest saved date, then newest file.
bool FolderBefore(const SaveInfo& a, const SaveInfo& b) {
    const bool aEmpty = a.lastPlayedTicks == 0, bEmpty = b.lastPlayedTicks == 0;
    if (aEmpty != bEmpty) return aEmpty;
    if (a.lastPlayedTicks != b.lastPlayedTicks) return a.lastPlayedTicks > b.lastPlayedTicks;
    return a.mtime > b.mtime;
}

// STAGE B. Any thread (pure file I/O). Fills `out`: main saves newest-first, each carrying its
// backups in folder order; a backup whose main is gone is a standalone entry among the mains.
void ParseScanList(const std::vector<ScanItem>& items, const SlotCdoDefaults& def,
                   std::vector<SaveInfo>& out) {
    std::vector<SaveInfo> mains;
    std::vector<SaveInfo> subs;
    mains.reserve(items.size());

    for (const ScanItem& it : items) {
        std::error_code ec;
        const std::filesystem::path p{it.path};
        const uint64_t sz = std::filesystem::file_size(p, ec);
        if (ec) continue;
        const int64_t mt = std::filesystem::last_write_time(p, ec).time_since_epoch().count();
        if (ec) continue;

        SaveInfo info;
        bool fromCache = false;
        {
            std::lock_guard<std::mutex> lk(g_metaMu);
            auto c = g_metaCache.find(it.base.slot);
            if (c != g_metaCache.end() && c->second.mtime == mt && c->second.size == sz) {
                info = c->second.info;
                fromCache = true;
            }
        }
        if (fromCache) {
            // What stage A classified THIS scan wins over what the cached row was classified as: a slot renamed in place or a
            // classifier that failed to resolve then must not keep the old answer for an unchanged file.
            info.mode        = it.base.mode;
            info.modeLabel   = it.base.modeLabel;
            info.displayName = it.base.displayName;
            info.isBackup    = it.base.isBackup;
            info.parentSlot  = it.base.parentSlot;
            info.backups.clear();
        }
        if (!fromCache) {
            gvas_meta::GvasSlotMeta m;
            if (!gvas_meta::ReadSlotMeta(it.path, m) || !m.isSaveSlotClass)
                continue;  // unreadable / not a saveSlot_C (data.sav): native-parity skip
            info = it.base;
            // Display formula parity (uicomp_saveSlot::upd): day = savedtime.Z + 1.
            info.day       = (m.hasSavedTimeZ ? m.savedTimeZ : def.savedTimeZ) + 1;
            info.points    = m.hasPoints ? m.points : def.points;
            info.health    = m.hasHealth ? m.health : def.health;
            info.maxHealth = m.hasMaxHealth ? m.maxHealth : def.maxHealth;
            info.version   = m.hasVersion ? m.version : def.version;
            // The game's compare is FString ==, which ignores case. An unresolved game version flags nothing.
            info.versionConflict = !def.gameVersion.empty() &&
                                   ::_wcsicmp(info.version.c_str(), def.gameVersion.c_str()) != 0;
            info.lastPlayedTicks = m.hasLastSavedDate ? m.lastSavedDateTicks : 0;
            info.mtime = mt;
            {
                std::lock_guard<std::mutex> lk(g_metaMu);
                g_metaCache[it.base.slot] = {mt, sz, info};
            }
        }

        if (info.isBackup) subs.push_back(std::move(info));
        else               mains.push_back(std::move(info));
    }

    // Index main saves by slot name so backups attach in O(1). The key ignores case, as the game's FString == does
    // (and the file system the slots live on).
    std::unordered_map<std::wstring, size_t> bySlot;
    bySlot.reserve(mains.size());
    for (size_t i = 0; i < mains.size(); ++i)
        bySlot[FoldCase(mains[i].slot)] = i;

    for (SaveInfo& b : subs) {
        auto it = bySlot.find(FoldCase(b.parentSlot));
        if (it != bySlot.end()) {
            mains[it->second].backups.push_back(std::move(b));
        } else {
            // Orphaned backup (main save deleted): surface as a standalone selectable entry
            // so it can still be hosted directly. The game's own menu lists none of these.
            mains.push_back(std::move(b));
        }
    }

    // Newest-first by file mtime rather than loadSlots' MaxOfDateTimeArray over the saved dates:
    // the same write stamps both, and lastSavedDate is delta-omitted on a fresh slot.
    // A main's backups are kept in the folder order of FolderRows.
    for (SaveInfo& m : mains)
        if (m.backups.size() > 1) std::stable_sort(m.backups.begin(), m.backups.end(), FolderBefore);
    std::stable_sort(mains.begin(), mains.end(),
                     [](const SaveInfo& a, const SaveInfo& b) { return a.mtime > b.mtime; });

    out.swap(mains);
    for (const SaveInfo& r : out) {
        UE_LOGI("save_browser:   '%ls' mode=%d(%ls) day=%d pts=%d hp=%.0f/%.0f ver='%ls' backups=%zu",
                r.slot.c_str(), r.mode, r.modeLabel.c_str(), r.day, r.points, r.health, r.maxHealth,
                r.version.c_str(), r.backups.size());
    }
}

}  // namespace

bool EnumerateSaves(std::vector<SaveInfo>& out) {
    out.clear();
    std::vector<ScanItem> items;
    SlotCdoDefaults def;
    if (!BuildScanList(items, def)) return false;
    ParseScanList(items, def, out);  // synchronous convenience path (dev probe)
    return true;
}

std::wstring SaveGamesDir() { return ResolveSaveGamesDir(); }

bool SlotExists(const std::wstring& slot) {
    if (slot.empty() || !ResolveGs() || !g_doesExistFn) return false;
    std::wstring buf = slot;
    R::FString fs = MakeFStr(buf);
    ParamFrame f(g_doesExistFn);
    f.SetRaw(L"SlotName", &fs, sizeof(fs));
    f.Set<int32_t>(L"UserIndex", 0);
    if (!Call(g_gsCdo, f)) return false;
    return f.Get<bool>(L"ReturnValue");
}

void SetRulesWriteProbe(RulesWrittenFn after, int pointsDelta) {
    g_rulesWritten = after;
    g_pointsDelta  = pointsDelta;
}

DefaultCmp CompareToSlotDefault(const std::wstring& name, const std::wstring& type, const std::vector<uint8_t>& payload) {
    void* cdo = R::FindClassDefaultObject(L"saveSlot_C");
    void* cls = cdo ? R::ClassOf(cdo) : nullptr;
    const int32_t off = cls ? R::FindPropertyOffset(cls, name.c_str()) : -1;
    if (off < 0) return DefaultCmp::Unjudged;
    const uint8_t* at = reinterpret_cast<const uint8_t*>(cdo) + off;
    const auto same = [&](const void* p, size_t n) {
        return payload.size() == n && std::memcmp(p, payload.data(), n) == 0 ? DefaultCmp::Equal : DefaultCmp::Differs;
    };
    if (type == L"IntProperty" || type == L"FloatProperty") return same(at, 4);
    if (type == L"ByteProperty" && payload.size() == 1) return same(at, 1);
    if (type == L"BoolProperty") {
        int32_t bOff = -1;
        uint8_t mask = 0;
        if (!R::FindBoolProperty(cls, name.c_str(), bOff, mask) || bOff < 0) return DefaultCmp::Unjudged;
        const uint8_t want = (reinterpret_cast<const uint8_t*>(cdo)[bOff] & mask) ? 1 : 0;
        return same(&want, 1);
    }
    if (type == L"StrProperty" || type == L"NameProperty") {
        std::wstring held;
        if (!gvas_meta::DecodeFString(payload, held)) return DefaultCmp::Unjudged;
        const std::wstring def = type == L"StrProperty"
                                     ? FStrToW(*reinterpret_cast<const R::FString*>(at))
                                     : R::ToString(*reinterpret_cast<const R::FName*>(at));
        return held == def ? DefaultCmp::Equal : DefaultCmp::Differs;
    }
    return DefaultCmp::Unjudged;
}

bool DeleteSlot(const std::wstring& slot) {
    if (slot.empty() || !ResolveGs()) return false;
    void* const fn = R::FindFunction(R::ClassOf(g_gsCdo), L"DeleteGameInSlot");
    if (!fn) return false;
    std::wstring buf = slot;
    R::FString fs = MakeFStr(buf);
    ParamFrame f(fn);
    f.SetRaw(L"SlotName", &fs, sizeof(fs));
    f.Set<int32_t>(L"UserIndex", 0);
    const bool ok = Call(g_gsCdo, f) && f.Get<bool>(L"ReturnValue");
    UE_LOGI("save_browser: DeleteGameInSlot('%ls') -> %s", slot.c_str(), ok ? "ok" : "refused");
    return ok;
}

bool CreateNamedSave(const std::wstring& name, uint8_t mode, std::wstring& outSlot,
                     const std::vector<std::pair<std::string, std::string>>& rules,
                     const std::wstring& mainMap) {
    outSlot.clear();
    if (name.empty()) { UE_LOGW("save_browser: CreateNamedSave -- empty name"); return false; }
    if (!mainMap.empty() && mode != ue_wrap::game_mode::kSandbox) {
        UE_LOGW("save_browser: CreateNamedSave -- a map ('%ls') was named for mode %u, which is not Sandbox",
                mainMap.c_str(), static_cast<unsigned>(mode));
        return false;
    }
    if (!ResolveGs()) { UE_LOGW("save_browser: CreateNamedSave -- GameplayStatics not resolved"); return false; }

    std::wstring prefix;
    if (!engine::GetSavePrefix(mode, prefix)) {
        UE_LOGW("save_browser: CreateNamedSave -- getSavePrefix(%u) unresolved (widget not loaded?)",
                static_cast<unsigned>(mode));
        return false;
    }
    const std::wstring slot = prefix + name;
    if (SlotExists(slot)) {
        UE_LOGW("save_browser: CreateNamedSave -- slot '%ls' already exists (name taken)", slot.c_str());
        return false;
    }

    // CreateSaveGameObject(saveSlot_C) -> a blank UsaveSlot_C (the New-Game baseline).
    void* saveCls = R::FindClass(L"saveSlot_C");
    if (!saveCls) { UE_LOGW("save_browser: CreateNamedSave -- saveSlot_C class missing"); return false; }
    void* save = nullptr;
    {
        ParamFrame f(g_createFn);
        f.Set<void*>(L"SaveGameClass", saveCls);
        if (!Call(g_gsCdo, f)) { UE_LOGE("save_browser: CreateSaveGameObject call failed"); return false; }
        save = f.Get<void*>(L"ReturnValue");
    }
    if (!save) { UE_LOGW("save_browser: CreateSaveGameObject returned null"); return false; }

    // Stamp Version as the native create does (lib_C::gameVersion), because a blank CDO-default
    // object serializes an empty one and every save row then paints the red "unk!" badge. The
    // out FString's buffer is minted engine-side in the call and its header moves into the fresh
    // object's field, so ownership transfers with no copy. A resolve failure still creates the
    // slot; only the badge is wrong.
    ResolveSlotOffsets();
    R::FString ver{};
    if (g_off.version < 0 || !CallGameVersion(save, ver)) {
        UE_LOGW("save_browser: CreateNamedSave -- Version stamp unavailable (VersionOff=%d); creating unversioned",
                g_off.version);
    } else {
        std::memcpy(reinterpret_cast<uint8_t*>(save) + g_off.version, &ver, sizeof(ver));
        UE_LOGI("save_browser: CreateNamedSave -- stamped Version '%ls'", FStrToW(ver).c_str());
    }

    // The map a Sandbox world opens on, written as the game's new-game path writes it (ui_saveSlots.cpp:395).
    if (!mainMap.empty()) {
        const int32_t mapOff = R::FindPropertyOffset(saveCls, L"mainMap");
        if (mapOff < 0) { UE_LOGE("save_browser: CreateNamedSave -- saveSlot_C::mainMap unresolved"); return false; }
        const R::FName mapName = ue_wrap::fname_utils::StringToFName(mainMap);
        std::memcpy(reinterpret_cast<uint8_t*>(save) + mapOff, &mapName, sizeof(mapName));
        UE_LOGI("save_browser: CreateNamedSave -- mainMap '%ls'", mainMap.c_str());
    }

    // The rules the player chose go into the fresh save before it is written, as the game's slot
    // menu does for a new game (ui_saveSlots).
    if (!rules.empty()) ue_wrap::game_rules::WriteSavedRules(save, rules);

    // SaveGameToSlot(save, "<prefix><name>", 0) -> writes <slot>.sav NOW (persist at create).
    std::wstring buf = slot;
    R::FString fs = MakeFStr(buf);
    bool ok = false;
    {
        ParamFrame f(g_saveToSlotFn);
        f.Set<void*>(L"SaveGameObject", save);
        f.SetRaw(L"SlotName", &fs, sizeof(fs));
        f.Set<int32_t>(L"UserIndex", 0);
        if (!Call(g_gsCdo, f)) {
            UE_LOGE("save_browser: SaveGameToSlot call failed");
            if (!rules.empty()) ProbeAfterSave(slot, false);   // the slot name is fixed: the observer knows what to clean
            return false;
        }
        ok = f.Get<bool>(L"ReturnValue");
    }
    if (!rules.empty()) ProbeAfterSave(slot, ok);
    if (!ok) { UE_LOGW("save_browser: SaveGameToSlot('%ls') returned false", slot.c_str()); return false; }

    outSlot = slot;
    UE_LOGI("save_browser: CreateNamedSave -- created + persisted '%ls' (mode=%u)",
            slot.c_str(), static_cast<unsigned>(mode));
    return true;
}

bool CreateNamedSaveUnique(const std::wstring& baseName, uint8_t mode, std::wstring& outSlot,
                           const std::vector<std::pair<std::string, std::string>>& rules,
                           const std::wstring& mainMap) {
    outSlot.clear();
    if (baseName.empty()) {
        UE_LOGW("save_browser: CreateNamedSaveUnique -- empty base name");
        return false;
    }
    std::wstring prefix;
    if (!ResolveGs() || !engine::GetSavePrefix(mode, prefix)) {
        UE_LOGW("save_browser: CreateNamedSaveUnique -- save system unresolved (mode=%u)",
                static_cast<unsigned>(mode));
        return false;
    }

    // Numbered from two, the way a save list numbers a repeat: the first world keeps the bare
    // name. The cap refuses rather than wrapping, since reusing a slot at the end of the range
    // would overwrite a world somebody played.
    for (int n = 1; n <= 99; ++n) {
        std::wstring name = baseName;
        if (n > 1) name += L" " + std::to_wstring(n);
        if (SlotExists(prefix + name)) continue;
        return CreateNamedSave(name, mode, outSlot, rules, mainMap);
    }
    UE_LOGW("save_browser: CreateNamedSaveUnique -- '%ls' and 98 numbered variants all exist",
            baseName.c_str());
    return false;
}

namespace {
// LoadGameFromSlot(slot), the game's own read of a save. Null when the call fails or the slot holds
// nothing. Game thread.
void* LoadSlotObject(const std::wstring& slot, R::FString& nameOut, std::wstring& nameBuf) {
    nameBuf = slot;
    nameOut = MakeFStr(nameBuf);
    ParamFrame f(g_loadSlotFn);
    f.SetRaw(L"SlotName", &nameOut, sizeof(nameOut));
    f.Set<int32_t>(L"UserIndex", 0);
    if (!Call(g_gsCdo, f)) return nullptr;
    void* save = f.Get<void*>(L"ReturnValue");
    return (save && R::IsLive(save)) ? save : nullptr;
}
}  // namespace

bool ApplyRulesToSlot(const std::wstring& slot,
                      const std::vector<std::pair<std::string, std::string>>& rules) {
    if (rules.empty()) return true;
    if (slot.empty() || !ResolveGs() || !g_loadSlotFn) {
        UE_LOGE("save_browser: rules write into '%ls' -- the save system is not resolved (slot empty=%d)",
                slot.c_str(), slot.empty() ? 1 : 0);
        return false;
    }

    // The game's own rules editor (ui_saveSlots.rulesSaved) sets the loaded save's localGameRules and
    // saves it back to its slot; the same verbs here, at menu time, before the world loads from it. Engine
    // calls: game thread only.
    UE_LOGI("save_browser: rules write into '%ls' -- %zu rule(s) asked", slot.c_str(), rules.size());
    R::FString fs{};
    std::wstring buf;
    void* save = LoadSlotObject(slot, fs, buf);
    if (!save) {
        UE_LOGE("save_browser: rules write into '%ls' -- LoadGameFromSlot gave no save; the file is untouched",
                slot.c_str());
        return false;
    }

    int written = 0;
    for (const ue_wrap::game_rules::RuleWrite& w : ue_wrap::game_rules::WriteSavedRules(save, rules))
        if (w.result == ue_wrap::game_rules::WriteResult::Written) ++written;
    if (written == 0) {
        // Nothing the player chose took: saving would only rewrite the file as it was, claiming a change.
        UE_LOGE("save_browser: rules write into '%ls' -- 0 of %zu rule(s) could be written; the file is not saved",
                slot.c_str(), rules.size());
        return false;
    }
    ProbeBeforeSave(save);

    ParamFrame sf(g_saveToSlotFn);
    sf.Set<void*>(L"SaveGameObject", save);
    sf.SetRaw(L"SlotName", &fs, sizeof(fs));
    sf.Set<int32_t>(L"UserIndex", 0);
    if (!Call(g_gsCdo, sf)) {
        UE_LOGE("save_browser: rules write into '%ls' -- the SaveGameToSlot call failed; the file may not be intact",
                slot.c_str());
        ProbeAfterSave(slot, false);
        return false;
    }
    const bool saved = sf.Get<bool>(L"ReturnValue");
    ProbeAfterSave(slot, saved);
    if (saved) UE_LOGI("save_browser: rules write into '%ls' -- SaveGameToSlot took, the file is rewritten", slot.c_str());
    else UE_LOGE("save_browser: rules write into '%ls' -- SaveGameToSlot returned false; the file may not be intact",
                 slot.c_str());
    return saved;
}

bool ReadSlotRules(const std::wstring& slot, std::vector<ue_wrap::game_rules::RuleField>& out) {
    out.clear();
    if (slot.empty() || !ResolveGs() || !g_loadSlotFn) return false;
    R::FString fs{};
    std::wstring buf;
    void* save = LoadSlotObject(slot, fs, buf);
    return save && ue_wrap::game_rules::ReadFromSaveObject(save, out);
}

bool RefreshAsync() {
    if (g_scanning.exchange(true)) return false;  // a scan is already in flight
    {
        std::lock_guard<std::mutex> lk(g_mu);
        g_status = "Scanning saves...";
    }
    GT::Post([] {
        // STAGE A here on the game thread, STAGE B on a detached worker, so no disk I/O runs under
        // the game tick. The worker touches only the statics above and a scan can be in flight only
        // while the picker is open.
        auto items = std::make_shared<std::vector<ScanItem>>();
        auto def   = std::make_shared<SlotCdoDefaults>();
        const bool ok = BuildScanList(*items, *def);
        if (!ok) {
            std::lock_guard<std::mutex> lk(g_mu);
            g_status = kStatusNotReady;
            ++g_rev;
            // Clear the coalescing flag inside the lock, after rev/cache/status are coherent, so a
            // render-thread RefreshAsync that sees g_scanning==false also sees the finished scan.
            g_scanning.store(false, std::memory_order_release);
            return;
        }
        std::thread([items, def] {
            std::vector<SaveInfo> v;
            ParseScanList(*items, *def, v);
            size_t totalBackups = 0;
            for (const auto& s : v) totalBackups += s.backups.size();
            std::lock_guard<std::mutex> lk(g_mu);
            g_cache.swap(v);
            char buf[96];
            std::snprintf(buf, sizeof(buf), "%zu save%s, %zu backup%s",
                          g_cache.size(), g_cache.size() == 1 ? "" : "s",
                          totalBackups, totalBackups == 1 ? "" : "s");
            g_status = buf;
            ++g_rev;
            g_scanning.store(false, std::memory_order_release);  // inside the lock
        }).detach();
    });
    return true;
}

uint64_t CopySaves(std::vector<SaveInfo>& out) {
    std::lock_guard<std::mutex> lk(g_mu);
    out = g_cache;
    return g_rev;
}

uint64_t Revision() {
    std::lock_guard<std::mutex> lk(g_mu);
    return g_rev;
}

std::vector<const SaveInfo*> FolderRows(const SaveInfo& main) {
    std::vector<const SaveInfo*> rows;
    rows.reserve(main.backups.size() + 1);
    rows.push_back(&main);
    for (const SaveInfo& b : main.backups) rows.push_back(&b);
    std::stable_sort(rows.begin(), rows.end(),
                     [](const SaveInfo* a, const SaveInfo* b) { return FolderBefore(*a, *b); });
    return rows;
}

std::wstring GameVersion() {
    std::lock_guard<std::mutex> lk(g_versionMu);
    return g_gameVersion;
}

std::string Status() {
    std::lock_guard<std::mutex> lk(g_mu);
    return g_status;
}

}  // namespace ue_wrap::save_browser
