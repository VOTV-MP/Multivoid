// coop/dev/claims_drill_host.cpp -- the host of the claims drill: it registers the dev classes, says begin, and judges each leg where the
// claim table changes (its observer's events, taken in the order they happened) or a marker the client sent behind them. See
// coop/dev/claims_drill.h.

#include "claims_drill_detail.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_marker.h"
#include "coop/interactables/device_occupancy.h"
#include "coop/interactables/claim_classes.h"
#include "coop/net/session.h"

#include "ue_wrap/core/log.h"

#include <cstdint>
#include <string>

namespace coop::dev::claims_drill::detail {

namespace DM = coop::dev::drill_marker;
namespace DO = coop::device_occupancy;
namespace CC = coop::claim_classes;
using DO::dev::Seen;

namespace {

constexpr int kClientSlot = 1;

bool g_started = false;
uint64_t g_stepAt = 0;
uint32_t g_markersDone = 0;     // the client's markers already acted on

// The end and bound legs.
std::wstring g_endNow;
bool g_asked = false;
// The classes leg.
bool g_capRefused = false, g_ageAsked = false, g_ageEndedByBound = false;
// The flood leg: part 1 counts the budget's decisions, part 2 the row cap's.
int g_decided = 0, g_grantedInWindow = 0, g_grantedAll = 0, g_freed = 0, g_rowGranted = 0;
uint64_t g_firstMs = 0;
bool g_floodJudged = false, g_rowPart = false;

void Progress() { g_stepAt = Now(); }

bool Late(uint64_t boundMs, const char* why) {
    if (Now() - g_stepAt <= boundMs) return false;
    Invalid("%s", why);
    return true;
}

void RegisterClasses() {
    constexpr uint32_t kBound = CC::kDefaultEndBoundSec;
    switch (CurrentLeg()) {
    case Leg::Classes:
        CC::Register({L"dcap", CC::Match::Prefix, 1, 0, kBound, 0});
        CC::Register({L"dage", CC::Match::Prefix, 0, kAgeCapSec, kAgeBoundSec, kCooldownSec});
        break;
    case Leg::Flood:
        CC::Register({L"dflood", CC::Match::Prefix, 0, 0, kBound, 0});
        CC::Register({L"drow", CC::Match::Prefix, 0, 0, kBound, 0});
        break;
    default:
        break;
    }
}

// The claim the client's lane holds on `laptop`, and the host's one trigger for the end and bound legs: the dev row names the
// key to ask about once a client holds it.
void OnGranted(const Ev& e) {
    if (CurrentLeg() == Leg::Lane || e.slot != kClientSlot) return;
    switch (CurrentLeg()) {
    case Leg::End:
    case Leg::Bound:
        if (e.key == kDevice && e.key == g_endNow) {
            Fact("the client holds '%ls' gen %u -- asking it to end", e.key.c_str(), static_cast<unsigned>(e.gen));
            DO::RequestEnd(e.key.c_str());
        }
        break;
    case Leg::Refuse:
        if (e.key == kNoClassKey) Fail("a key of no class was granted ('%ls' gen %u)", e.key.c_str(), static_cast<unsigned>(e.gen));
        break;
    case Leg::Classes:
        if (e.key == kCapKey2) Fail("the class of one row granted a second key ('%ls')", e.key.c_str());
        else if (e.key == kAgeKey && g_ageEndedByBound)
            Fail("the re-claim of '%ls' within the cooldown was granted", e.key.c_str());
        break;
    case Leg::Flood:
        if (HasPrefix(e.key, kFloodPrefix)) {
            if (!g_firstMs) g_firstMs = e.ms;
            ++g_decided;
            ++g_grantedAll;
            if (e.ms - g_firstMs <= kFloodWindowMs) ++g_grantedInWindow;
        } else if (HasPrefix(e.key, kRowPrefix)) {
            if (++g_rowGranted > kRowCap) Fail("a %dth row was granted: the row cap did not hold", g_rowGranted);
        }
        break;
    default:
        break;
    }
}

void OnFreed(const Ev& e) {
    if (e.slot != kClientSlot) return;
    switch (CurrentLeg()) {
    case Leg::Lane:
        if (e.key != kDevice) break;
        if (PeerSaidBefore(kDropped, e.markers))
            Pass("the table named the client until its lane let go of '%ls' (the screen had closed), then freed it", e.key.c_str());
        else
            Fail("the table freed '%ls' before the client's lane let go of it", e.key.c_str());
        break;
    case Leg::End:
        if (e.key != kDevice) break;
        if (g_asked) Pass("the host asked the holder of '%ls' to end, and its lane released it before the bound", e.key.c_str());
        else Invalid("'%ls' was freed with no end request: claims_end_now is not set on this host", e.key.c_str());
        break;
    case Leg::Bound:
        if (e.key == kDevice) Invalid("the client released '%ls' at the end request: claims_ignore_end is not set on it", e.key.c_str());
        break;
    case Leg::Classes:
        if (e.key == kAgeKey && g_ageAsked && !g_ageEndedByBound) {
            if (g_capRefused) Pass("the class of one row refused its second key; the age cap asked the holder of '%ls', who released it", e.key.c_str());
            else Fail("the age cap was met but the class of one row never refused its second key");
        }
        break;
    case Leg::Flood:
        if (HasPrefix(e.key, kFloodPrefix)) ++g_freed;
        break;
    default:
        break;
    }
}

void OnRefused(const Ev& e) {
    if (e.slot != kClientSlot) return;

    switch (CurrentLeg()) {
    case Leg::Refuse:
        if (e.key == kNoClassKey)
            Fact("'%ls' refused for the reason %u (unknown class is %u)", e.key.c_str(), static_cast<unsigned>(e.reason),
                 static_cast<unsigned>(coop::net::claim_refusal::kUnknownClass));
        break;
    case Leg::Classes:
        if (e.key == kCapKey2 && e.reason == coop::net::claim_refusal::kClassCap) {
            g_capRefused = true;
            Fact("the second key of the class of one row was refused for its class cap");
        } else if (e.key == kAgeKey && g_ageEndedByBound) {
            if (e.reason == coop::net::claim_refusal::kCooldown)
                Pass("the class's cap refused the second key, the bound ended '%ls' and the re-claim within the cooldown was refused", e.key.c_str());
            else Fail("the re-claim of '%ls' was refused for the reason %u, not the cooldown", e.key.c_str(), static_cast<unsigned>(e.reason));
        }
        break;
    case Leg::Flood:
        if (HasPrefix(e.key, kFloodPrefix)) {
            if (!g_firstMs) g_firstMs = e.ms;
            ++g_decided;
        } else if (HasPrefix(e.key, kRowPrefix)) {
            if (e.reason != coop::net::claim_refusal::kRowCap)
                Invalid("a row-cap claim was refused for the reason %u, not the row cap", static_cast<unsigned>(e.reason));
            else if (g_rowGranted != kRowCap) Fail("the row cap refused after %d rows, not %d", g_rowGranted, kRowCap);
            else Pass("a peer held %d rows and its next was refused for the row cap; the budget let %d of %d flood claims through", kRowCap, g_grantedInWindow, kFlood);
        }
        break;
    default:
        break;
    }
}

void OnAsked(const Ev& e) {
    if (e.slot != kClientSlot) return;
    if (CurrentLeg() == Leg::End || CurrentLeg() == Leg::Bound) {
        if (e.key == kDevice) g_asked = true;
    } else if (CurrentLeg() == Leg::Classes && e.key == kAgeKey) {
        g_ageAsked = true;
        Fact("the age cap asked slot %u to end '%ls' gen %u", static_cast<unsigned>(e.slot), e.key.c_str(), static_cast<unsigned>(e.gen));
    }
}

void OnEndedByBound(const Ev& e) {
    if (e.slot != kClientSlot) return;
    switch (CurrentLeg()) {
    case Leg::End:
        if (e.key == kDevice) Fail("the holder of '%ls' did not answer its end request: the host ended it after the bound", e.key.c_str());
        break;
    case Leg::Bound:
        if (e.key == kDevice) Fact("the host ended '%ls' gen %u after the bound; the client's loss of it decides the leg", e.key.c_str(), static_cast<unsigned>(e.gen));
        break;
    case Leg::Classes:
        if (e.key == kAgeKey) {
            g_ageEndedByBound = true;
            Fact("the bound ended '%ls'; a re-claim within the cooldown must be refused", e.key.c_str());
        }
        break;
    default:
        break;
    }
}

// The bound's scheduled end ran: a row that still stands means the bound did not end it.
void OnBoundFired(const Ev& e) {
    if (e.slot != kClientSlot || e.key != kDevice) return;
    if (DO::HolderOf(e.key.c_str()) == e.slot)
        Fail("the row of '%ls' outlived its end request's bound", e.key.c_str());
}

// The flood: every claim decided (granted, or refused) is the event that closes part 1, and the frees of what it granted the one
// that opens part 2.
void FloodStep(coop::net::Session& s) {
    if (!g_floodJudged && g_decided >= kFlood) {
        g_floodJudged = true;
        UE_LOGI("claims: flood granted %d of %d in %llu ms", g_grantedInWindow, kFlood, static_cast<unsigned long long>(kFloodWindowMs));
        if (g_grantedInWindow > kBurst) {
            Fail("the budget let %d of %d claims through in one tick, past its burst of %d", g_grantedInWindow, kFlood, kBurst);
            return;
        }
        Fact("the budget let %d of %d claims through in one tick (burst %d)", g_grantedInWindow, kFlood, kBurst);
        Send(s, kClientSlot, kFloodDone);
        Progress();
    }
    if (g_floodJudged && !g_rowPart && g_freed >= g_grantedAll) {
        g_rowPart = true;
        Send(s, kClientSlot, kRowPart);
        Progress();
    }
}

void OnMarker(coop::net::Session& s, uint32_t token) {
    Progress();
    if (token == kClosed && CurrentLeg() == Leg::Lane) {
        if (DO::HolderOf(kDevice) != kClientSlot) {
            Fail("the table no longer names the client for '%ls' after its screen closed", kDevice);
            return;
        }
        Fact("the screen closed and the table still names slot %d for '%ls'", kClientSlot, kDevice);
        Send(s, kClientSlot, kDropNow);
    }
}

}  // namespace

void HostTick(coop::net::Session& s) {
    if (!g_started) {
        if (!s.IsSlotWorldReady(kClientSlot)) return;
        g_started = true;
        const std::string endNow = coop::config::ResolveString(::coop::config_registry::rows::claims_end_now);
        g_endNow.assign(endNow.begin(), endNow.end());   // a claim key is ASCII
        const Leg leg = CurrentLeg();
        if ((leg == Leg::End || leg == Leg::Bound) && g_endNow != kDevice)
            return Invalid("claims_end_now is not '%ls' on this host", kDevice);
        RegisterClasses();
        Progress();
        Send(s, kClientSlot, kReady);
        Fact("leg %d begins; the client is world-ready", static_cast<int>(leg));
        return;
    }
    if (PeerEnded()) return EndedByPeer();
    while (MarkersSince() > g_markersDone && !Ended()) OnMarker(s, MarkerToken(g_markersDone++));
    Ev e;
    while (!Ended() && PopEvent(e)) {
        Progress();
        switch (e.what) {
        case Seen::Granted: OnGranted(e); break;
        case Seen::Freed: OnFreed(e); break;
        case Seen::Refused: OnRefused(e); break;
        case Seen::EndAsked: OnAsked(e); break;
        case Seen::EndedByBound: OnEndedByBound(e); break;
        case Seen::BoundFired: OnBoundFired(e); break;
        default: break;
        }
    }
    if (Ended()) return;
    if (CurrentLeg() == Leg::Flood) FloodStep(s);
    Late(CurrentLeg() == Leg::Lane ? kStageBoundMs : kBoundMs, "no change of the claim table came for a minute");
}

void HostOnDisconnect() {
    g_started = false;
    g_markersDone = 0;
    g_asked = false;
    g_capRefused = g_ageAsked = g_ageEndedByBound = false;
    g_decided = g_grantedInWindow = g_grantedAll = g_freed = g_rowGranted = 0;
    g_firstMs = 0;
    g_floodJudged = g_rowPart = false;
    NewLife();
}

}  // namespace coop::dev::claims_drill::detail
