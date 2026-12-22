// ui/skin_thumbs.cpp -- see ui/skin_thumbs.h.

#include "ui/skin_thumbs.h"

#include "coop/player/skin_preview.h"
#include "coop/player/skin_registry.h"

#include "ue_wrap/actors/puppet.h"
#include "ue_wrap/core/gc_pin.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/paths.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/png_codec.h"
#include "ue_wrap/engine/scene_capture.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/world_identity.h"

#include <windows.h>

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>

namespace ui::skin_thumbs {
namespace {

namespace SC = ue_wrap::scene_capture;
namespace SP = coop::skin_preview;
namespace R  = ue_wrap::reflection;
namespace fs = std::filesystem;

constexpr int kPixels = 128;            // a picture's width and height
constexpr float kFovDeg = 30.f;         // the capture's field of view
constexpr float kAimBelowTop = 0.2f;    // the camera looks this far below the mesh box's top, as a fraction of its height
constexpr float kViewFraction = 0.45f;  // the share of the box's height, from its top, the view is to hold
constexpr int kBakeVersion = 1;         // part of a file's name: a change of the look above is a new version

struct Entry {
    std::string name;
    std::wstring path;                  // the file this skin's picture has now, whether or not it exists
    State state = State::Queued;
    ue_wrap::GcPin texture;             // the picture's texture, once built
    int32_t textureIdx = -1;
    bool textureTried = false;          // a texture build that failed is not asked again for this file
    const char* why = "";               // a literal: what made the picture fail, for WhyOf
};

std::vector<Entry> g_entries;
int g_active = -1;                      // the entry being baked
uint64_t g_tick = 0;
uint64_t g_wornTick = 0;                // the tick the mannequin was first seen wearing the active skin; 0 = not yet
double g_requestAt = 0.0;               // QPC ms the active skin was first asked for
ue_wrap::scene_capture::Rig g_base, g_unlit;
std::atomic<bool> g_worldChanged{false};

// Game thread, inside the world identity's refresh: only the flag is stored.
void OnWorldChange() noexcept { g_worldChanged.store(true, std::memory_order_release); }

double QpcMs() {
    static const double perMs = [] {
        LARGE_INTEGER f{};
        ::QueryPerformanceFrequency(&f);
        return static_cast<double>(f.QuadPart) / 1000.0;
    }();
    LARGE_INTEGER c{};
    ::QueryPerformanceCounter(&c);
    return static_cast<double>(c.QuadPart) / perMs;
}

void Listen() {
    static const bool listening = ue_wrap::world_identity::AddWorldChangeListener(&OnWorldChange);
    (void)listening;
}

Entry* Find(const std::string& name) {
    for (Entry& e : g_entries)
        if (e.name == name) return &e;
    return nullptr;
}

std::wstring CacheDir() {
    const std::wstring data = ue_wrap::paths::ModDataDir();
    return data.empty() ? std::wstring() : (fs::path(data) / L"skin_thumbs").wstring();
}

// <dir>/<skin>.v<version>.<pak stamp>.png
std::wstring PathFor(const std::wstring& dir, const std::string& name) {
    wchar_t tail[48];
    std::swprintf(tail, sizeof(tail) / sizeof(tail[0]), L".v%d.%016llx.png", kBakeVersion,
                  static_cast<unsigned long long>(coop::skins::PakStamp(name)));
    return (fs::path(dir) / (std::wstring(name.begin(), name.end()) + tail)).wstring();   // a skin name is [A-Za-z0-9_-]
}

bool FileHasBytes(const std::wstring& path) {
    std::error_code ec;
    return fs::is_regular_file(path, ec) && fs::file_size(path, ec) > 0;
}

// A world change: the picture in progress is given up (its mannequin and capture actors are gone with the world) and every
// texture is let go, to be built again from the files.
void TakeWorldChange() {
    if (!g_worldChanged.exchange(false, std::memory_order_acq_rel)) return;
    g_base.Destroy();
    g_unlit.Destroy();
    for (Entry& e : g_entries) {
        e.texture.Release();
        e.textureIdx = -1;
        e.textureTried = false;
        if (e.state == State::Baking) e.state = State::Queued;
    }
    g_active = -1;
    g_wornTick = 0;
}

// Takes `e`'s skin picture with the mannequin as it stands: both rigs made, aimed, shot and composited, encoded and kept.
// False, said, when a step fails.
bool Bake(Entry& e, double applyMs) {
    void* const mannequin = SP::Mannequin();
    if (!mannequin) {
        e.why = "the mannequin was gone at the shot";
        return false;
    }
    const ue_wrap::FLinearColor clear{0.15f, 0.15f, 0.18f, 1.f};
    ue_wrap::scene_capture::Framing framing;
    std::vector<uint8_t> pixels, png;
    const double t0 = QpcMs();
    const bool made = g_base.Create(kPixels, kPixels, kFovDeg, clear, SC::BaseConfig()) &&
                      g_unlit.Create(kPixels, kPixels, kFovDeg, clear, SC::UnlitConfig());
    const bool framed = made &&
                        SC::FrameTop(mannequin, ue_wrap::puppet::GetMeshPlayerVisibleComponent(mannequin), kAimBelowTop, kViewFraction,
                                     kFovDeg, framing) &&
                        g_base.Aim(mannequin, framing.location, framing.rotation) &&
                        g_unlit.Aim(mannequin, framing.location, framing.rotation);
    const bool shot = framed && SC::Shoot2(g_base, g_unlit, pixels);
    g_base.Destroy();
    g_unlit.Destroy();
    const double t1 = QpcMs();
    if (!shot || !ue_wrap::png_codec::EncodePng(pixels.data(), kPixels, kPixels, png)) {
        e.why = !made ? "the capture rigs could not be made" : !framed ? "the mannequin could not be framed (its place or its mesh's bounds)"
                : !shot ? "the two-pass shot or its readback failed" : "the picture could not be encoded";
        UE_LOGW("skin_thumbs: the picture of '%s' could not be made (%s)", e.name.c_str(), e.why);
        return false;
    }
    const std::wstring tmp = e.path + L".tmp";
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        out.write(reinterpret_cast<const char*>(png.data()), static_cast<std::streamsize>(png.size()));
        if (!out) {
            e.why = "the picture file could not be written";
            UE_LOGW("skin_thumbs: the picture of '%s' could not be written", e.name.c_str());
            return false;
        }
    }
    std::error_code ec;
    fs::rename(tmp, e.path, ec);
    if (ec) {
        e.why = "the picture file could not be put in place";
        UE_LOGW("skin_thumbs: the picture of '%s' could not be put in place (%s)", e.name.c_str(), ec.message().c_str());
        return false;
    }
    // The skin's earlier files, of another pak stamp or another version, are no use now.
    const std::wstring prefix = std::wstring(e.name.begin(), e.name.end()) + L".v";
    for (fs::directory_iterator it(fs::path(e.path).parent_path(), ec), end; !ec && it != end; it.increment(ec)) {
        const fs::directory_entry& de = *it;
        std::error_code entryEc;
        const std::wstring file = de.path().filename().wstring();
        if (file.compare(0, prefix.size(), prefix) == 0 && de.path() != fs::path(e.path)) fs::remove(de.path(), entryEc);
    }
    const double t2 = QpcMs();
    UE_LOGI("skin_thumbs: baked '%s' apply=%.1f shoot2=%.1f encode=%.1f bytes=%zu", e.name.c_str(), applyMs, t1 - t0, t2 - t1,
            png.size());
    return true;
}

}  // namespace

