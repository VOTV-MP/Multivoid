// coop/dev/claims_drill_client.cpp -- the client of the claims drill: it registers the lane "drill", claims the keys the leg names with
// it, answers or ignores the host's end request as the leg wants, and says the verdicts that are the client's to say (the lane arm's
// release it hears for a key its lane holds, the bound arm's loss, the refuse arm's refusal). See coop/dev/claims_drill.h.

#include "claims_drill_detail.h"

#include "laptop_tab_drill_steps.h"  // co-located private header: the walk to the laptop, the aim and the enter

#include "coop/dev/drill_marker.h"
#include "coop/interactables/device_occupancy.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"  // HasAnnouncedWorldReady

#include "ue_wrap/core/log.h"
#include "ue_wrap/desk/device_screen.h"

#include <cstdint>
#include <string>
#include <vector>

namespace coop::dev::claims_drill::detail {

namespace DM = coop::dev::drill_marker;
namespace DO = coop::device_occupancy;
namespace DS = ue_wrap::device_screen;
namespace LS = coop::dev::laptop_tab_drill_steps;
using DO::dev::Seen;

namespace {

enum class St : uint8_t {
    WaitReady, Hold, WaitClosed, WaitDropNow,   // lane
    WaitEvent,                                  // end, bound, refuse
    Cap1, Cap2, Age, AgeWait, Recheck,          // classes
    FloodSent, WaitRows, Rows,                  // flood
    WaitEnd,
};
St g_c = St::WaitReady;
uint64_t g_stepAt = 0;
DO::LaneId g_lane = DO::kNoLane;

// The keys this lane holds: a release heard for one of them, while the lane holds it, is the lane arm's red.
std::vector<std::wstring> g_held;
// What the host's verdicts said of this peer's claims, as the observer saw them.
struct Said {
    std::wstring key;
    uint8_t reason = 0;
};
std::vector<std::wstring> g_echoed, g_endedHere, g_lost;
std::vector<Said> g_refused;
int g_rowSent = 0;
uint64_t g_rowNextMs = 0;

void Go(St s) {
    g_c = s;
    g_stepAt = Now();
}

bool Late(uint64_t boundMs, const char* why) {
    if (Now() - g_stepAt <= boundMs) return false;
    Invalid("%s", why);
    return true;
}

bool In(const std::vector<std::wstring>& v, const std::wstring& key) {
    for (const std::wstring& k : v)
        if (k == key) return true;
    return false;
}

void Forget(const std::wstring& key) {
    for (size_t i = 0; i < g_held.size(); ++i)
        if (g_held[i] == key) {
            g_held.erase(g_held.begin() + static_cast<std::ptrdiff_t>(i));
            return;
        }
}

uint8_t RefusedFor(const std::wstring& key) {
    for (const Said& r : g_refused)
        if (r.key == key) return r.reason;
    return 0;
}

const char* CauseName(DO::EndCause c) {
    return c == DO::EndCause::Requested ? "Requested" : c == DO::EndCause::Lost ? "Lost"
         : c == DO::EndCause::Closed ? "Closed" : "Expired";
}

// The lane's end: the host's request is answered with the lane's own drop (the answer the host waits for), everything else
// ends the lane's hold of the key.
void OnLaneEnd(const wchar_t* key, DO::EndCause cause, uint8_t reason) {
    (void)reason;  // the drill's lane judges the cause, not the host's reason byte
    Fact("the lane 'drill' is told %s for '%ls'", CauseName(cause), key);
    if (cause == DO::EndCause::Requested) {
        if (CurrentLeg() == Leg::Bound) {
            Invalid("the host's end request reached the lane: claims_ignore_end is not set on this client");
            return;
        }
        Forget(key);
        DO::Drop(key, DO::LaneDriver(g_lane));
        return;
    }
    Forget(key);
    if (cause == DO::EndCause::Lost) g_lost.push_back(key);
}

bool ClaimKey(const std::wstring& key) {
    uint8_t holder = 0xFF;
    if (DO::Claim(key.c_str(), DO::LaneDriver(g_lane), &holder) != DO::ClaimResult::Granted) {
        Invalid("the lane's claim of '%ls' was answered Busy (holder %u)", key.c_str(), static_cast<unsigned>(holder));
        return false;
    }
    g_held.push_back(key);
    Fact("the lane claimed '%ls'", key.c_str());
    return true;
}

void TakeEvents() {
    Ev e;
    while (!Ended() && PopEvent(e)) {
        switch (e.what) {
        case Seen::Echoed: g_echoed.push_back(e.key); break;
        case Seen::RefusedHere: g_refused.push_back({e.key, e.reason}); break;
        case Seen::EndedHere: g_endedHere.push_back(e.key); break;
        case Seen::FreedHere:
            if (In(g_held, e.key)) {
                UE_LOGW("claims: free broadcast for a key my lane holds");
                Fail("the host broadcast the release of '%ls', which this client's lane still holds", e.key.c_str());
            }
            break;
        default: break;
        }
    }
}

bool MayStart() {
    return coop::net_pump::HasAnnouncedWorldReady() &&
           coop::join_progress::CurrentPhase() == coop::join_progress::Phase::Idle &&
           coop::players::Registry::Get().LocalPeerId() != 0xFF && PeerSaid(kReady);
}

void Begin(coop::net::Session&) {
    g_lane = DO::RegisterLane("drill", &OnLaneEnd, 3600000);
    if (g_lane == DO::kNoLane) return Invalid("the lane 'drill' did not register");
    Fact("the lane 'drill' is registered; leg %d", static_cast<int>(CurrentLeg()));
    switch (CurrentLeg()) {
    case Leg::Lane: {
        const int tab = LS::kCamerasTab;
        LS::HolderStart(&tab, 1, -1);
        Go(St::Hold);
        return;
    }
    case Leg::End:
    case Leg::Bound:
        if (ClaimKey(kDevice)) Go(St::WaitEvent);
        return;
    case Leg::Refuse:
        if (ClaimKey(kNoClassKey)) Go(St::WaitEvent);
        return;
    case Leg::Classes:
        if (ClaimKey(kCapKey1)) Go(St::Cap1);
        return;
    case Leg::Flood:
        for (int i = 0; i < kFlood; ++i)
            if (!ClaimKey(std::wstring(kFloodPrefix) + std::to_wstring(i))) return;
        Go(St::FloodSent);
        return;
    default:
        return;
    }
}

}  // namespace

void ClientTick(coop::net::Session& s) {
    TakeEvents();
    if (Ended()) return;
    if (g_c != St::WaitReady && PeerEnded()) return EndedByPeer();
    void* const me = coop::players::Registry::Get().Local();
    switch (g_c) {
    case St::WaitReady:
        if (MayStart()) Begin(s);
        return;
    case St::Hold: {
        // The enter as a player's: the director walks the client to the laptop's box, aims and enters. The lane joins the claim the
        // screen made, and the screen closes.
        LS::HolderTick(&s);
        if (LS::Done() && !LS::HolderDone()) return Invalid("the walk to the laptop was abandoned (see the [LAPTOP-TAB-DRILL] line)");
        if (!LS::HolderDone()) {
            Late(kStageBoundMs, "the client never entered the laptop");
            return;
        }
        if (!me || !DS::ReadActiveInterface(me)) return Invalid("the laptop's screen is not open after its enter");
        if (!ClaimKey(kDevice)) return;
        if (!DS::ForceExitInterface(me)) return Invalid("the laptop's screen did not close");
        Go(St::WaitClosed);
        return;
    }
    case St::WaitClosed: {
        if (me && DS::ReadActiveInterface(me)) {
            Late(kBoundMs, "the laptop's screen stayed open");
            return;
        }
        // The screen's driver has dropped and the lane's stands: the claim is held by the lane alone. A record that is gone
        // while the lane held it is the red: the host's release broadcast comes and says it (FreedHere).
        const uint16_t d = DO::dev::DriversOf(kDevice);
        if (d != 0 && (d & 1u) == 0) {
            Send(s, 0, kClosed);
            Go(St::WaitDropNow);
            return;
        }
        Late(kBoundMs, "the screen closed and neither the lane's claim nor the host's release of it followed");
        return;
    }
    case St::WaitDropNow:
        if (PeerSaid(kDropNow)) {
            Send(s, 0, kDropped);   // ahead of the release it causes, on the one ordered stream
            Forget(kDevice);
            DO::Drop(kDevice, DO::LaneDriver(g_lane));
            Go(St::WaitEnd);
            return;
        }
        Late(kBoundMs, "the host never said the table still names this client");
        return;
    case St::WaitEvent:
        if (CurrentLeg() == Leg::Bound) {
            if (In(g_endedHere, kDevice) && In(g_lost, kDevice)) {
                Pass("the host ended '%ls' after its bound and this client's lane was told it lost it", kDevice);
                return;
            }
        } else if (CurrentLeg() == Leg::Refuse) {
            if (In(g_echoed, kNoClassKey)) return Fail("a key of no class was granted ('%ls')", kNoClassKey);
            const uint8_t why = RefusedFor(kNoClassKey);
            if (why == coop::net::claim_refusal::kUnknownClass) {
                UE_LOGI("claims: refused '%ls' -- unknown-class (the client's own line)", kNoClassKey);
                return Pass("a key of no class was refused for it and no table line was written for it");
            }
            if (why != 0) return Fail("a key of no class was refused for the reason %u, not unknown-class", static_cast<unsigned>(why));
        }
        Late(kBoundMs, "no change of this client's claim came for a minute");
        return;
    case St::Cap1:
        if (In(g_echoed, kCapKey1)) {
            if (ClaimKey(kCapKey2)) Go(St::Cap2);
            return;
        }
        Late(kBoundMs, "the host never granted the class's first key");
        return;
    case St::Cap2:
        if (In(g_echoed, kCapKey2)) return Fail("the class of one row granted a second key ('%ls')", kCapKey2);
        if (RefusedFor(kCapKey2) == coop::net::claim_refusal::kClassCap) {
            if (ClaimKey(kAgeKey)) Go(St::Age);
            return;
        }
        if (RefusedFor(kCapKey2) != 0) return Fail("the second key was refused for the reason %u, not the class cap", static_cast<unsigned>(RefusedFor(kCapKey2)));
        Late(kBoundMs, "the host never answered the class's second key");
        return;
    case St::Age:
        if (In(g_echoed, kAgeKey)) Go(St::AgeWait);
        else Late(kBoundMs, "the host never granted the age-capped key");
        return;
    case St::AgeWait:
        // Answered by the lane (the host's request, the host judges its release), or ended by the bound (claims_ignore_end): then
        // the same key is claimed again inside the cooldown.
        if (In(g_endedHere, kAgeKey) && In(g_lost, kAgeKey)) {
            g_refused.clear();
            if (ClaimKey(kAgeKey)) Go(St::Recheck);
            return;
        }
        Late(kBoundMs, "the age-capped key was neither released nor ended");
        return;
    case St::Recheck:
        Late(kBoundMs, "the host never judged the re-claim");
        return;
    case St::FloodSent:
        if (PeerSaid(kFloodDone)) {
            const std::vector<std::wstring> keys = g_held;
            for (const std::wstring& k : keys) {
                Forget(k);
                DO::Drop(k.c_str(), DO::LaneDriver(g_lane));
            }
            Fact("the flood's keys are released (%zu held)", keys.size());
            Go(St::WaitRows);
            return;
        }
        Late(kBoundMs, "the host never judged the flood");
        return;
    case St::WaitRows:
        if (PeerSaid(kRowPart)) {
            g_rowSent = 0;
            g_rowNextMs = 0;
            Go(St::Rows);
            return;
        }
        Late(kBoundMs, "the host never freed the flood's rows");
        return;
    case St::Rows:
        // Spaced inside the budget, so only the row cap can refuse them.
        if (g_rowSent >= kRowKeys) return Go(St::WaitEnd);
        if (Now() < g_rowNextMs) return;
        g_rowNextMs = Now() + kRowGapMs;
        if (ClaimKey(std::wstring(kRowPrefix) + std::to_wstring(g_rowSent))) ++g_rowSent;
        return;
    case St::WaitEnd:
        Late(kBoundMs, "the host never said its verdict");
        return;
    }
}

void ClientOnDisconnect() {
    LS::HolderCancelWalk();
    LS::HolderReset();
    g_c = St::WaitReady;
    g_held.clear();
    g_echoed.clear();
    g_endedHere.clear();
    g_lost.clear();
    g_refused.clear();
    g_rowSent = 0;
    g_rowNextMs = 0;
    NewLife();
}

}  // namespace coop::dev::claims_drill::detail
