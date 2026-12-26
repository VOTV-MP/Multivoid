// coop/player/skin_registry.cpp -- see coop/player/skin_registry.h.

#include "coop/player/skin_registry.h"

#include "coop/dev/own_skin_red.h"  // [dev] the drill's red arm of the record

#include "ue_wrap/core/asset_registry.h"
#include "ue_wrap/core/hot_path_guard.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/paths.h"  // ExeDir -- the pak folder is derived from the install dir
#include "ue_wrap/core/reflection.h"

#include <algorithm>
#include <chrono>
#include <cstring>
#include <cwchar>
#include <filesystem>
#include <iterator>
#include <random>   // PickRandomStarterSkin -- one roll per NEW identity (boot path)
#include <utility>

namespace coop::skins {

namespace {
namespace fs = std::filesystem;
namespace R  = ue_wrap::reflection;
namespace AR = ue_wrap::asset_registry;

// The folder every converter pak cooks its packages into.
constexpr const wchar_t* kSkinRoot = L"/Game/Mods/VOTVCoop";
// An asset list that cannot be read is asked again no sooner than this, so that it never costs a scan a tick.
constexpr std::chrono::seconds kAskAgainAfter{30};

std::vector<SkinEntry> g_list;  // the whole catalog, written once, when the registry has answered
bool g_listed = false;
uint64_t g_pakStamp = 0;        // StampOfPaks as the list was read

// The curated starter set a NEW peer rolls from: the four scientists.
constexpr const char* kStarterSkins[] = {
    "walter_v1sc", "sci_v1sc", "rvi_scientist_v1sc", "luther_v1sc",
};

// The form of a skin file's name: this, then this many hex digits of the file's id. A server's skin on another player
// has the second prefix, of the same length.
constexpr const char kFilePrefix[] = "file-";
constexpr const char kHostPrefix[] = "host-";
constexpr size_t kFilePrefixLen = sizeof(kFilePrefix) - 1;
static_assert(sizeof(kHostPrefix) == sizeof(kFilePrefix), "the two prefixes share one length");
constexpr size_t kFileHexLen = 40;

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
    {  1, kNativeSkinName,       nullptr },
    {  2, "kerfur_omega",        L"/Game/meshes/kerfurAnthro/sk/kerfurOmegaV1.kerfurOmegaV1" },
    {  3, "kerfur_omega_h",      L"/Game/meshes/kerfurAnthro/sk/kerfurOmegaV1_h.kerfurOmegaV1_h" },
    {  4, "kerfur_omega_m",      L"/Game/meshes/kerfurAnthro/sk/kerfurOmegaV1_m.kerfurOmegaV1_m" },
    {  5, "kerfur_omega_nc",     L"/Game/meshes/kerfurAnthro/sk/kerfurOmegaV1_nc.kerfurOmegaV1_nc" },
    // The omega body; its dress is a second mesh over it (coop/player/skin_effects).
    {  6, "kerfur_maid",         L"/Game/meshes/kerfurAnthro/sk/kerfurOmegaV1.kerfurOmegaV1" },
    {  7, "kerfur_ariral",       L"/Game/meshes/kerfurAnthro/sk/kerfurOmega_ariralSkin.kerfurOmega_ariralSkin" },
    {  8, "kerfur_ariral_suit",
       L"/Game/meshes/kerfurAnthro/sk/kerfurOmega_ariralSuitSkin.kerfurOmega_ariralSuitSkin" },
    {  9, "kerfur_keljoy",       L"/Game/meshes/kerfurAnthro/sk/kerfurOmega_keljoySkin.kerfurOmega_keljoySkin" },
    { 10, "kerfur_mannequin",
       L"/Game/meshes/kerfurAnthro/sk/kerfurOmega_mannequinSkin.kerfurOmega_mannequinSkin" },
    { 11, "skerfuro",            L"/Game/meshes/kerfurAnthro/sk/skerfuro.skerfuro" },
    { 12, "scrappy_keith",       L"/Game/meshes/kerfurAnthro/sk/ScrappyKeith.ScrappyKeith" },
    { 13, "kerfur_antibreather",
       L"/Game/meshes/antibreather/kerfurOmega_antibreatherSkin.kerfurOmega_antibreatherSkin" },
    { 14, "kerfur_argplush",     L"/Game/meshes/arg/oskin/kerfurOmega_argplushSkin.kerfurOmega_argplushSkin" },
    { 15, "kerfur_alien",        L"/Game/meshes/ayyLmaoFigure/kerfurOmega_alienSkin.kerfurOmega_alienSkin" },
    { 16, "kerfur_fleshly",      L"/Game/meshes/bonerman/kerfurOmega_fleshlySkin.kerfurOmega_fleshlySkin" },
    { 17, "kerfur_skeleton",     L"/Game/meshes/bonerman/kerfurOmega_skeletonSkin.kerfurOmega_skeletonSkin" },
    { 18, "kerfur_vargskeleton",
       L"/Game/meshes/bonerman/kerfurOmega_vargskeletonSkin.kerfurOmega_vargskeletonSkin" },
    { 19, "kerfur_maxwell",      L"/Game/meshes/dingus/kerfurOmega_maxwellskin.kerfurOmega_maxwellskin" },
    { 20, "kerfur_erie",         L"/Game/meshes/eriePlush/kerfurOmega_erieSkin.kerfurOmega_erieSkin" },
    { 21, "kerfur_erie_v4",      L"/Game/meshes/eriev4/kerfurOmega_erieV4Skin.kerfurOmega_erieV4Skin" },
    { 22, "kerfur_igetis",       L"/Game/meshes/igetis/kerfurOmega_igetisSkin.kerfurOmega_igetisSkin" },
    { 23, "kerfur_monique",      L"/Game/meshes/kerfurAnthro/kerfurOmega_moniqueSkin.kerfurOmega_moniqueSkin" },
    { 24, "kerfur_krampus",      L"/Game/meshes/krampus/kerfurOmega_krampusSkin.kerfurOmega_krampusSkin" },
    { 25, "kerfur_mynet",        L"/Game/meshes/mynetSkin/kerfurOmega_mynetSkin.kerfurOmega_mynetSkin" },
    { 26, "kerfur_furfur",       L"/Game/meshes/wendussy/kerfurOmega_furfurSkin.kerfurOmega_furfurSkin" },
    // The four starter scientists ship in scientists.pak.
    { 27, "walter_v1sc",         nullptr },
    { 28, "sci_v1sc",            nullptr },
    { 29, "rvi_scientist_v1sc",  nullptr },
    { 30, "luther_v1sc",         nullptr },
};

// Names compare without case, as the engine's names do.
bool SameName(const std::string& a, const std::string& b) { return ::_stricmp(a.c_str(), b.c_str()) == 0; }

const ShippedSkin* FindShipped(const std::string& name) {
    for (const ShippedSkin& s : kShipped)
        if (::_stricmp(name.c_str(), s.name) == 0) return &s;
    return nullptr;
}

// Where a skin's pak can lie: <game>/VotV/Content/Paks/LogicMods and every folder under it, the whole tree being
// mounted at startup. The top level comes first; the mod's own folder, multivoid/, and a mod manager's per-package
// folders (LogicMods\<Author>-<Name>\) are under it.
std::vector<std::wstring> PakDirs() {
    const std::wstring base = ue_wrap::paths::ExeDir();  // <game>/VotV/Binaries/Win64
    if (base.empty()) return {};
    std::error_code ec;
    const fs::path logic = fs::path(base).parent_path().parent_path() / L"Content" / L"Paks" / L"LogicMods";
    if (!fs::is_directory(logic, ec)) return {};
    std::vector<std::wstring> dirs{logic.wstring()};
    for (fs::recursive_directory_iterator it(logic, fs::directory_options::skip_permission_denied, ec), end;
         !ec && it != end; it.increment(ec)) {
        std::error_code entry;
        if (it->is_directory(entry)) dirs.push_back(it->path().wstring());
    }
    return dirs;
}

// One number over every .pak under LogicMods and its folders: its file name, size and write time. A sum, so the order
// the folders are walked in does not matter.
uint64_t StampOfPaks() {
    constexpr uint64_t kOffset = 0xcbf29ce484222325ull, kPrime = 0x100000001b3ull;  // FNV-1a
    uint64_t sum = kOffset;  // so that a pak skin's stamp is not the 0 of a skin with no pak
    for (const std::wstring& dir : PakDirs()) {
        std::error_code ec;
        for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
            const fs::path& p = it->path();
            if (::_wcsicmp(p.extension().c_str(), L".pak") != 0) continue;
            uint64_t h = kOffset;
            for (wchar_t c : p.filename().wstring()) h = (h ^ static_cast<uint64_t>(c)) * kPrime;
            std::error_code entry;
            h = (h ^ static_cast<uint64_t>(fs::file_size(p, entry))) * kPrime;
            h = (h ^ static_cast<uint64_t>(fs::last_write_time(p, entry).time_since_epoch().count())) * kPrime;
            sum += h;
        }
    }
    return sum;
}

