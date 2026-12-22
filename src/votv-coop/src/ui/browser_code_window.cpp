// ui/browser_code_window.cpp -- see ui/browser_code_window.h.

#include "ui/browser_code_window.h"

#include "l10n/l10n.h"

#include "coop/config/config_registry.h"
#include "coop/net/end_reason.h"
#include "coop/net/lobby_code.h"
#include "coop/net/master_slots.h"
#include "coop/session/session_manager.h"
#include "coop/text/utf8_codec.h"
#include "ui/native_screen_footer.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/engine_widget.h"

#include <optional>

namespace ui::browser_code_window {
namespace {

namespace sm = coop::session_manager;
namespace LC = coop::net::lobby_code;
namespace MS = coop::net::master_slots;

}  // namespace

View ViewFor(bool servicesOff, int selectedSlot) {
    if (servicesOff) return {kLabelServicesOff, false};
    return {selectedSlot == MS::kCustomIndex ? kLabelCustom : kLabelPublic, true};
}

// The one thing that holds a join by code back is the switch (lobby_code::RefusalFor), so the refusal's reason is the view's.
View CurrentView() {
    return ViewFor(LC::CodeJoinRefusalReason() == coop::net::EndReason::OnlineServicesOff, MS::SelectedIndex());
}

// The selected list's name over the code box, or what holds a join by code back in its place with the boxes gone and nothing to
// confirm. With no code to type, the Join that would confirm it is gone; Join by IP stands where the boxes are gone (the address
// window is the way on), and so does Open Settings (the switch that took the boxes away is one press off).
void ApplyView(const Widgets& w) {
    namespace E = ue_wrap::engine;
    namespace NS = ui::native_screen;
    const View view = CurrentView();
    if (w.label)
        E::SetWidgetText(w.label, coop::text::FromUtf8Lossy(l10n::T(view.label.c_str())).c_str());
    const uint8_t vis = view.boxes ? 0 : 1;   // Visible, or Collapsed
    if (w.box1)   E::SetWidgetVisibility(w.box1, vis);
    if (w.label2) E::SetWidgetVisibility(w.label2, vis);
    if (w.box2)   E::SetWidgetVisibility(w.box2, vis);
    // A refused visibility write leaves the disabled Join in the row and the footer wider than the window: said once.
    bool shown = true;
    if (w.okBtn) {
        NS::SetFooterButtonEnabled(w.okBtn, view.boxes);
        shown = NS::SetFooterButtonShown(w.okBtn, view.boxes) && shown;
    }
    if (w.altBtn) shown = NS::SetFooterButtonShown(w.altBtn, !view.boxes) && shown;
    if (w.settingsBtn) shown = NS::SetFooterButtonShown(w.settingsBtn, !view.boxes) && shown;
    static bool said = false;
    if (!shown && !said) {
        said = true;
        UE_LOGW("browser_code_window: a footer button's visibility could not be written: the footer may be wider than the window");
    }
}

bool LooksLikeCode(const std::string& text) { return LC::NormaliseForSend(text).has_value(); }

void OpenSettings(ui::settings_door::BackFn back) {
    UE_LOGI("browser_code_window: the window sends the player to Settings > Multiplayer: Connection > Online services");
    ui::settings_door::OpenAt(*coop::config_registry::rows::net_online_services.row, back);
}

// The refusal is asked again before anything else: the window is only set up at its showing, and with the switch off no code
// helps, so the answer is the services-off view, never a text about the list's address. Then what is typed is classified
// (lobby_code), and a text that is no code is answered here and sent nowhere.
Verdict Confirm(const std::string& typedCode, const std::string& typedPassword) {
    if (!CurrentView().boxes) {
        UE_LOGI("browser_code_window: confirm declined -- Online services went off under the open window");
        return {false, std::string(), true};
    }
    const std::optional<std::string> sendable = LC::NormaliseForSend(typedCode);
    if (!sendable) return {false, l10n::T(LC::kNotACode)};
    const std::string problem = LC::MasterProblem(MS::Selected().url, MS::SelectedIndex());
    if (!problem.empty()) return {false, l10n::T(problem.c_str())};
    // The password is the window's second box, set unconditionally as the IP window's is: an empty box is both "this server has
    // none" and the clear that stops a value typed for a previous server riding along.
    coop::net::Refusal refused;
    if (!sm::JoinByCode(*sendable, typedPassword, &refused)) {
        sm::SetJoinPassword("");
        // A refusal before the start is on screen as the connect-failed notice already. One with no end reason carries its own
        // text (the door says why it would not start), and with none either another action holds the door.
        if (refused.code == coop::net::EndReason::None)
            return {false, refused.detail.empty()
                               ? l10n::T("Could not start that connection -- another action is already in flight.")
                               : l10n::T(refused.detail.c_str())};
        UE_LOGI("browser_code_window: confirm declined -- the join was refused before it started (code %d), "
                "the connect-failed notice says why", static_cast<int>(refused.code));
        return {false, std::string()};
    }
    UE_LOGI("browser_code_window: join by code accepted -- join_progress owns the player from here");
    return {true, std::string()};
}

bool RunSelftest() {
    static bool ran = false;
    static bool passed = false;
    if (ran) return passed;
    ran = true;
    int total = 0, pass = 0;
    auto check = [&](bool ok, const char* what) {
        ++total;
        if (ok) { ++pass; return; }
        UE_LOGE("browser_code_window selftest: FAIL %s", what);
    };
    // The code window's label names the selected list, and a refusal takes the boxes' place.
    const View pub = ViewFor(false, MS::kOfficialIndex);
    const View cust = ViewFor(false, MS::kCustomIndex);
    check(pub.boxes && pub.label == kLabelPublic, "the public list's label");
    check(cust.boxes && cust.label == kLabelCustom, "the custom list's label");
    check(pub.label != cust.label, "the two lists read differently");
    const View off = ViewFor(true, MS::kOfficialIndex);
    check(!off.boxes && off.label == kLabelServicesOff, "Online services off replaces the label and takes the boxes away");
    check(off.label != pub.label && off.label != cust.label, "the services-off text is neither list's label");
    // The IP window refuses a text shaped like a code and takes every address.
    check(LooksLikeCode("ABCD-2345") && LooksLikeCode("abcd2345"), "a game code is taken for one");
    check(!LooksLikeCode("192.168.1.5") && !LooksLikeCode("host:7777") && !LooksLikeCode("example.com") &&
              !LooksLikeCode("ABCD-2345:7777") && !LooksLikeCode("localhost"),
          "an address is not taken for a code");
    // A bare eight-letter name is code-shaped and refused (the message names the way out); with its port it is not, and dials.
    check(LooksLikeCode("MYSERVER") && !LooksLikeCode("MYSERVER:7777"), "an eight-letter host name passes as NAME:port");
    passed = pass == total;
    if (passed) UE_LOGI("browser_code_window selftest: ALL PASS (%d checks)", total);
    else UE_LOGE("browser_code_window selftest: %d/%d checks passed", pass, total);
    return passed;
}

}  // namespace ui::browser_code_window
