// coop/dev/ping_key_drill.cpp -- see coop/dev/ping_key_drill.h.

#include "coop/dev/ping_key_drill.h"

#include "coop/comms/ping.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_chat.h"
#include "coop/dev/game_window.h"
#include "coop/input/game_key_use.h"
#include "coop/input/input_owner.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/session/host_world_settle.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"
#include "coop/session/teleport_client.h"
#include "coop/session/world_load_episode.h"
#include "harness/screenshot.h"
#include "ui/chat_input.h"
#include "ui/overlay_hotkeys.h"
#include "ui/ping_key_pane.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_pawn.h"

#include <windows.h>

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <string>

namespace coop::dev::ping_key_drill {
namespace {

namespace E  = ue_wrap::engine;
namespace DC = coop::dev::drill_chat;
namespace RV = coop::rig_verdict;
namespace GW = coop::dev::game_window;
using ue_wrap::FVector;

constexpr const char* kHead     = "[PING-KEY] ";
constexpr uint64_t    kBoundMs  = 30000;  // an echo or a word to its arrival; past it the run says INVALID
constexpr uint64_t    kCoolMs   = 5300;   // the ping's 5 s cooldown, run out
constexpr uint64_t    kShotMs   = 700;    // a ping's arrival to its picture: the ripples spread
constexpr uint32_t    kAimTicks = 20;     // an aim to the camera that follows it
constexpr uint32_t    kReadTicks = 10;    // a posted press to its read: the window's queue and Update have run
constexpr uint32_t    kPoseTicks = 180;   // the host's pose order to the first arm: the client stands
constexpr float       kYaw      = 0.f;    // the pose's facing; every aim is from it
const FVector         kPad{-750.f, 3460.f, 6260.f};  // open, level ground on the base's +y side

uint64_t Now() { return ::GetTickCount64(); }

// ---- the client's arms ----

enum class C : uint8_t {
    Pose, TapAim, TapCheck, TapEcho, ShotNear, CoolCheck, HoldWait, HoldUp, HoldCheck, ComboCheck, SkyAim,
    SkyCheck, AfterAim, AfterCheck, FarWait, FarAim, FarCheck, FarEcho, ShotFar, ArrowWait, ArrowAim, ArrowEcho,
    ShotBehind, ShotSide, MidWait, MidAltCheck, MidCheck, BindOpen, UsedCheck, MouseCheck, FreeCheck, PressWait,
    PressCheck, ChatOpen, ChatCheck, ChatAfter, ChatAfterCheck, ResetCheck, Done
};
C        g_c = C::Pose;
uint32_t g_f = 0;        // frames in this step
uint64_t g_ms = 0;       // this step's start
uint64_t g_sentMs = 0;   // the last sent ping's press: the cooldown's start
coop::ping::Counts g_c0{};  // the counts before this arm's press
FVector  g_from{}, g_dir{};  // the camera's ray at the tap

struct Result {
    int   tap = -1, cool = -1, hold = -1, combo = -1, sky = -1, after = -1, distant = -1, middle = -1;
    int   bindUsed = -1, bindMouse = -1, bindFree = -1, bindPress = -1, chat = -1, bindReset = -1;
    float perp = -1.f, t = -1.f, farM = -1.f;
} g_r;

void Go(C s) {
    g_c = s;
    g_f = 0;
    g_ms = Now();
}

void Aim(void* me, float pitch, float yaw) {
    if (void* const pc = E::GetController(me)) E::SetControlRotation(pc, ue_wrap::FRotator{pitch, yaw, 0.f});
}

// Alt as the OS posts it: a system key (context bit 29), the scan code 0x38; the release with its transition bits.
void PostAlt(bool down) {
    const HWND w = GW::GameWindow();
    if (!w) return;
    LPARAM lp = 1 | (0x38 << 16) | (1 << 29);
    if (!down) lp |= (1u << 30) | (1u << 31);
    ::PostMessageW(w, down ? WM_SYSKEYDOWN : WM_SYSKEYUP, VK_MENU, lp);
}
void Tap() {
    PostAlt(true);
    PostAlt(false);
}
void PostMiddle() {
    const HWND w = GW::GameWindow();
    RECT rc{};
    if (!w || !::GetClientRect(w, &rc)) return;
    const int x = (rc.right - rc.left) / 2, y = (rc.bottom - rc.top) / 2;
    GW::PostMouse(WM_MBUTTONDOWN, x, y, MK_MBUTTON);
    GW::PostMouse(WM_MBUTTONUP, x, y, 0);
}

void Press(void (*press)()) {
    g_c0 = coop::ping::GetCounts();
    press();
}
void TapNow() {
    Press(&Tap);
    g_sentMs = Now();
}

// The keys the Ping page is given: a letter the game binds (refused), and one neither the game nor Multivoid holds.
uint16_t g_usedVk = 0, g_freeVk = 0;
ui::ping_key_pane::Stats g_st0{};
bool g_rowSet = false;  // the drill set the rig's ping.key row: Exit resets it

void PickKeys() {
    namespace GK = coop::input::game_key_use;
    const GK::Table t = GK::ReadTable();
    for (const GK::Row& r : t.rows)
        if (r.vk >= 'A' && r.vk <= 'Z' && r.need == 0 &&
            ui::overlay_hotkeys::FunctionOnKey(r.vk, 0) == ui::overlay_hotkeys::Function::None) {
            g_usedVk = r.vk;
            break;
        }
    for (const char* k = "JKLUOPNBMYIHZX"; *k && t.readable; ++k)
        if (GK::Check(t, static_cast<uint16_t>(*k), 0).kind == GK::Kind::Free &&
            ui::overlay_hotkeys::FunctionOnKey(static_cast<uint16_t>(*k), 0) == ui::overlay_hotkeys::Function::None) {
            g_freeVk = static_cast<uint16_t>(*k);
            break;
        }
}
void PressFree() {
    GW::PostKeyDown(g_freeVk);
    GW::PostKeyUp(g_freeVk);
}
void PostX1() {
    GW::PostMouse(WM_XBUTTONDOWN, 10, 10, MAKEWPARAM(MK_XBUTTON1, XBUTTON1));
    GW::PostMouse(WM_XBUTTONUP, 10, 10, MAKEWPARAM(0, XBUTTON1));
}
// With the chat open: the side button (which the overlay does not swallow) and a letter.
void PressWhileTyping() {
    PostX1();
    PressFree();
}
std::string RowNow() { return coop::config::ResolveString(coop::config_registry::rows::ping_key); }

// The client's own ping echoed by the host: its point, while drawn.
bool Echoed(float at[3]) {
    return coop::ping::GetCounts().received > g_c0.received && coop::ping::LiveAt(1, at);
}

void Say(const char* fmt, float a = 0, float b = 0, float c = 0, float d = 0, float e = 0) {
    char line[200];
    std::snprintf(line, sizeof(line), fmt, a, b, c, d, e);
    UE_LOGI("%sclient: %s", kHead, line);
    DC::Say(std::string(kHead) + line);
}
void Invalid(const char* why) {
    UE_LOGI("%sclient: invalid %s", kHead, why);
    DC::Say(std::string(kHead) + "c1 done invalid " + why);
    Go(C::Done);
}

// Two raw asks inside the host's cooldown (the middle click's ping just taken): one a world point, one not.
void RawAsks(coop::net::Session* s, void* me) {
    FVector at{};
    E::TryGetActorLocation(me, at);
    coop::net::PingAskPayload p{};
    p.at[0] = at.X + 100.f; p.at[1] = at.Y; p.at[2] = at.Z;
    s->SendReliable(coop::net::ReliableKind::PingAsk, &p, sizeof(p));
    p.at[0] = std::numeric_limits<float>::quiet_NaN();
    s->SendReliable(coop::net::ReliableKind::PingAsk, &p, sizeof(p));
}

void Exit() {
    if (g_rowSet) coop::config::ResetValue(coop::config_registry::rows::ping_key);  // the rig's ini as it was
    g_rowSet = false;
    char line[280];
    std::snprintf(line, sizeof(line), "c1 exit tap=%d cool=%d hold=%d combo=%d sky=%d after=%d far=%d middle=%d "
                  "bind=%d%d%d%d%d%d perp=%.2f t=%.0f farm=%.1f", g_r.tap, g_r.cool, g_r.hold, g_r.combo, g_r.sky,
                  g_r.after, g_r.distant, g_r.middle, g_r.bindUsed, g_r.bindMouse, g_r.bindFree, g_r.bindPress,
                  g_r.chat, g_r.bindReset, g_r.perp, g_r.t, g_r.farM);
    UE_LOGI("%sclient: %s", kHead, line);
    DC::Say(std::string(kHead) + line);
    Go(C::Done);
}

bool Same(const coop::ping::Counts& a, const coop::ping::Counts& b) {
    return a.sent == b.sent && a.missed == b.missed && a.onCooldown == b.onCooldown;
}

void ClientTick(coop::net::Session* s) {
    void* const me = coop::players::Registry::Get().Local();
    if (!me) return;
    ++g_f;
    const uint64_t ms = Now() - g_ms;
    const coop::ping::Counts n = coop::ping::GetCounts();
    float at[3];
    switch (g_c) {
    case C::Pose: {
        const bool ready = coop::net_pump::HasAnnouncedWorldReady() && !coop::world_load_episode::InReconcileWindow();
        if (!ready || !DC::SeenHas(std::string(kHead) + "posed")) { g_f = 0; return; }
        if (g_f < kPoseTicks) return;
        static const bool red = coop::config::ResolveFlag(coop::config_registry::rows::ping_key_drill_red);
        if (red) coop::ping::SetKey("off");
        Aim(me, -30.f, kYaw);
        Go(C::TapAim);
        return;
    }
    case C::TapAim:
        if (g_f < kAimTicks) return;
        g_from = E::GetCameraLocation();
        {
            const ue_wrap::FRotator r = E::GetCameraRotation();
            const float p = r.Pitch * 0.01745329f, y = r.Yaw * 0.01745329f;
            g_dir = FVector{std::cos(p) * std::cos(y), std::cos(p) * std::sin(y), std::sin(p)};
        }
        TapNow();
        Go(C::TapCheck);
        return;
    case C::TapCheck:
        if (g_f < kReadTicks) return;
        if (n.sent != g_c0.sent + 1) { g_r.tap = 0; Exit(); return; }  // the tap sent nothing
        Go(C::TapEcho);
        return;
    case C::TapEcho: {
        if (!Echoed(at)) { if (ms > kBoundMs) Invalid("the tap's ping never came back from the host"); return; }
        const float vx = at[0] - g_from.X, vy = at[1] - g_from.Y, vz = at[2] - g_from.Z;
        const float t = vx * g_dir.X + vy * g_dir.Y + vz * g_dir.Z;
        const float px = vx - t * g_dir.X, py = vy - t * g_dir.Y, pz = vz - t * g_dir.Z;
        g_r.t = t;
        g_r.perp = std::sqrt(px * px + py * py + pz * pz);
        g_r.tap = g_r.perp < 10.f && t > 0.f && t < 3000.f ? 1 : 0;
        Say("c1 tap at=%.1f,%.1f,%.1f perp=%.2f t=%.0f", at[0], at[1], at[2], g_r.perp, t);
        Go(C::ShotNear);
        return;
    }
    case C::ShotNear:
        if (ms < kShotMs) return;
        harness::screenshot::CaptureNamed(L"ping_near.png");
        Press(&Tap);  // at once: on the cooldown
        Go(C::CoolCheck);
        return;
    case C::CoolCheck:
        if (g_f < kReadTicks) return;
        g_r.cool = n.onCooldown == g_c0.onCooldown + 1 && n.sent == g_c0.sent ? 1 : 0;
        Go(C::HoldWait);
        return;
    case C::HoldWait:
        if (Now() - g_sentMs < kCoolMs) return;
        g_c0 = n;
        PostAlt(true);
        Go(C::HoldUp);
        return;
    case C::HoldUp:
        if (ms < 400) return;  // past the tap's quarter second
        PostAlt(false);
        Go(C::HoldCheck);
        return;
    case C::HoldCheck:
        if (g_f < kReadTicks) return;
        g_r.hold = Same(n, g_c0) ? 1 : 0;
        g_c0 = n;
        PostAlt(true);
        GW::PostKeyDown(VK_F13);
        GW::PostKeyUp(VK_F13);
        PostAlt(false);
        Go(C::ComboCheck);
        return;
    case C::ComboCheck:
        if (g_f < kReadTicks) return;
        g_r.combo = Same(n, g_c0) ? 1 : 0;
        Aim(me, 80.f, kYaw);
        Go(C::SkyAim);
        return;
    case C::SkyAim:
        if (g_f < kAimTicks) return;
        Press(&Tap);
        Go(C::SkyCheck);
        return;
    case C::SkyCheck:
        if (g_f < kReadTicks) return;
        g_r.sky = n.missed == g_c0.missed + 1 && n.sent == g_c0.sent ? 1 : 0;
        Aim(me, -30.f, kYaw);
        Go(C::AfterAim);
        return;
    case C::AfterAim:
        if (g_f < kAimTicks) return;
        TapNow();  // the miss spent no cooldown: this sends
        Go(C::AfterCheck);
        return;
    case C::AfterCheck:
        if (g_f < kReadTicks) return;
        g_r.after = n.sent == g_c0.sent + 1 ? 1 : 0;
        Go(C::FarWait);
        return;
    case C::FarWait:
        if (Now() - g_sentMs < kCoolMs) return;
        Aim(me, -4.f, kYaw);
        Go(C::FarAim);
        return;
    case C::FarAim:
        if (g_f < kAimTicks) return;
        g_from = E::GetCameraLocation();
        TapNow();
        Go(C::FarCheck);
        return;
    case C::FarCheck:
        if (g_f < kReadTicks) return;
        if (n.sent != g_c0.sent + 1) { g_r.distant = 0; Go(C::ArrowWait); return; }
        Go(C::FarEcho);
        return;
    case C::FarEcho: {
        if (!Echoed(at)) { if (ms > kBoundMs) Invalid("the far ping never came back from the host"); return; }
        const float dx = at[0] - g_from.X, dy = at[1] - g_from.Y, dz = at[2] - g_from.Z;
        g_r.farM = std::sqrt(dx * dx + dy * dy + dz * dz) / 100.f;
        g_r.distant = g_r.farM > 15.f ? 1 : 0;  // past the ring's full-size reach: drawn smaller
        Say("c1 far at=%.1f,%.1f,%.1f dist=%.1f m", at[0], at[1], at[2], g_r.farM);
        Go(C::ShotFar);
        return;
    }
    case C::ShotFar:
        if (ms < kShotMs) return;
        harness::screenshot::CaptureNamed(L"ping_far.png");
        Go(C::ArrowWait);
        return;
    case C::ArrowWait:
        if (Now() - g_sentMs < kCoolMs) return;
        Aim(me, -30.f, kYaw);
        Go(C::ArrowAim);
        return;
    case C::ArrowAim:
        if (g_f < kAimTicks) return;
        TapNow();
        Go(C::ArrowEcho);
        return;
    case C::ArrowEcho:
        if (!Echoed(at)) { if (ms > kBoundMs) Invalid("the arrow's ping never came back from the host"); return; }
        Aim(me, -10.f, kYaw + 180.f);  // turned away: the ping is behind
        Go(C::ShotBehind);
        return;
    case C::ShotBehind:
        if (ms < kShotMs) return;
        harness::screenshot::CaptureNamed(L"ping_arrow_behind.png");
        Aim(me, -10.f, kYaw + 90.f);  // a quarter turn: the ping is to the right
        Go(C::ShotSide);
        return;
    case C::ShotSide:
        if (ms < 500) return;
        harness::screenshot::CaptureNamed(L"ping_arrow_side.png");
        Aim(me, -30.f, kYaw);
        Go(C::MidWait);
        return;
    case C::MidWait:
        if (Now() - g_sentMs < kCoolMs) return;
        coop::ping::SetKey("middle");
        Press(&Tap);  // Alt is not the key now
        Go(C::MidAltCheck);
        return;
    case C::MidAltCheck:
        if (g_f < kReadTicks) return;
        g_r.middle = n.sent == g_c0.sent ? 1 : 0;
        Press(&PostMiddle);
        g_sentMs = Now();
        Go(C::MidCheck);
        return;
    case C::MidCheck:
        if (g_f < kReadTicks) return;
        if (g_r.middle == 1) g_r.middle = n.sent == g_c0.sent + 1 ? 1 : 0;
        coop::ping::SetKey("alt");
        RawAsks(s, me);
        PickKeys();
        if (!g_usedVk || !g_freeVk) { Invalid("the game's key table gave no bound letter or no free one"); return; }
        GW::PostKeyDown(VK_F1);  // the menu open: the page's capture reads presses only then
        GW::PostKeyUp(VK_F1);
        Go(C::BindOpen);
        return;
    // ---- the F1 page's capture: a game key refused, a side button and a free key taken ----
    case C::BindOpen:
        if (g_f < kAimTicks) return;
        g_st0 = ui::ping_key_pane::ReadStats();
        ui::ping_key_pane::BeginCapture();
        GW::PostKeyDown(g_usedVk);
        GW::PostKeyUp(g_usedVk);
        Go(C::UsedCheck);
        return;
    case C::UsedCheck:
        if (g_f < kReadTicks) return;
        g_r.bindUsed = ui::ping_key_pane::ReadStats().refused == g_st0.refused + 1 && RowNow() == "alt" ? 1 : 0;
        g_st0 = ui::ping_key_pane::ReadStats();
        ui::ping_key_pane::BeginCapture();
        GW::PostMouse(WM_XBUTTONDOWN, 10, 10, MAKEWPARAM(MK_XBUTTON1, XBUTTON1));
        GW::PostMouse(WM_XBUTTONUP, 10, 10, MAKEWPARAM(0, XBUTTON1));
        g_rowSet = true;
        Go(C::MouseCheck);
        return;
    case C::MouseCheck:
        if (g_f < kReadTicks) return;
        g_r.bindMouse = ui::ping_key_pane::ReadStats().taken == g_st0.taken + 1 && RowNow() == "0x05" &&
                        coop::ping::KeyVk() == VK_XBUTTON1 ? 1 : 0;
        g_st0 = ui::ping_key_pane::ReadStats();
        ui::ping_key_pane::BeginCapture();
        PressFree();
        Go(C::FreeCheck);
        return;
    case C::FreeCheck:
        if (g_f < kReadTicks) return;
        g_r.bindFree = ui::ping_key_pane::ReadStats().taken == g_st0.taken + 1 &&
                       RowNow() == coop::ping::KeyText(g_freeVk) && coop::ping::KeyVk() == g_freeVk ? 1 : 0;
        GW::PostKeyDown(VK_F1);  // the menu closed: the key reaches the game, and the ping
        GW::PostKeyUp(VK_F1);
        Go(C::PressWait);
        return;
    case C::PressWait:
        if (Now() - g_sentMs < kCoolMs) return;
        Press(&PressFree);
        g_sentMs = Now();
        Go(C::PressCheck);
        return;
    case C::PressCheck:
        if (g_f < kReadTicks) return;
        g_r.bindPress = n.sent == g_c0.sent + 1 ? 1 : 0;
        coop::ping::SetKey("0x05");  // the side button: the press the overlay passes on while the chat is open
        ui::chat_input::Open();
        Go(C::ChatOpen);
        return;
    // ---- typing in the chat: no press asks for a ping ----
    case C::ChatOpen:
        if (!coop::input::input_owner::OverlayOwnsText()) {
            if (ms > 5000) Invalid("the chat never took the keyboard");
            return;
        }
        if (g_f < kAimTicks) return;
        Press(&PressWhileTyping);
        Go(C::ChatCheck);
        return;
    case C::ChatCheck:
        if (g_f < kReadTicks) return;
        g_r.chat = Same(n, g_c0) ? 1 : 0;  // not sent, not dropped on the cooldown: never asked
        ui::chat_input::Close();
        Go(C::ChatAfter);
        return;
    case C::ChatAfter:
        if (Now() - g_sentMs < kCoolMs || coop::input::input_owner::OverlayOwnsText()) return;
        Press(&PostX1);  // the chat closed: the same button pings
        Go(C::ChatAfterCheck);
        return;
    case C::ChatAfterCheck:
        if (g_f < kReadTicks) return;
        if (g_r.chat == 1) g_r.chat = n.sent == g_c0.sent + 1 ? 1 : 0;
        coop::config::ResetValue(coop::config_registry::rows::ping_key);
        g_rowSet = false;
        Go(C::ResetCheck);
        return;
    case C::ResetCheck:
        if (g_f < kReadTicks) return;
        g_r.bindReset = RowNow() == "alt" && coop::ping::KeyVk() == VK_MENU ? 1 : 0;
        Exit();
        return;
    case C::Done:
        return;
    }
}

// ---- the host: the pose order, its pictures, the judge ----

enum class H : uint8_t { Arm, Wait, Settle, Done };
H        g_h = H::Arm;
uint64_t g_hMs = 0;
uint32_t g_hTicks = 0;
uint32_t g_hReceived = 0;  // pings seen so far, for the pictures
uint64_t g_shotDueMs = 0;
uint32_t g_shots = 0;
int      g_match = -1;     // the client's tap point is the one the host took
std::string g_exit;

void HostEnds(RV::Outcome o, const std::string& why) {
    UE_LOGI("%shost %s: %s", kHead, o == RV::Outcome::Pass ? "PASS" : o == RV::Outcome::Fail ? "FAIL" : "INVALID",
            why.c_str());
    RV::Say("ping_key", o, "%s", why.c_str());
    g_h = H::Done;
}

// A picture of each ping on the host's own screen: another player's view of the client's rings.
void HostShots() {
    const uint32_t got = coop::ping::GetCounts().received;
    if (got > g_hReceived) {
        g_hReceived = got;
        g_shotDueMs = Now() + kShotMs;
    }
    if (g_shotDueMs != 0 && Now() >= g_shotDueMs && g_shots < 6) {
        wchar_t name[48];
        std::swprintf(name, 48, L"ping_host_%u.png", ++g_shots);
        harness::screenshot::CaptureNamed(name);
        g_shotDueMs = 0;
    }
}

void Judge() {
    int tap = 0, cool = 0, hold = 0, combo = 0, sky = 0, after = 0, distant = 0, middle = 0;
    char bind[8] = {};
    const bool read = std::sscanf(g_exit.c_str(), "tap=%d cool=%d hold=%d combo=%d sky=%d after=%d far=%d middle=%d "
                                  "bind=%6s", &tap, &cool, &hold, &combo, &sky, &after, &distant, &middle, bind) == 9;
    const uint32_t refused = coop::ping::GetCounts().refused;
    const bool pass = read && tap == 1 && cool == 1 && hold == 1 && combo == 1 && sky == 1 && after == 1 &&
                      distant == 1 && middle == 1 && std::string(bind) == "111111" && g_match == 1 && refused == 2;
    char why[320];
    std::snprintf(why, sizeof(why), "client %s; host: tap point matches %d, raw asks refused %u (want 2)",
                  g_exit.c_str(), g_match, refused);
    HostEnds(pass ? RV::Outcome::Pass : RV::Outcome::Fail, why);
}

void HostTick(coop::net::Session* s) {
    if (g_h == H::Arm) {
        if (!coop::host_world_settle::Settled() || !s->IsSlotWorldReady(1)) return;
        if (!coop::teleport_client::OrderToPose(*s, 1, kPad, ue_wrap::FRotator{0.f, kYaw, 0.f})) return;
        DC::Say(std::string(kHead) + "posed");
        UE_LOGI("%shost: slot 1 ordered to the pad", kHead);
        g_h = H::Wait;
        g_hMs = Now();
        return;
    }
    HostShots();
    std::string rest;
    if (g_h == H::Wait) {
        if (g_match < 0 && DC::SeenRestOf(std::string(kHead) + "c1 tap at=", &rest)) {
            float x = 0, y = 0, z = 0, at[3];
            g_match = std::sscanf(rest.c_str(), "%f,%f,%f", &x, &y, &z) == 3 && coop::ping::LiveAt(1, at) &&
                              std::fabs(at[0] - x) < 1.f && std::fabs(at[1] - y) < 1.f && std::fabs(at[2] - z) < 1.f
                          ? 1 : 0;
        }
        if (DC::SeenRestOf(std::string(kHead) + "c1 exit ", &rest)) {
            g_exit = rest;
            g_h = H::Settle;  // the raw asks crossed before the exit word; a settle for their reads
        } else if (DC::SeenRestOf(std::string(kHead) + "c1 done ", &rest)) {
            HostEnds(RV::Outcome::Invalid, "client: " + rest);
        } else if (Now() - g_hMs > 240000) {
            HostEnds(RV::Outcome::Invalid, "the client never finished its arms");
        }
        return;
    }
    if (g_h == H::Settle && ++g_hTicks >= 120) Judge();
}

}  // namespace

void Tick(coop::net::Session* s) {
    static const bool on = coop::config::ResolveFlag(::coop::config_registry::rows::ping_key_drill);
    if (!on || !s || !s->running() || !s->connected()) return;
    if (s->role() == coop::net::Role::Host) {
        if (g_h != H::Done) HostTick(s);
    } else if (coop::players::Registry::Get().LocalPeerId() == 1 && g_c != C::Done) {
        ClientTick(s);
    }
}

void OnDisconnect() {
    if (g_h != H::Done) { g_h = H::Arm; g_hTicks = 0; g_match = -1; }
    if (g_c != C::Done) { Go(C::Pose); g_r = Result{}; }
    if (g_rowSet) coop::config::ResetValue(coop::config_registry::rows::ping_key);
    g_rowSet = false;
}

}  // namespace coop::dev::ping_key_drill
