
#include "ue_wrap/engine/save_browser.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/engine/gvas_meta.h"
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
    if (s.Data && s.Num > 1) return std::wstring(s.Data, s.Data + (s.Num - 1));
    return std::wstring();
}

R::FString MakeFStr(std::wstring& buf) {
    R::FString fs{};
    fs.Data = buf.data();
    fs.Num  = static_cast<int32_t>(buf.size()) + 1;
    fs.Max  = fs.Num;
    return fs;
}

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

void WriteRuleOverrides(void* save, const std::vector<std::pair<std::string, std::string>>& rules) {
    if (!save || rules.empty()) return;
    namespace GR = ue_wrap::game_rules;
    int written = 0;
    for (const auto& kv : rules) {
        if (GR::WriteSavedRule(save, kv.first, kv.second) == GR::WriteResult::Written)
            ++written;
    }
    UE_LOGI("save_browser: applied %d/%zu world rule(s) to saveSlot_C %p",
            written, rules.size(), save);
}

struct SlotOffsets {
    int32_t savedtime = -1, points = -1, health = -1, maxHealth = -1, version = -1, lastDate = -1;
    bool tried = false;
};
SlotOffsets g_off;

void ResolveSlotOffsets() {
    if (g_off.tried) return;
    void* cls = R::FindClass(L"saveSlot_C");
    if (!cls) return;
    g_off.savedtime = R::FindPropertyOffset(cls, L"savedtime");
    g_off.points    = R::FindPropertyOffset(cls, L"Points");
    g_off.health    = R::FindPropertyOffset(cls, L"health");
    g_off.maxHealth = R::FindPropertyOffset(cls, L"maxHealth");
    g_off.version   = R::FindPropertyOffset(cls, L"Version");
    g_off.lastDate  = R::FindPropertyOffset(cls, L"lastDate");
    const bool all = g_off.savedtime >= 0 && g_off.points >= 0 && g_off.health >= 0 &&
                     g_off.maxHealth >= 0 && g_off.version >= 0 && g_off.lastDate >= 0;
    if (all) {
        g_off.tried = true;
        UE_LOGI("save_browser: saveSlot_C offsets savedtime=%d Points=%d health=%d maxHealth=%d Version=%d lastDate=%d",
                g_off.savedtime, g_off.points, g_off.health, g_off.maxHealth, g_off.version, g_off.lastDate);
    } else {
        UE_LOGW("save_browser: saveSlot_C offsets incomplete -- will retry");
    }
}

template <class T>
T ReadField(void* obj, int32_t off, T fallback = T{}) {
    if (!obj || off < 0) return fallback;
    return *reinterpret_cast<T*>(reinterpret_cast<uint8_t*>(obj) + off);
}

bool CallGameVersion(void* context, R::FString& out) {
    out = R::FString{};
    void* libCdo = R::FindClassDefaultObject(L"lib_C");
    void* libCls = libCdo ? R::ClassOf(libCdo) : nullptr;
    void* verFn = libCls ? R::FindFunction(libCls, L"GameVersion") : nullptr;
    if (!verFn) return false;
    ParamFrame f(verFn);
    f.Set<void*>(L"__WorldContext", context ? context : libCdo);
    if (!Call(libCdo, f)) return false;
    return f.GetRaw(L"Version", &out, static_cast<int32_t>(sizeof(out))) && out.Data;
}

std::mutex   g_versionMu;
std::wstring g_gameVersion;

std::wstring ResolveGameVersion() {
    {
        std::lock_guard<std::mutex> lk(g_versionMu);
        if (!g_gameVersion.empty()) return g_gameVersion;
    }
    R::FString ver{};
    if (!CallGameVersion(nullptr, ver)) {
        UE_LOGW("save_browser: lib_C.gameVersion unresolved");
        return {};
    }
    const std::wstring out = FStrToW(ver);
    R::EngineFree(ver.Data);
    std::lock_guard<std::mutex> lk(g_versionMu);
    g_gameVersion = out;
    return out;
}

struct ScanItem {
    SaveInfo     base;
    std::wstring path;
};

struct SlotCdoDefaults {
    bool    valid = false;
    int32_t savedTimeZ = 0;
    int32_t points = 0;
    float   health = 0.f;
    float   maxHealth = 0.f;
    std::wstring version;
    std::wstring gameVersion;
};

