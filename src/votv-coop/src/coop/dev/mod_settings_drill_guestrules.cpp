// coop/dev/mod_settings_drill_guestrules.cpp -- the mod-settings drill's guestrules arm: what its two halves share and the
// host's half (the guest's is in mod_settings_drill_guestrules_guest.cpp). A guest the host trusts changes the co-op rules
// from his own Settings, on one host and one client of a session, each step ended by a line in the chat:
// the host sets every rule to a value of its own for the run (the session only, but the cheats switch, which its file
// holds), sees "By the date" on its holidays row and takes every right from the guest; then grants and takes them as the
// guest's half asks, picks its own file's value of the cheats switch on its own page over the guest's, changes a row the
// guest has moved, and ends the game with a row moved on the guest's page.
// The verdict is `mod-settings-guestrules`: the guest says PASS; either peer says FAIL or INVALID.

#include "mod_settings_drill_guestrules.h"

#include "coop/commands/command_budget.h"
#include "coop/commands/command_sync.h"
#include "coop/config/config.h"
#include "coop/config/setting_words.h"
#include "coop/dev/drill_chat.h"
#include "coop/net/session.h"
#include "coop/permissions/explicit_only.h"
#include "coop/player/roster_ledger.h"
#include "coop/session/rig_verdict.h"
#include "l10n/l10n.h"
#include "ui/mod_settings/mod_settings.h"
#include "ui/mod_settings/mod_settings_calls.h"
#include "ui/native_pointer.h"
#include "ui/native_screen.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/engine_save.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_state.h"
#include "ue_wrap/engine/world_identity.h"

#include <windows.h>

#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <optional>

