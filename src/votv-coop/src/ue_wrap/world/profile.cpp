// ue_wrap/world/profile.cpp -- see ue_wrap/world/profile.h.

#include "ue_wrap/world/profile.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/world/world_singleton.h"

#include <cwchar>

namespace ue_wrap::profile {
namespace {

namespace R = reflection;

// Each member is read from the live class once and latched either way: a class that lacks it -- a game
// update renamed it -- lacks it for the process, so the lookup never repeats and the miss is said once.
int32_t g_saveMainOff = -1;      // mainGamemode_C::save_main
bool    g_saveMainMissing = false;
// A member of save_main_C's `stats` struct, which a Blueprint-mangled name reaches only by its prefix.
struct Stat {
    const wchar_t* prefix;     // with its trailing underscore, so "days_" cannot match "days_total_"
    const wchar_t* what;       // for the one line said on a miss
    int32_t off = -1;          // stats' offset plus the member's
    bool    missing = false;
};
Stat g_daysTotal{L"days_total_", L"the days lived"};
Stat g_signalsFound{L"signals_found_", L"the signals found"};
Stat g_signalsProcessed{L"signals_processed_", L"the signals processed"};
Stat g_masterVolume{L"S_master_", L"the game's Master volume steps"};   // in `settings`, 0..100
int32_t g_keybindNamesOff = -1;  // save_main_C::keybindsNames, a TArray<FName>
int32_t g_keybindKeysOff = -1;   // save_main_C::keybinds_keys, a TArray<FString> in the same order
bool    g_keybindsMissing = false;
void*   g_progressFn = nullptr;  // save_main_C::progressAchievement
bool    g_progressMissing = false;

// The running world's profile, or null.
void* Profile() {
    void* gm = world_singleton::Gamemode();  // world-stamped: never a dying world's
    if (!gm || g_saveMainMissing) return nullptr;
    if (g_saveMainOff < 0) {
        g_saveMainOff = R::FindPropertyOffset(R::ClassOf(gm), L"save_main");
        if (g_saveMainOff < 0) {
            g_saveMainMissing = true;
            UE_LOGW("profile: mainGamemode_C has no save_main -- the profile is out of reach");
            return nullptr;
        }
    }
    void* p = *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(gm) + g_saveMainOff);
    return (p && R::IsLive(p)) ? p : nullptr;
}

// The address of `profile`'s `stat`, or null. `in` is the struct member of the profile that holds it.
int32_t* StatOf(void* profile, Stat& stat, const wchar_t* in = L"stats") {
    if (!profile || stat.missing) return nullptr;
    if (stat.off < 0) {
        void* cls = R::ClassOf(profile);
        const int32_t statsOff = R::FindPropertyOffset(cls, in);
        void* stats = statsOff >= 0 ? R::PropertyInnerStruct(cls, in) : nullptr;
        const int32_t inner = stats ? R::FindPropertyOffsetByPrefix(stats, stat.prefix) : -1;
        if (inner < 0) {
            stat.missing = true;
            UE_LOGW("profile: save_main_C has no %ls.%ls (%ls@%d) -- %ls are out of reach", in, stat.prefix,
                    in, statsOff, stat.what);
            return nullptr;
        }
        stat.off = statsOff + inner;
    }
    return reinterpret_cast<int32_t*>(reinterpret_cast<uint8_t*>(profile) + stat.off);
}

// The engine's TArray header: the data, then its count and capacity.
struct ArrayHeader {
    void*   data;
    int32_t num;
    int32_t max;
};

}  // namespace

bool ReadDaysTotal(int32_t& out) {
    const int32_t* v = StatOf(Profile(), g_daysTotal);
    if (!v) return false;
    out = *v;
    return true;
}

bool AddDaysTotal(int32_t n) {
    int32_t* v = StatOf(Profile(), g_daysTotal);
    if (!v) return false;
    *v += n;
    return true;
}

bool ReadSignalsFound(int32_t& out) {
    const int32_t* v = StatOf(Profile(), g_signalsFound);
    if (!v) return false;
    out = *v;
    return true;
}