std::wstring ResolveSaveGamesDir() {
    static std::wstring s_dir;
    if (!s_dir.empty()) return s_dir;
    void* ksl = R::FindClassDefaultObject(L"KismetSystemLibrary");
    void* fn  = ksl ? R::FindFunction(R::ClassOf(ksl), L"GetProjectSavedDirectory") : nullptr;
    if (!fn) { UE_LOGW("save_browser: GetProjectSavedDirectory unresolved"); return {}; }
    ParamFrame f(fn);
    if (!Call(ksl, f)) return {};
    R::FString ret{};
    f.GetRaw(L"ReturnValue", &ret, static_cast<int32_t>(sizeof(ret)));
    std::wstring dir = FStrToW(ret);
    if (dir.empty()) return {};
    if (dir.back() != L'/' && dir.back() != L'\\') dir += L'/';
    dir += L"SaveGames/";
    s_dir = dir;
    UE_LOGI("save_browser: SaveGames dir = '%ls'", s_dir.c_str());
    return s_dir;
}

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

std::wstring MakeBackupLabel(const std::wstring& slot, const std::wstring& parentSlot) {
    const size_t pos = slot.rfind(L"_SUB_");
    if (pos != std::wstring::npos) {
        return L"Backup #" + slot.substr(pos + 5);
    }
    if (!parentSlot.empty() && slot.size() > parentSlot.size() && slot.rfind(parentSlot, 0) == 0) {
        std::wstring tail = slot.substr(parentSlot.size());
        if (!tail.empty() && tail.front() == L'_') tail.erase(tail.begin());
        if (!tail.empty()) return L"Backup (" + tail + L")";
    }
    return L"Backup";
}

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

        std::wstring prefix;
        if (item.base.mode >= 0 &&
            engine::GetSavePrefix(static_cast<uint8_t>(item.base.mode), prefix) &&
            !prefix.empty() && slot.rfind(prefix, 0) == 0) {
            item.base.displayName = slot.substr(prefix.size());
        } else {
            item.base.displayName = slot;
        }

        if (isSub) {
            if (!mainName.empty()) {
                if (!prefix.empty() && mainName.rfind(prefix, 0) != 0)
                    item.base.parentSlot = prefix + mainName;
                else
                    item.base.parentSlot = mainName;
            } else {
                const size_t subPos = slot.rfind(L"_SUB_");
                if (subPos != std::wstring::npos) item.base.parentSlot = slot.substr(0, subPos);
            }
            item.base.backupLabel = MakeBackupLabel(slot, item.base.parentSlot);
        }

        items.push_back(std::move(item));
    }
    if (ec) {
        UE_LOGW("save_browser: SaveGames listing failed (%s)", ec.message().c_str());
        return false;
    }
    return true;
}

std::mutex g_mu;
std::vector<SaveInfo> g_cache;
uint64_t g_rev = 0;
std::string g_status = "No save scan yet";
std::atomic<bool> g_scanning{false};

struct CachedMeta {
    int64_t  mtime = 0;
    uint64_t size = 0;
    SaveInfo info;
};
std::mutex g_metaMu;
std::map<std::wstring, CachedMeta> g_metaCache;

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
        if (!fromCache) {
            gvas_meta::GvasSlotMeta m;
            if (!gvas_meta::ReadSlotMeta(it.path, m) || !m.isSaveSlotClass)
                continue;
            info = it.base;
            info.day       = (m.hasSavedTimeZ ? m.savedTimeZ : def.savedTimeZ) + 1;
            info.points    = m.hasPoints ? m.points : def.points;
            info.health    = m.hasHealth ? m.health : def.health;
            info.maxHealth = m.hasMaxHealth ? m.maxHealth : def.maxHealth;
            info.version   = m.hasVersion ? m.version : def.version;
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

    std::unordered_map<std::wstring, size_t> bySlot;
    bySlot.reserve(mains.size());
    for (size_t i = 0; i < mains.size(); ++i)
        bySlot[mains[i].slot] = i;

    for (SaveInfo& b : subs) {
        auto it = bySlot.find(b.parentSlot);
        if (it != bySlot.end()) {
            mains[it->second].backups.push_back(std::move(b));
        } else {
            b.displayName = b.displayName + L" [" + b.backupLabel + L"]";
            mains.push_back(std::move(b));
        }
    }

    for (SaveInfo& m : mains) {
        if (m.backups.size() > 1) {
            std::stable_sort(m.backups.begin(), m.backups.end(),
                             [](const SaveInfo& a, const SaveInfo& b) { return a.mtime > b.mtime; });
        }
    }

    std::stable_sort(mains.begin(), mains.end(),
                     [](const SaveInfo& a, const SaveInfo& b) { return a.mtime > b.mtime; });

    out.swap(mains);
    for (const SaveInfo& r : out) {
        UE_LOGI("save_browser: '%ls' mode=%d(%ls) day=%d pts=%d backups=%zu",
                r.slot.c_str(), r.mode, r.modeLabel.c_str(), r.day, r.points, r.backups.size());
    }
}

}  // namespace