void Request(const std::vector<std::string>& names) {
    Listen();
    TakeWorldChange();
    const std::wstring dir = CacheDir();
    if (dir.empty()) return;
    bool dirMade = false;
    for (const std::string& name : names) {
        if (!coop::skins::IsValidSkinName(name)) continue;
        const std::wstring path = PathFor(dir, name);
        Entry* e = Find(name);
        if (e && e->path == path) continue;   // a skin already known under this stamp: no file is touched
        if (!dirMade) {
            std::error_code ec;
            fs::create_directories(dir, ec);
            dirMade = true;
        }
        if (!e) {
            g_entries.emplace_back();
            e = &g_entries.back();
            e->name = name;
        }
        // A file stamp that changed under a skin already known: its picture, its texture and a failure are all the old one's.
        if (g_active >= 0 && &g_entries[static_cast<size_t>(g_active)] == e) g_active = -1;
        e->path = path;
        e->texture.Release();
        e->textureIdx = -1;
        e->textureTried = false;
        e->why = "";
        e->state = FileHasBytes(path) ? State::Ready : State::Queued;
    }
}

void Tick(bool shown) {
    TakeWorldChange();
    if (!shown) return;
    ++g_tick;
    if (g_active < 0) {
        for (size_t i = 0; i < g_entries.size(); ++i) {
            if (g_entries[i].state != State::Queued) continue;
            g_active = static_cast<int>(i);
            g_entries[i].state = State::Baking;
            g_wornTick = 0;
            g_requestAt = QpcMs();
            break;
        }
        if (g_active < 0) return;
    }
    Entry& e = g_entries[static_cast<size_t>(g_active)];
    SP::Activate(e.name);
    switch (SP::WearOf(e.name)) {
    case SP::Wear::Waiting:
        return;
    case SP::Wear::Refused:
        UE_LOGW("skin_thumbs: the mannequin did not put '%s' on; it has no picture this run", e.name.c_str());
        e.state = State::Failed;
        e.why = SP::WhyNot();
        g_active = -1;
        return;
    case SP::Wear::Worn:
        break;
    }
    // The engine rebuilds a mesh's draw state at the end of the frame the mesh was set in: a picture queued in that frame
    // would show the body before, so the shot is taken the tick after the skin was first seen worn.
    if (g_wornTick == 0) { g_wornTick = g_tick; return; }
    if (g_tick <= g_wornTick) return;
    const double applyMs = QpcMs() - g_requestAt;
    e.state = Bake(e, applyMs) ? State::Ready : State::Failed;
    g_active = -1;
}

