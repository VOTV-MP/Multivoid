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

#include "skin_thumb_probe_pixels.h"

#include "ue_wrap/actors/puppet.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/paths.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/scene_capture.h"
#include "ue_wrap/engine/world_identity.h"

#include <windows.h>

#include <cmath>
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
constexpr float kAimFromTop = 0.125f;           // the camera looks this far below the mesh box's top, as a fraction of its height
constexpr float kViewFraction = 0.45f;          // the share of the box's height, from its top, the view is to hold
// One way to capture a skin. `oneOnly` variants are taken in the `one` row, the rest in `all`; the file is <skin>__<suffix>.png,
// or <skin>.png with no suffix. base: the albedo from the GBuffer. unlit: the final colour with Lighting off and a manual
// exposure. nopp: the final colour with Lighting and PostProcessing off. plain: the final colour with Lighting off.
struct Variant {
    const char* suffix;
    ue_wrap::scene_capture::Source source;
    std::vector<std::wstring> flagsOff;
    bool manualExposure;
    bool oneOnly;
};
const Variant kVariants[] = {
    {"base", ue_wrap::scene_capture::Source::BaseColor, {}, false, true},
    {"unlit", ue_wrap::scene_capture::Source::FinalColorLDR, {L"Lighting"}, true, true},
    {"nopp", ue_wrap::scene_capture::Source::FinalColorLDR, {L"Lighting", L"PostProcessing"}, false, true},
    {"", ue_wrap::scene_capture::Source::FinalColorLDR, {L"Lighting"}, false, false},
};
// What `one` draws besides the skin the player wears: two builtin skins.
constexpr const char* kOneSkins[] = {"kerfur_omega", "kerfur_maid"};
constexpr float kPi = 3.14159265358979f;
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
size_t g_variant = 0;                      // the variant of the skin taken next (one a tick)
std::string g_skin;                        // the skin being drawn
double g_requestAt = 0.0;                  // QPC ms of the request
double g_applyMs = 0.0;
SC::Rig g_rig;
std::wstring g_dir;                        // <mod data>/skin_thumbs
int g_pictures = 0;
double g_captureSum = 0.0, g_exportSum = 0.0;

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

// The rig is given back and the verdict said; the preview's keep-alive lapses on its own once nobody asks for it.
void Say(RV::Outcome o, const char* fmt, ...) {
    char why[320];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(why, sizeof(why), fmt, args);
    va_end(args);
    g_rig.Destroy();
    UE_LOGW("[SKIN-THUMB] %s -- %s", o == RV::Outcome::Pass ? "PASS" : o == RV::Outcome::Fail ? "FAIL" : "INVALID", why);
    RV::Say(kTag, o, "%s", why);
    ue_wrap::log::Flush();
    g_step = Step::Done;
}

std::string Utf8(const std::wstring& w) {
    if (w.empty()) return {};
    const int n = ::WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    if (n <= 0) return {};
    std::string out(static_cast<size_t>(n), '\0');
    ::WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), out.data(), n, nullptr, nullptr);
    return out;
}

// What a file starts with, named by the formats a render target export could be.
const char* Magic(const fs::path& file) {
    char head[10] = {};
    std::ifstream in(file, std::ios::binary);
    in.read(head, sizeof(head));
    const std::streamsize got = in.gcount();
    if (got >= 4 && static_cast<unsigned char>(head[0]) == 0x89 && head[1] == 'P' && head[2] == 'N' && head[3] == 'G') return "png";
    if (got >= 10 && std::string(head, 10) == "#?RADIANCE") return "hdr";
    if (got >= 2 && head[0] == 'B' && head[1] == 'M') return "bmp";
    return "other";
}

bool HostWorldUp(coop::net::Session& session) {
    return session.running() && session.role() == coop::net::Role::Host && coop::host_world_settle::Settled() &&
           coop::players::Registry::Get().Local() &&
           ue_wrap::world_identity::CurrentWorldKind() == ue_wrap::world_identity::WorldKind::Gameplay;
}

