// coop/dev/turn_on_drill_fit.cpp -- see coop/dev/turn_on_drill_fit.h.

#include "coop/dev/turn_on_drill_fit.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/game_window.h"
#include "coop/net/end_reason.h"
#include "coop/net/ice_policy.h"
#include "coop/net/session_config.h"
#include "coop/session/host_state.h"
#include "coop/text/utf8_codec.h"
#include "l10n/l10n.h"
#include "ui/host_session_settings.h"
#include "ui/mod_settings/mod_settings_calls.h"
#include "ui/profile_hint.h"
#include "ui/server_browser_pane.h"
#include "ui/server_browser_surface.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_state.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

namespace coop::dev::turn_on_drill_fit {
namespace {

namespace CF  = coop::config;
namespace U   = ue_wrap::umg;
namespace GW  = coop::dev::game_window;
namespace HSS = ui::host_session_settings;

constexpr const char* kLanguages[] = {"en", "ru"};
// Equal reads in a row before a text's place is judged: its wrap width is the last frame's, so the layout settles over frames.
constexpr int kStill = 5;
// How long the window stands for the runner's picture, taken on the SHOT line. It decides no verdict.
constexpr uint64_t kShotHoldMs = 2500;
// A laid-out edge may stand this far past its box and still be inside it (whole-pixel rounding).
constexpr float kEdgePx = 1.f;
// A wrapped text asks for the blank its line broke at too, which is drawn past the last letter and seen by nobody. In the
// text's own units; one blank of the line's font is narrower.
constexpr float kBlankUnits = 16.f;

enum class Phase { Choose, Language, Closing, Opening, Say, Painted, Settle, Picture, ListClose, List, Listed };

struct Rect {
    ue_wrap::FVector2D at{};
    ue_wrap::FVector2D size{};
    float Right() const { return at.X + size.X; }
    float Bottom() const { return at.Y + size.Y; }
};

// Game thread only.
struct State {
    Phase                    phase = Phase::Choose;
    size_t                   language = 0;
    size_t                   text = 0;
    std::vector<std::string> texts;
    Rect                     lastText, lastFrame, lastRules;
    int                      still = 0;
    uint64_t                 shotMs = 0;
} g;

// Every refusal a press of Host can leave on the line, the port one among them, the window's own held-back line, and the longest
// answer it gives: a listed port forwarding game with a password, under it how it is set up and what a press of Turn on that was
// not saved said. The amber lines stand under each at their longest.
std::vector<std::string> LongestTexts() {
    namespace net = coop::net;
    const auto said = [](const net::Refusal& r) { return coop::host_notice::CouldNotStartText(r); };
    net::Config automatic;
    automatic.role = net::Role::Host;
    automatic.topology = net::Topology::P2P;
    net::IcePolicy refused;
    refused.readable = false;
    refused.refused = "relay-only-when-possible";
    refused.origin = "multivoid.ini";
    net::IcePolicy unread = refused;
    unread.fileUnreadable = true;
    unread.fileFault = CF::IniFaultWords(CF::IniFault::NotText);
    std::vector<std::string> out = {
        HSS::WhoCanJoinText(true, true, false, true) + "\n" + HSS::ConnectionHint(true) + "\n" +
            l10n::T("Master server and relay are on until you close the game: the settings file could not be written."),
        HSS::ServicesOffLine(),
        said({net::EndReason::ScriptHooksUnavailable, "the script loop could not be hooked"}),
        said({net::EndReason::ScriptHooksUnavailable, "the game's save function could not be hooked"}),
        said({net::EndReason::ScriptHooksUnavailable, "the prop key watches were refused"}),
        said(net::IcePolicyRefusal(refused, automatic)),
        said(net::IcePolicyRefusal(unread, automatic)),
        said({net::EndReason::UdpPortInUse, net::UdpPortDetail(65535, false, "VoiceOverlayService.exe")}),
        said({net::EndReason::UdpPortInUse, net::UdpPortDetail(65535, true, std::string())}),
    };
    // The longest last: it is the one left standing for the picture.
    std::stable_sort(out.begin(), out.end(), [](const std::string& a, const std::string& b) { return a.size() < b.size(); });
    return out;
}

bool Read(void* widget, Rect& out) { return widget && U::WidgetScreenRect(widget, out.at, out.size); }

bool Same(const Rect& a, const Rect& b) {
    return std::fabs(a.at.X - b.at.X) < 0.5f && std::fabs(a.at.Y - b.at.Y) < 0.5f && std::fabs(a.size.X - b.size.X) < 0.5f &&
           std::fabs(a.size.Y - b.size.Y) < 0.5f;
}

Step Why(Step step, std::string& what, const char* said) {
    char line[260];
    std::snprintf(line, sizeof(line), "host window, %s, text %zu of %zu: %s", kLanguages[g.language], g.text + 1, g.texts.size(),
                  said);
    what = line;
    return step;
}

// One settled text of the status box, judged against its frame.
Step JudgeText(void* text, const char* name, const Rect& f, std::string& what) {
    Rect t;
    ue_wrap::FVector2D local{}, desired{};
    if (!Read(text, t) || !U::WidgetLocalSize(text, local) || !U::WidgetDesiredSize(text, desired) || t.size.Y <= 0.f)
        return Why(Step::Invalid, what, "a text of the status box could not be measured");
    UE_LOGI("turn-on: fit %s %zu: %s %.0fx%.0f, frame %.0fx%.0f, text bottom %.0f, frame bottom %.0f, wide %.0f of %.0f units",
            kLanguages[g.language], g.text + 1, name, t.size.X, t.size.Y, f.size.X, f.size.Y, t.Bottom(), f.Bottom(), desired.X,
            local.X);
    if (t.Bottom() > f.Bottom() + kEdgePx) return Why(Step::Fail, what, "a text runs out of its frame at the bottom");
    if (desired.X > local.X + kBlankUnits || t.Right() > f.Right() + kEdgePx)
        return Why(Step::Fail, what, "a text runs out of its frame at the right");
    return Step::Held;
}

bool Inside(const Rect& in, const Rect& out) {
    return in.at.X >= out.at.X - kEdgePx && in.at.Y >= out.at.Y - kEdgePx && in.Right() <= out.Right() + kEdgePx &&
           in.Bottom() <= out.Bottom() + kEdgePx;
}

// The settled texts, their frame, the line under the box and the window, judged. The chain is the window's own: a text in a box,
// the box in its frame, the frame in the sizer, the sizer in the window's column, the column in the window.
Step Judge(std::string& what) {
    void* const text = HSS::StatusText();
    void* const frame = U::WidgetParent(U::WidgetParent(text));
    void* const window = U::WidgetParent(U::WidgetParent(U::WidgetParent(frame)));
    Rect f, w, line;
    if (!Read(frame, f) || !Read(window, w) || f.size.Y <= 0.f)
        return Why(Step::Invalid, what, "the status frame or the window could not be measured");
    if (const Step s = JudgeText(text, "status", f, what); s != Step::Held) return s;
    if (const Step s = JudgeText(HSS::RulesText(), "amber lines", f, what); s != Step::Held) return s;
    if (!Inside(f, w)) return Why(Step::Fail, what, "the frame stands outside the window");
    if (!Read(HSS::ProfileLineText(), line) || line.size.Y <= 0.f)
        return Why(Step::Invalid, what, "the line about the profile could not be measured");
    if (!Inside(line, w)) return Why(Step::Fail, what, "the line about the profile stands outside the window");
    return Step::Held;
}

Step SettleTick(std::string& what) {
    void* const text = HSS::StatusText();
    Rect t, f, r;
    if (!Read(text, t) || !Read(U::WidgetParent(U::WidgetParent(text)), f) || !Read(HSS::RulesText(), r))
        return Why(Step::Invalid, what, "the texts or their frame could not be measured");
    g.still = Same(t, g.lastText) && Same(f, g.lastFrame) && Same(r, g.lastRules) ? g.still + 1 : 0;
    g.lastText = t;
    g.lastFrame = f;
    g.lastRules = r;
    if (g.still < kStill) return Step::Wait;
    if (const Step judged = Judge(what); judged != Step::Held) return judged;
    if (++g.text < g.texts.size()) {
        g.phase = Phase::Say;
        return Step::Wait;
    }
    UE_LOGI("rig: SHOT host-window-%s", kLanguages[g.language]);
    g.shotMs = ::GetTickCount64();
    g.phase = Phase::Picture;
    return Step::Wait;
}

// The language is taken on a later drain; English has no catalogue, so it reads as no locale at all.
bool Speaks(const char* language) {
    const char* const active = l10n::ActiveLocale();
    return std::strcmp(language, "en") == 0 ? active[0] == '\0' : std::strncmp(active, language, 2) == 0;
}

// The line stands whole in its clipped box, and it leaves both of the pane's headers inside the pane, above the row of filters.
// The chain is the pane's own: the line in its box, the box in About, About in the pane's column, the column in the pane.
Step JudgePane(void* line, std::string& what) {
    void* const box = U::WidgetParent(line);
    void* const pane = U::WidgetParent(U::WidgetParent(U::WidgetParent(box)));
    ue_wrap::FVector2D room{}, needs{};
    Rect p, players, more;
    if (!box || !U::WidgetLocalSize(box, room) || !U::WidgetDesiredSize(line, needs) || !Read(pane, p) || p.size.Y <= 0.f ||
        !Read(ui::server_browser_pane::PlayersHeader(), players) || !Read(ui::server_browser_pane::MoreInfoHeader(), more)) {
        what = "server list: the pane or its line about the profile could not be measured";
        return Step::Invalid;
    }
    UE_LOGI("turn-on: fit server list: the line needs %.0f of %.0f units, More info ends at %.0f, the pane at %.0f", needs.Y,
            room.Y, more.Bottom(), p.Bottom());
    if (needs.Y > room.Y + kEdgePx) {
        what = "server list: the line about the profile is cut at the bottom";
        return Step::Fail;
    }
    if (!Inside(players, p) || !Inside(more, p)) {
        what = "server list: a header of the pane stands outside the pane";
        return Step::Fail;
    }
    return Step::Held;
}

// The server list's picture, after the window's: with no server picked, its line about the profile stands.
Step ListedTick(std::string& what) {
    void* const line = ui::server_browser_pane::ProfileLine();
    Rect r;
    if (!ui::server_browser_surface::IsOpen() || !Read(line, r) || r.size.Y <= 0.f) return Step::Wait;
    g.still = Same(r, g.lastText) ? g.still + 1 : 0;
    g.lastText = r;
    if (g.still < kStill) return Step::Wait;
    const std::string want = l10n::T(ui::profile_hint::Text());
    std::wstring said;
    if (!ui::mod_settings::calls::GetText(line, L"TextBlock", L"GetText", said) ||
        said != coop::text::FromUtf8Lossy(want.data(), want.size())) {
        what = "server list: the line about the profile does not say what the profile line says";
        return Step::Fail;
    }
    if (const Step judged = JudgePane(line, what); judged != Step::Held) return judged;
    UE_LOGI("rig: SHOT server-list-profile");
    g.shotMs = ::GetTickCount64();
    g.phase = Phase::Listed;
    return Step::Wait;
}

}  // namespace

Step Tick(std::string& what) {
    switch (g.phase) {
    case Phase::Choose:
        if (!ui::profile_hint::Due()) {
            what = "host window: the profile line is not due, so it is not fitted: run with --nick PlayerNickname and no chosen "
                   "colour or skin";
            return Step::Invalid;
        }
        if (CF::SetValue(::coop::config_registry::rows::ui_language, kLanguages[g.language]) != CF::SetResult::Saved) {
            what = "host window: ui.language could not be written";
            return Step::Invalid;
        }
        g.phase = Phase::Language;
        return Step::Wait;

    case Phase::Language:
        if (!Speaks(kLanguages[g.language])) return Step::Wait;
        // The window's words are made at its opening: Escape closes it, as a player's does, and it is opened again.
        if (HSS::IsOpen() && !(GW::PostKeyDown(VK_ESCAPE) && GW::PostKeyUp(VK_ESCAPE))) {
            what = "host window: the game window was not found to post to";
            return Step::Invalid;
        }
        g.phase = Phase::Closing;
        return Step::Wait;

    case Phase::Closing:
        if (HSS::IsOpen()) return Step::Wait;
        HSS::Open();
        g.phase = Phase::Opening;
        return Step::Wait;

    case Phase::Opening:
        if (!HSS::IsOpen() || !HSS::StatusText()) return Step::Wait;
        g.texts = LongestTexts();
        HSS::ShowRulesText(HSS::LongestRules());
        g.text = 0;
        g.phase = Phase::Say;
        return Step::Wait;

    case Phase::Say:
        coop::host_notice::Say(g.texts[g.text], coop::host_state::HostStatusKind::Failed);
        g.phase = Phase::Painted;
        return Step::Wait;

    case Phase::Painted: {
        std::wstring line;
        if (!ui::mod_settings::calls::GetText(HSS::StatusText(), L"TextBlock", L"GetText", line))
            return Why(Step::Invalid, what, "the status line could not be read");
        if (line != coop::text::FromUtf8Lossy(g.texts[g.text].data(), g.texts[g.text].size())) return Step::Wait;
        g.lastText = Rect{};
        g.lastFrame = Rect{};
        g.lastRules = Rect{};
        g.still = 0;
        g.phase = Phase::Settle;
        return Step::Wait;
    }

    case Phase::Settle:
        return SettleTick(what);

    case Phase::Picture:
        if (::GetTickCount64() - g.shotMs < kShotHoldMs) return Step::Wait;
        if (++g.language < sizeof(kLanguages) / sizeof(kLanguages[0])) {
            g.phase = Phase::Choose;
            return Step::Wait;
        }
        if (!(GW::PostKeyDown(VK_ESCAPE) && GW::PostKeyUp(VK_ESCAPE))) {
            what = "server list: the game window was not found to post to";
            return Step::Invalid;
        }
        g.phase = Phase::ListClose;
        return Step::Wait;

    case Phase::ListClose:
        if (HSS::IsOpen()) return Step::Wait;
        ui::server_browser_surface::Open();
        g.lastText = Rect{};
        g.still = 0;
        g.phase = Phase::List;
        return Step::Wait;

    case Phase::List:
        return ListedTick(what);

    case Phase::Listed:
        return ::GetTickCount64() - g.shotMs < kShotHoldMs ? Step::Wait : Step::Held;
    }
    return Step::Wait;
}

}  // namespace coop::dev::turn_on_drill_fit
