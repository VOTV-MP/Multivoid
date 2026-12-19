// ui/browser_code_window.cpp -- see ui/browser_code_window.h.

#include "ui/browser_code_window.h"

#include "l10n/l10n.h"

#include "coop/net/end_reason.h"
#include "coop/net/lobby_code.h"
#include "coop/net/master_slots.h"
#include "coop/session/session_manager.h"
#include "ue_wrap/core/log.h"

#include <optional>

namespace ui::browser_code_window {
namespace {

namespace sm = coop::session_manager;
namespace LC = coop::net::lobby_code;
namespace MS = coop::net::master_slots;

}  // namespace

View ViewFor(const std::string& refusal, int selectedSlot) {
    if (!refusal.empty()) return {refusal, false};
    return {selectedSlot == MS::kCustomIndex ? kLabelCustom : kLabelPublic, true};
}

View CurrentView() { return ViewFor(LC::CodeJoinRefusal(), MS::SelectedIndex()); }

bool LooksLikeCode(const std::string& text) { return LC::NormaliseForSend(text).has_value(); }

// What is typed is classified first (lobby_code), and a text that is no code is answered here and sent nowhere.
Verdict Confirm(const std::string& typedCode, const std::string& typedPassword) {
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
    const View pub = ViewFor(std::string(), MS::kOfficialIndex);
    const View cust = ViewFor(std::string(), MS::kCustomIndex);
    check(pub.boxes && pub.label == kLabelPublic, "the public list's label");
    check(cust.boxes && cust.label == kLabelCustom, "the custom list's label");
    check(pub.label != cust.label, "the two lists read differently");
    const View held = ViewFor("held back for a reason", MS::kOfficialIndex);
    check(!held.boxes && held.label == "held back for a reason", "a refusal replaces the label and takes the boxes away");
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