// Stands the rig in front of the mannequin and looks back at the top of its mesh: the box is the visible mesh component's, not
// the actor's (whose capsule is taller than a kerfur). The aim is the middle of the box's top quarter; the distance puts the top
// kViewFraction of the box's height into the field of view. `log` says the numbers.
bool Frame(void* mannequin, bool log, std::string& whyNot) {
    ue_wrap::FVector loc{}, origin{}, extent{};
    ue_wrap::FRotator rot{};
    void* const mesh = ue_wrap::puppet::GetMeshPlayerVisibleComponent(mannequin);
    if (!E::TryGetActorLocation(mannequin, loc) || !E::TryGetActorRotation(mannequin, rot) ||
        !E::TryGetComponentBounds(mesh, origin, extent) || extent.Z <= 0.f) {
        whyNot = "the mannequin's place or its mesh's bounds could not be read";
        return false;
    }
    const float height = extent.Z * 2.f;
    const float aimZ = origin.Z + extent.Z - height * kAimFromTop;
    const float dist = height * kViewFraction * 0.5f / std::tan(kFovDeg * kPi / 360.f);
    const float yaw = rot.Yaw * kPi / 180.f;
    const ue_wrap::FVector cam{loc.X + std::cos(yaw) * dist, loc.Y + std::sin(yaw) * dist, aimZ};
    if (!g_rig.Aim(mannequin, cam, ue_wrap::FRotator{0.f, rot.Yaw + 180.f, 0.f})) {
        whyNot = "the capture actor could not be aimed";
        return false;
    }
    if (log)
        UE_LOGW("[SKIN-THUMB] frame %s mannequin=(%.0f,%.0f,%.0f) yaw=%.0f meshBox origin=(%.0f,%.0f,%.0f) extent=(%.0f,%.0f,%.0f) "
                "capsuleHalfHeight=%.0f aimZ=%.0f dist=%.0f camera=(%.0f,%.0f,%.0f) fov=%.0f size=%d",
                g_skin.c_str(), static_cast<double>(loc.X), static_cast<double>(loc.Y), static_cast<double>(loc.Z),
                static_cast<double>(rot.Yaw), static_cast<double>(origin.X), static_cast<double>(origin.Y),
                static_cast<double>(origin.Z), static_cast<double>(extent.X), static_cast<double>(extent.Y),
                static_cast<double>(extent.Z), static_cast<double>(E::GetActorCharacterHalfHeight(mannequin)),
                static_cast<double>(aimZ), static_cast<double>(dist), static_cast<double>(cam.X), static_cast<double>(cam.Y),
                static_cast<double>(cam.Z), static_cast<double>(kFovDeg), kPixels);
    return true;
}

// What the engine holds of a variant's show flags once its capture actor stands: the read-back says whether the array was
// written; the picture says what the flags do.
void LogHeld(const Variant& v) {
    std::string held;
    const auto flags = g_rig.ReadShowFlags();
    for (const auto& f : flags) held += (held.empty() ? "" : ",") + Utf8(f.first) + "=" + (f.second ? "on" : "off");
    UE_LOGW("[SKIN-THUMB] variant %s: source=%d manualExposure=%d show flags read back: n=%zu %s", v.suffix[0] ? v.suffix : "plain",
            static_cast<int>(v.source), v.manualExposure ? 1 : 0, flags.size(), held.c_str());
}

