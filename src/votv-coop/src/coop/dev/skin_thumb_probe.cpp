// coop/dev/skin_thumb_probe.cpp -- see coop/dev/skin_thumb_probe.h for WHY.
//
// One state machine on the session tick: the world, the catalog (all), then per skin the request, the wait for the mannequin to
// wear it, one frame, the picture. A wait ends on the event it waits for (the preview says Worn, the registry has answered for
// every name); a time bound says INVALID only.

#include "coop/dev/skin_thumb_probe.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/session.h"
#include "coop/player/local_body.h"
#include "coop/player/players_registry.h"
#include "coop/player/skin_preview.h"
#include "coop/player/skin_registry.h"
#include "coop/session/host_world_settle.h"
#include "coop/session/rig_verdict.h"
#include "harness/screenshot.h"

#include "ue_wrap/actors/puppet.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/paths.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/png_codec.h"
#include "ue_wrap/engine/scene_capture.h"
#include "ue_wrap/engine/world_identity.h"

#include <windows.h>

#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace coop::dev::skin_thumb_probe {
namespace {

namespace RV = coop::rig_verdict;
namespace E  = ue_wrap::engine;
namespace SC = ue_wrap::scene_capture;
namespace SP = coop::skin_preview;
namespace fs = std::filesystem;

constexpr const char* kTag = "skin-thumb";
constexpr int kPixels = 128;                    // the picture's width and height
constexpr float kFovDeg = 30.f;                 // the capture's field of view
constexpr float kAimBelowTop = 0.2f;            // the camera looks this far below the mesh box's top, as a fraction of its height
constexpr float kViewFraction = 0.45f;          // the share of the box's height, from its top, the view is to hold
// What `one` draws besides the skin the player wears: two builtin skins.
constexpr const char* kOneSkins[] = {"kerfur_omega", "kerfur_maid"};
constexpr uint64_t kWorldBoundMs = 180000;      // from the first tick to a host's world with its player
constexpr uint64_t kCatalogBoundMs = 60000;     // from the scan to the engine's answer for every skin name
constexpr uint64_t kWearBoundMs = 60000;        // from a request to the mannequin wearing the skin

enum class Mode { Off, One, All };

Mode CurMode() {
    static const Mode m = [] {
        const std::string v = coop::config::ResolveEnum(::coop::config_registry::rows::skin_thumb_probe);
        if (v == "one") return Mode::One;
        if (v == "all") return Mode::All;
        return Mode::Off;
    }();
    return m;
}

enum class Step { World, Catalog, Request, Wearing, Frame, Done };

Step g_step = Step::World;
uint64_t g_stepMs = 0;
uint64_t g_tick = 0;
uint64_t g_wornTick = 0;                   // the tick the mannequin was seen wearing the skin
std::vector<std::string> g_names;          // every name the catalog offers (all), asked of the engine
std::vector<std::string> g_queue;          // the skins to draw, in turn
size_t g_next = 0;
std::string g_skin;                        // the skin being drawn
double g_requestAt = 0.0;                  // QPC ms of the request
double g_applyMs = 0.0;
SC::Rig g_base, g_unlit;
std::wstring g_dir;                        // <mod data>/skin_thumbs
int g_pictures = 0;
double g_shootSum = 0.0, g_encodeSum = 0.0;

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

void Go(Step s) {
    g_step = s;
    g_stepMs = ::GetTickCount64();
}

// The rigs are given back and the verdict said; the preview's keep-alive lapses on its own once nobody asks for it.
void Say(RV::Outcome o, const char* fmt, ...) {
    char why[320];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(why, sizeof(why), fmt, args);
    va_end(args);
    g_base.Destroy();
    g_unlit.Destroy();
    UE_LOGW("[SKIN-THUMB] %s -- %s", o == RV::Outcome::Pass ? "PASS" : o == RV::Outcome::Fail ? "FAIL" : "INVALID", why);
    RV::Say(kTag, o, "%s", why);
    ue_wrap::log::Flush();
    g_step = Step::Done;
}

bool HostWorldUp(coop::net::Session& session) {
    return session.running() && session.role() == coop::net::Role::Host && coop::host_world_settle::Settled() &&
           coop::players::Registry::Get().Local() &&
           ue_wrap::world_identity::CurrentWorldKind() == ue_wrap::world_identity::WorldKind::Gameplay;
}

// Both rigs stood in front of the mannequin and looking back at the top of its mesh. `log` says the numbers.
bool Frame(void* mannequin, bool log, std::string& whyNot) {
    SC::Framing framing;
    if (!SC::FrameTop(mannequin, ue_wrap::puppet::GetMeshPlayerVisibleComponent(mannequin), kAimBelowTop, kViewFraction, kFovDeg,
                      framing)) {
        whyNot = "the mannequin's place or its mesh's bounds could not be read";
        return false;
    }
    if (!g_base.Aim(mannequin, framing.location, framing.rotation) || !g_unlit.Aim(mannequin, framing.location, framing.rotation)) {
        whyNot = "the capture actors could not be aimed";
        return false;
    }
    if (log)
        UE_LOGW("[SKIN-THUMB] frame %s meshBoxHeight=%.0f distance=%.0f camera=(%.0f,%.0f,%.0f) fov=%.0f size=%d", g_skin.c_str(),
                static_cast<double>(framing.boxHeight), static_cast<double>(framing.distance), static_cast<double>(framing.location.X),
                static_cast<double>(framing.location.Y), static_cast<double>(framing.location.Z), static_cast<double>(kFovDeg), kPixels);
    return true;
}

// The mean of the picture's pixels, each on a 0..255 scale: the luminance (0.299 R + 0.587 G + 0.114 B) and the alpha.
void Stats(const std::vector<uint8_t>& bgra, double& lum, double& alpha) {
    double l = 0.0, a = 0.0;
    for (size_t i = 0; i + 3 < bgra.size(); i += 4) {
        l += 0.114 * bgra[i] + 0.587 * bgra[i + 1] + 0.299 * bgra[i + 2];
        a += bgra[i + 3];
    }
    const double n = static_cast<double>(bgra.size() / 4);
    lum = n > 0 ? l / n : 0.0;
    alpha = n > 0 ? a / n : 0.0;
}

// One picture of the rigs' aim into <dir>/<skin>.png, timed, its file read after. FAIL, said, when the file is missing or empty.
bool Picture(double applyMs) {
    const std::wstring file = std::wstring(g_skin.begin(), g_skin.end()) + L".png";   // a skin name is [A-Za-z0-9_-]
    const fs::path path = fs::path(g_dir) / file;
    const double t0 = QpcMs();
    std::vector<uint8_t> pixels, png;
    if (!SC::Shoot2(g_base, g_unlit, pixels)) { Say(RV::Outcome::Fail, "the two-pass picture of '%s' could not be taken", g_skin.c_str()); return false; }
    const double t1 = QpcMs();
    const bool encoded = ue_wrap::png_codec::EncodePng(pixels.data(), kPixels, kPixels, png);
    if (encoded) {
        std::ofstream out(path, std::ios::binary | std::ios::trunc);
        out.write(reinterpret_cast<const char*>(png.data()), static_cast<std::streamsize>(png.size()));
    }
    const double t2 = QpcMs();
    std::error_code ec;
    const bool exists = fs::is_regular_file(path, ec);
    const uintmax_t bytes = exists ? fs::file_size(path, ec) : 0;
    double lum = 0.0, alpha = 0.0;
    Stats(pixels, lum, alpha);
    UE_LOGW("[SKIN-THUMB] %s apply=%.1f shoot2=%.1f encode=%.1f bytes=%llu lum=%.1f alpha=%.1f", g_skin.c_str(), applyMs, t1 - t0,
            t2 - t1, static_cast<unsigned long long>(bytes), lum, alpha);
    if (!encoded || !exists || bytes == 0) {
        Say(RV::Outcome::Fail, "the picture of '%s' is %s", g_skin.c_str(), !encoded ? "not encoded" : !exists ? "missing" : "empty");
        return false;
    }
    ++g_pictures;
    g_shootSum += t1 - t0;
    g_encodeSum += t2 - t1;
    return true;
}

void StepWorld(coop::net::Session& session, uint64_t now) {
    if (!HostWorldUp(session)) {
        if (now - g_stepMs > kWorldBoundMs)
            Say(RV::Outcome::Invalid, "no host world with its player within %llu s", static_cast<unsigned long long>(kWorldBoundMs / 1000));
        return;
    }
    std::error_code ec;
    const std::wstring data = ue_wrap::paths::ModDataDir();
    if (data.empty()) { Say(RV::Outcome::Invalid, "the mod's data folder is unknown"); return; }
    g_dir = (fs::path(data) / L"skin_thumbs").wstring();
    fs::create_directories(g_dir, ec);
    if (CurMode() == Mode::One) {
        const std::string& worn = coop::local_body::LocalSkinName();
        g_queue.push_back(worn.empty() ? std::string(coop::skins::kNativeSkinName) : worn);
        for (const char* s : kOneSkins)
            if (g_queue[0] != s) g_queue.push_back(s);
        Go(Step::Request);
        return;
    }
    // The catalog is the F1 browser's, which only the render thread reads; with the F1 skins section closed, as a rig run has it,
    // nothing else touches it. The engine's answers come from the registry's own game-thread pass (local_body::Tick).
    for (const coop::skins::SkinEntry& e : coop::skins::Entries()) g_names.push_back(e.name);
    coop::skins::RequestUsabilityScan(g_names);
    Go(Step::Catalog);
}

void StepCatalog(uint64_t now) {
    for (const std::string& n : g_names) {
        if (coop::skins::UsabilityOf(n) == coop::skins::Usable::Unknown) {
            if (now - g_stepMs > kCatalogBoundMs)
                Say(RV::Outcome::Invalid, "the engine did not answer for '%s' within %llu s", n.c_str(),
                    static_cast<unsigned long long>(kCatalogBoundMs / 1000));
            return;
        }
    }
    for (const std::string& n : g_names)
        if (coop::skins::UsabilityOf(n) == coop::skins::Usable::Yes) g_queue.push_back(n);
    UE_LOGW("[SKIN-THUMB] catalog: %zu skins offered, %zu usable", g_names.size(), g_queue.size());
    if (g_queue.empty()) { Say(RV::Outcome::Invalid, "no usable skin"); return; }
    Go(Step::Request);
}

void StepRequest() {
    g_skin = g_queue[g_next];
    g_requestAt = QpcMs();
    SP::Activate(g_skin);
    Go(Step::Wearing);
}

void StepWearing(uint64_t now) {
    SP::Activate(g_skin);
    switch (SP::WearOf(g_skin)) {
    case SP::Wear::Worn:
        g_applyMs = QpcMs() - g_requestAt;
        g_wornTick = g_tick;
        Go(Step::Frame);
        return;
    case SP::Wear::Refused:
        Say(RV::Outcome::Fail, "the mannequin did not put '%s' on", g_skin.c_str());
        return;
    case SP::Wear::Waiting:
        if (now - g_stepMs > kWearBoundMs)
            Say(RV::Outcome::Invalid, "the mannequin %s within %llu s", SP::Mannequin() ? "did not wear the skin" : "never stood",
                static_cast<unsigned long long>(kWearBoundMs / 1000));
        return;
    }
}

// The tick after the apply: the engine rebuilds a mesh's draw state at the end of the frame the mesh was set in, so a picture
// queued in that frame would show the body before. The two capture actors are made, set up before they register, and given
// back after the picture.
void StepFrame() {
    SP::Activate(g_skin);
    if (g_tick <= g_wornTick) return;
    void* const mannequin = SP::Mannequin();
    if (!mannequin) { Say(RV::Outcome::Invalid, "the mannequin is gone"); return; }
    const ue_wrap::FLinearColor clear{0.15f, 0.15f, 0.18f, 1.f};
    if (!g_base.Create(kPixels, kPixels, kFovDeg, clear, SC::BaseConfig()) || !g_unlit.Create(kPixels, kPixels, kFovDeg, clear, SC::UnlitConfig())) {
        Say(RV::Outcome::Invalid, "the capture rigs could not be made");
        return;
    }
    std::string whyNot;
    if (!Frame(mannequin, g_next == 0, whyNot)) { Say(RV::Outcome::Invalid, "%s", whyNot.c_str()); return; }
    if (!Picture(g_applyMs)) return;
    g_base.Destroy();
    g_unlit.Destroy();
    if (++g_next < g_queue.size()) { Go(Step::Request); return; }

    const double n = static_cast<double>(g_pictures);
    RV::Say(kTag, RV::Outcome::Pass, "%d pictures, shoot2 mean %.1f ms, encode mean %.1f ms", g_pictures, g_shootSum / n, g_encodeSum / n);
    UE_LOGW("[SKIN-THUMB] PASS -- %d pictures in %ls", g_pictures, g_dir.c_str());
    const bool shot = harness::screenshot::CaptureNamed(L"skin_thumb.png");
    UE_LOGW("rig: SHOT-READY skin_thumb -> coop-screenshots/skin_thumb.png tick=%llu saved=%d", static_cast<unsigned long long>(g_tick),
            shot ? 1 : 0);
    ue_wrap::log::Flush();
    g_step = Step::Done;
}

}  // namespace

void Tick(coop::net::Session& session) {
    if (CurMode() == Mode::Off || g_step == Step::Done) return;
    if (session.running() && session.role() != coop::net::Role::Host) { g_step = Step::Done; return; }   // the host measures
    if (g_stepMs == 0) g_stepMs = ::GetTickCount64();
    const uint64_t now = ::GetTickCount64();
    ++g_tick;
    switch (g_step) {
    case Step::World: StepWorld(session, now); return;
    case Step::Catalog: StepCatalog(now); return;
    case Step::Request: StepRequest(); return;
    case Step::Wearing: StepWearing(now); return;
    case Step::Frame: StepFrame(); return;
    case Step::Done: return;
    }
}

}  // namespace coop::dev::skin_thumb_probe
