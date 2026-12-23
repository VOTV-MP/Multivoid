// coop/dev/pause_players_drill_rights.cpp -- the host's side of the rights arm, and its host-alone form. The guests' side
// is pause_players_drill_rights_guests.cpp; see coop/dev/pause_players_drill.h.
//
//   rights       three peers. The host presses the checks of the block on the helper's row, each judged on the store and on
//                the check's own picture at a frame of the page; the cheats row; "Let them run the game"; "Take back what I
//                gave"; then the helper leaves for good and his block is pressed on Seen before. Reds: rights_told_off_red
//                (the helper is told nothing), rights_block_stale_red (the block does not read the store again) and
//                rightsaid_red (the page leaves the command's own reply under the cheats row)
//   rightsalone  the host with nobody connected: a record the drill writes shows the block on Seen before, and a press there
//                changes the store

#include "pause_players_drill_rights.h"

#include "coop/cheats/cheat_rights.h"
#include "coop/commands/command_sync.h"
#include "coop/dev/drill_chat.h"
#include "coop/moderation/moderation.h"
#include "coop/moderation/seen_players.h"
#include "coop/player/players_registry.h"
#include "coop/permissions/permission_host.h"
#include "coop/permissions/rights_lines.h"
#include "coop/player/roster_ledger.h"
#include "coop/text/utf8_codec.h"
#include "l10n/l10n.h"
#include "ui/pause_players/pause_players_dev.h"
#include "ui/pause_players/pause_players_model.h"
#include "ue_wrap/core/log.h"

#include <initializer_list>
#include <optional>
#include <string>