// dr_kel and the builtin skins, in number order: what the catalog holds before the registry has answered. Its own
// list, so a caller walking it is not disturbed when a later call reads the whole one.
const std::vector<SkinEntry>& GameSkins() {
    static const std::vector<SkinEntry> kSkins = [] {
        std::vector<SkinEntry> v;
        for (const ShippedSkin& s : kShipped)
            if (s.builtinPath || SameName(s.name, kNativeSkinName)) v.push_back({s.name, {}});
        return v;
    }();
    return kSkins;
}

// The pak skins the registry lists under the root, the shipped ones by number and the rest by name. False when the
// registry cannot be read. A mesh that is no skin is said with its reason and left out.
bool ReadPakSkins(std::vector<SkinEntry>& out) {
    const size_t prefix = std::wcslen(kSkinRoot) + 1;  // the root and its slash: what stands before a package's leaf
    struct Mesh {
        std::wstring leaf, object;  // the package's leaf and the mesh's object name
        int count;                  // how many skeletal meshes that package holds
    };
    std::vector<Mesh> meshes;
    std::vector<std::wstring> textures;  // the leaves of the packages that hold a texture of their own name
    const int rows = AR::Visit(kSkinRoot, false, [&](const AR::Row& row) {
        const bool mesh = R::NameEquals(row.cls, L"SkeletalMesh");
        if (!mesh && !R::NameEquals(row.cls, L"Texture2D")) return;
        const std::wstring package = R::ToString(row.package);
        if (package.size() <= prefix) return;
        const std::wstring leaf = package.substr(prefix);
        if (!mesh) {
            if (::_wcsicmp(R::ToString(row.asset).c_str(), leaf.c_str()) == 0) textures.push_back(leaf);
            return;
        }
        const auto same = std::find_if(meshes.begin(), meshes.end(), [&](const Mesh& m) {
            return ::_wcsicmp(m.leaf.c_str(), leaf.c_str()) == 0;
        });
        if (same != meshes.end()) ++same->count;
        else meshes.push_back({leaf, R::ToString(row.asset), 1});
    });
    if (rows < 0) return false;

    for (Mesh& m : meshes) {
        std::string name;
        for (wchar_t c : m.leaf) name.push_back(c <= 0x7F ? static_cast<char>(c) : '?');  // '?' is in no skin name
        const std::wstring texture = L"tex_" + m.leaf;
        const char* why = nullptr;
        if (!IsValidSkinName(name))
            why = "its package name is not a skin name ([A-Za-z0-9_-], up to 48 characters)";
        else if (SameName(name, kNativeSkinName) || BuiltinSkinPath(name))
            why = "it carries the name of one of the game's own skins";
        else if (IsBuiltSkin(name))
            why = "its name is the form of a skin file's";
        else if (m.count > 1)
            why = "its package holds more than one skeletal mesh";
        else if (std::none_of(textures.begin(), textures.end(), [&](const std::wstring& t) {
                     return ::_wcsicmp(t.c_str(), texture.c_str()) == 0;
                 }))
            why = "there is no texture tex_<its name> in a package of that name";
        if (why) {
            UE_LOGW("skin_registry: '%ls' under %ls is not listed: %s", m.leaf.c_str(), kSkinRoot, why);
            continue;
        }
        out.push_back({std::move(name), std::move(m.object)});
    }
    std::sort(out.begin(), out.end(), [](const SkinEntry& a, const SkinEntry& b) {
        const uint8_t na = ShippedNumber(a.name), nb = ShippedNumber(b.name);
        if (na && nb) return na < nb;
        if (na || nb) return na != 0;
        return ::_stricmp(a.name.c_str(), b.name.c_str()) < 0;
    });
    return true;
}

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

