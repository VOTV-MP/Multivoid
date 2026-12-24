// coop/dev/native_dialog_drill_reopen.cpp -- the native dialog drill's leg of the content offer opened again (see
// coop/dev/native_dialog_drill.h). At the menu the process is made a client of a host with no key by the policy's own connect
// edge, and a picture is named to the book, so that offer::Reopen() shows the real window; both are taken back at the
// leg's end. Nothing is remembered.

#include "native_dialog_drill_detail.h"

#include "coop/content_fetch/content_fetch.h"
#include "coop/content_policy/offer.h"
#include "coop/content_policy/policy.h"
#include "coop/session/rig_verdict.h"
#include "coop/text/utf8_codec.h"
#include "l10n/l10n.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/umg_build.h"
#include "ui/mod_settings/mod_settings_calls.h"
#include "ui/native_dialog.h"
#include "ui/native_surface.h"

#include <string>

namespace coop::dev::native_dialog_drill::detail {
namespace {

namespace CP = coop::content_policy;
namespace ND = ui::native_dialog;
namespace OF = coop::content_policy::offer;
namespace RV = coop::rig_verdict;
namespace SF = ui::native_surface;
namespace SM = coop::content_policy::server_memory;

constexpr const char* kBackWord = "Back";   // the msgid a reopened offer gives its left button

const char* Word(SM::Answer a) { return a == SM::Answer::Yes ? "Yes" : a == SM::Answer::No ? "No" : "Unasked"; }

}  // namespace

// A Yes, then a No, each given to the policy as the window's answer is. Each time the window opened again has a left button
// that reads Back and a Pictures tick that says the answer, and Escape leaves the answer in force as it was.
bool ReopenLeg(int base) {
    // One named picture of no host: the book's record that lets the button's window open.
    static const coop::content_fetch::Id kNamed{};
    struct TakeBack {
        ~TakeBack() {
            Q([] {
                coop::content_fetch::Forget(static_cast<uint8_t>(CP::Kind::Pictures), kNamed);
                OF::OnDisconnect();
                CP::OnDisconnect();
                return true;
            });
        }
    } takeBack;
    bool offered = false;
    Q([&] {
        CP::OnClientConnected();
        coop::content_fetch::Named(static_cast<uint8_t>(CP::Kind::Pictures), kNamed, 1024);
        offered = OF::CanReopen();
        return true;
    });
    if (!offered)
        return Say(RV::Outcome::Invalid, "content_offer reopen: nothing can be reopened: content.custom is not 'ask'");
    for (const SM::Answer answer : {SM::Answer::Yes, SM::Answer::No}) {
        bool applied = false, opened = false;
        Q([&] {
            CP::answer_rule::Click click;
            click.button = answer == SM::Answer::Yes ? CP::answer_rule::Button::Download : CP::answer_rule::Button::NotNow;
            click.kind[static_cast<size_t>(CP::Kind::Pictures)] = {answer, true};  // moved: the second replaces the first
            applied = CP::ApplyAnswer(CP::HostKey(), "Drill server", click, OF::Mark());
            opened = applied && OF::Reopen();
            return true;
        });
        if (!applied) return Say(RV::Outcome::Invalid, "content_offer reopen: the policy did not take the answer %s", Word(answer));
        if (!opened) return Say(RV::Outcome::Fail, "content_offer reopen: Reopen() showed no window after %s", Word(answer));
        if (!WaitUntil("the reopened offer to show", [] { return ND::IsShown(); })) return false;
        if (WorldMoved()) return Say(RV::Outcome::Invalid, "%s", kMovedText);
        std::wstring left;
        bool read = false, ticked = false;
        int held = 0;
        Q([&] {
            void* const button = ND::ButtonWidget(ND::Role::Back);
            void* const text = button ? ue_wrap::umg::ChildAt(button, 0) : nullptr;
            read = text && ui::mod_settings::calls::GetText(text, L"TextBlock", L"GetText", left);
            ticked = ND::CheckOn(0);
            held = SF::ModalCount();
            return true;
        });
        if (held != base + 1)
            return Say(RV::Outcome::Fail, "content_offer reopen: %d surfaces held while it shows, expected %d", held, base + 1);
        if (!read) return Say(RV::Outcome::Invalid, "content_offer reopen: the left button's label could not be read");
        if (coop::text::ToUtf8(left) != l10n::T(kBackWord))
            return Say(RV::Outcome::Fail, "content_offer reopen: after %s the left button reads '%s', expected '%s'", Word(answer),
                       coop::text::ToUtf8(left).c_str(), l10n::T(kBackWord));
        if (ticked != (answer == SM::Answer::Yes))
            return Say(RV::Outcome::Fail, "content_offer reopen: after %s the Pictures tick is %s", Word(answer),
                       ticked ? "set" : "unset");
        if (!KeyAnswer(How::Esc)) return false;
        Drain();   // an answer would be applied by a task posted from the click
        SM::Answer inForce = SM::Answer::Unasked;
        Q([&] {
            inForce = CP::AnswerInForce(CP::Kind::Pictures);
            held = SF::ModalCount();
            return true;
        });
        if (inForce != answer)
            return Say(RV::Outcome::Fail, "content_offer reopen: Escape changed the answer in force from %s to %s", Word(answer),
                       Word(inForce));
        if (held != base)
            return Say(RV::Outcome::Fail, "content_offer reopen: %d surfaces still held after Escape, expected %d", held, base);
        UE_LOGI("native_dialog_drill: content_offer reopen after %s: the left button reads '%s', the tick is %s, Escape kept %s",
                Word(answer), l10n::T(kBackWord), ticked ? "set" : "unset", Word(inForce));
    }
    return true;
}

}  // namespace coop::dev::native_dialog_drill::detail
