// coop/dev/picture_drill_fixtures.cpp -- the host's picture files for the picture drill: three PNGs (256 x 256 RGBA, a pattern of
// their own, with a see-through border and bands of alpha) written into the rig's asset folder (the row rig_asset_folder, never the player's own) for each list an arm needs,
// named mvdrill_<process id>_<n>.png, which the game's importAssets lists. The arm's start sweeps the `mvdrill_*.png` a killed run
// left in that folder; the drill's end removes the files this run wrote and the folders it made when they are empty, and the game
// imports once more so its lists forget them. See coop/dev/picture_drill.h.
//
// The import is the game's own call; its end is the POST of a script_gate watch on it, counted here (the call is synchronous, so a
// count read on the tick after the call has the POST in it).

#include "picture_drill_detail.h"

#include "ue_wrap/actors/main_gamemode_pictures.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/world/world_singleton.h"

#include "miniz.h"

#include <windows.h>

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <system_error>

namespace coop::dev::picture_drill::detail::fixture {
namespace {

namespace MGP = ue_wrap::main_gamemode_pictures;
namespace SG  = ue_wrap::script_gate;
namespace fs  = std::filesystem;

constexpr int kTag = 0x50445249;   // 'PDRI'
constexpr int kBorder = 32;        // the see-through border's width, alpha 0
constexpr uint8_t kBorderColour[3] = {200, 80, 140};   // the colour under it: a material that reads no alpha shows it
constexpr uint8_t kBandAlpha[4] = {64, 128, 192, 255};   // the inside's four equal vertical bands, left to right

bool g_armed = false;
uint32_t g_posts = 0;
std::vector<fs::path> g_written;   // the files this run wrote, to remove
std::vector<fs::path> g_made;      // the folders this run made, outermost first
bool g_ended = false;

void OnImportPost(const SG::Call&) { ++g_posts; }

const wchar_t* FolderOf(MGP::List list) {
    switch (list) {
    case MGP::List::Posters: return L"posters";
    case MGP::List::Rugs: return L"rugs";
    case MGP::List::Flags: return L"flags";
    case MGP::List::PicsH: return L"paintings\\h";
    case MGP::List::PicsS: return L"paintings\\s";
    case MGP::List::PicsV: return L"paintings\\v";
    case MGP::List::PicsT: return L"paintings\\t";
    }
    return L"";
}

// The name a fixture has: mvdrill_<digits>_<digits>.png, whoever's process id it carries.
bool IsFixtureName(const std::wstring& name) {
    const std::wstring head = L"mvdrill_", tail = L".png";
    if (name.size() <= head.size() + tail.size() || name.compare(0, head.size(), head) != 0 ||
        name.compare(name.size() - tail.size(), tail.size(), tail) != 0)
        return false;
    int underscores = 0;
    for (size_t i = head.size(); i + tail.size() < name.size(); ++i) {
        if (name[i] == L'_') ++underscores;
        else if (name[i] < L'0' || name[i] > L'9') return false;
    }
    return underscores == 1;
}

// A killed run's fixtures: every file of that name shape in `dir`, nothing else.
size_t SweepOrphans(const fs::path& dir) {
    size_t gone = 0;
    std::error_code ec;
    for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
        if (!it->is_regular_file(ec) || !IsFixtureName(it->path().filename().wstring())) continue;
        if (fs::remove(it->path(), ec)) ++gone;
    }
    return gone;
}

// `dir` made, the folders it needed that were missing remembered (outermost first) so End removes them again.
bool MakeFolder(const fs::path& root, const fs::path& dir) {
    std::error_code ec;
    fs::path at = root;
    for (const fs::path& part : fs::path(dir).lexically_relative(root)) {
        at /= part;
        if (fs::exists(at, ec)) continue;
        if (!fs::create_directory(at, ec) || ec) return false;
        g_made.push_back(at);
    }
    return true;
}

bool WritePng(const fs::path& path, MGP::List list, int n, int variant) {
    const std::vector<uint8_t> px = Pixels(list, n, variant, SaltOf(::GetCurrentProcessId()));
    size_t len = 0;
    void* const png = tdefl_write_image_to_png_file_in_memory(px.data(), kSide, kSide, 4, &len);
    if (!png || len == 0) {
        if (png) mz_free(png);
        return false;
    }
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out.write(static_cast<const char*>(png), static_cast<std::streamsize>(len));
    out.flush();
    const bool ok = out.good();
    mz_free(png);
    return ok;
}

}  // namespace

// A solid colour of its own per (list, n, variant), with a stripe of the inverse across it, so no two pictures share a byte stream.
// The host's process id shifts the colours, so no run's picture has the bytes, and so the id, of an earlier run's kept file.
// Variant 1 is the same picture's file written again with another pattern (the refresh arms). The alpha is the same in every one.
std::vector<uint8_t> Pixels(MGP::List list, int n, int variant, uint32_t salt) {
    const int k = static_cast<int>(list) * kPerList + n + variant * 40;
    const uint8_t base[3] = {static_cast<uint8_t>(60 + k * 29 + (salt >> 8)), static_cast<uint8_t>(200 - k * 17 + (salt >> 16)),
                             static_cast<uint8_t>(30 + k * 53 + (salt >> 24))};
    std::vector<uint8_t> px(static_cast<size_t>(kSide) * kSide * 4);
    for (int y = 0; y < kSide; ++y) {
        for (int x = 0; x < kSide; ++x) {
            const bool stripe = ((x + y) % 64) < 8;
            const bool border = x < kBorder || y < kBorder || x >= kSide - kBorder || y >= kSide - kBorder;
            uint8_t* const p = px.data() + (static_cast<size_t>(y) * kSide + x) * 4;
            for (int c = 0; c < 3; ++c)
                p[c] = border ? kBorderColour[c] : stripe ? static_cast<uint8_t>(255 - base[c]) : base[c];
            p[3] = border ? 0 : kBandAlpha[(x - kBorder) / ((kSide - 2 * kBorder) / 4)];
        }
    }
    return px;
}