namespace {

// `prefix` and 40 hex digits, in any case.
bool HasIdForm(const std::string& name, const char* prefix) {
    if (name.size() != kFilePrefixLen + kFileHexLen || ::_strnicmp(name.c_str(), prefix, kFilePrefixLen) != 0)
        return false;
    for (size_t i = kFilePrefixLen; i < name.size(); ++i) {
        const char c = name[i];
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'))) return false;
    }
    return true;
}

std::string IdName(const char* prefix, std::span<const uint8_t> id) {
    static const char kDigits[] = "0123456789abcdef";
    std::string out = prefix;
    for (size_t i = 0; i < kFileHexLen / 2 && i < id.size(); ++i) {
        out.push_back(kDigits[id[i] >> 4]);
        out.push_back(kDigits[id[i] & 0xF]);
    }
    return out;
}

}  // namespace

bool IsFileSkin(const std::string& name) { return HasIdForm(name, kFilePrefix); }
std::string FileSkinName(std::span<const uint8_t> id) { return IdName(kFilePrefix, id); }
bool IsHostSkin(const std::string& name) { return HasIdForm(name, kHostPrefix); }
std::string HostSkinName(std::span<const uint8_t> id) { return IdName(kHostPrefix, id); }
bool IsBuiltSkin(const std::string& name) { return IsFileSkin(name) || IsHostSkin(name); }

