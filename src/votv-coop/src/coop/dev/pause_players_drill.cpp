// coop/dev/pause_players_drill.cpp -- the Players page drill's runner, its verdict, the posted press and the steps every arm
// starts with. The arms are in pause_players_drill_solo.cpp, pause_players_drill_peers.cpp, pause_players_drill_tabs.cpp,
// pause_players_drill_admin.cpp, pause_players_drill_cheats.cpp and the two pause_players_drill_rights files. See coop/dev/pause_players_drill.h.

#include "coop/dev/pause_players_drill.h"

#include "pause_players_drill_detail.h"

#include "mod_settings_drill_detail.h"

#include "coop/commands/command_sync.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_chat.h"
#include "coop/moderation/ban_list.h"
#include "coop/text/utf8_codec.h"
#include "coop/player/players_registry.h"
#include "ui/pause_menu_state.h"
#include "ui/native_pointer.h"
#include "ui/pause_players/pause_players.h"
#include "ui/pause_players/pause_players_dev.h"
#include "harness/screenshot.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_widget.h"
#include "ue_wrap/engine/ui_menu.h"
#include "ue_wrap/engine/widget_click.h"
#include "ue_wrap/engine/widget_pixels.h"
#include "ue_wrap/engine/widget_state.h"

#include <windows.h>

#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace coop::dev::pause_players_drill {
namespace detail {

namespace R   = ue_wrap::reflection;
namespace PC  = coop::dev::posted_click;
namespace RV  = coop::rig_verdict;
namespace PP  = ui::pause_players;
namespace Dev = ui::pause_players::dev;
namespace DC  = coop::dev::drill_chat;
namespace PS  = coop::dev::mod_settings_drill::detail::pause;
namespace E   = ue_wrap::engine;
namespace U   = ue_wrap::umg;


// Game thread only.
std::string    g_arm;
bool           g_red = false;
bool           g_host = false;
uint64_t       g_stepMs = 0;
unsigned       g_enter0 = 0;
unsigned short g_picked = 0;
std::string    g_reply;
unsigned       g_replies = 0;
bool           g_baseListed = false;
unsigned       g_resume0 = 0;
unsigned       g_joined = 0;

namespace {

bool        g_hosting = false;
bool        g_enabled = false;
bool        g_chosen = false;
bool        g_finished = false;
bool        g_peerArm = false;     // the arm has a script for each peer: a failed end is told to the other one
const Step* g_steps = nullptr;
size_t      g_count = 0;
size_t      g_at = 0;
PC::Aim     g_aim;
int         g_phase = 0;           // the press's own phases
std::string g_tag;

}  // namespace

const char* Arg() { return g_steps && g_at < g_count ? g_steps[g_at].arg : nullptr; }

void Finish(RV::Outcome o, const char* what) {
    if (g_finished) return;
    g_finished = true;
    ui::native_pointer::Release();
    if (o == RV::Outcome::Invalid && (g_arm == "volume" || g_arm == "valuebox")) ShotNow(L"pause-players-volume-invalid.png");   // what the page looked like
    RV::Say(g_tag.c_str(), o, "%s", what);
    if (g_peerArm && o != RV::Outcome::Pass) DC::Say(kFailedLine);
    PeersCleanup();
}

void FinishF(RV::Outcome o, const char* fmt, ...) {
    char buf[384];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, args);
    va_end(args);
    Finish(o, buf);
}

void Fail(const char* what) { Finish(RV::Outcome::Fail, what); }
void Invalid(const char* what) { Finish(RV::Outcome::Invalid, what); }

void EndQuiet(const char* what) {
    if (g_finished) return;
    g_finished = true;
    ui::native_pointer::Release();
    UE_LOGI("pause_players_drill: %s ends with no verdict of its own: %s", g_tag.c_str(), what);
    PeersCleanup();
}

bool ShotNow(const wchar_t* file) {
    const bool ok = harness::screenshot::CaptureNamed(file);
    UE_LOGI("pause_players_drill: shot coop-screenshots/%ls %s", file, ok ? "written" : "NOT written");
    return ok;
}

