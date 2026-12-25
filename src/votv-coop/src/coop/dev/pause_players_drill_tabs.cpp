// coop/dev/pause_players_drill_tabs.cpp -- the Players page drill's arm of the record lists, `tabs`, the host alone: the
// page's layout, the Banned list taking a ban made by command, its right panel and Unban, Seen before and back to
// Playing. Also the presses on those lists that the two-player arm shares. See coop/dev/pause_players_drill.h.

#include "pause_players_drill_detail.h"

#include "coop/commands/command_sync.h"
#include "l10n/l10n.h"
#include "ui/pause_players/pause_players_dev.h"
#include "ui/pause_players/pause_players_sizes.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/umg_build.h"

#include <cstdint>
#include <string>
#include <string_view>

namespace coop::dev::pause_players_drill::detail {
namespace {

namespace CS  = coop::command_sync;
namespace Dev = ui::pause_players::dev;
namespace RV  = coop::rig_verdict;
namespace SZ  = ui::pause_players::sizes;
namespace U   = ue_wrap::umg;

// What the drill expects the page to say, looked up as the page looks it up (named, so no catalogue reference is added).
constexpr const char* kNotRefused = "not refused";
constexpr const char* kUnbannedNobody = "The player is unbanned.";

// The record tabs, in the order of records::Tab.
constexpr int kTabPlaying = 0, kTabSeen = 1, kTabBanned = 2;

bool g_sent = false;       // banid has gone out
bool g_answered = false;   // and has answered

Res PressOwnCard() { return PressKept(Dev::CardButton(0), "the host's own card"); }

Res LayoutJudge() {
    Dev::Parts p;
    Dev::PartsNow(p);
    Rect panel, side, strip, list, back;
    float sw = 0.f, sh = 0.f;
    if (!ReadRect(p.panel, panel) || !ReadRect(p.side, side) || !ReadRect(p.strip, strip) || !ReadRect(p.list, list) ||
        !ReadRect(p.back, back) || !ReadScreen(sw, sh) || !Settled({panel, side, strip, list, back}))
        return Res::Wait;
    LogRect("panel", panel);
    LogRect("side", side);
    LogRect("strip", strip);
    LogRect("list", list);
    LogRect("back", back);
    UE_LOGI("pause_players_drill: tabs: the screen is %.1f x %.1f; the right panel's right edge %.1f against %.1f (no "
            "verdict on it)",
            sw, sh, side.x + side.w, sw);
    const bool inside = panel.y >= -0.5f && panel.y + panel.h <= sh + 0.5f && back.y >= -0.5f && back.y + back.h <= sh + 0.5f;
    if (!Near(side.y, panel.y) || !Near(panel.w, 600.f) || !Near(panel.h, 760.f) ||
        !Near(list.h, SZ::kHostCards * SZ::kCardH) || !inside) {
        FinishF(RV::Outcome::Fail,
                "the host's layout: panel %.1fx%.1f at y %.1f, right panel at y %.1f, list %.1f high, inside the screen %d",
                panel.w, panel.h, panel.y, side.y, list.h, inside ? 1 : 0);
        return Res::Wait;
    }
    return Res::Done;
}

Res PressPlayingTab() { return PressKept(Dev::TabButton(kTabPlaying), "the Playing tab"); }

void OnTabsBan(std::string_view line) {
    g_answered = true;
    UE_LOGI("pause_players_drill: tabs: banid answered: %.*s", static_cast<int>(line.size()), line.data());
}

// The ban is typed as a command with no press on the page; the answer says it has run, and the row must be there.
Res TabsBan() {
    if (!g_sent) {
        g_sent = true;
        CS::Submit(std::string("banid ") + kMadeUpId + " " + kTabsReason, &OnTabsBan);
        return Res::Wait;
    }
    if (!g_answered) return Res::Wait;
    const int rank = Dev::RecordRank(kMadeUpId);
    if (rank < 0 || !Dev::RecordRow(rank)) {
        Fail("the row did not appear in the Banned list by itself");
        return Res::Wait;
    }
    g_sent = false;
    return Res::Done;
}

Res PressMadeUpRow() { return PressKept(Dev::RecordRow(Dev::RecordRank(kMadeUpId)), "the made-up id's row"); }

Res TabsPanel() {
    Dev::RecordPanel p;
    if (!Dev::ReadRecordPanel(p)) {
        Fail("the right panel did not show after the row was pressed");
        return Res::Wait;
    }
    if (p.reason != Wide(kTabsReason) || p.id != Wide(kMadeUpId) || p.address != Wide(l10n::T(kNotRefused))) {
        FinishF(RV::Outcome::Fail, "the right panel reads reason '%ls', address '%ls', id '%ls'", p.reason.c_str(),
                p.address.c_str(), p.id.c_str());
        return Res::Wait;
    }
    // The id's text is not cut: what it asks for fits in what its cell gives it.
    Rect cell;
    ue_wrap::FVector2D wants{};
    if (!ReadRect(p.idText, cell) || !U::WidgetDesiredSize(p.idText, wants) || wants.X < 1.f ||
        !Settled({cell, {0.f, 0.f, wants.X, wants.Y}}))
        return Res::Wait;
    UE_LOGI("pause_players_drill: tabs: the id's text wants %.1f x %.1f, its cell gives %.1f x %.1f", wants.X, wants.Y,
            cell.w, cell.h);
    if (wants.X > cell.w + 1.f) {
        FinishF(RV::Outcome::Fail, "the player id is cut: its text wants %.1f of a cell %.1f wide", wants.X, cell.w);
        return Res::Wait;
    }
    return Res::Done;
}

Res TabsUnbanned() {
    const std::wstring reply = Dev::ReplyLine();
    const bool banned = Banned(kMadeUpId);
    if (banned && reply.empty()) return Res::Wait;   // the command has not run
    const bool row = Dev::RecordRank(kMadeUpId) >= 0;
    const bool drawn = Dev::RecordRowDraws(Wide(kTabsReason));   // its reason is what a row of it would draw
    if (banned || row || drawn || reply != Wide(l10n::T(kUnbannedNobody))) {
        FinishF(RV::Outcome::Fail, "after Unban: the id is banned %d, listed %d, drawn on a row %d; the reply reads '%ls'",
                banned ? 1 : 0, row ? 1 : 0, drawn ? 1 : 0, reply.c_str());
        return Res::Wait;
    }
    return Res::Done;
}

Res ShotBanned() {
    ShotNow(L"pause-players-tabs-banned.png");
    return Res::Done;
}

// On Seen before the cards give way to the record list.
Res SeenJudged() {
    Dev::Parts p;
    Dev::PartsNow(p);
    if (Shown(p.cards) || !Shown(p.records)) {
        FinishF(RV::Outcome::Fail, "on Seen before the cards' box is shown %d and the record list's box %d",
                Shown(p.cards) ? 1 : 0, Shown(p.records) ? 1 : 0);
        return Res::Wait;
    }
    return Res::Done;
}

Res ShotSeen() {
    ShotNow(L"pause-players-tabs-seen.png");
    return Res::Done;
}

Res TabsCardsBack() {
    Dev::Parts p;
    Dev::PartsNow(p);
    if (!Shown(p.cards) || !Dev::CardButton(0)) {
        FinishF(RV::Outcome::Fail, "after the Playing tab the cards are not back (box shown %d, first card %d)",
                Shown(p.cards) ? 1 : 0, Dev::CardButton(0) ? 1 : 0);
        return Res::Wait;
    }
    ShotNow(L"pause-players-tabs-playing.png");
    Finish(RV::Outcome::Pass, "the layout holds, a ban by command appeared by itself, its panel read, Unban removed it "
                              "and Playing brought the cards back");
    return Res::Wait;
}

const Step kTabs[] = {
    PP_PRE,
    PP_OPENPAGE,
    {"the own card to take a press", &PressOwnCard, kBoundMs},
    {"the panels to be laid out", &LayoutJudge, kBoundMs},
    {"the Banned tab to take a press", &PressBannedTab, kBoundMs},
    {"the banid command's answer", &TabsBan, kBoundMs},
    {"the made-up row to take a press", &PressMadeUpRow, kBoundMs},
    {"the right panel to be read", &TabsPanel, kBoundMs},
    {"the picture of the Banned tab", &ShotBanned, kBoundMs},
    {"the Unban button to take a press", &PressUnban, kBoundMs},
    {"the unban's answer", &TabsUnbanned, kBoundMs},
    {"the Seen before tab to take a press", &PressSeenTab, kBoundMs},
    {"the record list to stand in the cards' place", &SeenJudged, kBoundMs},
    {"the picture of Seen before", &ShotSeen, kBoundMs},
    {"the Playing tab to take a press", &PressPlayingTab, kBoundMs},
    {"the cards to be back", &TabsCardsBack, kBoundMs},
};

}  // namespace

Res PressBannedTab() { return PressKept(Dev::TabButton(kTabBanned), "the Banned tab"); }
Res PressSeenTab() { return PressKept(Dev::TabButton(kTabSeen), "the Seen before tab"); }
Res PressUnban() { return PressKept(Dev::RecordUnbanButton(), "the Unban button"); }

Script TabsScript() { return {kTabs, sizeof(kTabs) / sizeof(kTabs[0])}; }

}  // namespace coop::dev::pause_players_drill::detail
