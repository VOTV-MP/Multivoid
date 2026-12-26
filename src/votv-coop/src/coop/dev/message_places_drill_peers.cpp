// coop/dev/message_places_drill_peers.cpp -- the clients' halves of the message places drill: A, who stays, and B, whom
// the rig takes out and starts again. See coop/dev/message_places_drill.h.

#include "message_places_drill_detail.h"  // co-located private header

#include "coop/cheats/cheat_request.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_chat.h"
#include "coop/net/protocol.h"
#include "coop/save/save_notice.h"
#include "ue_wrap/core/log.h"

#include <cstdint>

namespace coop::dev::message_places_drill::detail {
namespace {

namespace CR = ::coop::config_registry;
namespace DC = coop::dev::drill_chat;
namespace HF = coop::hint_feed;
namespace RV = coop::rig_verdict;

constexpr int kCheatOff = 10, kCheatOn = 11;   // B's two points cheats: with the host's rule off, then on

bool         g_secondLife = false;   // B: the life the rig restarted
HF::KindTally g_join, g_cheat;       // A: the tallies a step is judged against
uint64_t     g_ruleBase = 0;         // A: rule lines before the first cheat

// Whether `t` is `base` with exactly these more of each.
bool Is(const HF::KindTally& t, const HF::KindTally& base, uint64_t popup, uint64_t chat, uint64_t hidden,
        uint64_t silenced) {
    return t.popup == base.popup + popup && t.chat == base.chat + chat && t.hidden == base.hidden + hidden &&
           t.silenced == base.silenced + silenced;
}

// The host's saved line and then its failed one, handed to the client's receiver as the host's word.
void RestLines() {
    coop::net::WorldSavedPayload p{};
    const HF::KindTally rest = Tally(HF::Kind::HostRest);
    p.outcome = static_cast<uint8_t>(coop::net::WorldSaveOutcome::Saved);
    coop::save_notice::OnWorldSaved(p);
    const HF::KindTally after = Tally(HF::Kind::HostRest);
    if (!Is(after, rest, 0, 0, 1, 0)) {
        End(RV::Outcome::Fail, "a saved line with the host rest lines off was not held once as hidden (%s)",
            Counts(after).c_str());
        return;
    }
    const uint64_t notices = Tally(HF::Kind::Notice).popup;
    p.outcome = static_cast<uint8_t>(coop::net::WorldSaveOutcome::EventRunning);
    coop::save_notice::OnWorldSaved(p);
    if (Tally(HF::Kind::Notice).popup != notices + 1) {
        End(RV::Outcome::Fail, "a failed save was not a popup with the host rest lines off (notices %s)",
            Counts(Tally(HF::Kind::Notice)).c_str());
        return;
    }
    coop::config::ResetValue(CR::rows::ui_messages_host_rest);
    g_held.rest = false;
    g_ruleBase = Said(Tally(HF::Kind::RuleChange));
    g_cheat = Tally(HF::Kind::PlayerCheat);
    DC::Say(kA4);
    Go(Step::ARuleOn);
}

// A client's join and cheat lines as popups, so a line that was shown is told from one that went to the chat. True when set.
bool PutPopups() {
    return Pinned(coop::config::SetValue(CR::rows::ui_messages_joins, "popup"), g_held.popups) &&
           Pinned(coop::config::SetValue(CR::rows::ui_messages_cheats, "popup"), g_held.popups);
}

}  // namespace

void ATick() {
    switch (Current()) {
    case Step::Start:
        if (!PutPopups()) return;
        Go(Step::AJoin);
        return;
    case Step::AJoin: {   // B's boot is the host's to bound
        const HF::KindTally j = Tally(HF::Kind::Join);
        if (j.popup + j.chat + j.hidden != 0) {
            End(RV::Outcome::Fail, "B's join line was not silenced at A by the host's rule (%s)", Counts(j).c_str());
        } else if (j.silenced) {
            DC::Say(kA1);
            Go(Step::APopup);
        }
        return;
    }
    case Step::APopup:
        if (HF::PlaceNow(HF::Kind::Join) != HF::Place::Popup) {
            Bound();
            return;
        }
        g_join = Tally(HF::Kind::Join);
        DC::Say(kA2);
        Go(Step::ARejoin);
        return;
    case Step::ARejoin: {
        const HF::KindTally j = Tally(HF::Kind::Join);
        if (Said(j) == Said(g_join)) return;   // B's second boot is the host's to bound
        if (!Is(j, g_join, 1, 0, 0, 0)) {
            End(RV::Outcome::Fail, "B's rejoin line was not one popup at A with the rule on (%s)", Counts(j).c_str());
            return;
        }
        DC::Say(kA3);
        Go(Step::ARest);
        return;
    }
    case Step::ARest:
        if (!DC::SeenHas(kGoRest)) return;
        if (HF::PlaceNow(HF::Kind::Notice) != HF::Place::Popup ||
            HF::PlaceNow(HF::Kind::PlayerCheat) != HF::Place::Popup) {
            End(RV::Outcome::Invalid, "A's answers or cheats row is not popup");
            return;
        }
        if (Pinned(coop::config::SetValue(CR::rows::ui_messages_host_rest, "off"), g_held.rest)) Go(Step::AHidden);
        return;
    case Step::AHidden:
        if (HF::PlaceNow(HF::Kind::HostRest) == HF::Place::Hidden) RestLines();
        else Bound();
        return;
    case Step::ARuleOn: {
        if (Said(Tally(HF::Kind::RuleChange)) < g_ruleBase + 1) {
            Bound();
            return;
        }
        const HF::KindTally c = Tally(HF::Kind::PlayerCheat);
        if (Said(c) != Said(g_cheat)) {
            End(RV::Outcome::Fail, "a cheat was told to a player while the host's rule is off (%s)", Counts(c).c_str());
            return;
        }
        DC::Say(kA5);
        Go(Step::ARuleOff);
        return;
    }
    case Step::ARuleOff: {
        if (Said(Tally(HF::Kind::RuleChange)) < g_ruleBase + 2) {
            Bound();
            return;
        }
        const HF::KindTally c = Tally(HF::Kind::PlayerCheat);
        if (!Is(c, g_cheat, 1, 0, 0, 0)) {
            End(RV::Outcome::Fail, "the cheat made with the host's rule on was not one popup at A (%s)",
                Counts(c).c_str());
            return;
        }
        DC::Say(kA6);
        HalfDone();
        return;
    }
    default:
        return;
    }
}

namespace {

void BJoinLine() {
    const HF::KindTally j = Tally(HF::Kind::Join);
    if (Said(j) == 0) return;   // the host bounds it
    if (!g_secondLife) {
        if (j.popup + j.chat + j.hidden != 0) {
            End(RV::Outcome::Fail, "the host's rule did not hold B's first join line (%s; the place now reads %s)",
                Counts(j).c_str(), HF::PlaceNow(HF::Kind::Join) == HF::Place::Silenced ? "silenced" : "not silenced");
            return;
        }
        DC::Say(kB1);
        HalfDone();   // the rig takes this life out
        return;
    }
    if (!Is(j, HF::KindTally{}, 1, 0, 0, 0)) {
        End(RV::Outcome::Fail, "B's second life did not get A's join line as one popup (%s)", Counts(j).c_str());
        return;
    }
    DC::Say(kB3);
    Go(Step::BCheat1);
}

}  // namespace

void BTick() {
    switch (Current()) {
    case Step::Start:
        g_secondLife = coop::config::ReadEnv("VOTVCOOP_MSGPLACE_REJOIN") == "1";
        if (!PutPopups()) return;
        Go(Step::BJoin);
        return;
    case Step::BJoin:
        BJoinLine();
        return;
    case Step::BCheat1:
        if (!DC::SeenHas(kGoCheat1)) return;
        coop::cheats::AddPoints(kCheatOff);
        Go(Step::BCheat2);
        return;
    case Step::BCheat2:
        if (!DC::SeenHas(kGoCheat2)) return;
        coop::cheats::AddPoints(kCheatOn);
        UE_LOGI("msgplace: B HALF DONE");
        HalfDone();
        return;
    default:
        return;
    }
}

}  // namespace coop::dev::message_places_drill::detail
