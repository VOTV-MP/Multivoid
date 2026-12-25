// coop/dev/chat_drill_native.cpp -- see coop/dev/chat_drill_native.h.

#include "coop/dev/chat_drill_native.h"
#include "chat_drill_native_detail.h"

#include "coop/comms/chat_feed.h"
#include "coop/comms/chat_sync.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/command_drill.h"
#include "coop/dev/drill_cursor.h"
#include "coop/dev/frame_gaps.h"
#include "coop/dev/game_window.h"
#include "coop/dev/posted_click.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/session/host_world_settle.h"
#include "coop/session/shutdown.h"
#include "ui/chat/chat_bar.h"
#include "ui/chat/chat_lines.h"
#include "ui/native_pointer.h"
#include "ui/mod_keys.h"
#include "ui/window_filter.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/world_identity.h"

#include <windows.h>

#include <atomic>
#include <cstdarg>
#include <cstdio>

namespace coop::dev::chat_drill_native {
namespace {

namespace RV = coop::rig_verdict;
namespace GT = ue_wrap::game_thread;
namespace WI = ue_wrap::world_identity;
namespace GW = coop::dev::game_window;
namespace PC = coop::dev::posted_click;
namespace CF = coop::chat_feed;
namespace U  = ue_wrap::umg;

constexpr const char* kTag = "chat_native";
constexpr int kSeedLines = 24;   // the host's chat lines said before a joiner exists, which are its seed

std::atomic<uint32_t> g_off{0};          // a bit per Fix, set by a red arm
std::atomic<bool> g_started{false};
std::atomic<uint32_t> g_world{0};        // the world generation the drill runs in, 0 while it is not watching
bool g_seeded = false;                   // game thread
bool g_premised = false;                 // client 1's premises were asked, game thread

// Why the running leg ended short, on the drill's thread. The first reason recorded stands.
struct Why {
    bool invalid = false;
    std::string code;
    char text[240] = {};
} g_why;

void Record(bool invalid, const char* code, const char* fmt, va_list ap) {
    if (g_why.text[0]) return;
    g_why.invalid = invalid;
    g_why.code = code;
    std::vsnprintf(g_why.text, sizeof g_why.text, fmt, ap);
}

// The row client 1's steps need and this peer runs without, or null.
const char* MissingClientRow() {
    namespace CR = coop::config_registry;
    if (!coop::config::ResolveFlag(CR::rows::drill_cursor)) return "drill_cursor=1";
    if (!coop::config::ResolveFlag(CR::rows::voice_enabled)) return "voice.enabled=1";
    if (!coop::config::ResolveFlag(CR::rows::voice_nomic_drill)) return "voice_nomic_drill=1";
    return nullptr;
}

}  // namespace

bool Disabled(Fix fix) { return (g_off.load(std::memory_order_relaxed) & (1u << static_cast<int>(fix))) != 0; }

namespace detail {

bool Q(const std::function<bool()>& f) {
    return GT::RunAndWait([&](std::atomic<int>& answer) { answer.store(f() ? 1 : 2); }) == 1;
}

bool Failed(const char* code, const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    Record(false, code, fmt, ap);
    va_end(ap);
    return false;
}

bool Invalid(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    Record(true, "", fmt, ap);
    va_end(ap);
    return false;
}

void ClearReason() { g_why = Why{}; }

const char* ReasonText() { return g_why.text; }

void Note(const char* fmt, ...) {
    char buf[320];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    UE_LOGI("[CHAT-NATIVE] %s", buf);
}

namespace {

// The ground the drill stands on is gone, so what it waits for says nothing: INVALID.
bool Gone(const char* what) {
    const uint32_t world = g_world.load();
    if (world != 0 && Q([world] { return WI::Generation() != world; })) {
        Invalid("the world changed under the drill, waiting for %s", what);
        return true;
    }
    if (coop::shutdown::IsShuttingDown()) {
        Invalid("the game is shutting down, waiting for %s", what);
        return true;
    }
    return false;
}

}  // namespace

bool WaitUntil(const char* what, const std::function<bool()>& cond, uint64_t boundMs) {
    const uint64_t start = ::GetTickCount64();
    while (!Q(cond)) {
        if (Gone(what)) return false;
        if (::GetTickCount64() - start > boundMs) return Invalid("timed out waiting for %s", what);
        ::Sleep(5);
    }
    return true;
}

bool Frames(unsigned frames) {
    const uint64_t until = coop::dev::frame_gaps::Serial() + frames;
    return WaitUntil("frames to be presented", [until] { return coop::dev::frame_gaps::Serial() >= until; });
}

bool WithinFrames(unsigned frames, const std::function<bool()>& cond) {
    const uint64_t until = coop::dev::frame_gaps::Serial() + frames;
    const uint64_t start = ::GetTickCount64();
    while (coop::dev::frame_gaps::Serial() < until) {
        if (Q(cond)) return true;
        if (Gone("the screen to answer")) return false;
        if (::GetTickCount64() - start > kBoundMs) return Invalid("the window did not present %u frames", frames);
        ::Sleep(5);
    }
    return Q(cond);
}

bool KeyDown(unsigned vk) {
    return Q([vk] { return GW::PostKeyDown(vk); }) || Invalid("the game window was not found to post a key to");
}
bool KeyUp(unsigned vk) {
    return Q([vk] { return GW::PostKeyUp(vk); }) || Invalid("the game window was not found to post a key to");
}
bool KeyRepeat(unsigned vk) {
    return Q([vk] { return GW::PostKeyRepeat(vk); }) || Invalid("the game window was not found to post a key to");
}

bool Press(unsigned vk) { return KeyDown(vk) && Frames(2) && KeyUp(vk) && Frames(2); }

bool Type(const wchar_t* text) {
    for (const wchar_t* c = text; *c; ++c) {
        const wchar_t ch = *c;
        if (!Q([ch] { return GW::PostChar(ch); })) return Invalid("the game window was not found to post a character to");
    }
    return Frames(3);
}

bool Click(const std::function<void*()>& widgetOf, const char* what) {
    enum class S { Aim, Down, Land, Up, Done };
    PC::Aim aim;
    S state = S::Aim;
    const char* bad = nullptr;
    Q([] { ui::native_pointer::Hold(); return true; });
    const bool done = WaitUntil(what, [&] {
        void* const widget = widgetOf();
        if (!widget) { bad = "there is no such widget to press"; return true; }
        switch (state) {
        case S::Aim:
            switch (PC::AimAtWidget(aim, widget)) {
            case PC::Aimed::Wait:     break;
            case PC::Aimed::NoWindow: bad = "the game window was not found to post to"; break;
            case PC::Aimed::Covered:  bad = PC::kCoveredText; break;
            case PC::Aimed::On:       state = S::Down; break;
            }
            break;
        case S::Down:
            switch (PC::PostDown(aim, widget)) {
            case PC::Pressed::Sent:     state = S::Land; break;
            case PC::Pressed::Moved:    state = S::Aim; break;
            case PC::Pressed::NoWindow: bad = "the game window was not found to post to"; break;
            }
            break;
        case S::Land:
            switch (PC::AwaitPress(aim, widget, what)) {
            case PC::Landing::Wait:   break;
            case PC::Landing::Landed: state = PC::PostUp(aim) ? S::Up : S::Land; break;
            case PC::Landing::Lost:   state = S::Aim; break;
            case PC::Landing::GaveUp: bad = PC::kNeverPressedText; break;
            }
            break;
        case S::Up:
            if (PC::ClickHandled(aim)) state = S::Done;
            break;
        case S::Done:
            break;
        }
        return bad != nullptr || state == S::Done;
    });
    const bool framed = done && Frames(2);
    Q([] { ui::native_pointer::Release(); return true; });
    if (!framed) return false;
    return bad ? Invalid("%s: %s", what, bad) : true;
}

bool ClickAt(float fx, float fy) {
    RECT r{};
    if (!Q([&] { HWND const w = GW::GameWindow(); return w && ::GetClientRect(w, &r) != 0; }))
        return Invalid("the game window was not found to click");
    const int x = static_cast<int>(static_cast<float>(r.right) * fx), y = static_cast<int>(static_cast<float>(r.bottom) * fy);
    PC::Aim aim;
    Q([&] { ui::native_pointer::Hold(); return PC::Move(aim, x, y); });
    bool ok = Frames(3);
    ok = ok && Q([&] { return GW::PostMouse(WM_LBUTTONDOWN, x, y, MK_LBUTTON); });
    ok = ok && Frames(3);
    ok = ok && Q([&] { return GW::PostMouse(WM_LBUTTONUP, x, y, 0); });
    ok = ok && Frames(5);
    Q([] { ui::native_pointer::Release(); return true; });
    return ok || Invalid("the click on the world could not be posted");
}

bool Wheel(const std::function<void*()>& widgetOf, bool up) {
    PC::Aim aim;
    const char* bad = nullptr;
    Q([] { ui::native_pointer::Hold(); return true; });
    bool ok = WaitUntil("the pointer to stand on the history", [&] {
        void* const widget = widgetOf();
        const PC::Aimed a = widget ? PC::AimAtWidget(aim, widget) : PC::Aimed::NoWindow;
        if (a == PC::Aimed::NoWindow) bad = "the history or the window was not found";
        if (a == PC::Aimed::Covered) bad = PC::kCoveredText;
        return bad != nullptr || a == PC::Aimed::On;
    });
    ok = ok && !bad && Q([&] {
        return GW::PostWheel(static_cast<int>(aim.x), static_cast<int>(aim.y), up ? WHEEL_DELTA : -WHEEL_DELTA);
    });
    ok = ok && Frames(4);
    Q([] { ui::native_pointer::Release(); return true; });
    if (bad) return Invalid("the wheel: %s", bad);
    return ok || Invalid("the wheel step could not be posted");
}

bool BarOpen() { return ui::chat_bar::IsOpen(); }

std::string BarLine() {
    std::string out;
    Q([&] { out = ui::chat_bar::ReadForDrill().line; return true; });
    return out;
}

namespace {

bool FieldUp() { return ui::chat_bar::ReadForDrill().fieldActive; }

}  // namespace

// The key stays down until the bar is up: the character it types arrives after the key-down is read, and it is the held key
// that swallows it.
bool OpenBar() {
    const unsigned key = ui::mod_keys::ChatVk();
    // Each wait reads `what` when it gives up, so the reason carries the gate as it then stood.
    char what[240] = "the chat key to be listened to";
    // A press under a join's cover is dropped for good: the key goes down only once every gate is open.
    if (!WaitUntil(what, [&what] {
            const std::string gate = ui::window_filter::ChatOpenBlocker();
            std::snprintf(what, sizeof what, "the chat key to be listened to (%s)", gate.c_str());
            return gate.empty();
        }))
        return false;
    if (!KeyDown(key)) return false;
    std::snprintf(what, sizeof what, "the chat key to put the typing bar up");
    const bool up = WaitUntil(what, [&what] {
        if (FieldUp()) return true;
        const std::string gate = ui::window_filter::ChatOpenBlocker();
        std::snprintf(what, sizeof what, "the chat key to put the typing bar up (%s)",
                      gate.empty() ? "no gate names a reason" : gate.c_str());
        return false;
    });
    if (!up) {
        KeyUp(key);
        return false;
    }
    return KeyUp(key) && Frames(3);
}

bool ReopenBar(const char* code) {
    const unsigned key = ui::mod_keys::ChatVk();
    if (!KeyDown(key)) return false;
    if (!WithinFrames(120, &FieldUp)) {
        std::string gate;
        Q([&] { gate = ui::window_filter::ChatOpenBlocker(); return true; });
        Failed(code, "the typing bar did not open again: %s", gate.empty() ? "no gate names a reason" : gate.c_str());
        KeyUp(key);
        return false;
    }
    return KeyUp(key) && Frames(3);
}

bool CloseBar() {
    if (!Press(VK_ESCAPE)) return false;
    return WaitUntil("Escape to close the typing bar", [] { return !ui::chat_bar::IsOpen(); }) && Frames(3);
}

Rows ReadRows() {
    Rows rows;
    Q([&] { ui::chat_lines::RowsForDrill(rows.history, rows.live); return true; });
    return rows;
}

ui::chat_lines::DrillView View() {
    ui::chat_lines::DrillView view;
    Q([&] { view = ui::chat_lines::ReadForDrill(); return true; });
    return view;
}

void PushLines(const char* tag, int count) {
    Q([&] {
        for (int i = 0; i < count; ++i) {
            char line[96];
            std::snprintf(line, sizeof line, "[native-drill] %s %03d", tag, i);
            CF::Push(std::string(line), CF::Keep::History);
        }
        return true;
    });
}

bool WaitHistory(size_t rows) {
    std::vector<ui::chat_lines::DrillRow> history, live;
    const bool ok = WaitUntil("the history to be built", [&] {
        ui::chat_lines::RowsForDrill(history, live);
        return history.size() == rows;
    });
    if (!ok) Note("the history holds %zu rows, not the %zu the leg needs", history.size(), rows);
    return ok;
}

bool PlaceOf(void* widget, float& y, float& height) {
    ue_wrap::FVector2D at{}, size{};
    float scale = 0.f;
    if (!widget || !U::WidgetScreenRect(widget, at, size, &scale) || scale <= 0.f) return false;
    y = at.Y / scale;
    height = size.Y / scale;
    return true;
}

bool ScreenY(void* widget, float& y, float& height) {
    return Q([&] { return PlaceOf(widget, y, height); });
}

void CleanUp() {
    g_off.store(0, std::memory_order_relaxed);
    for (const unsigned vk : {static_cast<unsigned>('W'), ui::mod_keys::ChatVk()}) Q([vk] { return GW::PostKeyUp(vk); });
    CloseYieldDialog();
    ClosePause();
    Q([] { ui::chat_bar::Close(); return true; });
    Frames(3);
}

}  // namespace detail

namespace {

using namespace detail;

// One leg as it stands: it must pass.
bool Run(const char* name, bool (*leg)()) {
    ClearReason();
    const bool ok = leg();
    const Why why = g_why;   // the clean-up's waits may set a reason of their own
    CleanUp();
    if (ok) {
        Note("%s PASS:", name);
        return true;
    }
    Note("%s %s: %s", name, why.invalid ? "INVALID" : "FAIL", why.text);
    RV::Say(kTag, why.invalid ? RV::Outcome::Invalid : RV::Outcome::Fail, "%s: %s", name, why.text);
    return false;
}

// The same leg with one fix switched off: it must fail, and by the reason the switch makes.
bool Red(const char* name, Fix fix, const char* code, bool (*leg)()) {
    ClearReason();
    g_off.store(1u << static_cast<int>(fix), std::memory_order_relaxed);
    const bool ok = leg();
    const Why why = g_why;
    CleanUp();
    if (!ok && !why.invalid && why.code == code) {
        Note("%s PASS: failed as expected: %s", name, why.text);
        return true;
    }
    const bool invalid = !ok && why.invalid;
    const char* lead = ok ? "passed with its fix switched off" : invalid ? "" : "failed by another reason: ";
    const char* text = ok ? "" : why.text;
    Note("%s %s: %s%s", name, invalid ? "INVALID" : "FAIL", lead, text);
    RV::Say(kTag, invalid ? RV::Outcome::Invalid : RV::Outcome::Fail, "%s: %s%s", name, lead, text);
    return false;
}

bool RunHost() {
    // The short legs first: a fault shows early.
    return Run("look", &LegLook) && Run("keys", &LegKeys) && Run("escape", &LegEscape) && Run("focus", &LegFocus) &&
           Run("scroll", &LegScroll) && Run("evict", &LegEvict) && Red("red_heights", Fix::Heights, "heights", &LegEvict) &&
           Run("yield", &LegYield) && Run("ttl", &LegTtl) && Run("spread", &LegSpread) && Run("cost", &LegCost) &&
           Red("red_nav_keys", Fix::NavKeys, "no_pin", &LegScroll) && Red("red_yields", Fix::Yields, "dialog_waits", &LegYield) &&
           Red("red_spread", Fix::Spread, "burst", &LegSpread) && Red("red_ttl_call", Fix::TtlCall, "faded_open", &LegTtl);
}

DWORD WINAPI Thread(LPVOID arg) {
    const bool host = arg != nullptr;
    bool cursor = false;
    Q([&] {
        coop::dev::frame_gaps::Start();
        coop::dev::drill_cursor::EnsureInstalled();
        cursor = coop::dev::drill_cursor::Installed();
        ui::window_filter::SetDrillForeground(true);
        g_world.store(WI::Generation());
        return true;
    });
    if (!cursor) {
        RV::Say(kTag, RV::Outcome::Invalid, "the drill cursor is not installed: run with drill_cursor=1");
    } else if (!host) {
        RunClient();
    } else if (RunHost()) {
        Note("host legs PASS:");
        Q([] { coop::chat_sync::QueueSend(kHostDone); return true; });
    }
    g_world.store(0);
    Q([] {
        ui::window_filter::SetDrillForeground(false);
        coop::dev::frame_gaps::Stop();
        return true;
    });
    return 0;
}

}  // namespace

namespace detail {

void StopWatchingWorld() { g_world.store(0); }

void Verdict(const char* failedStep) {
    if (!failedStep) {
        RV::Say(kTag, RV::Outcome::Pass);
        return;
    }
    Note("%s %s: %s", failedStep, g_why.invalid ? "INVALID" : "FAIL", g_why.text);
    RV::Say(kTag, g_why.invalid ? RV::Outcome::Invalid : RV::Outcome::Fail, "%s: %s", failedStep, g_why.text);
}

}  // namespace detail

void Tick(coop::net::Session* session) {
    const bool host = session->role() == coop::net::Role::Host;
    if (host && !g_seeded && coop::chat_sync::SessionActive()) {
        g_seeded = true;
        for (int i = 0; i < kSeedLines; ++i) {
            char line[64];
            std::snprintf(line, sizeof line, "[native-drill] seed %02d", i);
            coop::chat_sync::QueueSend(line);
        }
    }
    if (g_started.load()) return;
    // Client 1's first tick in the world comes before it says that world is ready, which the host's first leg waits for: a
    // client whose steps cannot run ends the run here, on its own INVALID line.
    if (!host && !g_premised && coop::players::Registry::Get().LocalPeerId() == 1) {
        g_premised = true;
        if (const char* const row = MissingClientRow()) {
            g_started.store(true);
            RV::Say(kTag, RV::Outcome::Invalid, "premise: client 1 runs without %s", row);
            return;
        }
    }
    if (host ? !(coop::host_world_settle::Settled() && session->IsSlotWorldReady(1))
             : !coop::dev::command_drill::ClientReady(session))
        return;
    g_started.store(true);
    if (!host && coop::players::Registry::Get().LocalPeerId() != 1) return;
    const HANDLE thread = ::CreateThread(nullptr, 0, &Thread, host ? reinterpret_cast<LPVOID>(1) : nullptr, 0, nullptr);
    if (thread) ::CloseHandle(thread);
}

void OnDisconnect() {
    g_off.store(0, std::memory_order_relaxed);
    g_seeded = false;
    g_premised = false;
    g_started.store(false);
}

}  // namespace coop::dev::chat_drill_native
