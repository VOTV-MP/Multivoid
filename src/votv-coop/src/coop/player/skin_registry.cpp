// coop/player/skin_registry.cpp -- see coop/player/skin_registry.h.

#include "coop/player/skin_registry.h"

#include "coop/player/client_model.h"   // the only authority on "does this mesh exist"
#include "ue_wrap/core/hot_path_guard.h"  // UE_ASSERT_GAME_THREAD -- LoadObject is not free-thread

#include "ue_wrap/core/paths.h"  // ExeDir -- the pak folder is derived from the install dir
#include "ue_wrap/core/log.h"

#include <map>
#include <mutex>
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

// Builtin skins: the game's own anthro-kerfur bodies, loaded by asset path. No pak, and materials
// ship WITH the mesh, so client_model applies no 'tex' MID override for them.
//
// Every entry passed the four-check census: the Skeleton import is kerfurOmegaV1_Skeleton (the
// player-body rig), refskel bone 0 is rootKerfur, every refskel bone exists in the skeleton asset,
// and exactly one SkeletalMesh export is named for the stem (the LoadObject path). Sharing the
// Skeleton asset is not enough -- sk/assbreather points at the same skeleton but its root bone is
// 'rootKerfur_010', a Blender-side duplicate absent from the skeleton, and applying it poisons the
// player AnimInstance so locomotion never recovers across later mesh swaps. The game never loads
// that asset; its antibreather kerfur wears kerfurOmega_antibreatherSkin, which is in this list.
// Re-check those four properties at every game-version re-target before trusting this table.
// kerfurOmega_KelSkin is deliberately absent: dr_kel already provides that look through the
// pristine native mesh.
struct BuiltinSkin { const char* name; const wchar_t* path; };
constexpr BuiltinSkin kBuiltinSkins[] = {
    { "kerfur_omega",          L"/Game/meshes/kerfurAnthro/sk/kerfurOmegaV1.kerfurOmegaV1" },
    { "kerfur_omega_h",        L"/Game/meshes/kerfurAnthro/sk/kerfurOmegaV1_h.kerfurOmegaV1_h" },
    { "kerfur_omega_m",        L"/Game/meshes/kerfurAnthro/sk/kerfurOmegaV1_m.kerfurOmegaV1_m" },
    { "kerfur_omega_nc",       L"/Game/meshes/kerfurAnthro/sk/kerfurOmegaV1_nc.kerfurOmegaV1_nc" },
    { "kerfur_maid",           L"/Game/meshes/kerfurAnthro/sk/KerfurO_maid.KerfurO_maid" },
    { "kerfur_ariral",         L"/Game/meshes/kerfurAnthro/sk/kerfurOmega_ariralSkin.kerfurOmega_ariralSkin" },
    { "kerfur_ariral_suit",    L"/Game/meshes/kerfurAnthro/sk/kerfurOmega_ariralSuitSkin.kerfurOmega_ariralSuitSkin" },
    { "kerfur_keljoy",         L"/Game/meshes/kerfurAnthro/sk/kerfurOmega_keljoySkin.kerfurOmega_keljoySkin" },
    { "kerfur_mannequin",      L"/Game/meshes/kerfurAnthro/sk/kerfurOmega_mannequinSkin.kerfurOmega_mannequinSkin" },
    { "skerfuro",              L"/Game/meshes/kerfurAnthro/sk/skerfuro.skerfuro" },
    { "scrappy_keith",         L"/Game/meshes/kerfurAnthro/sk/ScrappyKeith.ScrappyKeith" },
    { "kerfur_antibreather",   L"/Game/meshes/antibreather/kerfurOmega_antibreatherSkin.kerfurOmega_antibreatherSkin" },
    { "kerfur_argplush",       L"/Game/meshes/arg/oskin/kerfurOmega_argplushSkin.kerfurOmega_argplushSkin" },
    { "kerfur_alien",          L"/Game/meshes/ayyLmaoFigure/kerfurOmega_alienSkin.kerfurOmega_alienSkin" },
    { "kerfur_fleshly",        L"/Game/meshes/bonerman/kerfurOmega_fleshlySkin.kerfurOmega_fleshlySkin" },
    { "kerfur_skeleton",       L"/Game/meshes/bonerman/kerfurOmega_skeletonSkin.kerfurOmega_skeletonSkin" },
    { "kerfur_vargskeleton",   L"/Game/meshes/bonerman/kerfurOmega_vargskeletonSkin.kerfurOmega_vargskeletonSkin" },
    { "kerfur_maxwell",        L"/Game/meshes/dingus/kerfurOmega_maxwellskin.kerfurOmega_maxwellskin" },
    { "kerfur_erie",           L"/Game/meshes/eriePlush/kerfurOmega_erieSkin.kerfurOmega_erieSkin" },
    { "kerfur_erie_v4",        L"/Game/meshes/eriev4/kerfurOmega_erieV4Skin.kerfurOmega_erieV4Skin" },
    { "kerfur_igetis",         L"/Game/meshes/igetis/kerfurOmega_igetisSkin.kerfurOmega_igetisSkin" },
    { "kerfur_monique",        L"/Game/meshes/kerfurAnthro/kerfurOmega_moniqueSkin.kerfurOmega_moniqueSkin" },
    { "kerfur_krampus",        L"/Game/meshes/krampus/kerfurOmega_krampusSkin.kerfurOmega_krampusSkin" },
    { "kerfur_mynet",          L"/Game/meshes/mynetSkin/kerfurOmega_mynetSkin.kerfurOmega_mynetSkin" },
    { "kerfur_furfur",         L"/Game/meshes/wendussy/kerfurOmega_furfurSkin.kerfurOmega_furfurSkin" },
};