namespace coop::dev::mod_settings_drill::detail::guestrules {
namespace {

namespace CF = coop::config;
namespace CS = coop::command_sync;
namespace DC = coop::dev::drill_chat;
namespace MS = ui::mod_settings;
namespace NS = ui::native_screen;
namespace PC = coop::dev::posted_click;
namespace U  = ue_wrap::umg;
namespace calls = ui::mod_settings::calls;

constexpr const char* kVerdictTag = "mod-settings-guestrules";
// A wait for the other peer is bounded past that peer's longest step, the rejoin; the bound only says INVALID.
constexpr uint64_t kBoundMs = 360000;
constexpr int      kSettleFrames = 3;

enum Host : int {
    kBegin, kOne, kTwo, kSixApply, kSixJudge, kThree, kFourTake, kFourGive, kFourTakeAgain, kFive, kFiveJudge, kSeven, kEight,
    kEnding
};

coop::net::Session* g_session = nullptr;
bool  g_done = false;
Steps g_host;
Click g_apply;
uint32_t g_guestNo = 0;          // the guest's player number, by which the permission lines name him
std::string g_cheatsOwn;         // the host's own value of the switch before the run
bool  g_cheatsWritten = false;
std::vector<std::string> g_ownAfter;   // the host's own values once it has set the run's up
std::vector<MS::SavedValue> g_messages;
uint32_t g_applied = 0;

void Permission(const char* node, bool give) {
    const std::string line = "mv user #" + std::to_string(g_guestNo) + " permission " + (give ? "set " : "unset ") + node +
                             (give ? " true" : "");
    UE_LOGI("%s: guestrules: host: /%s", kTag, line.c_str());
    CS::Submit(line);
}

void TakeAll() {
    if (g_guestNo == 0) return;
    Permission("multivoid.set", false);
    Permission("multivoid.set.cheats", false);
    Permission("multivoid.*", false);
}

void HostBegin() {
    if (!MS::Built() || !MS::Screen() || CF::SessionLayerSide() != CF::SessionSide::Host) return;
    if (!g_session || !g_session->IsSlotWorldReady(1) || coop::roster_ledger::Get(1).playerNo == 0) return;
    g_guestNo = coop::roster_ledger::Get(1).playerNo;
    TakeAll();   // what a run that died left
    const CR::Row* const holidays = CR::rows::world_holidays.row;
    if (InForce(holidays) != "auto") {
        Finish(RV::Outcome::Invalid, "the host's holiday choice is '%s', not by the date", InForce(holidays).c_str());
        return;
    }
    std::wstring label;
    calls::GetString(MS::Control(holidays), L"ComboBoxString", L"GetSelectedOption", label);
    const std::string byDate = coop::config::setting_words::Words(holidays, "auto");
    if (Widget(holidays) != "auto" || calls::Narrow(label) != byDate) {
        Finish(RV::Outcome::Fail, "the host's holidays row shows '%s' (%s), not '%s'", calls::Narrow(label).c_str(),
               Widget(holidays).c_str(), byDate.c_str());
        return;
    }
    if (RedNow() == RedArm::CheatsWildcard) coop::permissions::DevWildcardOpensExplicit(true);
    if (RedNow() == RedArm::GuestBudget) coop::commands::DevOneBudget(true);
    const CR::Row* const cheats = CR::rows::net_cheats.row;
    g_cheatsOwn = OwnText(cheats);
    g_cheatsWritten = true;
    for (const CR::Row* row : Rules()) {
        if (row == holidays) continue;
        const std::string value = HostValue(row);
        const CF::SetResult r = row == cheats ? CF::SetServerRow(row, value.c_str()) : CF::SetServerRowForSession(row, value.c_str());
        if (r == CF::SetResult::Refused) {
            Finish(RV::Outcome::Invalid, "the host could not set %s to %s", row->key, value.c_str());
            return;
        }
    }
    g_ownAfter.clear();
    for (const CR::Row* row : Rules()) g_ownAfter.push_back(OwnText(row));
    for (const MS::SavedValue& v : MS::Snapshot())
        if (v.row == CR::rows::ui_messages_rules.row) g_messages.push_back(v);
    MS::Restore({{CR::rows::ui_messages_rules.row, "off"}});   // a guest's change is still read, in the chat
    DC::Say(kSayHostReady);
    g_host.Go(kOne);
}

// What the guest's Apply left on the host: every rule in force as he picked it, the host's own file as it was.
void HostTwo() {
    if (!DC::SeenHas(kSayApplied)) return;
    size_t i = 0;
    for (const CR::Row* row : Rules()) {
        if (!SameValue(row, InForce(row), GuestPick(row))) {
            Finish(RV::Outcome::Fail, "the host holds '%s' for %s after the guest's Apply, not '%s'", InForce(row).c_str(), row->key,
                   GuestPick(row).c_str());
            return;
        }
        if (OwnText(row) != g_ownAfter[i++]) {
            Finish(RV::Outcome::Fail, "the guest's change wrote the host's own file at %s", row->key);
            return;
        }
    }
    if (!g_host.Settled(Announced())) return;
    // His file's own value of the switch, picked on his page over the guest's, is a change like any other.
    if (!Pick(CR::rows::net_cheats.row, "1")) {
        Finish(RV::Outcome::Fail, "the host's cheats row cannot be picked");
        return;
    }
    g_apply.Reset();
    g_applied = MS::Seen().apply;
    g_host.Go(kSixApply);
}

void HostSixApply() {
    const char* why = "";
    switch (g_apply.Press(NS::DonorField(MS::Screen(), L"button_apply"), false, "Apply", why)) {
    case Pace::Wait:    return;
    case Pace::Invalid: Finish(RV::Outcome::Invalid, "%s", why); return;
    case Pace::Done:    g_host.Go(kSixJudge); return;
    }
}

void HostSixJudge() {
    if (MS::Seen().apply == g_applied) {
        if (PC::ClickHandled(g_apply.aim)) {
            const char* const lost = PC::LostClick();
            Finish(lost ? RV::Outcome::Invalid : RV::Outcome::Fail, "%s", lost ? lost : "the host's Apply did not run");
        }
        return;
    }
    const CR::Row* const cheats = CR::rows::net_cheats.row;
    if (InForce(cheats) != "1" || Widget(cheats) != "1") {
        Finish(RV::Outcome::Fail, "the host picked its own value of the switch and holds '%s', shows '%s'", InForce(cheats).c_str(),
               Widget(cheats).c_str());
        return;
    }
    DC::Say(kSayHostPage);
    g_host.Go(kThree);
}

void HostFiveJudge() {
    if (!DC::SeenHas(kSayWildcard)) return;
    if (InForce(CR::rows::net_cheats.row) != "1" || InForce(CR::rows::world_holidays.row) != GuestPick(CR::rows::world_holidays.row)) {
        Finish(RV::Outcome::Fail, "a refused line moved the host's cheats switch or holidays: '%s', '%s'",
               InForce(CR::rows::net_cheats.row).c_str(), InForce(CR::rows::world_holidays.row).c_str());
        return;
    }
    g_host.Go(kSeven);
}

void HostEnding() {
    namespace WI = ue_wrap::world_identity;
    if ((g_session && g_session->running()) || WI::CurrentWorldKind() != WI::WorldKind::Other) return;
    TakeAll();
    UE_LOGI("%s: guestrules: HOST DONE the game is ended and the guest's rights are taken", kTag);
    g_done = true;
}

}  // namespace

const std::vector<const CR::Row*>& Rules() {
    static const std::vector<const CR::Row*> rules = {
        CR::rows::voice_distance_cm.row,   CR::rows::voice_radio_reach_all.row, CR::rows::chat_joins.row,
        CR::rows::chat_skin_changes.row,   CR::rows::chat_shared_work.row,      CR::rows::chat_host_rest.row,
        CR::rows::chat_player_cheats.row,  CR::rows::world_backrooms.row,       CR::rows::world_holidays.row,
        CR::rows::net_hunger_shared.row,   CR::rows::world_sleep_speedup.row,   CR::rows::world_ragdoll_plush.row,
        CR::rows::net_cheats.row,          CR::rows::net_allow_player_cheats.row,
    };
    return rules;
}

std::string HostValue(const CR::Row* row) {
    if (row == CR::rows::voice_distance_cm.row) return "3000";
    if (row == CR::rows::world_sleep_speedup.row) return "host";
    if (row == CR::rows::net_allow_player_cheats.row) return "yes";
    if (row == CR::rows::world_holidays.row) return "auto";
    return row->defB ? "0" : "1";
}

std::string GuestPick(const CR::Row* row) {
    if (row == CR::rows::voice_distance_cm.row) return "2500";
    if (row == CR::rows::world_sleep_speedup.row) return "never";
    if (row == CR::rows::net_allow_player_cheats.row) return "no";
    if (row == CR::rows::world_holidays.row) return "christmas";
    if (row == CR::rows::net_cheats.row) return "0";
    return HostValue(row) == "1" ? "0" : "1";
}

std::string InForce(const CR::Row* row) { return CF::EffectiveText(*row); }
std::string OwnText(const CR::Row* row) { return CF::BelowSessionText(*row); }

bool SameValue(const CR::Row* row, const std::string& a, const std::string& b) {
    if (row->kind != CR::Kind::Float) return a == b;
    return std::fabs(std::atof(a.c_str()) - std::atof(b.c_str())) < 0.5;
}

std::string Widget(const CR::Row* row) {
    std::string t;
    return MS::WidgetValue(row, t) ? t : std::string("?");
}

bool Shown(const CR::Row* row) {
    const std::optional<uint8_t> v = U::WidgetVisibility(MS::RowWidget(row));
    return v && *v != 1 && *v != 2;   // ESlateVisibility Collapsed, Hidden
}

bool Enabled(const CR::Row* row) {
    const std::optional<bool> e = U::WidgetIsEnabled(MS::Control(row));
    return e && *e;
}

std::wstring NameShown(const CR::Row* row) {
    std::wstring out;
    calls::GetText(NS::DonorField(MS::RowWidget(row), L"textv"), L"TextBlock", L"GetText", out);
    return out;
}

bool Announced() {
    const std::string words = l10n::T(kAnnounce);
    const size_t from = words.find("%1$s"), to = words.find("%2$s");
    if (from == std::string::npos || to == std::string::npos || to <= from + 4) return false;
    return DC::SeenHas(words.substr(from + 4, to - from - 4));
}

bool Pick(const CR::Row* row, const std::string& token) {
    return Shown(row) && Enabled(row) && MS::DevNameplatePick(row, token);
}

void Click::Reset() {
    PC::Forget(aim);
    state = 0;
    scrollRequested = false;
}

Pace Click::Press(void* widget, bool inScroll, const char* what, const char*& why) {
    if (!widget) {
        why = "a widget to press is not there";
        return Pace::Invalid;
    }
    switch (state) {
    case 0:
        if (inScroll) {
            const Pace p = scroll::ToTop(MS::Scroll(), widget, scrollRequested, what, why);
            if (p != Pace::Done) return p;
        }
        switch (PC::AimAtWidget(aim, widget)) {
        case PC::Aimed::Wait:     return Pace::Wait;
        case PC::Aimed::NoWindow: why = "the game window was not found to post to"; return Pace::Invalid;
        case PC::Aimed::Covered:  why = PC::kCoveredText; return Pace::Invalid;
        case PC::Aimed::On:       state = 1; return Pace::Wait;
        }
        return Pace::Wait;
    case 1:
        switch (PC::PostDown(aim, widget)) {
        case PC::Pressed::Sent:     state = 2; break;
        case PC::Pressed::Moved:    state = 0; break;
        case PC::Pressed::NoWindow: why = "the game window was not found to post to"; return Pace::Invalid;
        }
        return Pace::Wait;
    case 2:
        switch (PC::AwaitPress(aim, widget, what)) {
        case PC::Landing::Wait:   return Pace::Wait;
        case PC::Landing::Lost:   state = 0; return Pace::Wait;
        case PC::Landing::GaveUp: why = PC::kNeverPressedText; return Pace::Invalid;
        case PC::Landing::Landed: break;
        }
        if (!PC::PostUp(aim)) {
            why = "the game window was not found to post to";
            return Pace::Invalid;
        }
        state = 3;
        return Pace::Done;
    }
    return Pace::Done;
}

void Steps::Go(int step) {
    at = step;
    ms = ::GetTickCount64();
    frames = 0;
}

bool Steps::Settled(bool holds) {
    if (!holds) {
        frames = 0;
        return false;
    }
    return ++frames > kSettleFrames;
}

void Finish(RV::Outcome o, const char* fmt, ...) {
    if (g_done) return;
    char buf[384];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, args);
    va_end(args);
    if (o != RV::Outcome::Pass) DC::Say(kSayFailed);
    if (g_session && g_session->role() == coop::net::Role::Host)
        HostCleanUp();
    else
        GuestCleanUp();
    g_done = true;
    const char* word = o == RV::Outcome::Pass ? "PASS" : o == RV::Outcome::Fail ? "FAIL" : "INVALID";
    UE_LOGI("%s: VERDICT %s %s %s", kTag, kVerdictTag, word, buf);
    RV::Say(kVerdictTag, o, "%s", buf);
}