namespace coop::dev::pause_players_drill::detail {
namespace {

namespace CR  = coop::cheats::rights;
namespace CS  = coop::command_sync;
namespace DC  = coop::dev::drill_chat;
namespace Dev = ui::pause_players::dev;
namespace G   = coop::permissions::grants;
namespace M   = ui::pause_players::model;
namespace PH  = coop::permissions::host;
namespace R   = coop::permissions::rights;
namespace RV  = coop::rig_verdict;

// The page's own words, which the drill compares; each is a msgid the product code extracts.
constexpr const char* kLetSaid = "You let %s use the Sandbox menu and cheats.";
constexpr const char* kNotLetSaid = "You do not let %s use the Sandbox menu and cheats.";
constexpr const char* kDefaultSaid = "Your setting for players' cheats now decides for %s.";
constexpr const char* kGivesWords =
    "Gives: kick, ban, mute, send to the crematorium, bring. You stay out of their reach. "
    "Press again to give.";
constexpr const char* kModeratorWord = "Moderator";

constexpr const char* kFixtureId = "feedfacefeedfacefeedfacefeedface";  // no player's id
constexpr const char* kFixtureNick = "PPR fixture";

std::string g_helper;              // the helper's id
std::string g_other;               // the second guest's
bool g_records = false;            // the block judged and pressed is the one on Seen before
bool g_wrote = false;              // the arm wrote rights: every end takes them back
std::optional<unsigned> g_frame0;  // the page's frame count when the wait for its next one began

// True at the first pause frame the shown page runs after this was first asked: a command a press sent has run by then
// (the game thread's queue keeps its order), and the block repaints on such a frame.
bool PageFramePassed() {
    if (!g_frame0) g_frame0 = Dev::Seen().frames;
    if (Dev::Seen().frames == *g_frame0) return false;
    g_frame0.reset();
    return true;
}

std::wstring Nick() { return coop::roster_ledger::DisplayName(kHelperSlot); }

void Command(const std::string& line) {
    UE_LOGI("pause_players_drill: rights: /%s", line.c_str());
    CS::Submit(line);
}

// Every entry the arm wrote for `id` goes: `clear` removes the yes entries, the rest take a no out.
void TakeBack(const std::string& id) {
    if (id.empty()) return;
    for (const char* line : {"print", "mute", "cheats"}) Command("mv user " + id + " rights " + line + " default");
    Command("mv user " + id + " rights clear");
}

// The id of the guest in `slot`, empty until he is seated and proved. No page is needed for it.
std::string SeatedId(int slot) {
    const coop::roster_ledger::Row& row = coop::roster_ledger::Get(slot);
    return row.occupied() ? coop::moderation::ProvedIdOf(slot, row.playerNo) : std::string();
}

// Whether `id` holds a told line otherwise than a player the host said nothing about: that guest was told at his join.
bool HoldsUnusual(const std::string& id) {
    const auto view = PH::RightsOf(id);
    for (size_t i = 0; i < view.size(); ++i)
        if (R::kLines[i].phrase && view[i].inForce != (R::kLines[i].usual == R::Usual::Yes)) return true;
    return false;
}

// Before the first check: what a run that died left goes, and the helper is told whether he was holding any of it.
Res Clear() {
    g_helper = SeatedId(kHelperSlot);
    g_other = SeatedId(kOtherSlot);
    if (g_helper.empty() || g_other.empty()) return Res::Wait;
    g_wrote = true;
    const bool left = HoldsUnusual(g_helper);
    TakeBack(g_helper);
    TakeBack(g_other);
    Command("mv group default permission unset multivoid.mute");
    if (left) DC::Say(kLeftOver);
    DC::Say(kCleared);
    return Res::Done;
}

Res PickHelper() {
    const M::Entry* const e = M::At(M::RankOfSlot(kHelperSlot));
    if (!e || !e->worldReady) return Res::Wait;
    if (Press(Dev::CardButton(M::RankOfSlot(kHelperSlot)), "the helper's card") == Res::Wait) return Res::Wait;
    if (M::PickedNo() != e->playerNo) {
        Fail("the press on the helper's card did not pick the helper");
        return Res::Wait;
    }
    return Res::Done;
}

// Whether the store reads each of these lines as `want`. A command a press or the drill sent has run by then.
bool StoreReads(std::initializer_list<const char*> tokens, bool want) {
    const auto view = PH::RightsOf(g_helper);
    for (const char* token : tokens) {
        const R::Line* const line = R::Find(token);
        if (!line || view[static_cast<size_t>(line - R::kLines)].inForce != want) return false;
    }
    return true;
}

// Whether the block's check of each shows `want`; says the FAIL otherwise. Asked at a frame of the page, the store
// already reading so.
bool ChecksShow(std::initializer_list<const char*> tokens, bool want) {
    for (const char* token : tokens) {
        if (!Dev::RightsCheck(g_records, token)) {
            Fail("the block is not shown, or holds no check for the line");
            return false;
        }
        if (Dev::RightsChecked(g_records, token) != want) {
            FinishF(RV::Outcome::Fail, "%s: the store reads %d and the check does not", token, want ? 1 : 0);
            return false;
        }
    }
    return true;
}

// Arg() is the line's word and '+' or '-': what the store and then its check must read. A command sent before this step
// has run by the page's next frame, so what the store reads there is the outcome.
Res JudgeLine() {
    std::string token = Arg();
    const bool want = token.back() == '+';
    token.pop_back();
    if (!PageFramePassed()) return Res::Wait;
    if (!StoreReads({token.c_str()}, want)) {
        FinishF(RV::Outcome::Fail, "%s: the store does not read %s", token.c_str(), want ? "on" : "off");
        return Res::Wait;
    }
    if (!ChecksShow({token.c_str()}, want)) return Res::Wait;
    UE_LOGI("pause_players_drill: rights: %s reads %s in the store and on the check", token.c_str(), want ? "on" : "off");
    return Res::Done;
}

// Whether a press's command has run: the press cleared the page's reply line, and the line is written behind the command.
bool Answered() { return !Dev::ReplyLine().empty(); }

// The step after a check's press.
Res JudgePressed() { return Answered() ? JudgeLine() : Res::Wait; }

Res PressLine() { return Press(Dev::RightsCheck(g_records, Arg()), "a check of the rights block"); }

Res BlockShown() {
    if (!PageFramePassed()) return Res::Wait;
    if (Dev::RightsHead(g_records).empty() || !Dev::RightsCheck(g_records, "kick")) {
        Fail("the block for the picked player's rights is not shown");
        return Res::Wait;
    }
    return Res::Done;
}

// The group gives mute to everyone: the check follows the store, and the press then takes it from this player alone.
Res GroupMute() {
    Command("mv group default permission set multivoid.mute true");
    return Res::Done;
}
Res GroupUnmute() {
    Command("mv group default permission unset multivoid.mute");
    return Res::Done;
}

// Arg() is the press's number: the cheats row goes Allowed, Not allowed and unset, and the reply says each in words.
Res JudgeCheats() {
    const int press = Arg()[0] - '0';
    const G::OwnAnswer want = press == 1 ? G::OwnAnswer::Allowed : press == 2 ? G::OwnAnswer::Denied : G::OwnAnswer::Unset;
    if (!Answered() || !PageFramePassed()) return Res::Wait;
    CR::PlayerRight r;
    if (!CR::ReadPlayerRight(g_helper, r) || r.entry != want) {
        FinishF(RV::Outcome::Fail, "cheats press %d: the store does not hold the entry the press asks for", press);
        return Res::Wait;
    }
    const std::wstring text = Dev::RightsCheatsText(false);
    if (text.rfind(Dev::RightsCheatsAnswer(want), 0) != 0) {
        FinishF(RV::Outcome::Fail, "cheats press %d: the button reads '%ls'", press, text.c_str());
        return Res::Wait;
    }
    const char* const format =
        press == 1   ? l10n::T(kLetSaid)
        : press == 2 ? l10n::T(kNotLetSaid)
                     : l10n::T(kDefaultSaid);
    char said[320];
    if (l10n::Fmt(said, sizeof(said), format, coop::text::ToUtf8(Nick()).c_str()) < 0 || Dev::ReplyLine() != Wide(said)) {
        FinishF(RV::Outcome::Fail, "cheats press %d: the page answers '%ls', not in its own words", press,
                Dev::ReplyLine().c_str());
        return Res::Wait;
    }
    return Res::Done;
}

Res PressCheats() { return Press(Dev::RightsCheatsButton(false), "the cheats row of the rights block"); }
Res PressRun() { return Press(Dev::RightsRunButton(g_records), "Let them run the game"); }
Res PressClear() { return Press(Dev::RightsClearButton(g_records), "Take back what I gave"); }

// After the first press nothing moved: ban and mute are still off, and the pane says what a second press gives.
Res JudgeArmed() {
    if (!PageFramePassed()) return Res::Wait;
    if (!StoreReads({"ban", "mute"}, false) ||
        Dev::DescLine().find(Wide(l10n::T(kGivesWords))) == std::wstring::npos) {
        Fail("the first press of Let them run the game gave a right, or the pane does not say what it gives");
        return Res::Wait;
    }
    return Res::Done;
}

#define PPR_RUN_LINES {"kick", "ban", "mute", "cremate", "bring"}

Res JudgeRun() {
    if (!Answered() || !PageFramePassed()) return Res::Wait;
    if (!StoreReads(PPR_RUN_LINES, true)) {
        Fail("Let them run the game did not give the five rights");
        return Res::Wait;
    }
    if (!ChecksShow(PPR_RUN_LINES, true)) return Res::Wait;
    const std::wstring mark = Dev::CardMark(M::RankOfSlot(kHelperSlot));
    if (mark != Wide(l10n::T(kModeratorWord))) {
        FinishF(RV::Outcome::Fail, "the helper's card reads '%ls' beside the name, not Moderator", mark.c_str());
        return Res::Wait;
    }
    return Res::Done;
}

// Five off, and the printer's no stays.
Res JudgeTakenBack() {
    if (!Answered() || !PageFramePassed()) return Res::Wait;
    if (!StoreReads(PPR_RUN_LINES, false)) {
        Fail("Take back what I gave left one of the five rights");
        return Res::Wait;
    }
    if (!ChecksShow(PPR_RUN_LINES, false)) return Res::Wait;
    if (!StoreReads({"print"}, false)) {
        Fail("Take back what I gave removed the no on the 3D printer");
        return Res::Wait;
    }
    return Res::Done;
}

#undef PPR_RUN_LINES

Res Shot() {
    if (!PageFramePassed()) return Res::Wait;
    ShotNow(g_records ? L"pause-players-rights-seen.png" : L"pause-players-rights-block.png");
    return Res::Done;
}

Res HelperGone() { return coop::roster_ledger::Get(kHelperSlot).occupied() ? Res::Wait : Res::Done; }

// The record of g_helper on Seen before, picked.
Res PickRecord() {
    const int rank = Dev::RecordRank(g_helper);
    if (rank < 0 || !Dev::RecordRow(rank)) return Res::Wait;
    if (Press(Dev::RecordRow(rank), "the helper's record") == Res::Wait) return Res::Wait;
    g_records = true;
    return Res::Done;
}

Res Verdict() {
    Finish(RV::Outcome::Pass, "the checks read and changed the store for a seated guest, the guest was told and acted by "
                              "what was given, the cheats row and both buttons did their part, and the record on Seen "
                              "before changed the store by id");
    return Res::Wait;
}

Res Fixture() {
    g_helper = kFixtureId;
    g_wrote = true;
    coop::seen_players::DevSetRecord(kFixtureId, kFixtureNick);
    TakeBack(g_helper);
    return Res::Done;
}

Res AloneVerdict() {
    Finish(RV::Outcome::Pass, "with nobody connected, a record on Seen before showed the block and a press changed the store");
    return Res::Wait;
}

#define PPR_SAY(line) {"its line to be said", &Say, kBoundMs, line, true}
#define PPR_WAIT(line) {"a guest's line", &WaitSeen, kPeerBoundMs, line, true}
#define PPR_JUDGE(arg) {"the check " arg " at a frame of the page", &JudgeLine, kBoundMs, arg}
#define PPR_PRESS(token) {"the check " token " to take a press", &PressLine, kBoundMs, token}
#define PPR_PRESSED(arg) {"the check " arg " after its press", &JudgePressed, kBoundMs, arg}

const Step kRightsHost[] = {
    {"the world, its player, the pause menu and the page's watches", &Ready, kReadyBoundMs},
    PPR_WAIT(kOtherIn),
    {"both guests' ids, and no right left from before", &Clear, kBoundMs, nullptr, true},
    PPR_WAIT(kHelperClean),
    {"the player's Escape event", &Escape, kBoundMs},
    {"the pause menu to open with the Players button injected", &WaitMenu, kBoundMs},
    PP_OPENPAGE,
    {"the helper's card to take a press", &PickHelper, kBoundMs},
    {"the block on the helper's row", &BlockShown, kBoundMs},
    PPR_JUDGE("kick-"),
    PPR_JUDGE("print+"),
    PPR_PRESS("kick"),
    PPR_PRESSED("kick+"),
    PPR_SAY(kKickGiven),
    PPR_WAIT(kKickTold),
    PPR_PRESS("bring"),
    PPR_PRESSED("bring+"),
    PPR_SAY(kBringGiven),
    PPR_WAIT(kBringTold),
    PPR_PRESS("cremate"),
    PPR_PRESSED("cremate+"),
    PPR_SAY(kCremateGiven),
    PPR_WAIT(kCremateTold),
    PPR_WAIT(kBroughtOk),
    PPR_WAIT(kBurned),
    PPR_WAIT(kKicked),
    PPR_PRESS("print"),
    PPR_PRESSED("print-"),
    PPR_SAY(kPrintTaken),
    PPR_WAIT(kPrintTold),
    {"the group's mute to be sent", &GroupMute, kBoundMs},
    PPR_JUDGE("mute+"),
    PPR_PRESS("mute"),
    PPR_PRESSED("mute-"),
    PPR_PRESS("mute"),
    PPR_PRESSED("mute+"),
    {"the group's mute to be taken back", &GroupUnmute, kBoundMs},
    PPR_JUDGE("mute-"),
    {"the cheats row to take the first press", &PressCheats, kBoundMs},
    {"the answer of the first cheats press", &JudgeCheats, kBoundMs, "1"},
    {"the cheats row to take the second press", &PressCheats, kBoundMs},
    {"the answer of the second cheats press", &JudgeCheats, kBoundMs, "2"},
    {"the cheats row to take the third press", &PressCheats, kBoundMs},
    {"the answer of the third cheats press", &JudgeCheats, kBoundMs, "3"},
    {"Let them run the game to take a press", &PressRun, kBoundMs},
    {"nothing given by the first press", &JudgeArmed, kBoundMs},
    {"Let them run the game to take a second press", &PressRun, kBoundMs},
    {"the five rights and the Moderator mark", &JudgeRun, kBoundMs},
    {"the picture of the block", &Shot, kBoundMs},
    PPR_SAY(kRunGiven),
    PPR_WAIT(kRunTold),
    PPR_SAY(kLeave),
    PPR_WAIT(kReturned),
    {"the returned helper's card to take a press", &PickHelper, kBoundMs},
    {"the block on the returned helper's row", &BlockShown, kBoundMs},
    PPR_JUDGE("kick+"),
    PPR_JUDGE("bring+"),
    {"Take back what I gave to take a press", &PressClear, kBoundMs},
    {"the five rights off and the printer's no kept", &JudgeTakenBack, kBoundMs},
    PPR_SAY(kTakenBack),
    PPR_WAIT(kBackTold),
    PPR_SAY(kForge),
    PPR_WAIT(kForgeRefused),
    PPR_SAY(kGo),
    {"the helper's seat to empty", &HelperGone, kPeerBoundMs, nullptr, true},
    {"the Seen before tab to take a press", &PressSeenTab, kBoundMs},
    {"the helper's record to take a press", &PickRecord, kBoundMs},
    {"the block on the record", &BlockShown, kBoundMs},
    PPR_PRESS("kick"),
    PPR_JUDGE("kick+"),
    {"the picture of Seen before", &Shot, kBoundMs},
    {"the end", &Verdict, kBoundMs},
};

const Step kRightsAlone[] = {
    PP_PRE,
    PP_OPENPAGE,
    {"the fixture's record to be written", &Fixture, kBoundMs},
    {"the Seen before tab to take a press", &PressSeenTab, kBoundMs},
    {"the fixture's record to take a press", &PickRecord, kBoundMs},
    {"the block on the record", &BlockShown, kBoundMs},
    PPR_JUDGE("kick-"),
    PPR_PRESS("kick"),
    PPR_PRESSED("kick+"),
    {"the picture of Seen before", &Shot, kBoundMs},
    {"the end", &AloneVerdict, kBoundMs},
};

#undef PPR_SAY
#undef PPR_WAIT
#undef PPR_JUDGE
#undef PPR_PRESS
#undef PPR_PRESSED

}  // namespace

Script RightsScript(const std::string& arm, bool host) {
    if (arm == "rightsalone")
        return host ? Script{kRightsAlone, sizeof(kRightsAlone) / sizeof(kRightsAlone[0])} : Script{};
    if (arm != "rights" && arm != "rights_told_off" && arm != "rights_block_stale" && arm != "rightsaid") return {};
    if (host) return {kRightsHost, sizeof(kRightsHost) / sizeof(kRightsHost[0])};
    return RightsGuestScript(static_cast<int>(coop::players::Registry::Get().LocalPeerId()));
}

void RightsCleanup() {
    if (!g_wrote) return;
    g_wrote = false;
    TakeBack(g_helper);
    TakeBack(g_other);
    Command("mv group default permission unset multivoid.mute");
    if (g_helper == kFixtureId) coop::seen_players::DevSetRecord(kFixtureId, "");
}

}  // namespace coop::dev::pause_players_drill::detail
