// coop/dev/item_contents_drill_carried.cpp -- the item-contents drill's carried arm: a big can the client carries by the grab (no
// hand holds it) is the host's own prop, so the host's copy is the count. The client pours it, and the host's copy must fall by what
// the tank took; the client then forges its copy up and sends the record the release would send, and the host's copy must stay where
// it stands (the content field is the host's in every record). See coop/dev/item_contents_drill.h.
//
// The record is sent by the lane's own publish (prop_save_data::Publish), as a release sends it, so the arm needs no release verb.

#include "item_contents_drill_detail.h"

#include "harness/autotest/meet.h"
#include "harness/session_runtime.h"

#include "coop/dev/director/aimed_grab.h"
#include "coop/interactables/generator_sync.h"
#include "coop/player/hand_item.h"
#include "coop/player/players_registry.h"
#include "coop/props/prop_key_index.h"
#include "coop/props/prop_save_data.h"

#include "ue_wrap/actors/gas_can.h"
#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/log.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <thread>

namespace coop::dev::item_contents_drill::detail {
namespace {

namespace PS = harness::autotest::peer_signal;
namespace RV = coop::rig_verdict;
namespace IC = coop::item_contents;
namespace GS = coop::generator_sync;
namespace DR = coop::director;
namespace GC = ue_wrap::gas_can;

constexpr float kGrabReachCm = 110.f;   // inside the use key's horizontal reach of about 113 cm
constexpr int kGrabTries = 3;
constexpr float kForgedBigCan = 10000.f;

// The director walks beside the can and the game's grab takes it, ticked until it answers; false with the cause in `why`.
bool GrabCan(const Fixture& f, std::string& why) {
    if (!harness::autotest::meet::WalkToPoint(kTag, f.canAt, kGrabReachCm, "the big can")) {
        why = "the director could not walk to the big can";
        return false;
    }
    why = "no try ran";
    for (int attempt = 0; attempt < kGrabTries; ++attempt) {
        std::shared_ptr<DR::AimedGrab> grab;
        OnGT([&] {
            void* me = coop::players::Registry::Get().Local();
            void* p = coop::prop_key_index::Find(f.canKey);
            if (me && p) grab = std::make_shared<DR::AimedGrab>(me, p);
        });
        DR::GrabState st = DR::GrabState::Failed;
        for (int i = 0; grab && i < 1200; ++i) {
            OnGT([&] { st = grab->Tick(); });
            if (st != DR::GrabState::Working) break;
            std::this_thread::sleep_for(std::chrono::milliseconds(16));
        }
        if (st == DR::GrabState::Grabbed) return true;
        why = grab ? grab->Why() : "no can or player";
        UE_LOGI("item-contents: CLIENT grab try %d of the big can failed (%s)", attempt + 1, why.c_str());
    }
    why = "the grab took no big can in " + std::to_string(kGrabTries) + " tries (" + why + ")";
    return false;
}

float GainedOf(const std::string& text) {
    const size_t at = text.find("gained=");
    return at == std::string::npos ? -1.f : std::strtof(text.c_str() + at + 7, nullptr);
}

IC::dev::Counts CountsNow() {
    IC::dev::Counts c;
    OnGT([&] { c = IC::dev::CountsNow(); });
    return c;
}

GS::DrillView ViewNow() {
    GS::DrillView v;
    OnGT([&] { v = GS::ReadForDrill(); });
    return v;
}

}  // namespace

void HostCarried() {
    Fixture f;
    if (!HostFixture(f, kBigCanClass, nullptr)) return;
    std::string t;
    if (!Next("cr_grabbed", t, 600)) return;
    if (t != "ok") {
        End(RV::Outcome::Invalid, "carried: %s", t.c_str());
        return;
    }
    // The event: the host's hand state says the client carries a gas can, and the host's copy of it is the count.
    float content = -1.f;
    if (!Until("the host sees the client carry the can", kEventSec, [&] {
            bool carrying = false;
            OnGT([&] { carrying = coop::hand_item::CarriedGasCanContent(kClientSlot, content); });
            return carrying;
        }))
        return;
    const float before = GeneratorFuel(f.genKey);
    const GS::DrillView v0 = ViewNow();
    PS::Mark("cr_go");
    if (!Next("cr_poured", t)) return;
    const float gained = GainedOf(t);
    if (!(gained > 1.f)) {
        End(RV::Outcome::Invalid, "carried: the client's copy gained %.2f from the carried can: nothing for the host to judge",
            static_cast<double>(gained));
        return;
    }
    if (!Until("the host's judge of the pour", kEventSec, [&] {
            const GS::DrillView v = ViewNow();
            return v.pours > v0.pours || v.refused > v0.refused;
        }))
        return;
    const float after = GeneratorFuel(f.genKey);
    float copy = -1.f;
    if (!AmountOf(f.canKey, copy)) {
        End(RV::Outcome::Invalid, "carried: the host's copy of the carried can does not read");
        return;
    }
    const float taken = after - before;
    char leg1[240];
    std::snprintf(leg1, sizeof(leg1), "the client poured the carried can (it held %.2f, its copy gained %.2f): the host's generator %.2f -> %.2f, the host's copy %.2f -> %.2f",
                  static_cast<double>(content), static_cast<double>(gained), static_cast<double>(before), static_cast<double>(after),
                  static_cast<double>(content), static_cast<double>(copy));
    const bool fell = taken > 1.f && std::fabs((content - copy) - taken) <= kTol;
    UE_LOGI("item-contents: ARM carried pour %s -- %s", fell ? "PASS" : "FAIL", leg1);
    if (!fell) {
        End(RV::Outcome::Fail, "carried: the host's copy of the carried can did not fall by what the tank took: %s", leg1);
        return;
    }

    // The release's record, forged: its content is the host's (a field claim, item_contents_seams), so the copy must stay. The lane parks a
    // record of a can a player carries until it is let go, so the record does not land in the bound and the arm has no red of its own:
    // the field keep's red (field_keep_off) is the cremator fuel drill's cangate arm.
    const IC::dev::Counts c0 = CountsNow();
    WatchLand(f.canKey);
    PS::Mark("cr_forge");
    if (!Next("cr_sent", t)) {
        UnwatchLand();
        return;
    }
    float landAmount = -1.f;
    // The gate's own answer decides: a record it lets through is parked while the client still carries the can (the lane holds a
    // record of a prop in a player's hands), so it never lands in the bound; its allowing is the verdict, a refusal is the rule.
    if (!Until("the carried can's record decided", kEventSec, [&] {
            const IC::dev::Counts c = CountsNow();
            return c.gateRefused > c0.gateRefused || c.gateAllowed > c0.gateAllowed || LandSeen(landAmount);
        })) {
        UnwatchLand();
        return;
    }
    const bool refused = CountsNow().gateRefused > c0.gateRefused;
    const bool landed = LandSeen(landAmount);
    UnwatchLand();
    float copy2 = -1.f;
    AmountOf(f.canKey, copy2);
    char leg2[240];
    std::snprintf(leg2, sizeof(leg2), "the client forged its carried can to %.0f and sent its record: the gate %s it; the host's copy reads %.2f (it read %.2f)%s",
                  static_cast<double>(kForgedBigCan), refused ? "refused" : "let through", static_cast<double>(copy2),
                  static_cast<double>(copy), landed ? ", the record landed on it" : "");
    const bool kept = copy2 >= 0.f && copy2 <= copy + kTol && (!landed || landAmount <= copy + kTol);
    UE_LOGI("item-contents: ARM carried record %s -- %s", kept ? "PASS" : "FAIL", leg2);
    if (!kept) {
        End(RV::Outcome::Fail, "carried: a forged record of a carried can reached the host's copy: %s", leg2);
        return;
    }
    End(RV::Outcome::Pass, "the carried can's copy fell by the pour and a forged record of it left the host's copy where it stood: %s", leg2);
    UE_LOGI("item-contents: DONE on host");
}

void ClientCarried() {
    Fixture f;
    if (!ClientFixture(f, kBigCanClass)) return;
    std::string why;
    const bool grabbed = GrabCan(f, why);
    PS::Mark("cr_grabbed", grabbed ? std::string("ok") : "the client's grab: " + why);
    if (!grabbed) return;
    std::string t;
    if (!Next("cr_go", t)) return;
    const float gained = Pour(f.genKey, true);
    UE_LOGI("item-contents: CLIENT poured the carried can: the copy gained %.2f", static_cast<double>(gained));
    PS::Mark("cr_poured", "gained=" + std::to_string(gained));
    if (!Next("cr_forge", t)) return;
    bool sent = false;
    OnGT([&] {
        void* me = coop::players::Registry::Get().Local();
        void* can = me ? DR::Grabbing(me) : nullptr;
        const std::wstring key = can ? ue_wrap::prop::GetKeyString(can) : std::wstring();
        sent = can && !key.empty() && GC::WriteAmount(can, kForgedBigCan) &&
               coop::prop_save_data::Publish(&harness::session_runtime::Session(), can, key);
    });
    if (!sent) {
        End(RV::Outcome::Invalid, "the client could not forge its carried can and send its record");
        return;
    }
    UE_LOGI("item-contents: CLIENT forged the carried can to %.0f and sent its record", static_cast<double>(kForgedBigCan));
    PS::Mark("cr_sent");
    UE_LOGI("item-contents: DONE on client");
}

}  // namespace coop::dev::item_contents_drill::detail
