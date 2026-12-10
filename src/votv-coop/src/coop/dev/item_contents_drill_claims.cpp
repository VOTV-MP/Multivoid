// coop/dev/item_contents_drill_claims.cpp -- the item-contents drill's arms on what a client's profile claims: squat (a profile
// naming the key of a prop that is live in the host's world seeds nothing, and the take of that prop then counts the host's copy)
// and firstjoin (a profile claiming a can past its class's maximum is counted at the maximum). See coop/dev/item_contents_drill.h.
//
// The claim is the client's own hold slot written by hand (no actor stands for it) and its profile sent at once: the host takes it
// as it takes any profile, which is the path under test.

#include "item_contents_drill_detail.h"

#include "ue_wrap/actors/inventory.h"
#include "ue_wrap/core/log.h"

#include <cmath>
#include <cstdio>
#include <string>

namespace coop::dev::item_contents_drill::detail {
namespace {

namespace PS = harness::autotest::peer_signal;
namespace RV = coop::rig_verdict;
namespace IC = coop::item_contents;

constexpr const wchar_t* kClaimedKey = L"drillfirstjoincan";   // a key the host's world and ledger never held
constexpr float kPastTheMaximum = 50000.f;                    // what the client's profile claims of a big can (the class holds 10000)
constexpr float kBigCanMax = 10000.f;

// The client's hold slot written as a held can of `cls` under `key` holding `amount`, with no actor behind it.
bool WriteClaim(const wchar_t* cls, const std::wstring& key, float amount) {
    bool ok = false;
    OnGT([&] { ok = ue_wrap::inventory::WriteHeldItem(L"gascan", cls, &amount, key.c_str()); });
    return ok;
}

bool ClearClaim() {
    bool ok = false;
    OnGT([&] { ok = ue_wrap::inventory::WriteHeldItem(L"None", nullptr); });
    return ok;
}

}  // namespace

// ---- squat ----

void HostSquat() {
    Fixture f;
    const float fuel = kCanFuel;
    if (!HostFixture(f, kCanClass, &fuel)) return;
    std::string t;
    if (!Next("sq_sent", t)) return;
    // The event: the profile that names the can's key is the one the store holds, so the host's seam has run on it.
    float stored = -1.f;
    bool roundTrips = false;
    const char* why = "";
    if (!Until("the stored profile naming the can's key", kEventSec, [&] { return StoredAmount(f.canKey, stored, roundTrips, &why); }))
        return;
    float count = -1.f;
    IC::Source source = IC::Source::Claimed;
    const bool have = CountOf(f.canKey, count, source);
    IC::dev::Counts c;
    OnGT([&] { c = IC::dev::CountsNow(); });
    char what[240];
    std::snprintf(what, sizeof(what), "the client's profile claimed the live world can '%ls' at %.0f: the host counts %s (%u squats refused)",
                  f.canKey.c_str(), static_cast<double>(stored), have ? "it" : "nothing", c.seedRefusedSquat);
    UE_LOGI("item-contents: ARM squat %s -- %s", have ? "FAIL" : "PASS", what);
    if (have) {
        End(RV::Outcome::Fail, "squat: a profile naming a prop live in the host's world was counted as the client's own (%.2f, %s)",
            static_cast<double>(count), source == IC::Source::Observed ? "observed" : "claimed");
        return;
    }
    // Then the real take: the host's own copy is what the count starts from.
    PS::Mark("sq_take");
    if (!HostAwaitTake(f, "squat", "can_in_hand")) return;
    End(RV::Outcome::Pass, "a profile naming a live world can seeded nothing, and the take of the can counted its %.0f", static_cast<double>(kCanFuel));
    UE_LOGI("item-contents: DONE on host");
}

void ClientSquat() {
    Fixture f;
    if (!ClientFixture(f, kCanClass)) return;
    if (!WriteClaim(kCanClass, f.canKey, kForged) || !SendProfile()) {
        End(RV::Outcome::Invalid, "the client could not claim the host's can in its profile and send it");
        return;
    }
    PS::Mark("sq_sent");
    std::string t;
    if (!Next("sq_take", t)) return;
    if (!ClearClaim()) {
        End(RV::Outcome::Invalid, "the client could not empty its hold slot again");
        return;
    }
    if (!ClientHold(f, "can_in_hand")) return;
    UE_LOGI("item-contents: DONE on client");
}

// ---- firstjoin ----

void HostFirstJoin() {
    std::string t;
    if (!Next("client_ready", t, kJoinSec)) return;
    if (!Next("fj_sent", t)) return;
    float stored = -1.f;
    bool roundTrips = false;
    const char* why = "";
    if (!Until("the stored profile naming the claimed can", kEventSec, [&] { return StoredAmount(kClaimedKey, stored, roundTrips, &why); }))
        return;
    float count = -1.f;
    IC::Source source = IC::Source::Observed;
    const bool have = CountOf(kClaimedKey, count, source);
    char what[240];
    std::snprintf(what, sizeof(what), "the client's profile claimed a big can at %.0f (the class holds %.0f): the host counts %s%.2f",
                  static_cast<double>(stored), static_cast<double>(kBigCanMax), have ? "" : "nothing, ", static_cast<double>(have ? count : -1.f));
    const bool bounded = have && source == IC::Source::Claimed && std::fabs(count - kBigCanMax) <= kTol;
    UE_LOGI("item-contents: ARM firstjoin %s -- %s", bounded ? "PASS" : "FAIL", what);
    PS::Mark("fj_done");
    if (!bounded) {
        End(RV::Outcome::Fail, "firstjoin: a claim past its class's maximum was not counted at the maximum: %s", what);
        return;
    }
    End(RV::Outcome::Pass, "a profile claiming %.0f of a can the class holds %.0f of was counted at %.0f", static_cast<double>(stored),
        static_cast<double>(kBigCanMax), static_cast<double>(count));
    UE_LOGI("item-contents: DONE on host");
}

void ClientFirstJoin() {
    if (!HostPuppetUp()) return;
    PS::Mark("client_ready");
    if (!WriteClaim(kBigCanClass, kClaimedKey, kPastTheMaximum) || !SendProfile()) {
        End(RV::Outcome::Invalid, "the client could not claim a big can in its profile and send it");
        return;
    }
    PS::Mark("fj_sent");
    std::string t;
    if (!Next("fj_done", t)) return;
    ClearClaim();
    UE_LOGI("item-contents: DONE on client");
}

}  // namespace coop::dev::item_contents_drill::detail
