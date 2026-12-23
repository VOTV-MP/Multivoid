// coop/dev/pause_players_drill_cheats.cpp -- the Players page drill's arm of the cheats switch and I am stuck, which the host
// runs alone over synthetic rows with net.cheats off: nothing of the cheats stands on the page, I am stuck stands on the
// player's own row alone and moves him, and the host's own command turns cheats on with the page standing, at which the
// buttons come back. Its red leaves Restore vitals standing with cheats off. See coop/dev/pause_players_drill.h.

#include "pause_players_drill_detail.h"

#include "coop/cheats/self_teleport.h"
#include "coop/cheats/world_cheats.h"
#include "coop/commands/command_sync.h"
#include "coop/permissions/grants_core.h"
#include "coop/player/players_registry.h"
#include "coop/session/local_grants.h"
#include "l10n/l10n.h"
#include "ui/pause_players/pause_players_dev.h"
#include "ui/pause_players/pause_players_model.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"

#include <cmath>
#include <initializer_list>
#include <string>

namespace coop::dev::pause_players_drill::detail {
namespace {

namespace RV  = coop::rig_verdict;
namespace Dev = ui::pause_players::dev;
namespace M   = ui::pause_players::model;
namespace E   = ue_wrap::engine;
namespace G   = coop::permissions::grants;
namespace LG  = coop::session::local_grants;
namespace ST  = coop::cheats::self_teleport;
namespace WCh = coop::cheats::world_cheats;

// BandButton's numbers.
enum Band { kTp, kTphere, kRestore, kCremate, kKick, kBan, kStuck };
constexpr const char* kNames[] = {"Teleport to them", "Bring them here", "Restore vitals",  "Send to the crematorium",
                                  "Kick",             "Ban",             "I am stuck"};
constexpr const char* kMovedMsg = "You were moved to the nearest safe floor.";
// The details column's line about the buttons, with cheats on and off.
constexpr const char* kRightsMsgOn = "Teleport, Kick and Ban show by your permission. Ban and the crematorium ask to confirm.";
constexpr const char* kRightsMsgOff = "Kick and Ban show by your permission. Ban and the crematorium ask to confirm.";
constexpr int kShotFrames = 4;   // a picture is of what has been painted

bool          g_switched = false;   // this run turned net.cheats on, and turns it off at its end
ST::Landings  g_before{};
int           g_frames = 0;

// Whether each button of `shown` stands and each of `gone` does not; FAIL with the first that says otherwise.
bool Stand(const char* when, std::initializer_list<Band> shown, std::initializer_list<Band> gone) {
    for (const Band b : shown)
        if (!Dev::BandShown(b)) {
            FinishF(RV::Outcome::Fail, "%s: %s is not shown", when, kNames[b]);
            return false;
        }
    for (const Band b : gone)
        if (Dev::BandShown(b)) {
            FinishF(RV::Outcome::Fail, "%s: %s is shown", when, kNames[b]);
            return false;
        }
    return true;
}

// The divider and the two buttons for everyone.
bool Everyone(const char* when, bool shown) {
    if (Dev::EveryoneRowShown() == shown && Dev::EveryoneDividerShown() == shown) return true;
    FinishF(RV::Outcome::Fail, "%s: the buttons for everyone are %s and their divider is %s", when,
            Dev::EveryoneRowShown() ? "shown" : "gone", Dev::EveryoneDividerShown() ? "shown" : "gone");
    return false;
}

Res PreviewOff() {
    if (WCh::On()) {
        Invalid("cheats are on at the start: the arm runs with --config net.cheats=0");
        return Res::Wait;
    }
    if (M::PickedNo() != 0) {
        Invalid("a row is picked before any press");
        return Res::Wait;
    }
    const char* const when = "cheats off, nothing picked";
    if (!Stand(when, {kTphere, kCremate, kKick, kBan}, {kTp, kRestore, kStuck}) || !Everyone(when, false)) return Res::Wait;
    return Res::Done;
}

// The card at `rank`, pressed: the own row's (the host's, the first) or a synthetic one's.
Res PickRank(int rank, bool own) {
    const M::Entry* const e = M::At(rank);
    if (!e || (own ? !e->isLocal : !e->synthetic)) {
        Invalid("the model's rows are not the host's own first and the synthetic rows after it");
        return Res::Wait;
    }
    if (Press(Dev::CardButton(rank), "a card") == Res::Wait) return Res::Wait;
    g_picked = M::PickedNo();
    if (g_picked != e->playerNo) {
        Fail("a press on a card picked another player");
        return Res::Wait;
    }
    return Res::Done;
}

Res PickOwn() { return PickRank(0, true); }
// A synthetic row, which is always in the world: a real guest still joining is offered none of the host's buttons.
Res PickOther() {
    int rank = 1;
    while (M::At(rank) && !M::At(rank)->synthetic) ++rank;
    return PickRank(rank, false);
}

Res OwnOff() {
    const char* const when = "cheats off, the own row picked";
    if (!Stand(when, {kStuck}, {kTp, kTphere, kRestore, kCremate, kKick, kBan}) || !Everyone(when, false)) return Res::Wait;
    g_before = ST::Outcomes();
    return Res::Done;
}

Res PressStuck() { return Press(Dev::BandButton(kStuck), "the I am stuck button"); }

// The move is done at the press, so the press's end decides it.
Res StuckJudge() {
    const ST::Landings o = ST::Outcomes();
    if (o.refused != g_before.refused) {
        Invalid("I am stuck found no floor here, or the game's teleport failed");
        return Res::Wait;
    }
    if (o.landed == g_before.landed) {
        Fail("I am stuck was pressed and nobody was moved");
        return Res::Wait;
    }
    void* const local = coop::players::Registry::Get().Local();
    const float half = local ? E::GetActorCharacterHalfHeight(local) : 0.f;
    ue_wrap::FVector at{};
    if (!local || !(half > 0.f) || !E::TryGetActorLocation(local, at)) {
        Invalid("this player's place or capsule does not read");
        return Res::Wait;
    }
    const float dx = at.X - o.target.X, dy = at.Y - o.target.Y, dz = at.Z - o.target.Z;
    const float off = std::sqrt(dx * dx + dy * dy + dz * dz);
    if (off > half) {
        FinishF(RV::Outcome::Fail, "after I am stuck the body stands %.0f cm from the landing point", off);
        return Res::Wait;
    }
    if (Dev::ReplyLine() != Wide(l10n::T(kMovedMsg))) {
        Fail("the line under the buttons does not say the player was moved");
        return Res::Wait;
    }
    return Res::Done;
}

Res Picture() {
    if (++g_frames < kShotFrames) return Res::Wait;
    g_frames = 0;
    ShotNow(Arg() && std::string(Arg()) == "off" ? L"pause-players-cheats-off.png" : L"pause-players-cheats-on.png");
    return Res::Done;
}

// Whether the details column's text holds the line of `msgid`.
bool Says(const char* msgid) { return Dev::DescLine().find(Wide(l10n::T(msgid))) != std::wstring::npos; }

Res OtherOff() {
    const char* const when = "cheats off, another player's row picked";
    if (!Stand(when, {kTphere, kCremate, kKick, kBan}, {kTp, kRestore, kStuck}) || !Everyone(when, false)) return Res::Wait;
    // The line with Teleport holds the other one inside it in English, so both are asked.
    if (!Says(kRightsMsgOff) || Says(kRightsMsgOn)) {
        Fail("cheats off: the details line is not the one that leaves Teleport out");
        return Res::Wait;
    }
    return Res::Done;
}

// The host's own command, as the player types it. The page is left standing and untouched.
Res TurnOn() {
    g_switched = true;
    coop::command_sync::Submit("set net.cheats yes");
    return Res::Done;
}

// The bits are written after the switch is seen, and the page's observer runs inside that write.
Res OnJudge() {
    if (!WCh::On() || !LG::Has(G::Projected::Tp)) return Res::Wait;
    const char* const when = "cheats turned on under the standing page";
    if (!Stand(when, {kTp, kTphere, kRestore, kCremate, kKick, kBan}, {kStuck}) || !Everyone(when, true)) return Res::Wait;
    if (!Says(kRightsMsgOn)) {
        Fail("cheats on: the details line does not name Teleport");
        return Res::Wait;
    }
    return Res::Done;
}

Res Verdict() {
    Finish(RV::Outcome::Pass,
           "with cheats off nothing of them stood, I am stuck stood on the own row alone, moved the player and said so, and "
           "turning cheats on brought the buttons back on the standing page");
    return Res::Wait;
}

const Step kCheats[] = {PP_PRE, PP_OPENPAGE,
    {"the page with nothing picked", &PreviewOff, kBoundMs}, {"the own card to take a press", &PickOwn, kBoundMs},
    {"the own row's buttons", &OwnOff, kBoundMs}, {"I am stuck to take a press", &PressStuck, kBoundMs},
    {"the move and the line that says it", &StuckJudge, kBoundMs}, {"the picture with cheats off", &Picture, kBoundMs, "off"},
    {"another card to take a press", &PickOther, kBoundMs}, {"another row's buttons", &OtherOff, kBoundMs},
    {"the host's command", &TurnOn, kBoundMs}, {"the switch and the host's own grants", &OnJudge, kBoundMs},
    {"the picture with cheats on", &Picture, kBoundMs, "on"}, {"the verdict", &Verdict, kBoundMs}};

}  // namespace

Script CheatsScript() { return {kCheats, sizeof(kCheats) / sizeof(kCheats[0])}; }

void CheatsCleanup() {
    if (!g_switched) return;
    g_switched = false;
    coop::command_sync::Submit("set net.cheats no");
}

}  // namespace coop::dev::pause_players_drill::detail