bool EnumerateSaves(std::vector<SaveInfo>& out) {
    out.clear();
    std::vector<ScanItem> items;
    SlotCdoDefaults def;
    if (!BuildScanList(items, def)) return false;
    ParseScanList(items, def, out);
    return true;
}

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

bool CreateNamedSave(const std::wstring& name, uint8_t mode, std::wstring& outSlot,
                     const std::vector<std::pair<std::string, std::string>>& rules) {
    outSlot.clear();
    if (name.empty()) { UE_LOGW("save_browser: CreateNamedSave -- empty name"); return false; }
    if (!ResolveGs()) { UE_LOGW("save_browser: CreateNamedSave -- GameplayStatics not resolved"); return false; }

    std::wstring prefix;
    if (!engine::GetSavePrefix(mode, prefix)) {
        UE_LOGW("save_browser: CreateNamedSave -- getSavePrefix(%u) unresolved", static_cast<unsigned>(mode));
        return false;
    }
    const std::wstring slot = prefix + name;
    if (SlotExists(slot)) {
        UE_LOGW("save_browser: CreateNamedSave -- slot '%ls' already exists", slot.c_str());
        return false;
    }

    void* saveCls = R::FindClass(L"saveSlot_C");
    if (!saveCls) { UE_LOGW("save_browser: CreateNamedSave -- saveSlot_C class missing"); return false; }
    void* save = nullptr;
    {
        ParamFrame f(g_createFn);
        f.Set<void*>(L"SaveGameClass", saveCls);
        if (!Call(g_gsCdo, f)) return false;
        save = f.Get<void*>(L"ReturnValue");
    }
    if (!save) return false;

    ResolveSlotOffsets();
    R::FString ver{};
    if (g_off.version >= 0 && CallGameVersion(save, ver)) {
        std::memcpy(reinterpret_cast<uint8_t*>(save) + g_off.version, &ver, sizeof(ver));
    }

    WriteRuleOverrides(save, rules);

    std::wstring buf = slot;
    R::FString fs = MakeFStr(buf);
    bool ok = false;
    {
        ParamFrame f(g_saveToSlotFn);
        f.Set<void*>(L"SaveGameObject", save);
        f.SetRaw(L"SlotName", &fs, sizeof(fs));
        f.Set<int32_t>(L"UserIndex", 0);
        if (!Call(g_gsCdo, f)) return false;
        ok = f.Get<bool>(L"ReturnValue");
    }
    if (!ok) return false;

    outSlot = slot;
    UE_LOGI("save_browser: CreateNamedSave -- created '%ls' (mode=%u)", slot.c_str(), static_cast<unsigned>(mode));
    return true;
}

bool CreateNamedSaveUnique(const std::wstring& baseName, uint8_t mode, std::wstring& outSlot,
                           const std::vector<std::pair<std::string, std::string>>& rules) {
    outSlot.clear();
    if (baseName.empty()) return false;
    std::wstring prefix;
    if (!ResolveGs() || !engine::GetSavePrefix(mode, prefix)) return false;

    for (int n = 1; n <= 99; ++n) {
        std::wstring name = baseName;
        if (n > 1) name += L" " + std::to_wstring(n);
        if (SlotExists(prefix + name)) continue;
        return CreateNamedSave(name, mode, outSlot, rules);
    }
    return false;
}