bool OthersMayLack(const std::string& pick) { return !pick.empty() && ShippedNumber(pick) == 0; }

Group GroupOf(const std::string& name) {
    const uint8_t number = ShippedNumber(name);
    if (!number) return Group::Yours;   // a pak's skin, or a skin file
    const bool game = BuiltinSkinPath(name) || number == ShippedNumber(kNativeSkinName);
    return game ? Group::Game : Group::Scientists;
}

const char* BackupName(uint8_t number) {
    const char* name = ShippedName(number);
    return name ? name : kNativeSkinName;
}

coop::net::SkinRecord RecordOf(const std::string& pick, const std::string& backup, const std::string& serverId) {
    if (pick.empty()) return {};
    if (const uint8_t number = ShippedNumber(pick)) return {number, 0, {}};
    const uint8_t shipped = ShippedNumber(backup);
    const uint8_t number = shipped ? shipped : ShippedNumber(kNativeSkinName);
    if (IsFileSkin(pick) && !coop::dev::own_skin_red::Is(coop::dev::own_skin_red::Arm::Name)) {
        if (serverId.size() == coop::net::kSkinIdBytes) return {number, coop::net::kSkinTagServer, serverId};
        return {number, coop::net::kSkinTagOwn, {}};
    }
    return {number, coop::net::kSkinTagPak, pick};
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

bool IsStarterSkin(const std::string& name) {
    if (SameName(name, kNativeSkinName)) return true;
    for (const char* s : kStarterSkins)
        if (SameName(name, s)) return true;
    return false;
}

std::string PickRandomStarterSkin() {
    // Exactly the four of kStarterSkins, picked at random, when the pak that carries them is
    // installed. The other scientist skins are installable like any other pak; they are simply
    // not in the roll.
    bool installed = false;
    std::error_code ec;
    for (const std::wstring& dirW : PakDirs())
        installed = installed || fs::is_regular_file(fs::path(dirW) / L"scientists.pak", ec);
    if (!installed) {
        // The stock body needs no pak.
        UE_LOGI("skin_registry: no starter-list pak present -- new identity falls back to "
                "the stock body '%s'", kNativeSkinName);
        return kNativeSkinName;
    }
    std::mt19937 rng{std::random_device{}()};
    const char* pick = kStarterSkins[rng() % std::size(kStarterSkins)];
    UE_LOGI("skin_registry: new identity rolled starter skin '%s'", pick);
    return pick;
}

const std::vector<SkinEntry>& Entries() {
    UE_ASSERT_GAME_THREAD("skins::Entries");
    if (g_listed) return g_list;
    using Clock = std::chrono::steady_clock;
    const auto us = [](Clock::duration d) {
        return static_cast<long long>(std::chrono::duration_cast<std::chrono::microseconds>(d).count());
    };
    const Clock::time_point start = Clock::now();
    static Clock::time_point s_askAgain{};
    if (start < s_askAgain) return GameSkins();
    s_askAgain = start + kAskAgainAfter;
    const bool scanned = AR::Scan(kSkinRoot);
    const Clock::time_point read = Clock::now();
    std::vector<SkinEntry> paks;
    if (!scanned || !ReadPakSkins(paks)) {
        static bool s_said = false;
        if (!s_said)
            UE_LOGW("skin_registry: the game's asset list cannot be read -- only dr_kel and the game's own bodies are "
                    "listed, and it is asked again no sooner than %lld s later",
                    static_cast<long long>(kAskAgainAfter.count()));
        s_said = true;
        return GameSkins();
    }
    const Clock::time_point done = Clock::now();
    g_list = GameSkins();
    g_list.insert(g_list.end(), paks.begin(), paks.end());
    g_pakStamp = StampOfPaks();
    g_listed = true;
    UE_LOGI("skin_registry: %zu skin(s): %zu of the game, %zu from paks (scan %lld us, read %lld us)", g_list.size(),
            GameSkins().size(), paks.size(), us(read - start), us(done - read));
    return g_list;
}

bool Listed() {
    UE_ASSERT_GAME_THREAD("skins::Listed");
    return g_listed;
}

const SkinEntry* FindEntry(const std::string& name) {
    for (const SkinEntry& e : Entries())
        if (SameName(e.name, name)) return &e;
    return nullptr;
}

uint64_t PakStamp(const std::string& name) {
    UE_ASSERT_GAME_THREAD("skins::PakStamp");
    const SkinEntry* const e = FindEntry(name);
    return e && !e->meshObject.empty() ? g_pakStamp : 0;
}

}  // namespace coop::skins
