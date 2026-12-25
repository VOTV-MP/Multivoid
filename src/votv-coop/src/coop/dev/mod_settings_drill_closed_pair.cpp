// coop/dev/mod_settings_drill_closed_pair.cpp -- the mod-settings drill's two-player closed arm
// (mod_settings_drill=closedguest), on a host and a guest of one session, each in the Settings of his pause menu, each step
// ended by a line in the chat: the host turns the skin changes rule on; the guest reads his Skin changes row open; the host
// turns the rule off, and the guest's row closes with the guest's sentence over its own words, shows his own value and takes
// no pick; the host turns it on again, and the row opens with his own value, his own file as it was. The host's puts are of
// the session only and are undone at every ending. The verdict is `mod-settings-closed`: the guest says PASS; either peer
// says FAIL or INVALID. Run line (mp.py): `smoke --config drill_cursor=1,mod_settings_drill=closedguest`.

#include "mod_settings_drill_detail.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_chat.h"
#include "coop/net/session.h"
#include "ui/mod_settings/mod_settings.h"
#include "ue_wrap/core/log.h"

#include <windows.h>

#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <string>

namespace coop::dev::mod_settings_drill::detail::closed_pair {
namespace {

namespace CF = coop::config;
namespace CR = coop::config_registry;
namespace DC = coop::dev::drill_chat;
namespace MS = ui::mod_settings;
namespace RV = coop::rig_verdict;

constexpr const char* kSayUp = "cg: screen up";
constexpr const char* kSayRuleStands = "cg: rule on";
constexpr const char* kSayOpen = "cg: row open";
constexpr const char* kSayRuleOff = "cg: rule off";
constexpr const char* kSayClosed = "cg: row closed";
constexpr const char* kSayRuleBack = "cg: rule back";
constexpr const char* kSayDone = "cg: done";
constexpr const char* kSayFailed = "cg: failed";
constexpr uint64_t kBoundMs = 360000;   // past the other peer's boot and join; the bound only says INVALID
constexpr int      kSettleFrames = 3;

coop::net::Session* g_session = nullptr;
// Which half this peer runs, read once while its session says what it is.
int          g_side = 0;   // 1 host, 2 guest
int          g_step = 0;
int          g_frames = 0;
uint64_t     g_stepMs = 0;
bool         g_done = false;
bool         g_put = false;   // the host's session put of the rule stands
std::wstring g_words;         // the guest's Skin changes row's own words
std::string  g_own, g_file;   // his own value of it, and what his own layers hold

void Go(int step) {
    g_step = step;
    g_stepMs = ::GetTickCount64();
    g_frames = 0;
}

bool Settled(bool holds) {
    if (!holds) {
        g_frames = 0;
        return false;
    }
    return ++g_frames > kSettleFrames;
}

void Undo() {
    if (!g_put) return;
    g_put = false;
    CF::ResetServerRowForSession(CR::rows::chat_skin_changes.row);
}

void Finish(RV::Outcome o, const char* fmt, ...) {
    if (g_done) return;
    char what[500];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(what, sizeof(what), fmt, args);
    va_end(args);
    if (o != RV::Outcome::Pass) DC::Say(kSayFailed);
    Undo();
    g_done = true;
    const char* word = o == RV::Outcome::Pass ? "PASS" : o == RV::Outcome::Fail ? "FAIL" : "INVALID";
    UE_LOGI("%s: closedguest: VERDICT %s %s", kTag, word, what);
    RV::Say(closed::kVerdictTag, o, "%s", what);
}

bool Put(const char* value) {
    if (CF::SetServerRowForSession(CR::rows::chat_skin_changes.row, value) == CF::SetResult::Refused) {
        Finish(RV::Outcome::Invalid, "the host could not set the skin changes rule to %s", value);
        return false;
    }
    g_put = true;
    return true;
}

void HostTick() {
    switch (g_step) {
    case 0:   // the host's screen and the guest's seat stand
        if (!g_session || !g_session->IsSlotWorldReady(1) || !DC::SeenHas(kSayUp) || !Put("1")) return;
        DC::Say(kSayRuleStands);
        Go(1);
        return;
    case 1:
        if (!DC::SeenHas(kSayOpen) || !Put("0")) return;
        DC::Say(kSayRuleOff);
        Go(2);
        return;
    case 2:
        if (!DC::SeenHas(kSayClosed) || !Put("1")) return;
        DC::Say(kSayRuleBack);
        Go(3);
        return;
    default:
        if (!DC::SeenHas(kSayDone)) return;
        Undo();
        UE_LOGI("%s: closedguest: HOST HALF DONE the rule was put on, off and on for the guest's row", kTag);
        g_done = true;
        return;
    }
}

// Whether the guest's widget shows his own value with nothing staged.
bool ShowsOwn() {
    std::string shown, staged;
    return MS::WidgetValue(CR::rows::ui_messages_skins.row, shown) && shown == g_own &&
           !MS::Staged(CR::rows::ui_messages_skins.row, staged);
}

void GuestTick() {
    const CR::Row* const row = CR::rows::ui_messages_skins.row;
    const bool rule = CF::ResolveFlag(CR::rows::chat_skin_changes);
    switch (g_step) {
    case 0:
        DC::Say(kSayUp);
        Go(1);
        return;
    case 1: {
        if (!Settled(DC::SeenHas(kSayRuleStands) && rule)) return;
        closed::Look look;
        if (!closed::Read(row, look) || !look.stands || !look.answers) {
            Finish(RV::Outcome::Fail, "the guest's Skin changes row does not stand open with the host's rule on");
            return;
        }
        g_words = look.words;
        g_own = CF::ResolveEnum(CR::rows::ui_messages_skins);
        g_file = CF::BelowSessionText(*row);
        if (!ShowsOwn()) {
            Finish(RV::Outcome::Invalid, "the guest's Skin changes row does not show his own value '%s' at the start",
                   g_own.c_str());
            return;
        }
        DC::Say(kSayOpen);
        Go(2);
        return;
    }
    case 2: {
        if (!Settled(DC::SeenHas(kSayRuleOff) && !rule)) return;
        const std::string wrong = closed::WrongClosed(row, closed::kWhyGuest, g_words);
        if (!wrong.empty()) {
            Finish(RV::Outcome::Fail, "with the host's rule off: %s", wrong.c_str());
            return;
        }
        if (!ShowsOwn()) {
            Finish(RV::Outcome::Fail, "the guest's closed row does not show his own value '%s'", g_own.c_str());
            return;
        }
        if (!MS::DevNameplatePick(row, g_own == "chat" ? "popup" : "chat") || !ShowsOwn()) {
            Finish(RV::Outcome::Fail, "a pick on the guest's closed row was taken");
            return;
        }
        DC::Say(kSayClosed);
        Go(3);
        return;
    }
    default: {
        if (!Settled(DC::SeenHas(kSayRuleBack) && rule)) return;
        const std::string wrong = closed::WrongOpen(row, g_words);
        if (!wrong.empty()) {
            Finish(RV::Outcome::Fail, "with the host's rule on again: %s", wrong.c_str());
            return;
        }
        if (!ShowsOwn() || CF::BelowSessionText(*row) != g_file) {
            Finish(RV::Outcome::Fail, "the guest's own choice moved: it was '%s', his file held '%s', it holds '%s'", g_own.c_str(),
                   g_file.c_str(), CF::BelowSessionText(*row).c_str());
            return;
        }
        DC::Say(kSayDone);
        Finish(RV::Outcome::Pass, "the guest's row closed under the host's rule with the guest's sentence, kept his own value and "
                                  "opened with it again");
        return;
    }
    }
}

}  // namespace

void Feed(coop::net::Session* session) { g_session = session; }

void Tick() {
    if (g_done) return;
    const CF::SessionSide side = CF::SessionLayerSide();
    if (g_side == 0) {
        if (side == CF::SessionSide::None) return;
        g_side = side == CF::SessionSide::Host ? 1 : 2;
        g_stepMs = ::GetTickCount64();
    }
    if (DC::SeenHas(kSayFailed)) {
        if (g_side == 2)
            Finish(RV::Outcome::Invalid, "the host's half failed");
        else
            Undo();
        g_done = true;
        return;
    }
    if (::GetTickCount64() - g_stepMs > kBoundMs) {
        Finish(RV::Outcome::Invalid, "the %s timed out at step %d", g_side == 1 ? "host" : "guest", g_step);
        return;
    }
    if (const char* failure = MS::BuildFailure()) {
        Finish(RV::Outcome::Fail, "the sections or their page were not built: %s", failure);
        return;
    }
    if (!MS::Built() || !MS::Screen()) return;
    if (g_side == 1)
        HostTick();
    else
        GuestTick();
}

}  // namespace coop::dev::mod_settings_drill::detail::closed_pair