void* Menu() { return ue_wrap::ui_menu::PauseMenu(); }

void OnReply(std::string_view line) {
    if (line.substr(0, 5) == "[mv] ") return;   // /mv's notice to a holder of the log node, not the reply
    g_reply.assign(line);
    ++g_replies;
}

// ---- the press: a posted pointer on the widget, down, the button read pressed, up, the click handled ----------------------

namespace {

// `fraction` < 0 presses the widget's centre; otherwise the point at that fraction of its width, at mid height (a slider).
Res PressImpl(void* widget, float fraction, const char* what) {
    if (!widget) return Res::Wait;
    switch (g_phase) {
    case 0:
        switch (PC::AimAtWidget(g_aim, widget)) {
        case PC::Aimed::Wait: return Res::Wait;
        case PC::Aimed::NoWindow: Invalid("the game window was not found to post to"); return Res::Wait;
        case PC::Aimed::Covered: Invalid(PC::kCoveredText); return Res::Wait;
        case PC::Aimed::On: g_phase = fraction < 0.f ? 1 : 4; return Res::Wait;
        }
        return Res::Wait;
    case 4:
        switch (PC::AimAtPoint(g_aim, g_aim.rectX + g_aim.rectW * fraction, g_aim.rectY + g_aim.rectH * 0.5f)) {
        case PC::Aimed::Wait: return Res::Wait;
        case PC::Aimed::NoWindow: Invalid("the game window was not found to post to"); return Res::Wait;
        case PC::Aimed::Covered: Invalid(PC::kCoveredText); return Res::Wait;
        case PC::Aimed::On: g_phase = 1; return Res::Wait;
        }
        return Res::Wait;
    case 1:
        switch (PC::PostDown(g_aim, fraction < 0.f ? widget : nullptr)) {
        case PC::Pressed::Sent: g_phase = 2; break;
        case PC::Pressed::Moved: g_phase = 0; break;
        case PC::Pressed::NoWindow: Invalid("the game window was not found to post to"); break;
        }
        return Res::Wait;
    case 2:
        switch (PC::AwaitPress(g_aim, fraction < 0.f ? widget : nullptr, what)) {
        case PC::Landing::Wait: return Res::Wait;
        case PC::Landing::Lost: g_phase = 0; return Res::Wait;
        case PC::Landing::GaveUp: Invalid(PC::kNeverPressedText); return Res::Wait;
        case PC::Landing::Landed: break;
        }
        if (!PC::PostUp(g_aim)) Invalid("the game window was not found to post to");
        g_phase = 3;
        return Res::Wait;
    default:
        if (!PC::ClickHandled(g_aim)) return Res::Wait;
        if (const char* lost = PC::LostClick(false)) Invalid(lost);
        g_pressX = g_aim.x;
        g_pressY = g_aim.y;
        g_phase = 0;
        PC::Forget(g_aim);
        return Res::Done;
    }
}

}  // namespace

// Done once the click the press made has been handled to its end; Wait until then. An unrecoverable press ends the run.
Res Press(void* widget, const char* what) { return PressImpl(widget, -1.f, what); }
Res PressAt(void* widget, float fraction, const char* what) { return PressImpl(widget, fraction, what); }

// ---- what the tools arms share ------------------------------------------------------------------------------------------

long g_pressX = 0, g_pressY = 0;

namespace {

void* g_kept = nullptr;   // the widget a kept press began on

bool Scale(float& out) {
    void* const ctx = E::GetWorldContext();
    return ctx && U::ViewportScale(ctx, out) && out > 0.f;
}

}  // namespace

std::wstring Wide(const char* utf8) { return coop::text::FromUtf8Lossy(utf8); }
bool Banned(const std::string& id) { return !coop::ban_list::IdsWithPrefix(id).empty(); }

bool Shown(void* widget) {
    const std::optional<uint8_t> vis = widget ? U::WidgetVisibility(widget) : std::nullopt;
    return vis && *vis != 1;   // ESlateVisibility::Collapsed
}