// Bundle paks: one .pak carrying several skins -- the four starter scientists ship as one
// scientists.pak. UE mounts every pak under LogicMods and assets resolve by their internal
// package paths, so all the registry needs from a bundle is which skin names its presence
// vouches for. The bundle stem itself is never offered as a skin.
struct SkinBundle { const char* pakStem; const char* members[8]; };
constexpr SkinBundle kSkinBundles[] = {
    { "scientists", { "walter_v1sc", "sci_v1sc", "rvi_scientist_v1sc",
                      "luther_v1sc", nullptr } },
};

const SkinBundle* BundleForStem(const std::string& stem) {
    for (const auto& b : kSkinBundles)
        if (stem == b.pakStem) return &b;
    return nullptr;
}

// The pak in `dirW` that provides `skin`: its own <skin>.pak, or the bundle pak listing it; empty when the directory has none.
fs::path PakProvidingSkin(const std::wstring& dirW, const char* skin) {
    std::error_code ec;
    fs::path own = fs::path(dirW) / skin;
    own += L".pak";
    if (fs::is_regular_file(own, ec)) return own;
    for (const auto& b : kSkinBundles) {
        for (const char* const* m = b.members; *m; ++m) {
            if (std::string(*m) != skin) continue;
            fs::path bp = fs::path(dirW) / b.pakStem;
            bp += L".pak";
            if (fs::is_regular_file(bp, ec)) return bp;
        }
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

const wchar_t* BuiltinSkinPath(const std::string& name) {
    for (const auto& b : kBuiltinSkins)
        if (name == b.name) return b.path;
    return nullptr;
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
    // harness/mod_environment.cpp reads this SAME directory for the opposite question, "what is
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
    for (const auto& de : fs::directory_iterator(logic, ec)) {
        if (!de.is_directory(ec)) continue;
        if (de.path() == multivoid) continue;
        dirs.push_back(de.path().wstring());
    }
    return dirs;
}

const std::vector<SkinEntry>& Entries(bool rescan) {
    if (g_scanned && !rescan) return g_entries;
    g_scanned = true;
    g_entries.clear();
    g_entries.push_back({kNativeSkinName, L""});  // the stock body is always offered

    const std::vector<std::wstring> dirs = PakDirs();

    // Builtin kerfur skins: always offered (game assets, no pak). Preview tile =
    // the same sidecar convention, looked up across the pak dirs by skin name.
    std::error_code ec;
    for (const auto& b : kBuiltinSkins) {
        std::wstring preview;
        for (const std::wstring& dirW : dirs) {
            for (const wchar_t* pext : {L".png", L".bmp"}) {
                fs::path cand = fs::path(dirW) / b.name;
                cand += pext;
                if (fs::is_regular_file(cand, ec)) { preview = cand.wstring(); break; }
            }
            if (!preview.empty()) break;
        }
        g_entries.push_back({b.name, std::move(preview)});
    }

    if (dirs.empty()) {
        UE_LOGW("skin_registry: no LogicMods pak subdirectory found -- dr_kel + builtins only");
        return g_entries;
    }
    // First dir wins a stem collision (multivoid/ sorts first -- the dev/manual
    // lane's copy beats a managed duplicate of the same model).
    std::vector<std::string> seen;
    for (const std::wstring& dirW : dirs) {
        for (const auto& de : fs::directory_iterator(dirW, ec)) {
            if (!de.is_regular_file(ec)) continue;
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
            if (const SkinBundle* bundle = BundleForStem(stem)) {
                for (const char* const* m = bundle->members; *m; ++m) {
                    std::string member(*m);
                    if (std::find(seen.begin(), seen.end(), member) != seen.end())
                        continue;
                    seen.push_back(member);
                    std::wstring preview;
                    for (const wchar_t* pext : {L".png", L".bmp"}) {
                        fs::path cand = p.parent_path() / member;
                        cand += pext;
                        if (fs::is_regular_file(cand, ec)) { preview = cand.wstring(); break; }
                    }
                    g_entries.push_back({std::move(member), std::move(preview)});
                }
                continue;
            }
            if (std::find(seen.begin(), seen.end(), stem) != seen.end()) continue;
            seen.push_back(stem);
            // Preview tile = sibling <stem>.png or <stem>.bmp (user convention).
            std::wstring preview;
            for (const wchar_t* pext : {L".png", L".bmp"}) {
                fs::path cand = p; cand.replace_extension(pext);
                if (fs::is_regular_file(cand, ec)) { preview = cand.wstring(); break; }
            }
            g_entries.push_back({std::move(stem), std::move(preview)});
        }
    }
    UE_LOGI("skin_registry: %zu skin(s) catalogued (incl. dr_kel) across %zu LogicMods subdir(s)",
            g_entries.size(), dirs.size());
    return g_entries;
}

uint64_t PakStamp(const std::string& name) {
    if (name == kNativeSkinName || BuiltinSkinPath(name) || !IsValidSkinName(name)) return 0;
    std::error_code ec;
    for (const std::wstring& dirW : PakDirs()) {
        const fs::path pak = PakProvidingSkin(dirW, name.c_str());
        if (pak.empty()) continue;
        const auto written = fs::last_write_time(pak, ec);
        const uintmax_t size = fs::file_size(pak, ec);
        if (ec) return 0;
        // The write time and the size, mixed: either changing changes the stamp.
        return static_cast<uint64_t>(written.time_since_epoch().count()) ^ (static_cast<uint64_t>(size) * 0x9E3779B97F4A7C15ull);
    }
    return 0;
}

// --- usability: names in from the render thread, verdicts out to it ----------------------
// NOTHING SHARED WITH `g_entries`. The first version put the verdict on `SkinEntry` and had
// the game thread write it, which meant touching a vector the panel `clear()`s and
// reallocates on Refresh -- a heap use-after-free one click wide. The two directions now
// travel separately and the catalog stays render-thread-only, as its header requires.
std::mutex                          g_usableMu;
std::vector<std::string>            g_pendingNames;   // asked, not yet answered
std::map<std::string, Usable>       g_verdicts;
// WHICH SCAN a verdict belongs to. `ResolvePending` releases the lock across the LoadObject --
// it has to, the load is slow -- so a Refresh can clear the store while an answer is in flight,
// and that answer would then land in the NEW epoch describing the OLD catalog. With a vector and
// first-match lookup the stale answer won permanently: a player who installed a pak and pressed
// the one button offered for it kept seeing the skin hidden. The map also retires the linear
// scan the panel ran per entry per frame.
uint64_t                            g_scanEpoch = 0;

void RequestUsabilityScan(std::vector<std::string> names) {
    std::lock_guard<std::mutex> lk(g_usableMu);
    g_pendingNames = std::move(names);
    g_verdicts.clear();   // a rescan re-asks: the paks on disk may have changed
    ++g_scanEpoch;        // ...and answers still in flight belong to the scan before it
}

Usable UsabilityOf(const std::string& name) {
    std::lock_guard<std::mutex> lk(g_usableMu);
    const auto it = g_verdicts.find(name);
    return it == g_verdicts.end() ? Usable::Unknown : it->second;
}

void ResolvePending(int budget) {
    UE_ASSERT_GAME_THREAD("skins::ResolvePending (LoadObject)");
    std::vector<std::string> deferred;   // throttled this pass; put back at the END (see below)
    while (budget > 0) {
        std::string name;
        uint64_t epoch = 0;
        {
            std::lock_guard<std::mutex> lk(g_usableMu);
            if (g_pendingNames.empty()) break;
            name = std::move(g_pendingNames.back());
            g_pendingNames.pop_back();
            epoch = g_scanEpoch;
        }
        // The stock body, because reaching here means no starter pak is installed. The retired
        // kDefaultSkinName was itself a pak skin, so naming it here handed a fresh identity a skin
        // that by construction could not resolve either. dr_kel needs no pak.
        if (name.empty() || name == kNativeSkinName || BuiltinSkinPath(name)) {
            std::lock_guard<std::mutex> lk(g_usableMu);
            if (epoch == g_scanEpoch) g_verdicts[std::move(name)] = Usable::Yes;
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
        std::lock_guard<std::mutex> lk(g_usableMu);
        // ONLY IF THE SCAN IT BELONGS TO IS STILL THE CURRENT ONE. A Refresh during the load
        // above replaced the catalog; this answer describes the one before it.
        if (epoch == g_scanEpoch) g_verdicts[std::move(name)] = ok ? Usable::Yes : Usable::No;
    }
    if (!deferred.empty()) {
        std::lock_guard<std::mutex> lk(g_usableMu);
        g_pendingNames.insert(g_pendingNames.begin(),
                              std::make_move_iterator(deferred.begin()),
                              std::make_move_iterator(deferred.end()));
    }
}

}  // namespace coop::skins