bool AddSignalsFound(int32_t n) {
    int32_t* v = StatOf(Profile(), g_signalsFound);
    if (!v) return false;
    *v += n;
    return true;
}

bool ReadSignalsProcessed(int32_t& out) {
    const int32_t* v = StatOf(Profile(), g_signalsProcessed);
    if (!v) return false;
    out = *v;
    return true;
}

bool AddStat(std::wstring_view name, int32_t n) {
    Stat* stat = name == L"days_total"          ? &g_daysTotal
                 : name == L"signals_found"     ? &g_signalsFound
                 : name == L"signals_processed" ? &g_signalsProcessed
                                                : nullptr;
    int32_t* v = stat ? StatOf(Profile(), *stat) : nullptr;
    if (!v) return false;
    *v += n;
    return true;
}

// One bool of save_main.settings, resolved once: the byte offset from the profile object, its bit mask, and whether it is
// known to be missing (said once).
struct SettingBit {
    const wchar_t* prefix;    // the member's name up to its recook GUID, with the trailing "_"
    size_t         prefixLen;
    const char*    label;     // for the one line said on a miss
    int32_t        off;
    uint8_t        mask;
    bool           missing;
};

// The byte holding one save_main.settings bool and its bit mask. The member's name carries a recook GUID, so it is found by
// its prefix among the struct's own fields and then asked for by its whole name.
static bool SettingByte(SettingBit& s, uint8_t*& byte, uint8_t& mask) {
    void* p = Profile();
    if (!p || s.missing) return false;
    if (s.off < 0) {
        void* cls = R::ClassOf(p);
        const int32_t settingsOff = R::FindPropertyOffset(cls, L"settings");
        void* settings = settingsOff >= 0 ? R::PropertyInnerStruct(cls, L"settings") : nullptr;
        int32_t inner = -1;
        uint8_t m = 0;
        if (settings) {
            for (const R::StructFieldInfo& f : R::EnumerateStructFields(settings))
                if (::_wcsnicmp(f.name.c_str(), s.prefix, s.prefixLen) == 0) {
                    if (!R::FindBoolProperty(settings, f.name.c_str(), inner, m)) inner = -1;
                    break;
                }
        }
        if (inner < 0) {
            s.missing = true;
            UE_LOGW("profile: save_main_C has no settings.%s (settings@%d) -- that setting is out of reach", s.label,
                    settingsOff);
            return false;
        }
        s.off = settingsOff + inner;
        s.mask = m;
    }
    byte = static_cast<uint8_t*>(p) + s.off;
    mask = s.mask;
    return true;
}

static SettingBit g_autoGetup{L"autoGetup_", 10, "autoGetup", -1, 0, false};
static SettingBit g_autoScreenshot{L"autoscreenshot_", 15, "autoscreenshot", -1, 0, false};
static SettingBit g_enablePopups{L"M_enablePopups_", 15, "enablePopups", -1, 0, false};
static SettingBit g_mirrorMode{L"mirrorMode_", 11, "mirrorMode", -1, 0, false};
static SettingBit g_hidePlayermodel{L"hidePlayermodel_", 16, "hidePlayermodel", -1, 0, false};

static bool ReadSetting(SettingBit& s, bool& on) {
    uint8_t* b = nullptr;
    uint8_t mask = 0;
    if (!SettingByte(s, b, mask)) return false;
    on = (*b & mask) != 0;
    return true;
}

static bool WriteSetting(SettingBit& s, bool on) {
    uint8_t* b = nullptr;
    uint8_t mask = 0;
    if (!SettingByte(s, b, mask)) return false;
    if (on) *b |= mask; else *b &= static_cast<uint8_t>(~mask);
    return true;
}