bool ApplyRulesToSlot(const std::wstring& slot,
                      const std::vector<std::pair<std::string, std::string>>& rules) {
    if (rules.empty()) return true;
    if (slot.empty() || !ResolveGs() || !g_loadSlotFn) return false;

    std::wstring buf = slot;
    R::FString fs = MakeFStr(buf);
    void* save = nullptr;
    {
        ParamFrame f(g_loadSlotFn);
        f.SetRaw(L"SlotName", &fs, sizeof(fs));
        f.Set<int32_t>(L"UserIndex", 0);
        if (!Call(g_gsCdo, f)) return false;
        save = f.Get<void*>(L"ReturnValue");
    }
    if (!save || !R::IsLive(save)) return false;

    WriteRuleOverrides(save, rules);

    ParamFrame sf(g_saveToSlotFn);
    sf.Set<void*>(L"SaveGameObject", save);
    sf.SetRaw(L"SlotName", &fs, sizeof(fs));
    sf.Set<int32_t>(L"UserIndex", 0);
    if (!Call(g_gsCdo, sf)) return false;
    return sf.Get<bool>(L"ReturnValue");
}

bool ReadSlotRules(const std::wstring& slot, std::vector<ue_wrap::game_rules::RuleField>& out) {
    out.clear();
    if (slot.empty() || !ResolveGs() || !g_loadSlotFn) return false;

    std::wstring buf = slot;
    R::FString fs = MakeFStr(buf);
    ParamFrame f(g_loadSlotFn);
    f.SetRaw(L"SlotName", &fs, sizeof(fs));
    f.Set<int32_t>(L"UserIndex", 0);
    if (!Call(g_gsCdo, f)) return false;
    void* save = f.Get<void*>(L"ReturnValue");
    if (!save || !R::IsLive(save)) return false;
    return ue_wrap::game_rules::ReadFromSaveObject(save, out);
}

bool ReadSlotPreview(const std::wstring& slot, std::vector<uint8_t>& outBytes) {
    outBytes.clear();
    if (slot.empty()) return false;
    const std::wstring dir = ResolveSaveGamesDir();
    if (dir.empty()) return false;
    const std::wstring path = dir + slot + L".sav";
    const bool ok = gvas_meta::ReadSlotPreview(path, outBytes);
    if (!ok || outBytes.empty()) {
        // Fallback: if GVAS skipped/missed preview, inspect the loaded saveSlot_C's preview TArray.
        if (ResolveGs() && g_loadSlotFn) {
            std::wstring buf = slot;
            R::FString fs = MakeFStr(buf);
            ParamFrame f(g_loadSlotFn);
            f.SetRaw(L"SlotName", &fs, sizeof(fs));
            f.Set<int32_t>(L"UserIndex", 0);
            if (Call(g_gsCdo, f)) {
                void* save = f.Get<void*>(L"ReturnValue");
                if (save && R::IsLive(save)) {
                    const int32_t off = R::FindPropertyOffset(R::ClassOf(save), L"preview");
                    if (off >= 0) {
                        struct RawBytes { const uint8_t* Data; int32_t Num; int32_t Max; };
                        const auto* arr = reinterpret_cast<const RawBytes*>(
                            reinterpret_cast<const uint8_t*>(save) + off);
                        if (arr->Data && arr->Num > 0 && arr->Num <= 16 * 1024 * 1024) {
                            outBytes.assign(arr->Data, arr->Data + arr->Num);
                            return true;
                        }
                    }
                }
            }
        }
        UE_LOGI("save_browser: preview empty for '%ls' (gvasOk=%d)", slot.c_str(), ok ? 1 : 0);
        return false;
    }
    UE_LOGI("save_browser: preview read %zu bytes for '%ls'", outBytes.size(), slot.c_str());
    return true;
}

void RefreshAsync() {
    if (g_scanning.exchange(true)) return;
    {
        std::lock_guard<std::mutex> lk(g_mu);
        g_status = "Scanning saves...";
    }
    GT::Post([] {
        auto items = std::make_shared<std::vector<ScanItem>>();
        auto def   = std::make_shared<SlotCdoDefaults>();
        const bool ok = BuildScanList(*items, *def);
        if (!ok) {
            std::lock_guard<std::mutex> lk(g_mu);
            g_status = "Save system not ready (try again)";
            ++g_rev;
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
            g_scanning.store(false, std::memory_order_release);
        }).detach();
    });
}

uint64_t CopySaves(std::vector<SaveInfo>& out) {
    std::lock_guard<std::mutex> lk(g_mu);
    out = g_cache;
    return g_rev;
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