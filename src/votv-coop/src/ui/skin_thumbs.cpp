// ui/skin_thumbs.cpp -- see ui/skin_thumbs.h.

#include "ui/skin_thumbs.h"

#include "coop/dev/own_skin_red.h"  // [dev] the drill's red arm of the pass-over
#include "coop/player/client_model.h"
#include "coop/player/skin_preview.h"
#include "coop/player/skin_registry.h"
#include "coop/skin_file/skin_maker.h"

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

constexpr int kPixels = 128;            // a head picture's width and height
constexpr float kViewCm = 86.f;         // how much of the body, around its head, that picture holds at least
constexpr int kFigureWidth = 320, kFigureHeight = 400;
constexpr uint8_t kBackground[3] = {72, 62, 58};   // B, G, R: lighter than the darkest skins and darker than the light ones
constexpr int kHeadVersion = 2;         // part of a file's name: a change of that framing's look is a new version
constexpr int kFigureVersion = 1;
constexpr float kHeadThereDeg = 3.f;    // the head looks into the picture
constexpr uint64_t kHeadWaitTicks = 120;   // the most a picture waits for it

struct Entry {
    std::string name;
    Framing framing = Framing::Head;
    std::wstring path;                  // the file this picture has now, whether or not it exists
    State state = State::Queued;
    ue_wrap::GcPin texture;             // the picture's texture, once built
    int32_t textureIdx = -1;
    bool textureTried = false;          // a texture build that failed is not asked again for this file
    bool looksOut = true;               // the head was turned to the picture when it was taken
    const char* why = "";               // a literal: what made the picture fail, for WhyOf
};

std::vector<Entry> g_entries;
int g_active = -1;                      // the entry being baked
uint64_t g_tick = 0;
uint64_t g_wornTick = 0;                // the tick the mannequin was first seen wearing the active skin; 0 = not yet
double g_requestAt = 0.0;               // QPC ms the active skin was first asked for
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

Entry* Find(const std::string& name, Framing framing) {
    for (Entry& e : g_entries)
        if (e.framing == framing && e.name == name) return &e;
    return nullptr;
}

// The letter a framing's files carry before their version.
wchar_t KindOf(Framing framing) { return framing == Framing::Head ? L'v' : L'f'; }

std::wstring CacheDir() {
    const std::wstring data = ue_wrap::paths::ModDataDir();
    return data.empty() ? std::wstring() : (fs::path(data) / L"skin_thumbs").wstring();
}

// <dir>/<skin>.v<version>.<pak stamp>.png for the head, <skin>.f<version>.<pak stamp>.png for the figure.
std::wstring PathFor(const std::wstring& dir, const std::string& name, Framing framing) {
    wchar_t tail[48];
    std::swprintf(tail, sizeof(tail) / sizeof(tail[0]), L".%lc%d.%016llx.png", KindOf(framing),
                  framing == Framing::Head ? kHeadVersion : kFigureVersion,
                  static_cast<unsigned long long>(coop::skins::PakStamp(name)));
    return (fs::path(dir) / (std::wstring(name.begin(), name.end()) + tail)).wstring();   // a skin name is [A-Za-z0-9_-]
}

bool FileHasBytes(const std::wstring& path) {
    std::error_code ec;
    return fs::is_regular_file(path, ec) && fs::file_size(path, ec) > 0;
}

// A skin file still being made: its picture waits, and the others are taken meanwhile.
bool Making(const std::string& name) {
    if (coop::dev::own_skin_red::Is(coop::dev::own_skin_red::Arm::Baker)) return false;  // [dev] nothing is passed over
    return coop::skins::IsBuiltSkin(name) && coop::client_model::CanWear(name) == coop::client_model::Wearable::Making;
}

// The first queued skin whose picture can be taken now, -1 for none. A file skin is asked of the maker only while the
// maker has nothing to make, so the files are built one by one, and only while pictures are being taken.
int NextMade() {
    for (size_t i = 0; i < g_entries.size(); ++i) {
        const Entry& e = g_entries[i];
        if (e.state != State::Queued) continue;
        if (coop::skins::IsBuiltSkin(e.name) && coop::skin_file::maker::Busy()) continue;
        if (!Making(e.name)) return static_cast<int>(i);
    }
    return -1;
}

// A world change: the picture in progress is given up (its mannequin is gone with the world) and every
// texture is let go, to be built again from the files.
void TakeWorldChange() {
    if (!g_worldChanged.exchange(false, std::memory_order_acq_rel)) return;
    for (Entry& e : g_entries) {
        e.texture.Release();
        e.textureIdx = -1;
        e.textureTried = false;
        if (e.state == State::Baking) e.state = State::Queued;
    }
    g_active = -1;
    g_wornTick = 0;
}

