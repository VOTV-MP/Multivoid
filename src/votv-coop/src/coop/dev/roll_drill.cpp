// coop/dev/roll_drill.cpp -- the roll drill's thread and the legs of each arm; see coop/dev/roll_drill.h.

#include "coop/dev/roll_drill.h"

#include "roll_drill_detail.h"
#include "drill_creature_stage.h"      // HostUp, GuestAlive, GuestReady
#include "picture_drill_detail.h"      // fixture::End

#include "coop/building/building_adopt.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/session.h"
#include "coop/props/prop_snapshot.h"
#include "coop/save/join_window_baseline.h"
#include "harness/autotest.h"          // IsClientRole
#include "harness/autotest/peer_signal.h"
#include "harness/session_runtime.h"

#include <algorithm>
#include <iterator>

namespace coop::dev::roll_drill {
namespace detail {
namespace {

namespace PS = harness::autotest::peer_signal;
namespace ST = coop::dev::drill_stage;

constexpr const char* kRejoin = "leave";  // the command after which the rig kills and rejoins the guest

struct Leg {
    const char* name;
    bool (*run)(std::string& facts);
};

const Leg kGreen[] = {{"here", &LegHere},         {"hand", &LegHand},       {"pic_rug", &LegPicRug},
                      {"pic_poster", &LegPicPoster}, {"twice", &LegTwice},     {"far", &LegFar},
                      {"taken", &LegTaken},       {"crate", &LegCrate},     {"edge", &LegEdge},
                      {"wall", &LegWall},         {"take_rug", &LegTakeRug}, {"take_poster", &LegTakePoster},
                      {"tool", &LegTool},         {"leave", &LegLeave},     {"join", &LegJoin}};
const Leg kForged[] = {{"away", &LegAway},         {"mid-air", &LegMidAir}, {"host-roll", &LegHostRoll},
                       {"again", &LegAgain},       {"rule-off", &LegRuleOff}, {"here-poster", &LegHerePoster},
                       {"nan", &LegNan},           {"tilted", &LegTilted},  {"junk", &LegJunk}};
const Leg kRecord[] = {{"record", &LegRecord}};
const Leg kCandle[] = {{"candle", &LegCandle},             {"candle_light", &LegCandleLight}, {"candle_leave", &LegCandleLeave},
                       {"candle_join", &LegCandleJoin},    {"candle_take", &LegCandleTake}};
const Leg kFaucet[] = {{"faucet_dry", &LegFaucetDry},     {"faucet", &LegFaucet},          {"faucet_tap", &LegFaucetTap},
                       {"faucet_leave", &LegFaucetLeave}, {"faucet_join", &LegFaucetJoin}, {"faucet_take", &LegFaucetTake}};

// One leg and its line. A leg that did not pass has said its verdict, and nothing after it runs.
bool Run(const Leg& leg) {
    TU::StepIs(leg.name);
    std::string facts;
    const bool passed = leg.run(facts) && !TU::Over();
    if (passed) {
        UE_LOGI("roll-act: leg %hs ok %hs", leg.name, facts.c_str());
        TU::StepPassed();
        return true;
    }
    if (!TU::Over()) TU::Invalid("the leg ended with no word");
    UE_LOGI("roll-act: leg %hs %hs", leg.name, TU::Said().c_str());
    return false;
}

void RunLegs(const Leg* legs, size_t count) {
    for (const std::string& name : TU::Split(coop::config::ResolveString(::coop::config_registry::rows::roll_drill_legs)))
        if (std::none_of(legs, legs + count, [&](const Leg& leg) { return name == leg.name; }))
            return TU::Invalid("roll_drill_legs names '%hs', which is no leg of this arm", name.c_str());
    for (size_t i = 0; i < count; ++i)
        if (Wanted(legs[i].name) && !Run(legs[i])) return;
}

bool SayReady() {
    return coop::building_adopt::ReplaySettled() && ST::GuestReady();
}

void SayLife1() { UE_LOGI("roll-act: client life 1 done"); }

}  // namespace

bool GuestJoined() {
    return harness::session_runtime::Session().IsSlotWorldReady(1) && coop::prop_snapshot::IsBracketClosed(1) &&
           !coop::join_window_baseline::IsLateWindowOpen(1);
}

void RunHost(const std::string& arm) {
    if (!PS::Begin(TU::Tag())) return;
    TU::StepIs("start");
    if (!ST::HostUp() || !ST::GuestAlive()) return;
    if (!TU::Poll("the guest's join closed", 600, [] { return GuestJoined(); })) {
        TU::Invalid("the guest's join never closed");
        return;
    }
    bool watched = false;
    TU::OnGT([&] { watched = coop::prop_drop_intent::SubscribeBirthAccepted(&OnBirth); });
    if (!watched) {
        TU::Invalid("no watch on the drops the host takes");
        return;
    }
    const Leg start{"start", &LegStart};
    // A held leg arms the hold itself: every other leg presses with it off.
    if (!Run(start) || !Hold(false)) return;
    if (arm == "green") RunLegs(kGreen, std::size(kGreen));
    else if (arm == "forged") RunLegs(kForged, std::size(kForged));
    else if (arm == "candle") RunLegs(kCandle, std::size(kCandle));
    else if (arm == "faucet") RunLegs(kFaucet, std::size(kFaucet));
    else RunLegs(kRecord, std::size(kRecord));
    if (!TU::Over()) TU::PassAll();
    if (H().pictures) TU::OnGT([] { coop::dev::picture_drill::detail::fixture::End(); });
}

}  // namespace detail

DWORD WINAPI Thread(LPVOID) {
    const std::string arm = coop::config::ResolveEnum(::coop::config_registry::rows::roll_drill);
    if (arm == "off") return 0;
    drill_turns::Open(detail::kTag, "rolld");
    if (harness::autotest::IsClientRole())
        drill_turns::RunGuest(&detail::SayReady, detail::kRejoin, &detail::SayLife1, &detail::GuestRun);
    else
        detail::RunHost(arm);
    return 0;
}

}  // namespace coop::dev::roll_drill
