// coop/dev/skin_thumb_probe.cpp -- see coop/dev/skin_thumb_probe.h for WHY.
//
// One state machine on the session tick: the world, the catalog (all), then the bake of ui/skin_thumbs run to its end for the
// names asked, and the verdict read from the files. A wait ends on the event it waits for (the registry has answered for every
// name, the bake has no skin left to do); a time bound says INVALID only.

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
#include "ui/native_screen_picture_list.h"
#include "ui/skin_thumbs.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/paths.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/png_codec.h"
#include "ue_wrap/engine/ui_menu.h"
#include "ue_wrap/engine/widget_pixels.h"
#include "ue_wrap/engine/world_identity.h"

#include <windows.h>

#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace coop::dev::skin_thumb_probe {
namespace {

namespace RV = coop::rig_verdict;
namespace ST = ui::skin_thumbs;
namespace SP = coop::skin_preview;
namespace fs = std::filesystem;

constexpr const char* kTag = "skin-thumb";
// What `one` draws besides the skin the player wears: two builtin skins.
constexpr const char* kOneSkins[] = {"kerfur_omega", "kerfur_maid"};
// What `menu` asks for: the stock body and the same two builtin skins, none of which needs a pak.
constexpr const char* kMenuSkins[] = {"dr_kel", "kerfur_omega", "kerfur_maid"};
constexpr uint64_t kWorldBoundMs = 180000;      // from the first tick to a host's world with its player
constexpr uint64_t kCatalogBoundMs = 60000;     // from the scan to the engine's answer for every skin name
constexpr uint64_t kBakeStallMs = 120000;       // without one more picture done (the mannequin never stood, or never wore a skin)
constexpr uint64_t kMenuStallMs = 20000;        // the same, at the main menu (a picture takes tens of ms; a long bound outlasts the run)
constexpr int kMenuSettleTicks = 120;           // frames the main menu's widget stands before the arm starts (the nameplate arm's)
constexpr int kPauseHeldTicks = 120;            // frames the pause must stand by itself: a world's start still takes a pause away
constexpr uint64_t kPauseBoundMs = 30000;       // from the first pause to one that stands
constexpr uint64_t kLayoutBoundMs = 30000;      // from the picture list opening to its first row having a place on screen

enum class Mode { Off, One, All, List, Menu, Paused, PausedRed };

Mode CurMode() {
    static const Mode m = [] {
        const std::string v = coop::config::ResolveEnum(::coop::config_registry::rows::skin_thumb_probe);
        if (v == "one") return Mode::One;
        if (v == "all") return Mode::All;
        if (v == "list") return Mode::List;
        if (v == "menu") return Mode::Menu;
        if (v == "paused") return Mode::Paused;
        if (v == "paused_red") return Mode::PausedRed;
        return Mode::Off;
    }();
    return m;
}

bool InPausedGame() { return CurMode() == Mode::Paused || CurMode() == Mode::PausedRed; }

// How long the bake may go without one more picture before the verdict is INVALID. A skin the mannequin refuses is FAIL at once
// (its entry is Failed); only a mannequin that never stands waits for this bound, and the menu's is the shorter.
uint64_t StallBoundMs() { return CurMode() == Mode::Menu ? kMenuStallMs : kBakeStallMs; }

enum class Step { World, Catalog, Pausing, Baking, List, Done };

Step g_step = Step::World;
uint64_t g_stepMs = 0;
uint64_t g_tick = 0;
std::vector<std::string> g_names;          // every name the catalog offers (all), asked of the engine
std::vector<std::string> g_queue;          // the skins to draw, in turn
size_t g_pending = 0;                      // how many of them the bake still has to do, as last seen
int g_pictures = 0;                        // how many files were read back whole

void Go(Step s) {
    g_step = s;
    g_stepMs = ::GetTickCount64();
}

// The verdict said; the preview's keep-alive lapses on its own once the bake stops asking for the mannequin.
void Say(RV::Outcome o, const char* fmt, ...) {
    char why[320];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(why, sizeof(why), fmt, args);
    va_end(args);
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

void StepWorld(coop::net::Session& session, uint64_t now) {
    if (!HostWorldUp(session)) {
        if (now - g_stepMs > kWorldBoundMs)
            Say(RV::Outcome::Invalid, "no host world with its player within %llu s", static_cast<unsigned long long>(kWorldBoundMs / 1000));
        return;
    }
    // A run bakes every picture afresh: the files an earlier run left are taken away first.
    std::error_code ec;
    const std::wstring data = ue_wrap::paths::ModDataDir();
    if (data.empty()) { Say(RV::Outcome::Invalid, "the mod's data folder is unknown"); return; }
    fs::remove_all(fs::path(data) / L"skin_thumbs", ec);
    if (CurMode() == Mode::One || InPausedGame()) {
        const std::string& worn = coop::local_body::LocalSkinName();
        g_queue.push_back(worn.empty() ? std::string(coop::skins::kNativeSkinName) : worn);
        for (const char* s : kOneSkins)
            if (g_queue[0] != s) g_queue.push_back(s);
        if (InPausedGame()) { Go(Step::Pausing); return; }
        ST::Request(g_queue);
        g_pending = ST::Pending();
        Go(Step::Baking);
        return;
    }
    // The catalog is read on the game thread, as the Profile section does; the engine's answers are asked for in StepCatalog.
    for (const coop::skins::SkinEntry& e : coop::skins::Entries()) g_names.push_back(e.name);
    coop::skins::RequestUsabilityScan(g_names);
    Go(Step::Catalog);
}

// Pauses the game and waits until nothing takes the pause away; the skins are asked for only then.
void StepPausing(uint64_t now) {
    static int held = 0;
    if (!ue_wrap::engine::IsGamePaused()) {
        held = 0;
        if (now - g_stepMs > kPauseBoundMs) { Say(RV::Outcome::Invalid, "the game did not stay paused"); return; }
        ue_wrap::engine::SetGamePaused(true);
        return;
    }
    if (++held < kPauseHeldTicks) return;
    ST::Request(g_queue);
    g_pending = ST::Pending();
    Go(Step::Baking);
}

void StepCatalog(uint64_t now) {
    coop::skins::ResolvePending(2);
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
    ST::Request(g_queue);
    g_pending = ST::Pending();
    Go(Step::Baking);
}

// The verdict, then the window shot named `shot` for the lead to read: `rig: SHOT-READY <shot>`.
void Pass(const char* shot) {
    RV::Say(kTag, RV::Outcome::Pass, "%d pictures baked", g_pictures);
    UE_LOGW("[SKIN-THUMB] PASS -- %d pictures", g_pictures);
    const std::wstring file = std::wstring(shot, shot + std::strlen(shot)) + L".png";
    const bool saved = harness::screenshot::CaptureNamed(file.c_str());
    UE_LOGW("rig: SHOT-READY %s -> coop-screenshots/%s.png tick=%llu saved=%d", shot, shot, static_cast<unsigned long long>(g_tick),
            saved ? 1 : 0);
    ue_wrap::log::Flush();
    g_step = Step::Done;
}

// The bake runs while the probe says a surface is showing; each skin it finishes is judged by its file.
void StepBaking(uint64_t now) {
    // The preview's tick is TickProfile's, which runs in every world. The bake's own tick is asked for here with `shown` true:
    // this probe's arms run with no settings screen, and TickProfile bakes only while the Profile section is on screen.
    if (InPausedGame() && !ue_wrap::engine::IsGamePaused()) { Say(RV::Outcome::Invalid, "the game did not stay paused"); return; }
    ST::Tick(true);
    for (const std::string& n : g_queue) {
        if (ST::StateOf(n) == ST::State::Failed) {
            Say(RV::Outcome::Fail, "the picture of '%s' could not be made: %s", n.c_str(), ST::WhyOf(n));
            return;
        }
    }
    for (const std::string& n : g_queue) {
        if (ST::StateOf(n) == ST::State::Ready && !ST::LooksOut(n)) {
            Say(RV::Outcome::Fail, "the head of '%s' does not look out of its picture", n.c_str());
            return;
        }
    }
    const size_t pending = ST::Pending();
    if (pending != 0) {
        if (pending != g_pending) { g_pending = pending; g_stepMs = now; }
        else if (now - g_stepMs > StallBoundMs())
            Say(RV::Outcome::Invalid, "no picture done within %llu s with %zu to go; the preview says: %s (mannequin %s, local pawn %s)",
                static_cast<unsigned long long>(StallBoundMs() / 1000), pending, SP::WhyNot(), SP::Mannequin() ? "stands" : "absent",
                coop::players::Registry::Get().Local() ? "present" : "absent");
        return;
    }
    int pictures = 0;
    for (const std::string& n : g_queue) {
        std::ifstream in(ST::PathOf(n), std::ios::binary);
        const std::vector<uint8_t> png((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        int w = 0, h = 0;
        std::vector<uint8_t> pixels;
        if (png.empty() || !ue_wrap::png_codec::DecodeBgra(png.data(), png.size(), w, h, pixels)) {
            Say(RV::Outcome::Fail, "the picture of '%s' is %s", n.c_str(), png.empty() ? "missing or empty" : "not a PNG that decodes");
            return;
        }
        double lum = 0.0, alpha = 0.0;
        Stats(pixels, lum, alpha);
        UE_LOGW("[SKIN-THUMB] %s bytes=%zu size=%dx%d lum=%.1f alpha=%.1f", n.c_str(), png.size(), w, h, lum, alpha);
        ++pictures;
    }
    g_pictures = pictures;
    if (CurMode() == Mode::List) { Go(Step::List); return; }
    Pass(CurMode() == Mode::Menu ? "skin_thumb_menu" : "skin_thumb");
}

// The list arm: every baked skin in the kit's picture list, open under a rect of the screen, judged by its rows having a place
// (Slate has laid it out) and shot with the list showing.
void StepList(uint64_t now) {
    static ui::native_screen::PictureList list;
    static bool tried = false;
    if (!tried) {
        tried = true;
        std::vector<ui::native_screen::PictureList::Row> rows;
        for (const std::string& n : g_queue) {
            void* const texture = ST::TextureFor(n);
            if (!texture) { Say(RV::Outcome::Fail, "'%s' has a picture file and no texture", n.c_str()); return; }
            rows.push_back({std::wstring(n.begin(), n.end()), texture});   // a skin name is [A-Za-z0-9_-]
        }
        if (!list.OpenAt(ue_wrap::FVector2D{200.f, 120.f}, ue_wrap::FVector2D{320.f, 48.f}, rows, 0, nullptr, nullptr)) {
            Say(RV::Outcome::Fail, "the picture list did not open with %zu rows", rows.size());
            return;
        }
        g_stepMs = now;
        return;
    }
    list.Tick();
    if (!list.IsOpen()) { Say(RV::Outcome::Fail, "the picture list closed by itself"); return; }
    ue_wrap::FVector2D topLeft{}, size{};
    if (!ue_wrap::umg::PixelRect(list.RowButton(0), ue_wrap::engine::GetWorldContext(), topLeft, size) || size.X <= 0.f) {
        if (now - g_stepMs > kLayoutBoundMs) Say(RV::Outcome::Invalid, "the picture list's first row has no place on screen");
        return;
    }
    UE_LOGW("[SKIN-THUMB] list open: %zu rows, the first at (%.0f,%.0f) size %.0fx%.0f px", g_queue.size(),
            static_cast<double>(topLeft.X), static_cast<double>(topLeft.Y), static_cast<double>(size.X), static_cast<double>(size.Y));
    Pass("skin_thumb_list");
    list.Close();
}

}  // namespace

bool StaysPaused() { return CurMode() == Mode::PausedRed; }

void TickMenu() {
    if (CurMode() != Mode::Menu || g_step == Step::Done) return;
    if (g_stepMs == 0) g_stepMs = ::GetTickCount64();
    const uint64_t now = ::GetTickCount64();
    ++g_tick;
    if (g_step == Step::Baking) { StepBaking(now); return; }
    // The main menu proper: the game's menu widget, not the pause menu, the same one for kMenuSettleTicks frames.
    static void* menu = nullptr;
    static int stood = 0;
    void* const live = ue_wrap::ui_menu::GamemodeMenu();
    if (!live || ue_wrap::ui_menu::PauseMenu()) {
        menu = nullptr;
        stood = 0;
        if (now - g_stepMs > kWorldBoundMs)
            Say(RV::Outcome::Invalid, "no main menu within %llu s", static_cast<unsigned long long>(kWorldBoundMs / 1000));
        return;
    }
    if (live != menu) { menu = live; stood = 0; }
    if (++stood < kMenuSettleTicks) return;
    const std::wstring data = ue_wrap::paths::ModDataDir();
    if (data.empty()) { Say(RV::Outcome::Invalid, "the mod's data folder is unknown"); return; }
    std::error_code ec;
    fs::remove_all(fs::path(data) / L"skin_thumbs", ec);
    for (const char* s : kMenuSkins) g_queue.push_back(s);
    const ue_wrap::FVector cam = ue_wrap::engine::GetCameraLocation();
    UE_LOGW("[SKIN-THUMB] menu: world=%p localPawn=%p camera=(%.0f,%.0f,%.0f); asking for %zu skins", ue_wrap::engine::GetWorldContext(),
            coop::players::Registry::Get().Local(), static_cast<double>(cam.X), static_cast<double>(cam.Y), static_cast<double>(cam.Z),
            g_queue.size());
    ST::Request(g_queue);
    g_pending = ST::Pending();
    Go(Step::Baking);
}

void Tick(coop::net::Session& session) {
    if (CurMode() == Mode::Off || CurMode() == Mode::Menu || g_step == Step::Done) return;
    if (session.running() && session.role() != coop::net::Role::Host) { g_step = Step::Done; return; }   // the host measures
    if (g_stepMs == 0) g_stepMs = ::GetTickCount64();
    const uint64_t now = ::GetTickCount64();
    ++g_tick;
    switch (g_step) {
    case Step::World: StepWorld(session, now); return;
    case Step::Catalog: StepCatalog(now); return;
    case Step::Pausing: StepPausing(now); return;
    case Step::Baking: StepBaking(now); return;
    case Step::List: StepList(now); return;
    case Step::Done: return;
    }
}

}  // namespace coop::dev::skin_thumb_probe