Res PressKept(void* widget, const char* what) {
    if (!g_kept) g_kept = widget;
    if (!g_kept) return Res::Wait;
    const Res r = Press(g_kept, what);
    if (r == Res::Done) g_kept = nullptr;
    return r;
}

bool Keeping() { return g_kept != nullptr; }

bool ReadRect(void* widget, Rect& out) {
    float s = 0.f;
    ue_wrap::FVector2D tl{}, sz{};
    if (!widget || !Scale(s) || !U::PixelRect(widget, E::GetWorldContext(), tl, sz) || sz.X < 1.f || sz.Y < 1.f) return false;
    out = {tl.X / s, tl.Y / s, sz.X / s, sz.Y / s};
    return true;
}

bool ReadScreen(float& w, float& h) {
    float s = 0.f;
    ue_wrap::FVector2D sz{};
    if (!Scale(s) || !E::GetViewportSize(sz) || sz.X < 1.f) return false;
    w = sz.X / s;
    h = sz.Y / s;
    return true;
}

bool Settled(const std::vector<Rect>& now) {
    static std::vector<Rect> last;
    static int same = 0;
    bool equal = last.size() == now.size();
    for (size_t i = 0; equal && i < now.size(); ++i)
        equal = std::fabs(now[i].x - last[i].x) <= 0.5f && std::fabs(now[i].y - last[i].y) <= 0.5f &&
                std::fabs(now[i].w - last[i].w) <= 0.5f && std::fabs(now[i].h - last[i].h) <= 0.5f;
    last = now;
    same = equal ? same + 1 : 0;
    if (same < 2) return false;
    same = 0;
    last.clear();
    return true;
}

bool Near(float got, float want) { return std::fabs(got - want) <= 1.f; }

void LogRect(const char* what, const Rect& r) {
    UE_LOGI("pause_players_drill: %s: rect %-6s %.1f,%.1f %.1fx%.1f", g_arm.c_str(), what, r.x, r.y, r.w, r.h);
}

// ---- the steps every arm starts with ------------------------------------------------------------------------------------

namespace {

int Rows() {
    if (!g_host) return 0;   // a peer arm judges on the real rows
    if (g_arm == "perf") return 100;
    if (g_arm == "joinleave") return 3;
    if (g_arm == "tabs" || g_arm == "rightsalone") return 0;   // the host alone: its own card
    if (SoloScript(g_arm).steps) return 16;
    return 0;
}

}  // namespace

Res Ready() {
    const bool up = g_host ? g_hosting : g_joined > 0;
    if (!up || !coop::players::Registry::Get().Local() || !Menu() || !Dev::WatchesLive()) return Res::Wait;
    if (g_arm == "open" && g_red) ue_wrap::widget_click::DevExpectLastSize(L"OnUserScrolled", 3);   // a bind must be refused
    Dev::SetSynthetic(Rows());
    if (g_arm == "clipboard") {
        PP::JoinCodeView v;
        v.state = PP::CodeState::Code;
        v.code = kTestCode;
        PP::SetJoinCode(v);
    }
    g_enter0 = Dev::Seen().enter;
    return Res::Done;
}

Res Escape() {
    if (!PS::SendEscape()) {
        Invalid("the Escape event was not found on the local player");
        return Res::Wait;
    }
    return Res::Done;
}

Res WaitMenu() {
    if (!ui::pause_menu_state::IsPauseMenuOpen() || Dev::Seen().enter == g_enter0 || !Dev::PlayersButton()) return Res::Wait;
    return Res::Done;
}

Res PressPlayers() { return Press(Dev::PlayersButton(), "the Players button"); }

// The press is handled: the page is shown or it never will be by this press. Built with every delegate bound is what
// "shown" asks, so a refused bind says FAIL here.
Res JudgeShown() {
    if (Dev::PageShownNow()) return Res::Done;
    Fail("the page was not shown after the Players press (a delegate bind of the page was refused, or the build failed)");
    return Res::Wait;
}