// Takes `e`'s skin picture with the mannequin as it stands: shot, encoded and kept.
// False, said, when a step fails.
bool Bake(Entry& e, double applyMs) {
    void* const mannequin = SP::Mannequin();
    if (!mannequin) {
        e.why = "the mannequin was gone at the shot";
        return false;
    }
    std::vector<uint8_t> pixels, png;
    const double t0 = QpcMs();
    const bool head = e.framing == Framing::Head;
    const SC::Framing shot = head ? SC::Framing(SC::Head{kPixels, kViewCm})
                                  : SC::Framing(SC::Figure{kFigureWidth, kFigureHeight});
    const char* const failed = SC::ShootPortrait(mannequin, ue_wrap::puppet::GetMeshPlayerVisibleComponent(mannequin), shot,
                                                 kBackground, pixels);
    const double t1 = QpcMs();
    if (failed || !ue_wrap::png_codec::EncodePng(pixels.data(), head ? kPixels : kFigureWidth,
                                                 head ? kPixels : kFigureHeight, png)) {
        e.why = failed ? failed : "the picture could not be encoded";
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
    // The skin's earlier files of this framing, of another pak stamp or another version, are no use now.
    const std::wstring prefix = std::wstring(e.name.begin(), e.name.end()) + L'.' + KindOf(e.framing);
    for (fs::directory_iterator it(fs::path(e.path).parent_path(), ec), end; !ec && it != end; it.increment(ec)) {
        const fs::directory_entry& de = *it;
        std::error_code entryEc;
        const std::wstring file = de.path().filename().wstring();
        if (file.compare(0, prefix.size(), prefix) == 0 && de.path() != fs::path(e.path)) fs::remove(de.path(), entryEc);
    }
    const double t2 = QpcMs();
    UE_LOGI("skin_thumbs: baked '%s' apply=%.1f shot=%.1f encode=%.1f bytes=%zu%hs", e.name.c_str(), applyMs, t1 - t0, t2 - t1,
            png.size(), head ? "" : " (figure)");
    return true;
}

}  // namespace

void Request(const std::vector<std::string>& names, Framing framing) {
    Listen();
    TakeWorldChange();
    const std::wstring dir = CacheDir();
    if (dir.empty()) return;
    bool dirMade = false;
    for (const std::string& name : names) {
        if (!coop::skins::IsValidSkinName(name)) continue;
        const std::wstring path = PathFor(dir, name, framing);
        Entry* e = Find(name, framing);
        // A skin already known under this stamp: no file is touched. A file skin's path never changes, so its failed
        // picture is asked again here, once its skin may have been made.
        if (e && e->path == path && !(e->state == State::Failed && coop::skins::IsBuiltSkin(name))) continue;
        if (!dirMade) {
            std::error_code ec;
            fs::create_directories(dir, ec);
            dirMade = true;
        }
        if (!e) {
            g_entries.emplace_back();
            e = &g_entries.back();
            e->name = name;
            e->framing = framing;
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
    // A skin being made is passed over while another picture can be taken.
    if (g_active >= 0 && Making(g_entries[static_cast<size_t>(g_active)].name) && NextMade() >= 0) {
        g_entries[static_cast<size_t>(g_active)].state = State::Queued;
        g_active = -1;
    }
    if (g_active < 0) {
        int next = NextMade();
        // Every queued one is being made: the first is waited on, the mannequin standing for it (the maker reads the
        // game's skeleton off its body in a menu).
        for (size_t i = 0; next < 0 && i < g_entries.size(); ++i)
            if (g_entries[i].state == State::Queued) next = static_cast<int>(i);
        if (next < 0) return;
        g_active = next;
        g_entries[static_cast<size_t>(next)].state = State::Baking;
        g_wornTick = 0;
        g_requestAt = QpcMs();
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
    float off = -1.f;
    e.looksOut = SP::HeadOffDeg(off) && off <= kHeadThereDeg;
    if (!e.looksOut) {
        if (g_tick - g_wornTick < kHeadWaitTicks) return;
        UE_LOGW("skin_thumbs: the head of '%s' is not turned to the picture after %llu ticks (%.0f deg off, -1 = not read); taken "
                "as it is", e.name.c_str(), static_cast<unsigned long long>(kHeadWaitTicks), static_cast<double>(off));
    }
    const double applyMs = QpcMs() - g_requestAt;
    e.state = Bake(e, applyMs) ? State::Ready : State::Failed;
    g_active = -1;
}

void Hidden() {
    g_wornTick = 0;   // a shot half-timed when the surface hid is timed again from the next sighting of the worn skin
}

void* TextureFor(const std::string& name, Framing framing) {
    TakeWorldChange();
    Entry* const e = Find(name, framing);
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

State StateOf(const std::string& name, Framing framing) {
    const Entry* const e = Find(name, framing);
    return e ? e->state : State::Unknown;
}

bool LooksOut(const std::string& name, Framing framing) {
    const Entry* const e = Find(name, framing);
    return !e || e->looksOut;
}

size_t Pending() {
    size_t n = 0;
    for (const Entry& e : g_entries)
        if (e.state == State::Queued || e.state == State::Baking) ++n;
    return n;
}

const char* WhyOf(const std::string& name, Framing framing) {
    const Entry* const e = Find(name, framing);
    return e ? e->why : "";
}

std::wstring PathOf(const std::string& name, Framing framing) {
    const Entry* const e = Find(name, framing);
    return e ? e->path : std::wstring();
}

}  // namespace ui::skin_thumbs