void Hidden() {
    g_wornTick = 0;   // a shot half-timed when the surface hid is timed again from the next sighting of the worn skin
}

void* TextureFor(const std::string& name) {
    TakeWorldChange();
    Entry* const e = Find(name);
    if (!e || e->state != State::Ready) return nullptr;
    if (e->texture.Held() && R::IsLiveByIndex(e->texture.Raw(), e->textureIdx)) return e->texture.Raw();
    if (e->textureTried && !e->texture.Held()) return nullptr;
    e->texture.Release();
    e->textureTried = true;
    std::ifstream in(e->path, std::ios::binary);
    const std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    void* const tex = bytes.empty() ? nullptr : ue_wrap::umg::CreateTextureFromImageBytes(bytes.data(), bytes.size());
    if (!tex || !e->texture.Pin(tex)) {
        UE_LOGW("skin_thumbs: the picture of '%s' did not become a texture", name.c_str());
        return nullptr;
    }
    e->textureIdx = R::InternalIndexOf(tex);
    return tex;
}

State StateOf(const std::string& name) {
    const Entry* const e = Find(name);
    return e ? e->state : State::Unknown;
}

size_t Pending() {
    size_t n = 0;
    for (const Entry& e : g_entries)
        if (e.state == State::Queued || e.state == State::Baking) ++n;
    return n;
}

const char* WhyOf(const std::string& name) {
    const Entry* const e = Find(name);
    return e ? e->why : "";
}

std::wstring PathOf(const std::string& name) {
    const Entry* const e = Find(name);
    return e ? e->path : std::wstring();
}

}  // namespace ui::skin_thumbs