uint32_t SaltOf(uint32_t processId) { return processId * 2654435761u; }   // a multiplicative hash of the id

std::wstring Name(int n) {
    wchar_t buf[64];
    std::swprintf(buf, sizeof(buf) / sizeof(buf[0]), L"mvdrill_%lu_%d.png", static_cast<unsigned long>(::GetCurrentProcessId()), n);
    return buf;
}

void ArmWatch() {
    if (g_armed) return;
    g_armed = true;
    if (!SG::WatchName(MGP::ImportAssetsRow(), kTag, nullptr, &OnImportPost))
        UE_LOGE("picture drill: the watch on importAssets was refused -- the fixtures' import cannot be waited for");
}

bool WatchReady() {
    return SG::NameWatchLive(MGP::ImportAssetsRow(), kTag);
}

uint32_t Posts() { return g_posts; }

bool Write(const std::wstring& root, const std::vector<MGP::List>& lists) {
    std::error_code rootEc;
    if (root.empty() || !fs::is_directory(root, rootEc)) {
        Fact("the rig's asset folder '%ls' is not a folder", root.c_str());
        return false;
    }
    size_t swept = 0;
    for (const MGP::List list : {MGP::List::Posters, MGP::List::Rugs, MGP::List::Flags, MGP::List::PicsH, MGP::List::PicsS,
                                 MGP::List::PicsV, MGP::List::PicsT})
        swept += SweepOrphans(fs::path(root) / FolderOf(list));
    if (swept) Fact("swept %zu fixture file(s) a killed run left in '%ls'", swept, root.c_str());
    for (const MGP::List list : lists) {
        const fs::path dir = fs::path(root) / FolderOf(list);
        if (!MakeFolder(fs::path(root), dir)) {
            Fact("the folder '%ls' could not be made", dir.c_str());
            return false;
        }
        for (int n = 0; n < kPerList; ++n) {
            const fs::path file = dir / Name(n);
            g_written.push_back(file);   // listed first: a file half written is still removed
            if (!WritePng(file, list, n, 0)) {
                Fact("the picture '%ls' could not be written", file.c_str());
                return false;
            }
        }
    }
    Fact("wrote %zu picture file(s) under '%ls'", g_written.size(), root.c_str());
    return true;
}

bool Add(const std::wstring& root, MGP::List list, int n) {
    const fs::path file = fs::path(root) / FolderOf(list) / Name(n);
    g_written.push_back(file);
    if (!WritePng(file, list, n, 0)) {
        Fact("the picture '%ls' could not be written", file.c_str());
        return false;
    }
    Fact("wrote picture %d into list %u", n, static_cast<unsigned>(list));
    return true;
}

bool Rewrite(const std::wstring& root, const std::vector<MGP::List>& lists, int n) {
    for (const MGP::List list : lists) {
        const fs::path file = fs::path(root) / FolderOf(list) / Name(n);
        if (!WritePng(file, list, n, 1)) {
            Fact("the picture '%ls' could not be written again", file.c_str());
            return false;
        }
    }
    Fact("wrote picture %d again with another pattern in %zu list(s)", n, lists.size());
    return true;
}

bool Import() {
    void* const gm = ue_wrap::world_singleton::Gamemode();
    void* const fn = ue_wrap::facts::Resolve(MGP::ImportAssetsRow()).Fn();
    ue_wrap::ParamFrame f(fn);
    return gm && fn && f.valid() && ue_wrap::Call(gm, f);
}

bool Listed(MGP::List list, int n) {
    return MGP::FindName(list, ue_wrap::fname_utils::StringToFName(Name(n))) >= 0;
}

void End() {
    if (g_ended) return;
    g_ended = true;
    if (g_written.empty() && g_made.empty()) return;
    size_t gone = 0;
    for (const fs::path& file : g_written) {
        std::error_code ec;
        if (fs::remove(file, ec)) ++gone;
    }
    const size_t wrote = g_written.size();
    g_written.clear();
    size_t dirs = 0;
    for (auto it = g_made.rbegin(); it != g_made.rend(); ++it) {   // innermost first: only a folder that is empty goes
        std::error_code ec;
        if (fs::is_empty(*it, ec) && !ec && fs::remove(*it, ec)) ++dirs;
    }
    g_made.clear();
    const bool imported = Import();
    Fact("removed %zu of %zu picture file(s) and %zu empty folder(s); the game imported again: %s", gone, wrote, dirs,
         imported ? "yes" : "no");
}

}  // namespace coop::dev::picture_drill::detail::fixture