bool Done() { return g_done; }
coop::net::Session* TheSession() { return g_session; }

void HostCleanUp() {
    ui::native_pointer::Release();
    coop::permissions::DevWildcardOpensExplicit(false);
    coop::commands::DevOneBudget(false);
    MS::DevDropStage();
    if (g_cheatsWritten) {
        g_cheatsWritten = false;
        const CR::Row* const cheats = CR::rows::net_cheats.row;
        if (g_cheatsOwn == (cheats->defB ? "1" : "0"))
            CF::ResetServerRow(cheats);
        else
            CF::SetServerRow(cheats, g_cheatsOwn.c_str());
    }
    if (!g_messages.empty()) {
        MS::Restore(g_messages);
        g_messages.clear();
    }
}

void HostTick() {
    if (g_done) return;
    if (g_host.ms == 0) g_host.ms = ::GetTickCount64();
    if (DC::SeenHas(kSayFailed)) {
        HostCleanUp();
        TakeAll();
        g_done = true;
        return;
    }
    if (::GetTickCount64() - g_host.ms > kBoundMs) {
        Finish(RV::Outcome::Invalid, "the host timed out at step %d", g_host.at);
        return;
    }
    // A step that only answers the guest: when his line is there, the host does its part and goes on.
    const auto answer = [](const char* line, int next) {
        if (!DC::SeenHas(line)) return false;
        g_host.Go(next);
        return true;
    };
    switch (g_host.at) {
    case kBegin:    HostBegin(); break;
    case kOne:
        if (answer(kSayNoRight, kTwo)) {
            Permission("multivoid.set", true);
            Permission("multivoid.set.cheats", true);
        }
        break;
    case kTwo:      HostTwo(); break;
    case kSixApply: HostSixApply(); break;
    case kSixJudge: HostSixJudge(); break;
    case kThree:
        if (answer(kSayStaged, kFourTake))
            CF::SetServerRowForSession(CR::rows::world_sleep_speedup.row, "everyone");
        break;
    case kFourTake:
        if (answer(kSayMoved, kFourGive)) {
            Permission("multivoid.set", false);
            Permission("multivoid.set.cheats", false);
        }
        break;
    case kFourGive:
        if (answer(kSayGone, kFourTakeAgain)) {
            Permission("multivoid.set", true);
            Permission("multivoid.set.cheats", true);
        }
        break;
    case kFourTakeAgain:
        if (answer(kSayBack, kFive)) {
            Permission("multivoid.set", false);
            Permission("multivoid.set.cheats", false);
        }
        break;
    case kFive:
        if (answer(kSayGoneAgain, kFiveJudge)) Permission("multivoid.*", true);
        break;
    case kFiveJudge: HostFiveJudge(); break;
    case kSeven:
        if (answer(kSayRejoined, kEight)) {
            HostCleanUp();   // the host's values go back before the guest's last row is moved
            DC::Say(kSayRestored);
        }
        break;
    case kEight:
        if (answer(kSayEnd, kEnding) && !ue_wrap::engine::ReturnToMainMenu())
            Finish(RV::Outcome::Invalid, "the host's return to the main menu could not be asked");
        break;
    case kEnding:   HostEnding(); break;
    }
}

void Feed(coop::net::Session* session) { g_session = session; }

// The side is read once, while this peer's session still says what it is: it ends under both halves before the run does.
void Tick() {
    static int side = 0;   // 1 host, 2 guest
    if (side == 0) {
        const CF::SessionSide now = CF::SessionLayerSide();
        if (now == CF::SessionSide::None) return;
        side = now == CF::SessionSide::Host ? 1 : 2;
    }
    if (side == 1)
        HostTick();
    else
        GuestTick();
}

}  // namespace coop::dev::mod_settings_drill::detail::guestrules
