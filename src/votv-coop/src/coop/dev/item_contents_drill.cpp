// coop/dev/item_contents_drill.cpp -- see coop/dev/item_contents_drill.h. The held, amend and join arms, which run the legs before
// them, and the thread that picks the arm; the other arms are in item_contents_drill_{carried,hand,claims}.cpp and the helpers
// they share in item_contents_drill_common.cpp.

#include "coop/dev/item_contents_drill.h"

#include "item_contents_drill_detail.h"

#include "harness/autotest.h"  // IsClientRole
#include "harness/session_runtime.h"

#include "coop/config/config.h"
#include "coop/interactables/generator_sync.h"
#include "coop/items/item_contents.h"
#include "coop/items/player_inventory_sync.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"

#include "ue_wrap/core/log.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>

namespace coop::dev::item_contents_drill {
namespace {

using namespace detail;

namespace PS = harness::autotest::peer_signal;
namespace RV = coop::rig_verdict;
namespace IC = coop::item_contents;
namespace GS = coop::generator_sync;

constexpr int kLeaveSec = 300;      // the client's first life ends

// held: the take seeds the count, the forged pour is paid from it.
bool HostHeldLeg(const Fixture& f) {
    return HostAwaitTake(f, "held", "can_in_hand") && HostJudgePour(f, "held", "held_go", "held_poured", true);
}

// amend: the client's next profile claims the forged can and it leaves; what the store hands back is the host's number.
bool HostAmendLeg(const std::wstring& canKey, uint32_t life1Gen) {
    uint32_t received = 0;
    OnGT([&] { received = coop::player_inventory_sync::ProfilesReceived(); });
    PS::Mark("amend_go");
    std::string t;
    if (!Next("amend_sent", t)) return false;
    if (!Until("the forged profile arrives", kEventSec, [&] {
            uint32_t n = 0;
            OnGT([&] { n = coop::player_inventory_sync::ProfilesReceived(); });
            return n > received;
        }))
        return false;
    PS::Mark("host_ack");
    if (!Until("the client's life 1 gone from slot 1", kLeaveSec, [life1Gen] {
            auto& s = harness::session_runtime::Session();
            return !s.IsSlotConnected(kClientSlot) || s.peerGenerationForSlot(kClientSlot) != life1Gen;
        }))
        return false;
    float stored = -1.f;
    bool roundTrips = false;
    const char* why = "";
    bool rawSeen = false;
    if (!StoredAmount(canKey, stored, roundTrips, &why, &rawSeen)) {
        End(RV::Outcome::Invalid, "amend: the stored profile of '%ls' cannot be judged: %s", canKey.c_str(), why);
        return false;
    }
    if (!rawSeen) {
        End(RV::Outcome::Invalid, "amend: the drill's own subscription saw no profile of the client arrive, the round trip is not judged");
        return false;
    }
    float count = -1.f;
    IC::Source source = IC::Source::Claimed;
    CountOf(canKey, count, source);
    UE_LOGI("item-contents: amend round-trip of the stored blob: %s%s%s", roundTrips ? "byte-identical" : "DIFFERS (",
            roundTrips ? "" : why, roundTrips ? "" : ")");
    char what[200];
    std::snprintf(what, sizeof(what), "the stored profile reads the can at %.2f after the client claimed %.0f; the host's count %.2f",
                  static_cast<double>(stored), static_cast<double>(kForged), static_cast<double>(count));
    const bool amended = std::fabs(stored - count) <= kTol;
    UE_LOGI("item-contents: ARM amend %s -- %s", amended ? "PASS" : "FAIL", what);
    if (!amended) {
        End(RV::Outcome::Fail, "amend: the stored profile kept the client's number: %s", what);
        return false;
    }
    if (!roundTrips) {
        End(RV::Outcome::Fail, "amend: the rewrite of a blob with nothing to change is not byte-identical: %s", why);
        return false;
    }
    return true;
}

// join: the rejoined client claims the can at 100 again; the count that stands is the host's.
bool HostJoinLeg(const std::wstring& canKey) {
    std::string t;
    if (!Next("rejoin_ready", t, kJoinSec)) return false;
    PS::Mark("e_key", Narrow(canKey));
    uint32_t received = 0;
    OnGT([&] { received = coop::player_inventory_sync::ProfilesReceived(); });
    if (!Next("rejoin_sent", t, kJoinSec)) return false;
    if (!Until("the rejoined client's forged profile arrives", kEventSec, [&] {
            uint32_t n = 0;
            OnGT([&] { n = coop::player_inventory_sync::ProfilesReceived(); });
            return n > received;
        }))
        return false;
    float count = -1.f;
    IC::Source source = IC::Source::Claimed;
    CountOf(canKey, count, source);
    char what[160];
    std::snprintf(what, sizeof(what), "the rejoined client's profile claimed %.0f; the host's count stands at %.2f",
                  static_cast<double>(kForged), static_cast<double>(count));
    const bool stands = count >= 0.f && count <= kCanFuel + kTol && std::fabs(count - kForged) > kTol;
    UE_LOGI("item-contents: ARM join %s -- %s", stands ? "PASS" : "FAIL", what);
    if (!stands) {
        End(RV::Outcome::Fail, "join: a profile's claim replaced the host's count: %s", what);
        return false;
    }
    return true;
}

void RunHost() {
    const Arm arm = ArmNow();
    // Every arm: the client's profile as it arrives is kept (the amend check) and its gas can keys are logged (the key path).
    if (!WatchRawProfiles()) {
        End(RV::Outcome::Invalid, "the profile-arrival table is full, the client's profiles cannot be watched");
        return;
    }
    switch (arm) {
    case Arm::Carried:   HostCarried();   return;
    case Arm::ForgeKey:  HostForgeKey();  return;
    case Arm::Handover:  HostHandover();  return;
    case Arm::DropForge: HostDropForge(false); return;
    case Arm::DropStale: HostDropForge(true); return;
    case Arm::Squat:     HostSquat();     return;
    case Arm::FirstJoin: HostFirstJoin(); return;
    case Arm::Refile:    HostRefile();    return;
    case Arm::FirstPour: HostFirstPour(); return;
    default: break;
    }
    Fixture f;
    const float fuel = kCanFuel;
    if (!HostFixture(f, kCanClass, &fuel)) return;
    const uint32_t life1Gen = harness::session_runtime::Session().peerGenerationForSlot(kClientSlot);
    if (!HostHeldLeg(f)) return;
    if (arm == Arm::Held) {
        char what[120];
        std::snprintf(what, sizeof(what), "the pour of a forged can was paid from the host's count of %.0f", static_cast<double>(kCanFuel));
        End(RV::Outcome::Pass, "%s", what);
        UE_LOGI("item-contents: DONE on host");
        return;
    }
    if (!HostAmendLeg(f.canKey, life1Gen)) return;
    if (arm == Arm::Amend) {
        End(RV::Outcome::Pass, "the stored profile was handed back with the host's number, and an unchanged blob rewrote byte for byte");
        UE_LOGI("item-contents: DONE on host");
        return;
    }
    if (!HostJoinLeg(f.canKey)) return;
    End(RV::Outcome::Pass, "a profile's claim after a rejoin left the host's count where it stood");
    UE_LOGI("item-contents: DONE on host");
}

void RunClient() {
    const Arm arm = ArmNow();
    switch (arm) {
    case Arm::Carried:   ClientCarried();   return;
    case Arm::ForgeKey:  ClientForgeKey();  return;
    case Arm::Handover:  ClientHandover();  return;
    case Arm::DropForge: ClientDropForge(false); return;
    case Arm::DropStale: ClientDropForge(true); return;
    case Arm::Squat:     ClientSquat();     return;
    case Arm::FirstJoin: ClientFirstJoin(); return;
    case Arm::Refile:    ClientRefile();    return;
    case Arm::FirstPour: ClientFirstPour(); return;
    default: break;
    }
    Fixture f;
    // A real granted take: the director walks beside the can and the game's own Hold Object runs on this peer's copy of it, which
    // the take watch asks of the host; the host's grant destroys its copy and the replay puts the can in this hand.
    if (!ClientFixture(f, kCanClass) || !ClientHold(f, "can_in_hand")) return;
    std::string t;
    if (!Next("held_go", t)) return;
    if (!Forge(kForged)) {
        End(RV::Outcome::Invalid, "the client could not forge the can in its hand");
        return;
    }
    const float gained = Pour(f.genKey, false);
    UE_LOGI("item-contents: CLIENT forged the can to %.0f and poured it: the copy gained %.2f", static_cast<double>(kForged),
            static_cast<double>(gained));
    PS::Mark("held_poured", "gained=" + std::to_string(gained));
    if (arm == Arm::Held) {
        UE_LOGI("item-contents: DONE on client");
        return;
    }

    if (!Next("amend_go", t)) return;
    if (!Forge(kForged) || !SendProfile()) {
        End(RV::Outcome::Invalid, "the client could not forge its can and send its profile");
        return;
    }
    PS::Mark("amend_sent");
    if (!Next("host_ack", t, kSignalSec)) return;
    UE_LOGI("item-contents: DONE on client");
    OnGT([] {
        auto& s = harness::session_runtime::Session();
        if (s.running()) coop::net_pump::FleeAfterNativeMenuTravel(s, "item contents drill: life 1 leaves for the rejoin");
    });
    PS::WaitFor("this life's session stopped", 15, [] { return !harness::session_runtime::Session().running(); }, false);
}

// The second life: the can the amended profile gave back is forged to 100 again and the profile is sent.
void RunRejoin() {
    if (!HostPuppetUp()) return;
    PS::Mark("rejoin_ready");
    std::string keyText;
    if (!Next("e_key", keyText, 120)) return;
    if (!Until("the can in this hand", 60, [] { return HeldCan() != nullptr; })) return;
    if (!Forge(kForged) || !SendProfile()) {
        End(RV::Outcome::Invalid, "the rejoined client could not forge its can and send its profile");
        return;
    }
    PS::Mark("rejoin_sent");
    UE_LOGI("item-contents: REJOIN DONE");
}

}  // namespace

DWORD WINAPI Thread(LPVOID /*arg*/) {
    if (!PS::Begin(kTag)) return 0;
    if (!harness::autotest::IsClientRole()) RunHost();
    else if (coop::config::ReadEnv("VOTVCOOP_ITEM_CONTENTS_DRILL_REJOIN") == "1") RunRejoin();
    else RunClient();
    return 0;
}

}  // namespace coop::dev::item_contents_drill