// One picture of the rig's aim into <dir>/<label>.png, timed, its file read after. FAIL, said, when the file is missing or empty.
bool Picture(const std::string& label, double applyMs) {
    const std::wstring file = std::wstring(label.begin(), label.end()) + L".png";   // a skin name is [A-Za-z0-9_-]
    const double t0 = QpcMs();
    if (!g_rig.Shoot()) { Say(RV::Outcome::Invalid, "CaptureScene could not be called for '%s'", label.c_str()); return false; }
    const double t1 = QpcMs();
    const bool exported = g_rig.Export(g_dir, file);
    const double t2 = QpcMs();
    const fs::path path = fs::path(g_dir) / file;
    std::error_code ec;
    const bool exists = fs::is_regular_file(path, ec);
    const uintmax_t bytes = exists ? fs::file_size(path, ec) : 0;
    const char* magic = exists && bytes > 0 ? Magic(path) : "none";
    detail::PixelStats px;
    const bool read = exists && bytes > 0 && detail::ReadPixelStats(path.wstring(), px);
    UE_LOGW("[SKIN-THUMB] %s apply=%.1f capture=%.1f export=%.1f bytes=%llu path=%s magic=%s lum=%.1f alpha=%.1f%s", label.c_str(),
            applyMs, t1 - t0, t2 - t1, static_cast<unsigned long long>(bytes), Utf8(path.wstring()).c_str(), magic,
            px.meanLuminance, px.meanAlpha, read ? "" : " (pixels unread)");
    if (!exported || !exists || bytes == 0) {
        Say(RV::Outcome::Fail, "the picture of '%s' is %s", label.c_str(), !exported ? "not exported (the call failed)" : !exists ? "missing" : "empty");
        return false;
    }
    ++g_pictures;
    g_captureSum += t1 - t0;
    g_exportSum += t2 - t1;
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

// The nth variant the row takes, or null past the last.
const Variant* NthVariant(size_t n) {
    for (const Variant& v : kVariants) {
        if (v.oneOnly != (CurMode() == Mode::One)) continue;
        if (n-- == 0) return &v;
    }
    return nullptr;
}

// The tick after the apply: the engine rebuilds a mesh's draw state at the end of the frame the mesh was set in, so a picture
// queued in that frame would show the body before.
void StepFrame() {
    SP::Activate(g_skin);
    if (g_tick <= g_wornTick) return;
    void* const mannequin = SP::Mannequin();
    if (!mannequin) { Say(RV::Outcome::Invalid, "the mannequin is gone"); return; }
    // One variant a tick, each with a capture actor of its own that is set up before it registers and destroyed after its export.
    const Variant* const v = NthVariant(g_variant);
    ue_wrap::scene_capture::Config config;
    config.source = v->source;
    config.flagsOff = v->flagsOff;
    config.manualExposure = v->manualExposure;
    if (!g_rig.Create(kPixels, kPixels, kFovDeg, ue_wrap::FLinearColor{0.15f, 0.15f, 0.18f, 1.f}, config)) {
        Say(RV::Outcome::Invalid, "the capture rig could not be made");
        return;
    }
    std::string whyNot;
    if (!Frame(mannequin, g_variant == 0, whyNot)) { Say(RV::Outcome::Invalid, "%s", whyNot.c_str()); return; }
    LogHeld(*v);
    if (!Picture(v->suffix[0] ? g_skin + "__" + v->suffix : g_skin, g_applyMs)) return;
    g_rig.Destroy();
    if (NthVariant(++g_variant)) return;
    g_variant = 0;
    if (++g_next < g_queue.size()) { Go(Step::Request); return; }

    const double n = static_cast<double>(g_pictures);
    RV::Say(kTag, RV::Outcome::Pass, "%d pictures, capture mean %.1f ms, export mean %.1f ms", g_pictures, g_captureSum / n, g_exportSum / n);
    UE_LOGW("[SKIN-THUMB] PASS -- %d pictures in %ls", g_pictures, g_dir.c_str());
    const bool shot = harness::screenshot::CaptureNamed(L"skin_thumb.png");
    UE_LOGW("rig: SHOT-READY skin_thumb -> coop-screenshots/skin_thumb.png tick=%llu saved=%d", static_cast<unsigned long long>(g_tick),
            shot ? 1 : 0);
    g_rig.Destroy();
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
