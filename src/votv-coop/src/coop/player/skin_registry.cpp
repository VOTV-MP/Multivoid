// coop/player/skin_registry.cpp -- see coop/player/skin_registry.h.

#include "coop/player/skin_registry.h"

#include "coop/player/client_model.h"   // the only authority on "does this mesh exist"
#include "ue_wrap/core/hot_path_guard.h"  // UE_ASSERT_GAME_THREAD -- LoadObject is not free-thread

#include "ue_wrap/core/paths.h"  // ExeDir -- the pak folder is derived from the install dir
#include "ue_wrap/core/log.h"

#include <map>
#include <utility>
#include <algorithm>  // std::find -- the cross-subdir stem dedupe
#include <cwctype>
#include <filesystem>
#include <random>   // PickRandomStarterSkin -- one roll per NEW identity (boot path)

namespace coop::skins {

namespace {
namespace fs = std::filesystem;

std::vector<SkinEntry> g_entries;
bool g_scanned = false;

// The shipped skins, by number. APPEND ONLY: a number never moves and is never reused.

// The built-in ones are the game's own anthro-kerfur bodies, loaded by asset path. No pak, and materials
// ship WITH the mesh, so client_model applies no 'tex' MID override for them.
//
// Every built-in entry passed the four-check census: the Skeleton import is kerfurOmegaV1_Skeleton (the
// player-body rig), refskel bone 0 is rootKerfur, every refskel bone exists in the skeleton asset,
// and exactly one SkeletalMesh export is named for the stem (the LoadObject path). Sharing the
// Skeleton asset is not enough -- sk/assbreather points at the same skeleton but its root bone is
// 'rootKerfur_010', a Blender-side duplicate absent from the skeleton, and applying it poisons the
// player AnimInstance so locomotion never recovers across later mesh swaps. The game never loads
// that asset; its antibreather kerfur wears kerfurOmega_antibreatherSkin, which is in this list.
// Re-check those four properties at every game-version re-target before trusting this table.
// kerfurOmega_KelSkin is deliberately absent: dr_kel already provides that look through the
// pristine native mesh.
constexpr ShippedSkin kShipped[] = {
    {  1, kNativeSkinName,       nullptr, nullptr },
    {  2, "kerfur_omega",        L"/Game/meshes/kerfurAnthro/sk/kerfurOmegaV1.kerfurOmegaV1", nullptr },
    {  3, "kerfur_omega_h",      L"/Game/meshes/kerfurAnthro/sk/kerfurOmegaV1_h.kerfurOmegaV1_h", nullptr },
    {  4, "kerfur_omega_m",      L"/Game/meshes/kerfurAnthro/sk/kerfurOmegaV1_m.kerfurOmegaV1_m", nullptr },
    {  5, "kerfur_omega_nc",     L"/Game/meshes/kerfurAnthro/sk/kerfurOmegaV1_nc.kerfurOmegaV1_nc", nullptr },
    {  6, "kerfur_maid",         L"/Game/meshes/kerfurAnthro/sk/KerfurO_maid.KerfurO_maid", nullptr },
    {  7, "kerfur_ariral",       L"/Game/meshes/kerfurAnthro/sk/kerfurOmega_ariralSkin.kerfurOmega_ariralSkin",
       nullptr },
    {  8, "kerfur_ariral_suit",
       L"/Game/meshes/kerfurAnthro/sk/kerfurOmega_ariralSuitSkin.kerfurOmega_ariralSuitSkin", nullptr },
    {  9, "kerfur_keljoy",       L"/Game/meshes/kerfurAnthro/sk/kerfurOmega_keljoySkin.kerfurOmega_keljoySkin",
       nullptr },
    { 10, "kerfur_mannequin",
       L"/Game/meshes/kerfurAnthro/sk/kerfurOmega_mannequinSkin.kerfurOmega_mannequinSkin", nullptr },
    { 11, "skerfuro",            L"/Game/meshes/kerfurAnthro/sk/skerfuro.skerfuro", nullptr },
    { 12, "scrappy_keith",       L"/Game/meshes/kerfurAnthro/sk/ScrappyKeith.ScrappyKeith", nullptr },
    { 13, "kerfur_antibreather",
       L"/Game/meshes/antibreather/kerfurOmega_antibreatherSkin.kerfurOmega_antibreatherSkin", nullptr },
    { 14, "kerfur_argplush",     L"/Game/meshes/arg/oskin/kerfurOmega_argplushSkin.kerfurOmega_argplushSkin",
       nullptr },
    { 15, "kerfur_alien",        L"/Game/meshes/ayyLmaoFigure/kerfurOmega_alienSkin.kerfurOmega_alienSkin",
       nullptr },
    { 16, "kerfur_fleshly",      L"/Game/meshes/bonerman/kerfurOmega_fleshlySkin.kerfurOmega_fleshlySkin",
       nullptr },
    { 17, "kerfur_skeleton",     L"/Game/meshes/bonerman/kerfurOmega_skeletonSkin.kerfurOmega_skeletonSkin",
       nullptr },
    { 18, "kerfur_vargskeleton",
       L"/Game/meshes/bonerman/kerfurOmega_vargskeletonSkin.kerfurOmega_vargskeletonSkin", nullptr },
    { 19, "kerfur_maxwell",      L"/Game/meshes/dingus/kerfurOmega_maxwellskin.kerfurOmega_maxwellskin",
       nullptr },
    { 20, "kerfur_erie",         L"/Game/meshes/eriePlush/kerfurOmega_erieSkin.kerfurOmega_erieSkin", nullptr },
    { 21, "kerfur_erie_v4",      L"/Game/meshes/eriev4/kerfurOmega_erieV4Skin.kerfurOmega_erieV4Skin", nullptr },
    { 22, "kerfur_igetis",       L"/Game/meshes/igetis/kerfurOmega_igetisSkin.kerfurOmega_igetisSkin", nullptr },
    { 23, "kerfur_monique",      L"/Game/meshes/kerfurAnthro/kerfurOmega_moniqueSkin.kerfurOmega_moniqueSkin",
       nullptr },
    { 24, "kerfur_krampus",      L"/Game/meshes/krampus/kerfurOmega_krampusSkin.kerfurOmega_krampusSkin",
       nullptr },
    { 25, "kerfur_mynet",        L"/Game/meshes/mynetSkin/kerfurOmega_mynetSkin.kerfurOmega_mynetSkin", nullptr },
    { 26, "kerfur_furfur",       L"/Game/meshes/wendussy/kerfurOmega_furfurSkin.kerfurOmega_furfurSkin",
       nullptr },
    // The four starter scientists ship as one bundle, scientists.pak. UE mounts every pak under
    // LogicMods and assets resolve by their internal package paths, so all the registry needs from a
    // bundle is which skin names its presence vouches for. The bundle stem itself is never offered.
    { 27, "walter_v1sc",         nullptr, "scientists" },
    { 28, "sci_v1sc",            nullptr, "scientists" },
    { 29, "rvi_scientist_v1sc",  nullptr, "scientists" },
    { 30, "luther_v1sc",         nullptr, "scientists" },
};

const ShippedSkin* FindShipped(const std::string& name) {
    for (const ShippedSkin& s : kShipped)
        if (name == s.name) return &s;
    return nullptr;
}

bool IsBundleStem(const std::string& stem) {
    for (const ShippedSkin& s : kShipped)
        if (s.bundle && stem == s.bundle) return true;
    return false;
}

// The pak in `dirW` that provides `skin`: its own <skin>.pak, or the bundle pak listing it; empty when the directory has none.
fs::path PakProvidingSkin(const std::wstring& dirW, const char* skin) {
    std::error_code ec;
    fs::path own = fs::path(dirW) / skin;
    own += L".pak";
    if (fs::is_regular_file(own, ec)) return own;
    if (const ShippedSkin* s = FindShipped(skin); s && s->bundle) {
        fs::path bp = fs::path(dirW) / s->bundle;
        bp += L".pak";
        if (fs::is_regular_file(bp, ec)) return bp;
    }
    return {};
}

bool DirProvidesSkin(const std::wstring& dirW, const char* skin) { return !PakProvidingSkin(dirW, skin).empty(); }

}  // namespace

bool IsValidSkinName(const std::string& name) {
    if (name.empty() || name.size() > 48) return false;
    for (char c : name) {
        const bool ok = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') ||
                        (c >= 'A' && c <= 'Z') || c == '_' || c == '-';
        if (!ok) return false;
    }
    return true;
}

std::span<const ShippedSkin> ShippedSkins() { return kShipped; }

uint8_t ShippedNumber(const std::string& name) {
    const ShippedSkin* s = FindShipped(name);
    return s ? s->number : 0;
}

const char* ShippedName(uint8_t number) {
    for (const ShippedSkin& s : kShipped)
        if (s.number == number) return s.name;
    return nullptr;
}

bool OthersMayLack(const std::string& pick) { return !pick.empty() && ShippedNumber(pick) == 0; }

const char* BackupName(uint8_t number) {
    const char* name = ShippedName(number);
    return name ? name : kNativeSkinName;
}

coop::net::SkinRecord RecordOf(const std::string& pick, const std::string& backup) {
    if (pick.empty()) return {};
    if (const uint8_t number = ShippedNumber(pick)) return {number, 0, {}};
    const uint8_t number = ShippedNumber(backup);
    return {number ? number : ShippedNumber(kNativeSkinName), 1, pick};
}

std::string BackupFrom(const std::string& stored, const std::string& pick) {
    if (ShippedNumber(stored) != 0) return stored;
    if (ShippedNumber(pick) != 0) return pick;
    return kNativeSkinName;
}

const wchar_t* BuiltinSkinPath(const std::string& name) {
    const ShippedSkin* s = FindShipped(name);
    return s ? s->builtinPath : nullptr;
}

std::vector<std::wstring> PakDirs();  // defined below (the LogicMods subdir scan)

std::string PickRandomStarterSkin() {
    // The curated starter set a NEW peer rolls from: exactly these four scientists, picked at
    // random. Names are pak stems, and a name qualifies only when its pak is present, so a fresh
    // install without the bundle still boots with a loadable body. The other scientist skins are
    // installable like any other pak; they are simply not in the roll.
    static constexpr const char* kStarterSkins[] = {
        "walter_v1sc", "sci_v1sc", "rvi_scientist_v1sc", "luther_v1sc",
    };
    std::vector<const char*> present;
    const std::vector<std::wstring> dirs = PakDirs();
    for (const char* s : kStarterSkins) {
        for (const std::wstring& dirW : dirs) {
            if (DirProvidesSkin(dirW, s)) { present.push_back(s); break; }
        }
    }
    if (present.empty()) {
        // The stock body, because reaching here means no starter pak is installed. The retired
        // kDefaultSkinName was itself a pak skin, so naming it here handed a fresh identity a skin
        // that by construction could not resolve either. dr_kel needs no pak.
        UE_LOGI("skin_registry: no starter-list pak present -- new identity falls back to "
                "the stock body '%s'", kNativeSkinName);
        return kNativeSkinName;
    }
    std::mt19937 rng{std::random_device{}()};
    const char* pick = present[rng() % present.size()];
    UE_LOGI("skin_registry: new identity rolled starter skin '%s' (%zu of %zu list skins provided by installed paks)",
            pick, present.size(), std::size(kStarterSkins));
    return pick;
}

std::vector<std::wstring> PakDirs() {
    // ExeDir is <game>/VotV/Binaries/Win64. Model paks auto-mount from ANY subdirectory of
    // <game>/VotV/Content/Paks/LogicMods, since UE mounts the whole tree at startup, so the scan
    // covers every LogicMods SUBDIRECTORY rather than multivoid/ alone: r2modman's shimloader
    // VFS-maps each package's pak dir to LogicMods\<Author>-<Name>\, landing skin paks in a
    // subdir we cannot name in advance. The TOP LEVEL is deliberately excluded -- foreign UE4SS
    // blueprint mods live there (DebugMod.pak), and listing those would offer unloadable
    // garbage. multivoid/ sorts first, by the manual-lane convention and dev deploys, so its
    // entries win the dedupe.
    //
    // coop/mod_environment/mod_environment.cpp reads this SAME directory for the opposite question, "what is
    // here that is NOT ours". Keep the two in agreement: foreign blueprint paks sit at the top
    // level on the manual lane and one level down on the managed one.
    const std::wstring base = ue_wrap::paths::ExeDir();
    if (base.empty()) return {};
    std::error_code ec;
    fs::path logic = fs::path(base).parent_path().parent_path()
                     / L"Content" / L"Paks" / L"LogicMods";
    if (!fs::is_directory(logic, ec)) return {};
    std::vector<std::wstring> dirs;
    fs::path multivoid = logic / L"multivoid";
    if (fs::is_directory(multivoid, ec)) dirs.push_back(multivoid.wstring());
    for (fs::directory_iterator it(logic, ec), end; !ec && it != end; it.increment(ec)) {
        const fs::directory_entry& de = *it;
        if (!de.is_directory(ec)) continue;
        if (de.path() == multivoid) continue;
        dirs.push_back(de.path().wstring());
    }
    return dirs;
}

namespace {
// The write time and the size of the pak that provides `name` in `dirs`, mixed: either changing changes the stamp. 0 for the stock
// body, a builtin, a name no pak provides, and a pak that cannot be read.
uint64_t StampOnDisk(const std::vector<std::wstring>& dirs, const std::string& name) {
    if (name == kNativeSkinName || BuiltinSkinPath(name) || !IsValidSkinName(name)) return 0;
    std::error_code ec;
    for (const std::wstring& dirW : dirs) {
        const fs::path pak = PakProvidingSkin(dirW, name.c_str());
        if (pak.empty()) continue;
        const auto written = fs::last_write_time(pak, ec);
        const uintmax_t size = fs::file_size(pak, ec);
        if (ec) return 0;
        return static_cast<uint64_t>(written.time_since_epoch().count()) ^ (static_cast<uint64_t>(size) * 0x9E3779B97F4A7C15ull);
    }
    return 0;
}
}  // namespace

const std::vector<SkinEntry>& Entries(bool rescan) {
    if (g_scanned && !rescan) return g_entries;
    g_scanned = true;
    g_entries.clear();
    g_entries.push_back({kNativeSkinName});  // the stock body is always offered

    const std::vector<std::wstring> dirs = PakDirs();

    // Builtin kerfur skins: always offered (game assets, no pak).
    std::error_code ec;
    for (const ShippedSkin& s : kShipped)
        if (s.builtinPath) g_entries.push_back({s.name});

    if (dirs.empty()) {
        UE_LOGW("skin_registry: no LogicMods pak subdirectory found -- dr_kel + builtins only");
        return g_entries;
    }
    // First dir wins a stem collision (multivoid/ sorts first -- the dev/manual
    // lane's copy beats a managed duplicate of the same model).
    std::vector<std::string> seen;
    for (const std::wstring& dirW : dirs) {
        for (fs::directory_iterator it(dirW, ec), end; !ec && it != end; it.increment(ec)) {
            const fs::directory_entry& de = *it;
            std::error_code entryEc;
            if (!de.is_regular_file(entryEc)) continue;
            const fs::path& p = de.path();
            std::wstring ext = p.extension().wstring();
            for (wchar_t& c : ext) c = static_cast<wchar_t>(::towlower(c));
            if (ext != L".pak") continue;
            const std::wstring stemW = p.stem().wstring();
            std::string stem;
            stem.reserve(stemW.size());
            bool ascii = true;
            for (wchar_t c : stemW) {
                if (c > 0x7F) { ascii = false; break; }
                stem.push_back(static_cast<char>(c));
            }
            if (!ascii || !IsValidSkinName(stem)) {
                UE_LOGW("skin_registry: pak '%ls' has a non-portable stem -- skipped (allowed: "
                        "[A-Za-z0-9_-], <=48 chars)", p.filename().c_str());
                continue;
            }
            if (stem == kNativeSkinName || BuiltinSkinPath(stem)) {
                UE_LOGW("skin_registry: pak '%ls' shadows a builtin skin name -- skipped "
                        "(rename the pak)", p.filename().c_str());
                continue;
            }
            // A bundle pak contributes its MEMBER skins, never its own stem.
            if (IsBundleStem(stem)) {
                for (const ShippedSkin& s : kShipped) {
                    if (!s.bundle || stem != s.bundle) continue;
                    std::string member(s.name);
                    if (std::find(seen.begin(), seen.end(), member) != seen.end())
                        continue;
                    seen.push_back(member);
                    g_entries.push_back({std::move(member)});
                }
                continue;
            }
            if (std::find(seen.begin(), seen.end(), stem) != seen.end()) continue;
            seen.push_back(stem);
            g_entries.push_back({std::move(stem)});
        }
    }
    for (SkinEntry& e : g_entries) e.stamp = StampOnDisk(dirs, e.name);
    UE_LOGI("skin_registry: %zu skin(s) catalogued (incl. dr_kel) across %zu LogicMods subdir(s)",
            g_entries.size(), dirs.size());
    return g_entries;
}

uint64_t PakStamp(const std::string& name) {
    UE_ASSERT_GAME_THREAD("skins::PakStamp");
    for (const SkinEntry& e : Entries())
        if (e.name == name) return e.stamp;
    return 0;
}

// --- usability: names in by value, verdicts out through a store of their own -------------
// NOTHING SHARED WITH `g_entries`: a rescan `clear()`s and reallocates it, so a verdict kept
// on `SkinEntry` would be written through a vector that moves.
// The game thread's alone (the Profile section's tick and the dev probe's), so a scan and an answer never overlap.
std::vector<std::string>            g_pendingNames;   // asked, not yet answered
std::map<std::string, Usable>       g_verdicts;

void RequestUsabilityScan(std::vector<std::string> names) {
    UE_ASSERT_GAME_THREAD("skins::RequestUsabilityScan");
    g_pendingNames = std::move(names);
    g_verdicts.clear();   // a rescan re-asks: the paks on disk may have changed
}

Usable UsabilityOf(const std::string& name) {
    UE_ASSERT_GAME_THREAD("skins::UsabilityOf");
    const auto it = g_verdicts.find(name);
    return it == g_verdicts.end() ? Usable::Unknown : it->second;
}

void ResolvePending(int budget) {
    UE_ASSERT_GAME_THREAD("skins::ResolvePending (LoadObject)");
    std::vector<std::string> deferred;   // throttled this pass; put back at the END (see below)
    while (budget > 0) {
        if (g_pendingNames.empty()) break;
        std::string name = std::move(g_pendingNames.back());
        g_pendingNames.pop_back();
        // The stock body, because reaching here means no starter pak is installed. The retired
        // kDefaultSkinName was itself a pak skin, so naming it here handed a fresh identity a skin
        // that by construction could not resolve either. dr_kel needs no pak.
        if (name.empty() || name == kNativeSkinName || BuiltinSkinPath(name)) {
            g_verdicts[std::move(name)] = Usable::Yes;
            continue;   // deliberately NOT charged against `budget`
        }
        --budget;
        // WEARABLE, not merely present. `GetSkinMesh` alone is a WEAKER predicate than the
        // apply: a pak carrying a mesh but no `tex_<name>` passes it and then fails to
        // apply, which would show the skin in the picker and refuse it on click. One
        // predicate for the gate, the picker and the fallback.
        const coop::client_model::Wearable w = coop::client_model::CanWearSkin(name);
        if (w == coop::client_model::Wearable::Unknown) {
            // A THROTTLED MISS IS NOT AN ABSENCE. `GetSkinMesh` returns null without asking
            // inside its retry window, and recording that as `No` would hide a perfectly
            // installed skin until the player found the Refresh button.
            //
            // DEFERRED TO THE END, NOT PUT BACK AND ABANDONED. The queue pops from the back, so
            // returning a throttled name to the back re-popped the same one next tick and stalled
            // the WHOLE pass for the length of the retry window -- and the most reliable source of
            // that throttle is local_body's own per-tick probe of the player's current skin, i.e.
            // exactly the state this feature exists for. Hold it aside and keep going.
            deferred.push_back(std::move(name));
            continue;
        }
        const bool ok = (w == coop::client_model::Wearable::Yes);
        if (!ok)
            UE_LOGI("skin_registry: '%s' is listed by a pak but cannot be worn here -- hidden "
                    "from the picker (another mod's pak, or a skin pak for a different game "
                    "version)", name.c_str());
        g_verdicts[std::move(name)] = ok ? Usable::Yes : Usable::No;
    }
    if (!deferred.empty()) {
        g_pendingNames.insert(g_pendingNames.begin(),
                              std::make_move_iterator(deferred.begin()),
                              std::make_move_iterator(deferred.end()));
    }
}

}  // namespace coop::skins
