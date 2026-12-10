// coop/dev/picture_drill_fixtures.cpp -- the host's picture files for the picture drill: three PNGs (256 x 256 RGBA, a pattern of
// their own) written into the host's own Assets folder for each list an arm needs, named mvdrill_<process id>_<n>.png, which the
// game's importAssets lists. The files are removed at the drill's end, only those names in the folders this run named, and the game
// imports once more so its lists forget them. See coop/dev/picture_drill.h.
//
// The import is the game's own call; its end is the POST of a script_gate watch on it, counted here (the call is synchronous, so a
// count read on the tick after the call has the POST in it).

#include "picture_drill_detail.h"

#include "coop/props/printer_models.h"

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
constexpr int32_t kSide = 256;

bool g_armed = false;
uint32_t g_posts = 0;
std::vector<fs::path> g_written;   // the files this run wrote, to remove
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

// A solid colour of its own per (list, n), with a stripe of the inverse across it, so no two pictures share a byte stream.
std::vector<uint8_t> Pixels(MGP::List list, int n) {
    const int k = static_cast<int>(list) * kPerList + n;
    const uint8_t base[3] = {static_cast<uint8_t>(60 + k * 29), static_cast<uint8_t>(200 - k * 17), static_cast<uint8_t>(30 + k * 53)};
    std::vector<uint8_t> px(static_cast<size_t>(kSide) * kSide * 4);
    for (int y = 0; y < kSide; ++y) {
        for (int x = 0; x < kSide; ++x) {
            const bool stripe = ((x + y) % 64) < 8;
            uint8_t* const p = px.data() + (static_cast<size_t>(y) * kSide + x) * 4;
            for (int c = 0; c < 3; ++c) p[c] = stripe ? static_cast<uint8_t>(255 - base[c]) : base[c];
            p[3] = 255;
        }
    }
    return px;
}

bool WritePng(const fs::path& path, MGP::List list, int n) {
    const std::vector<uint8_t> px = Pixels(list, n);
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
    SG::ResolvePendingNames();
    return SG::NameWatchSettled(MGP::ImportAssetsRow(), kTag) && SG::NameWatchLive(MGP::ImportAssetsRow(), kTag);
}

uint32_t Posts() { return g_posts; }

bool Write(const std::vector<MGP::List>& lists) {
    const std::wstring root = coop::printer_models::AssetFolderPath();
    if (root.empty()) {
        Fact("the host's asset folder was not found");
        return false;
    }
    for (const MGP::List list : lists) {
        const fs::path dir = fs::path(root) / FolderOf(list);
        std::error_code ec;
        fs::create_directories(dir, ec);
        if (ec) {
            Fact("the folder '%ls' could not be made (%d)", dir.c_str(), ec.value());
            return false;
        }
        for (int n = 0; n < kPerList; ++n) {
            const fs::path file = dir / Name(n);
            g_written.push_back(file);   // listed first: a file half written is still removed
            if (!WritePng(file, list, n)) {
                Fact("the picture '%ls' could not be written", file.c_str());
                return false;
            }
        }
    }
    Fact("wrote %zu picture file(s) under '%ls'", g_written.size(), root.c_str());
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
    if (g_written.empty()) return;
    size_t gone = 0;
    for (const fs::path& file : g_written) {
        std::error_code ec;
        if (fs::remove(file, ec)) ++gone;
    }
    const size_t wrote = g_written.size();
    g_written.clear();
    const bool imported = Import();
    Fact("removed %zu of %zu picture file(s); the game imported again: %s", gone, wrote, imported ? "yes" : "no");
}

}  // namespace coop::dev::picture_drill::detail::fixture
