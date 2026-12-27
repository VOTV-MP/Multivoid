// coop/dev/mod_settings_drill_content.cpp -- the headers arm's leg of the Custom content section's act [Forget]. One server with
// an answer is added to what is remembered, then: the act's press opens a dialog that asks about the servers remembered now and
// stages nothing; "Keep them" leaves them; the dialog opened again stays up under a posted Enter; "Forget" leaves none, and
// the act pressed once more says none is remembered. Then [Clear] is pressed and its question, which waits for a count of the
// kept files, comes up and is closed with nothing deleted. What was remembered before the leg is put back when it ends, however it
// ends. Its red (mod_settings_drill_red=red_forget_nothing) makes the Forget answer clear nothing: FAIL at that step. See
// mod_settings_drill_detail.h.

#include "mod_settings_drill_detail.h"

#include "coop/catalog_cache/catalog_cache.h"
#include "coop/content_policy/content_kind.h"
#include "coop/content_policy/server_memory.h"
#include "coop/dev/game_window.h"
#include "coop/dev/posted_click.h"
#include "l10n/l10n.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ui/mod_settings/mod_settings.h"
#include "ui/native_dialog.h"
#include "ui/native_keys.h"

#include <windows.h>

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace coop::dev::mod_settings_drill::detail::content_section {
namespace {

namespace CP = coop::content_policy;
namespace GT = ue_wrap::game_thread;
namespace MS = ui::mod_settings;
namespace ND = ui::native_dialog;
namespace NK = ui::native_keys;
namespace PC = coop::dev::posted_click;
namespace SM = coop::content_policy::server_memory;

constexpr const char* kDialog = "content_forget";   // the dialog's tag
constexpr const char* kClear = "content_clear";     // [Clear]'s identifier in the table and its dialog's tag
// The msgids of the dialog's line, marked where the dialog is made.
constexpr const char* kNone = "No server is remembered.";
constexpr const char* kOne = "Forget your answer for %d server? It will ask you again.";
constexpr const char* kMany = "Forget your answers for %d servers? Each will ask you again.";

// Where the leg stands, named by what was done last: the act pressed (the dialog is to show), "Keep them" pressed, the act
// pressed again, Enter posted, "Forget" pressed, the act pressed with nothing left to forget, [Clear] pressed.
enum class At { Open, Keep, OpenAgain, Enter, Forget, OpenEmpty, Clear };

At          g_at = At::Open;
size_t      g_held = 0;        // the servers remembered once the drill's own is among them
bool        g_taken = false;   // what was remembered before the leg is held in g_before, to be put back
std::string g_before;
uint32_t    g_keysBefore = 0;  // the posted Enter: the window's count before it, then the drain it was seen at
bool        g_keySeen = false;
uint64_t    g_seenSerial = 0;
int         g_counts = 0;      // the leg's own counts after the press of [Clear]: 1 asked, 2 answered

void PutBack() {
    if (!g_taken) return;
    g_taken = false;
    if (SM::DevPutText(g_before))
        UE_LOGI("%s: headers: content: the remembered servers are as before the leg, %zu", kTag, SM::Count());
    else
        UE_LOGW("%s: headers: content: the remembered servers of before the leg could not all be written back", kTag);
}

// The dialog up now asks about `n` servers, with the buttons that go with that, and the press staged nothing.
bool Asks(size_t n, std::string& why) {
    if (SM::Count() != n) {
        why = std::to_string(SM::Count()) + " servers are remembered where " + std::to_string(n) + " should be";
        return false;
    }
    char want[200];
    if (n == 0)
        l10n::Fmt(want, sizeof(want), "%s", l10n::T(kNone));
    else
        l10n::Fmt(want, sizeof(want), l10n::Tn(kOne, kMany, n), static_cast<int>(n));
    const std::vector<std::string> said = ND::BodyTexts();
    if (said.size() != 1 || said[0] != want) {
        why = "the dialog after [Forget] does not ask about the " + std::to_string(n) + " remembered servers";
        return false;
    }
    // With servers to forget there are two buttons; with none, the lone one answers both roles.
    if ((ND::ButtonWidget(ND::Role::Back) != ND::ButtonWidget(ND::Role::Confirm)) != (n != 0)) {
        why = "the dialog after [Forget] has the wrong buttons for " + std::to_string(n) + " remembered servers";
        return false;
    }
    if (MS::NamedStaged(kForget)) {
        why = "the press of [Forget] staged a value for the act";
        return false;
    }
    UE_LOGI("%s: headers: content: the dialog asks about %zu remembered servers and nothing is staged", kTag, n);
    return true;
}

// A press handled to its end that did not do what it should: from outside the game (INVALID), else `missing` (FAIL).
Leg Missing(const std::string& missing, std::string& why) {
    if (const char* lost = PC::LostClick()) {
        why = lost;
        return Leg::Invalid;
    }
    why = missing;
    return Leg::Fails;
}

// The posted Enter has been handed over by the window procedure and a drain of the game thread has begun since.
bool EnterHandled() {
    if (!g_keySeen) {
        if (NK::ModalKeysSeen() != g_keysBefore) {
            g_keySeen = true;
            g_seenSerial = GT::DrainSerial();
        }
        return false;
    }
    return GT::DrainSerial() >= g_seenSerial + 1;
}

}  // namespace

void Begin() {
    g_before = SM::DevText();
    g_taken = true;
    SM::Answer answers[CP::kKindCount] = {};
    answers[static_cast<size_t>(CP::Kind::Pictures)] = SM::Answer::Yes;
    const size_t was = SM::Count();
    const bool written = SM::Store("gen:" + std::string(64, 'd'), "Drill server", answers, true);
    g_held = SM::Count();
    g_at = At::Open;
    g_counts = 0;
    if (RedNow() == RedArm::ForgetNothing) MS::DevForgetNothing(true);
    UE_LOGI("%s: headers: content: %zu servers were remembered, %zu with the drill's one%s", kTag, was, g_held,
            written ? "" : " (not written to the file)");
}

void* Target() {
    if (g_at == At::Clear) return MS::NamedControl(kClear);
    if (g_at == At::Open || g_at == At::OpenAgain || g_at == At::OpenEmpty) return MS::NamedControl(kForget);
    if (g_at == At::Enter || !ND::IsOpen(kDialog) || !ND::TakesClicks()) return nullptr;
    return ND::ButtonWidget(g_at == At::Keep ? ND::Role::Back : ND::Role::Confirm);
}

bool InScroll() { return g_at == At::Open || g_at == At::OpenAgain || g_at == At::OpenEmpty || g_at == At::Clear; }

const char* TargetName() {
    switch (g_at) {
    case At::Keep:   return "the Forget dialog's Keep them";
    case At::Enter:  return "the posted Enter";
    case At::Forget: return "the Forget dialog's Forget";
    case At::Clear:  return "the [Clear] button";
    default:         return "the [Forget] button";
    }
}

Leg Judge(bool handled, std::string& why) {
    if (g_held == 0) {
        why = "the drill's server could not be added to the remembered ones";
        return Leg::Invalid;
    }
    switch (g_at) {
    case At::Open:
    case At::OpenAgain:
    case At::OpenEmpty:
        if (!ND::IsOpen(kDialog)) return handled ? Missing("the press of [Forget] opened no dialog", why) : Leg::Wait;
        if (!ND::IsShown()) return Leg::Wait;
        if (!Asks(g_at == At::OpenEmpty ? 0 : g_held, why)) return Leg::Fails;
        if (g_at == At::Open) {
            g_at = At::Keep;
            return Leg::Press;
        }
        if (g_at == At::OpenAgain) {
            g_keysBefore = NK::ModalKeysSeen();
            g_keySeen = false;
            if (!coop::dev::game_window::PostKeyPress(VK_RETURN)) {
                why = "the game window was not found to post Enter to";
                return Leg::Invalid;
            }
            g_at = At::Enter;
            return Leg::Wait;
        }
        ND::Close(kDialog);
        PutBack();
        g_at = At::Clear;
        return Leg::Press;
    case At::Clear:
        if (!ND::IsOpen(kClear)) {
            // The question comes with the answer to a count of its own: one asked after the press, and one after that, are later.
            if (handled && g_counts == 0) {
                g_counts = 1;
                coop::catalog_cache::AskTotals([](coop::catalog_cache::Totals) {
                    coop::catalog_cache::AskTotals([](coop::catalog_cache::Totals) { g_counts = 2; });
                });
            }
            return g_counts == 2 ? Missing("the press of [Clear] asked nothing once the files were counted", why) : Leg::Wait;
        }
        if (!ND::IsShown()) return Leg::Wait;
        UE_LOGI("%s: headers: content: [Clear] asked its question after the count", kTag);
        ND::Close(kClear);
        return Leg::Holds;
    case At::Keep:
        if (ND::IsOpen(kDialog)) return handled ? Missing("a click on Keep them left the dialog open", why) : Leg::Wait;
        if (SM::Count() != g_held) {
            why = "Keep them left " + std::to_string(SM::Count()) + " remembered servers of " + std::to_string(g_held);
            return Leg::Fails;
        }
        UE_LOGI("%s: headers: content: Keep them closed the dialog, %zu still remembered", kTag, SM::Count());
        g_at = At::OpenAgain;
        return Leg::Press;
    case At::Enter:
        if (!EnterHandled()) return Leg::Wait;
        if (!ND::IsOpen(kDialog) || SM::Count() != g_held) {
            why = std::string("Enter on the Forget dialog ") + (ND::IsOpen(kDialog) ? "left it up" : "closed it") + " with " +
                  std::to_string(SM::Count()) + " remembered servers of " + std::to_string(g_held);
            return Leg::Fails;
        }
        UE_LOGI("%s: headers: content: Enter was handled, the dialog stays and %zu are still remembered", kTag, SM::Count());
        g_at = At::Forget;
        return Leg::Press;
    case At::Forget:
        if (ND::IsOpen(kDialog)) return handled ? Missing("a click on Forget left the dialog open", why) : Leg::Wait;
        if (SM::Count() != 0) {
            why = "after Forget " + std::to_string(SM::Count()) + " servers are still remembered";
            return Leg::Fails;
        }
        UE_LOGI("%s: headers: content: Forget closed the dialog and no server is remembered", kTag);
        g_at = At::OpenEmpty;
        return Leg::Press;
    }
    return Leg::Wait;
}

void End() {
    MS::DevForgetNothing(false);
    ND::Close(kDialog);
    ND::Close(kClear);
    PutBack();
}

}  // namespace coop::dev::mod_settings_drill::detail::content_section