bool ReadSettingsAutoGetup(bool& on) { return ReadSetting(g_autoGetup, on); }
bool SetSettingsAutoGetup(bool on) { return WriteSetting(g_autoGetup, on); }
bool ReadSettingsAutoscreenshot(bool& on) { return ReadSetting(g_autoScreenshot, on); }
bool SetSettingsAutoscreenshot(bool on) { return WriteSetting(g_autoScreenshot, on); }
bool ReadSettingsEnablePopups(bool& on) { return ReadSetting(g_enablePopups, on); }
bool SetSettingsEnablePopups(bool on) { return WriteSetting(g_enablePopups, on); }
bool ReadSettingsMirrorMode(bool& on) { return ReadSetting(g_mirrorMode, on); }
bool SetSettingsMirrorMode(bool on) { return WriteSetting(g_mirrorMode, on); }
bool ReadSettingsHidePlayermodel(bool& on) { return ReadSetting(g_hidePlayermodel, on); }
bool SetSettingsHidePlayermodel(bool on) { return WriteSetting(g_hidePlayermodel, on); }

bool ReadSettingsMasterVolume(float& share) {
    const int32_t* v = StatOf(Profile(), g_masterVolume, L"settings");
    if (!v) return false;
    share = static_cast<float>(*v) / 100.f;
    return true;
}

bool SetSettingsMasterVolume(float share) {
    int32_t* v = StatOf(Profile(), g_masterVolume, L"settings");
    if (!v) return false;
    *v = static_cast<int32_t>(share * 100.f + 0.5f);
    return true;
}

bool ReadPlayerIsMirror(void* player, bool& on) {
    if (!player || !R::IsLive(player)) return false;
    static R::BoolOffset sIsMirror{L"isMirror"};
    int32_t byte = -1;
    uint8_t mask = 0;
    if (!sIsMirror.Of(player, byte, mask)) return false;
    on = (static_cast<const uint8_t*>(player)[byte] & mask) != 0;
    return true;
}

bool KeybindDisplayName(const wchar_t* name, std::wstring& out) {
    void* p = Profile();
    if (!p || !name || g_keybindsMissing) return false;
    if (g_keybindNamesOff < 0 || g_keybindKeysOff < 0) {
        void* cls = R::ClassOf(p);
        g_keybindNamesOff = R::FindPropertyOffset(cls, L"keybindsNames");
        g_keybindKeysOff = R::FindPropertyOffset(cls, L"keybinds_keys");
        if (g_keybindNamesOff < 0 || g_keybindKeysOff < 0) {
            g_keybindsMissing = true;
            UE_LOGW("profile: save_main_C has no keybindsNames or keybinds_keys (%d/%d) -- a binding is out of reach",
                    g_keybindNamesOff, g_keybindKeysOff);
            return false;
        }
    }
    const auto* names = reinterpret_cast<const ArrayHeader*>(static_cast<uint8_t*>(p) + g_keybindNamesOff);
    const auto* keys = reinterpret_cast<const ArrayHeader*>(static_cast<uint8_t*>(p) + g_keybindKeysOff);
    if (!names->data || !keys->data || names->num <= 0 || names->num != keys->num) return false;
    const auto* nameAt = static_cast<const R::FName*>(names->data);
    for (int32_t i = 0; i < names->num; ++i) {
        if (!R::NameEquals(nameAt[i], name)) continue;
        const ArrayHeader& key = static_cast<const ArrayHeader*>(keys->data)[i];
        if (!key.data || key.num <= 1) return false;
        out.assign(static_cast<const wchar_t*>(key.data), static_cast<size_t>(key.num - 1));
        return true;
    }
    return false;
}

bool ProgressAchievement(const wchar_t* name, bool autosave) {
    void* p = Profile();
    if (!p || g_progressMissing) return false;
    if (!g_progressFn) {
        g_progressFn = R::FindDispatchFunction(R::ClassOf(p), L"progressAchievement", nullptr);
        if (!g_progressFn) {
            g_progressMissing = true;
            UE_LOGW("profile: save_main_C has no progressAchievement -- an achievement cannot progress");
            return false;
        }
    }
    const R::FName achievement = fname_utils::StringToFName(name);
    if (achievement.ComparisonIndex == 0) return false;
    ParamFrame f(g_progressFn);
    const bool popup = true;
    if (!f.valid() || !f.Set(L"achievement", achievement) || !f.Set(L"popup", popup) ||
        !f.Set(L"autosave", autosave))
        return false;
    return Call(p, f);
}

}  // namespace ue_wrap::profile