void CallMenu(const wchar_t* fnName) {
    void* const menu = Menu();
    void* const fn = menu ? R::FindFunction(R::ClassOf(menu), fnName) : nullptr;
    if (!fn) {
        Invalid("the pause menu's function was not found");
        return;
    }
    const int32_t size = R::FunctionFrameSize(fn);
    std::vector<uint8_t> frame(size > 0 ? static_cast<size_t>(size) : 0, 0u);
    R::CallFunction(menu, fn, frame.empty() ? nullptr : frame.data());
}

int CountOf(const std::wstring& s) { return static_cast<int>(std::wcstol(s.c_str(), nullptr, 10)); }

// ---- the lobby chat the two peers sequence themselves on ----------------------------------------------------------------

Res Say() {
    if (const char* line = Arg()) DC::Say(line);
    return Res::Done;
}

Res WaitSeen() {
    if (DC::SeenHas(kFailedLine)) {
        EndQuiet("the other peer failed, so no later step runs");
        return Res::Wait;
    }
    const char* const line = Arg();
    return line && DC::SeenHas(line) ? Res::Done : Res::Wait;
}

}  // namespace detail

using namespace detail;

namespace {

// Picks the script once the milestone says which peer this is: the host's `hosting`, a client's `joined`.
void Choose() {
    if (g_chosen || (!detail::g_host && detail::g_joined == 0)) return;
    g_chosen = true;
    std::string v = coop::config::ResolveEnum(coop::config_registry::rows::pause_players_drill);
    if (v == "off") return;
    detail::g_red = v.size() > 4 && v.compare(v.size() - 4, 4, "_red") == 0;
    detail::g_arm = detail::g_red ? v.substr(0, v.size() - 4) : v;
    if (detail::g_arm == "admin_tail") {   // admin's second red, which its own steps read by that name
        detail::g_arm = "admin";
        detail::g_red = false;
    }
    detail::Script s = detail::g_host ? detail::SoloScript(detail::g_arm) : detail::Script{};
    detail::Script peer = detail::PeerScript(detail::g_arm, detail::g_host);
    g_peerArm = peer.steps != nullptr;
    if (g_peerArm) s = peer;
    g_steps = s.steps;
    g_count = s.count;
    g_tag = "pause-players-" + detail::g_arm;
    g_enabled = g_steps != nullptr;
    if (g_enabled) {
        if (g_peerArm) DC::SeenHas(kFailedLine);   // the first Seen read starts the history of the other peer's lines
        UE_LOGI("pause_players_drill: %s runs the %s script of %s%s", detail::g_host ? "the host" : "the client",
                g_peerArm ? "two-peer" : "solo", detail::g_arm.c_str(), detail::g_red ? " (red)" : "");
    } else {
        UE_LOGI("pause_players_drill: %s stands by for the arm %s", detail::g_host ? "the host" : "the client",
                detail::g_arm.c_str());
    }
}

}  // namespace

void OnMilestone(const char* milestone) {
    const std::string_view m(milestone);
    if (m == "hosting") {
        g_hosting = true;
        detail::g_host = true;
        if (coop::config::ResolveEnum(coop::config_registry::rows::pause_players_drill) != "off") detail::ClearLeftBans();
    } else if (m == "joined") {
        ++detail::g_joined;
    }
}

void OnFrameTail() {
    Choose();
    if (!g_enabled || g_finished) return;
    if (g_stepMs == 0 && g_at == 0) g_stepMs = ::GetTickCount64();
    const detail::Step& s = g_steps[g_at];
    if (::GetTickCount64() - detail::g_stepMs > s.boundMs) {
        if (s.onBound) s.onBound();
        detail::FinishF(RV::Outcome::Invalid, "timed out waiting for %s (step %zu)", s.waits, g_at);
        return;
    }
    if (g_at > 0 && !s.menuMayVanish && !detail::Menu() && std::string_view(s.waits) != "the player's Escape event") {
        detail::FinishF(RV::Outcome::Invalid, "the pause menu was gone while waiting for %s", s.waits);
        return;
    }
    if (s.run() == detail::Res::Done && !g_finished && ++g_at < g_count) detail::g_stepMs = ::GetTickCount64();
    if (g_at >= g_count) g_finished = true;
}

}  // namespace coop::dev::pause_players_drill
