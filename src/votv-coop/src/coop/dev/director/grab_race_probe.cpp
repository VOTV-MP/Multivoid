// coop/dev/director/grab_race_probe.cpp -- the two-peer GRAB race, the measure of the one-holder rule
// (coop/props/prop_hold_claim). DEV-ONLY, env-gated; see coop/dev/director/director.h.
//
// The host picks a loose keyed prop near itself and names it in a peer_signal signal (VOTVCOOP_CAN_DIR); both peers
// walk to it, aim until their own trace takes it and log ARRIVED. The host, once the client arrived, names a GO
// instant in a signal and both run the use key's grab chain at it. Each peer then watches the prop for a few
// seconds -- does its own player hold it, which slot's drive moves its copy, and how many ticks both were true --
// and logs a RESULT. The client hands its numbers to the host, which judges the two and logs VERDICT PASS or FAIL:
// one holder, and the other peer's copy driven by that holder's slot, and that other peer, whose grab was taken away,
// standing where it stood. "control" mode fires the host alone. VOTVCOOP_RACE_THING=heavy|light races an
// order box or a roll of tape the host lays.
// VOTVCOOP_RACE_FIRE_DELAY_MS holds the grab of the peer VOTVCOOP_RACE_DELAY_ROLE names (host|client) back.

#include "coop/dev/director/aimed_grab.h"
#include "coop/dev/director/director.h"
#include "../opening_drill_detail.h"   // an order box laid on level ground

#include "harness/autotest.h"   // IsClientRole
#include "harness/autotest/peer_signal.h"

#include "coop/config/config.h"
#include "coop/props/join_membership_sweep.h"  // HasLoadTailQuiesced: the join's corrections have ended
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/props/prop_hold_claim.h"
#include "coop/props/prop_key_index.h"
#include "coop/props/remote_prop.h"
#include "coop/session/net_pump.h"   // IsWorldSettled: a client's join has settled

#include "ue_wrap/actors/prop.h"
#include "ue_wrap/actors/prop_gather.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <cmath>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace coop::director {
namespace {

namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace GT = ue_wrap::game_thread;
namespace PS = harness::autotest::peer_signal;

constexpr float kReachCm   = 140.f;
constexpr float kPickMinCm = 250.f;    // far enough that both players walk to it
constexpr float kPickMaxCm = 1500.f;
constexpr int   kWatchMs   = 4000;
constexpr int   kGoLeadMs  = 3000;     // the GO instant is this far ahead of the host's word; both re-aim until it
// How long the refused peer's own grab may hold: the one round trip to the host's word plus a margin.
constexpr int   kRefusedHoldMaxMs = 250;
// The share of a watch a result must hold for: the watch starts at fire time, so the first ticks race the grab.
constexpr double kMajority = 0.8;
// How far the player whose grab was taken away may stand from where it stood: a pawn that keeps walking covers 600 cm.
constexpr int   kStoodCm = 60;
constexpr float kOrderBoxCm = 100.f, kTapeCm = 12.f;   // about their heights

const char* g_faultedStep = nullptr;

template <class Fn>
int Step(const char* name, Fn&& body) {
    const int r = GT::RunAndWait(std::forward<Fn>(body));
    if (r == GT::kTaskFaulted && !g_faultedStep) g_faultedStep = name;
    return r;
}

uint64_t NowUnixMs() {   // the wall clock, shared by both peers on one machine
    FILETIME ft;
    ::GetSystemTimeAsFileTime(&ft);
    const uint64_t t = (static_cast<uint64_t>(ft.dwHighDateTime) << 32) | ft.dwLowDateTime;
    return (t - 116444736000000000ULL) / 10000ULL;
}

// No other keyed prop this close to a target: a trace aimed at it would take a neighbour at the slightest shift.
constexpr float kIsolationCm = 60.f;

bool Isolated(void* a, const ue_wrap::FVector& p, const std::vector<coop::prop_key_index::DebugEntry>& all) {
    for (const auto& o : all) {
        if (o.actor == a || !o.actor || !R::IsLive(o.actor)) continue;
        ue_wrap::FVector q{};
        if (!E::TryGetActorLocation(o.actor, q)) continue;
        if (std::fabs(q.X - p.X) < kIsolationCm && std::fabs(q.Y - p.Y) < kIsolationCm &&
            std::fabs(q.Z - p.Z) < kIsolationCm)
            return false;
    }
    return true;
}

// HOST: the nearest loose keyed prop a hand can hold, at walking distance, with no neighbour at hand. Game thread.
void* PickTarget(void* player, std::wstring& outKey) {
    ue_wrap::FVector me{};
    if (!E::TryGetActorLocation(player, me)) return nullptr;
    std::vector<coop::prop_key_index::DebugEntry> all;
    coop::prop_key_index::DebugCollect(all);
    void* best = nullptr;
    float bestD = 1e30f;
    for (const auto& e : all) {
        void* a = e.actor;
        if (e.lane != coop::prop_key_index::Lane::Prop) continue;  // the prop reads below are for a prop
        if (!a || !R::IsLive(a) || !coop::prop_hold_claim::IsArbitrated(a)) continue;
        if (ue_wrap::prop::IsFrozen(a) || ue_wrap::prop::IsStatic(a) || ue_wrap::prop::IsHeavy(a)) continue;
        ue_wrap::prop_gather::HoldFacts hf{};
        if (!ue_wrap::prop_gather::ReadHoldFacts(a, hf) || hf.child || !hf.canHold || hf.heavy || hf.pickupRefused)
            continue;
        ue_wrap::FVector p{};
        if (!E::TryGetActorLocation(a, p)) continue;
        const float d = std::sqrt((p.X - me.X) * (p.X - me.X) + (p.Y - me.Y) * (p.Y - me.Y) +
                                  (p.Z - me.Z) * (p.Z - me.Z));
        if (d < kPickMinCm || d > kPickMaxCm || std::fabs(p.Z - me.Z) > 150.f) continue;
        if (d < bestD && Isolated(a, p, all)) { bestD = d; best = a; outKey = e.key; }
    }
    return best;
}

// HOST: an order box or a roll of tape laid on level ground beside this player. Its key is read once it has one.
void* LayThing(void* player, bool heavy) {
    namespace OD = coop::dev::opening_drill::detail;
    ue_wrap::FVector me{}, at{};
    if (!E::TryGetActorLocation(player, me) || !OD::GroundSpot(me, {1.f, 0.f, 0.f}, heavy ? kOrderBoxCm : kTapeCm, at))
        return nullptr;
    return heavy ? OD::SpawnOrderBox(at, /*standing=*/false) : OD::SpawnTape(at);
}

// What one peer measured over its watch: the client sends it as text, the host reads its own and the client's.
struct Result {
    int held = 0, samples = 0, slot = -1, slotCount = 0, both = 0;
    int moved = 0;     // cm on the floor plane, the farthest this player got from where it stood at GO
    int letGos = 0;    // times the one-holder rule took the prop out of this player's hand
    int heavy = 0;     // the pawn carried it as a heavy thing at some tick of its grab
    int pulled = 0;    // the pawn's heavy carry stood at the watch's last sample: 1, 0, or -1 unread
};

std::string Format(const Result& r) {
    return std::to_string(r.held) + " " + std::to_string(r.samples) + " " + std::to_string(r.slot) + " " +
           std::to_string(r.slotCount) + " " + std::to_string(r.both) + " " + std::to_string(r.moved) + " " +
           std::to_string(r.letGos) + " " + std::to_string(r.heavy) + " " + std::to_string(r.pulled);
}

bool Parse(const std::string& text, Result& r) {
    int* const fields[] = {&r.held, &r.samples, &r.slot, &r.slotCount, &r.both, &r.moved, &r.letGos, &r.heavy,
                           &r.pulled};
    const char* at = text.c_str();
    for (int* f : fields) {
        char* next = nullptr;
        *f = static_cast<int>(std::strtol(at, &next, 10));
        if (next == at) return false;
        at = next;
    }
    return true;
}

bool Most(int n, int of) { return of > 0 && n >= kMajority * of; }

// The failed clause of the one-holder rule over the two watches, or nullptr on a PASS; `winner` is the holder.
const char* Judge(bool control, const Result& host, const Result& client, const char*& winner) {
    winner = "host";
    if (host.both != 0 || client.both != 0) return "both_ticks above 0";
    if (control) {
        if (!Most(host.held, host.samples)) return "the host did not hold";
        if (client.held != 0) return "the client held";
        if (client.slot != 0 || !Most(client.slotCount, client.samples))
            return "the client's copy was not driven by slot 0";
        return nullptr;
    }
    const bool hostHolds = Most(host.held, host.samples);
    const bool clientHolds = Most(client.held, client.samples);
    if (hostHolds == clientHolds) return hostHolds ? "both peers held" : "no peer held";
    const Result& other = hostHolds ? client : host;
    winner = hostHolds ? "host" : "client";
    // The refused grab is the game's own and holds until the host's word arrives, one round trip (docs/props.md's
    // known limit; measured 1 sample of 157 on loopback): a hold past kRefusedHoldMaxMs of the watch is the defect.
    // The watch runs kWatchMs, so its samples convert to time at samples / kWatchMs.
    const double allowedSamples = std::ceil(kRefusedHoldMaxMs * static_cast<double>(other.samples) / kWatchMs);
    if (other.held > allowedSamples) return "the other peer also held";
    if (other.slot != (hostHolds ? 0 : 1) || !Most(other.slotCount, other.samples))
        return "the other peer's copy was not driven by the holder's slot";
    if (other.pulled != 0) return "a heavy thing taken away still pulls the other peer's player";
    if (other.moved > kStoodCm) return "the other peer walked by itself after its grab was taken away";
    return nullptr;
}

}  // namespace

void RunGrabRace() {
    const std::string mode = coop::config::ReadEnv("VOTVCOOP_RACE_MODE");      // "race" | "control"
    // The peer's own role, from the session it launched as: one env shared by both peers cannot name two roles.
    const std::string role = harness::autotest::IsClientRole() ? "client" : "host";
    const bool isHost = role == "host";
    const bool control = mode == "control";
    const bool shouldFire = !control || isHost;
    UE_LOGI("grab-race: START mode=%s role=%s fire=%d", mode.c_str(), role.c_str(), shouldFire ? 1 : 0);
    if (!PS::Begin("grab-race")) return;
    g_faultedStep = nullptr;

    // The world is up and the player possessed; a client also has the host's puppet (its join settled).
    auto player = std::make_shared<void*>(nullptr);
    PS::WaitFor("a possessed local player", 120, [&] {
        Step("the player", [player](std::atomic<int>& d) {
            void* p = coop::players::Registry::Get().Local();
            if (p && R::IsLive(p) && E::GetController(p)) *player = p;
            d.store(1);
        });
        return *player || g_faultedStep;
    }, false);
    if (!*player) { UE_LOGW("grab-race: VERDICT ABORT -- no possessed local player (role=%s)", role.c_str()); return; }
    if (!isHost && !PS::WaitFor("the host's puppet", 60, [&] {
            auto have = std::make_shared<bool>(false);
            Step("the puppet", [have](std::atomic<int>& d) {
                coop::RemotePlayer* pp = coop::players::Registry::Get().Puppet(0);
                *have = pp && pp->valid();
                d.store(1);
            });
            return *have;
        }))
        return;

    // The shared target: the host picks and names it; the client reads the name and finds its copy.
    auto prop = std::make_shared<void*>(nullptr);
    auto key = std::make_shared<std::wstring>();
    if (isHost) {
        const std::string thing = coop::config::ReadEnv("VOTVCOOP_RACE_THING");
        const bool heavy = thing == "heavy", lays = heavy || thing == "light";
        if (!lays)
            Step("the pick", [player, prop, key](std::atomic<int>& d) { *prop = PickTarget(*player, *key); d.store(1); });
        if (!lays && !*prop) { UE_LOGW("grab-race: VERDICT ABORT -- no holdable keyed prop within reach of a walk"); return; }
        // Named once the client is in: a signal counts only if written after the reader's drill began, and the
        // host picks before the client has even launched (measured: the client never saw a target written early).
        if (!PS::Await("client_ready")) return;
        if (lays) {
            Step("the thing", [player, prop, heavy](std::atomic<int>& d) { *prop = LayThing(*player, heavy); d.store(1); });
            PS::WaitFor("the thing to rest under a key", 30, [&] {
                Step("the thing's key", [prop, key](std::atomic<int>& d) {
                    if (*prop && R::IsLive(*prop) && E::IsActorRootBodyAtRest(*prop) &&
                        coop::prop_hold_claim::IsArbitrated(*prop))
                        *key = ue_wrap::prop::GetInteractableKeyString(*prop);
                    d.store(1);
                });
                return !key->empty() || !*prop || g_faultedStep;
            });
            if (key->empty()) { UE_LOGW("grab-race: VERDICT ABORT -- nothing laid rests here under a key"); return; }
        }
        PS::Mark("target", std::string(key->begin(), key->end()));
    } else {
        // The join's corrections replace and move props for a while after the world is up. The target is read once
        // the join's load tail has quiesced (join_membership_sweep::HasLoadTailQuiesced, the signal that announces the
        // corrections' end: the sweep runs and the deferred mirrors are revealed there), with the world announced and
        // no world change waiting (net_pump::IsWorldSettled).
        auto settled = std::make_shared<bool>(false);
        const bool joined = PS::WaitFor("this client's join to settle", 120, [&] {
            Step("the join", [settled](std::atomic<int>& d) {
                *settled = coop::net_pump::IsWorldSettled() && coop::join_membership_sweep::HasLoadTailQuiesced();
                d.store(1);
            });
            return *settled || g_faultedStep;
        });
        if (!joined) return;
        if (!*settled) { UE_LOGW("grab-race: VERDICT ABORT -- a game-thread step faulted (%s) before the join settled", g_faultedStep); return; }
        PS::Mark("client_ready");
        std::string k;
        if (!PS::AwaitText("target", k)) return;
        *key = std::wstring(k.begin(), k.end());
        for (int i = 0; i < 240 && !*prop && !g_faultedStep; ++i) {
            Step("the find", [prop, key](std::atomic<int>& d) { *prop = coop::prop_key_index::Find(*key); d.store(1); });
            if (!*prop) ::Sleep(500);
        }
        if (!*prop) { UE_LOGW("grab-race: VERDICT ABORT -- the host's target never resolved here"); return; }
    }
    ue_wrap::FVector targetPos{};
    Step("the target's place", [prop, &targetPos](std::atomic<int>& d) {
        E::TryGetActorLocation(*prop, targetPos);
        d.store(1);
    });
    UE_LOGI("grab-race: TARGET role=%s key=%ls at (%.0f,%.0f,%.0f)", role.c_str(), key->c_str(), targetPos.X,
            targetPos.Y, targetPos.Z);

    DirectorGoal goal;
    goal.reachCm = kReachCm;
    goal.targetActor = *prop;
    goal.targetPos = targetPos;
    {
        ControlManager mgr;
        AddWalkToProcesses(mgr, goal);
        mgr.Run(goal, /*maxSeconds=*/180);
    }
    if (!goal.reached) {
        UE_LOGW("grab-race: VERDICT ABORT -- did not reach the target (role=%s reason=%s)", role.c_str(),
                goal.failReason);
        return;
    }

    // Aim until the trace takes the prop, and hold there.
    auto grab = std::make_shared<AimedGrab>(*player, *prop);
    grab->HoldAtAim();
    auto state = std::make_shared<GrabState>(GrabState::Working);
    for (int i = 0; i < 1200 && !grab->Aimed() && !g_faultedStep; ++i) {
        Step("the aim", [player, prop, key, grab, state](std::atomic<int>& d) {
            // A prop the join or the game replaced is the same prop under the same key: aim at the new actor.
            if (!R::IsLive(*prop)) {
                if (void* now = coop::prop_key_index::Find(*key)) {
                    *prop = now;
                    *grab = AimedGrab(*player, now);
                    grab->HoldAtAim();
                }
            }
            *state = grab->Tick();
            d.store(1);
        });
        if (*state == GrabState::Failed) break;
        ::Sleep(16);
    }
    if (!grab->Aimed()) {
        UE_LOGW("grab-race: VERDICT ABORT -- the aim never took the prop (role=%s: %s)", role.c_str(), grab->Why());
        return;
    }
    UE_LOGI("grab-race: ARRIVED role=%s -- aimed, waiting for GO", role.c_str());
    PS::Mark((role + "_arrived").c_str());
    uint64_t goMs = 0;
    if (isHost) {
        // The shared instant is the race's definition, not a readiness wait: both peers fire at it.
        if (!control && !PS::Await("client_arrived")) return;
        goMs = NowUnixMs() + kGoLeadMs;
        PS::Mark("go", std::to_string(goMs));
    } else {
        std::string goText;
        if (!PS::AwaitText("go", goText)) return;
        goMs = std::strtoull(goText.c_str(), nullptr, 10);
    }
    // The aim is held through the lead: a trace that drifts off the target (the other player walking up, a
    // neighbour settling) aims again, so the chain at GO acts on the target. The GO instant itself is spun to.
    auto reaims = std::make_shared<int>(0);
    while (!g_faultedStep && goMs != 0 && NowUnixMs() + 100 < goMs) {   // the last 100 ms are spun below, unaimed
        Step("the held aim", [player, prop, grab, state, reaims](std::atomic<int>& d) {
            if (grab->Aimed() && E::ReadMainPlayerHitActor(*player) != *prop) { grab->Reaim(); ++*reaims; }
            if (!grab->Aimed()) *state = grab->Tick();
            d.store(1);
        });
        ::Sleep(16);
    }
    if (goMs == 0) {
        UE_LOGW("grab-race: VERDICT ABORT -- no GO (role=%s)", role.c_str());
        return;
    }
    while (NowUnixMs() < goMs) ::Sleep(1);
    UE_LOGI("grab-race: GO role=%s -- %d re-aim(s) while waiting", role.c_str(), *reaims);

    // What this player's own trace takes at the GO instant: the grab chain acts on it, not on the prop.
    // Where it stands now, before its grab: a pawn the let-go sets walking may be stopped by a wall before the watch starts.
    auto from = std::make_shared<ue_wrap::FVector>();
    auto stands = std::make_shared<bool>(false);
    Step("the trace at GO", [player, prop, from, stands](std::atomic<int>& d) {
        *stands = E::TryGetActorLocation(*player, *from);
        void* const hit = E::ReadMainPlayerHitActor(*player);
        UE_LOGI("grab-race: AT GO the trace takes %p (%ls)%s", hit, hit ? R::ClassNameOf(hit).c_str() : L"nothing",
                hit == *prop ? " -- the target" : " -- NOT the target");
        d.store(1);
    });
    if (!*stands) {
        UE_LOGW("grab-race: VERDICT ABORT -- this player's place could not be read (role=%s)", role.c_str());
        return;
    }
    auto heavySeen = std::make_shared<bool>(false);
    if (shouldFire) {
        // VOTVCOOP_RACE_FIRE_DELAY_MS holds this peer's grab back, so the other peer's hold arrives first.
        // VOTVCOOP_RACE_DELAY_ROLE names the one peer it applies to (both peers share one environment).
        const int fireDelayMs = coop::config::ReadEnv("VOTVCOOP_RACE_DELAY_ROLE") == role
                                    ? std::atoi(coop::config::ReadEnv("VOTVCOOP_RACE_FIRE_DELAY_MS").c_str()) : 0;
        if (fireDelayMs > 0) ::Sleep(static_cast<DWORD>(fireDelayMs));
        grab->Fire();
        for (int i = 0; i < 60 && *state == GrabState::Working && !g_faultedStep; ++i) {
            Step("the grab", [grab, state, heavySeen](std::atomic<int>& d) {
                *state = grab->Tick();
                if (coop::dev::opening_drill::detail::PullsHeavy() == 1) *heavySeen = true;
                d.store(1);
            });
            ::Sleep(16);
        }
        UE_LOGI("grab-race: FIRED role=%s at %llu -- local grab %s", role.c_str(),
                static_cast<unsigned long long>(NowUnixMs()),
                *state == GrabState::Grabbed ? "took" : (*state == GrabState::Failed ? grab->Why() : "pending"));
    }

    // The watch: who holds this copy now.
    auto holds = std::make_shared<int>(0);
    auto driver = std::make_shared<int>(-1);
    auto both = std::make_shared<int>(0);
    auto samples = std::make_shared<int>(0);
    auto heldSamples = std::make_shared<int>(0);
    auto moved = std::make_shared<float>(0.f);
    auto pulled = std::make_shared<int>(-1);
    auto letGos = std::make_shared<uint32_t>(0);
    auto drivenBy = std::make_shared<std::vector<int>>(coop::players::kMaxPeers, 0);   // samples per driving slot
    const uint64_t end = NowUnixMs() + kWatchMs;
    while (NowUnixMs() < end && !g_faultedStep) {
        Step("the watch", [player, prop, holds, driver, both, samples, heldSamples, drivenBy, moved, from,
                           letGos, pulled](std::atomic<int>& d) {
            void* const a = *prop;
            const bool mine = a && R::IsLive(a) && Grabbing(*player) == a;
            const int slot = (a && R::IsLive(a)) ? coop::remote_prop::DrivingSlotOf(a) : -1;
            *holds = mine ? 1 : 0;
            *driver = slot;
            if (mine && slot >= 0) ++*both;
            if (mine) ++*heldSamples;
            if (slot >= 0 && slot < static_cast<int>(drivenBy->size())) ++(*drivenBy)[slot];
            ue_wrap::FVector at{};
            if (E::TryGetActorLocation(*player, at))
                *moved = (std::max)(*moved, std::hypot(at.X - from->X, at.Y - from->Y));
            *pulled = coop::dev::opening_drill::detail::PullsHeavy();
            *letGos = coop::prop_hold_claim::DrillLetGos();   // counted from the session's start; nothing else grabs here
            ++*samples;
            d.store(1);
        });
        ::Sleep(16);
    }
    // Over the watch, not at its last sample: the other peer's watch can end, and its release land, first.
    int topSlot = -1, topCount = 0;
    for (int s = 0; s < static_cast<int>(drivenBy->size()); ++s)
        if ((*drivenBy)[s] > topCount) { topCount = (*drivenBy)[s]; topSlot = s; }
    UE_LOGI("grab-race: RESULT role=%s mode=%s held=%d/%d driven_by_slot=%d (%d) both_ticks=%d moved=%.0f cm "
            "let_gos=%u heavy=%d pulled=%d | at the end: holds=%d driver_slot=%d", role.c_str(), mode.c_str(), *heldSamples, *samples, topSlot, topCount, *both,
            *moved, *letGos, *heavySeen ? 1 : 0, *pulled, *holds, *driver);
    Result mine;
    mine.held = *heldSamples;
    mine.samples = *samples;
    mine.slot = topSlot;
    mine.slotCount = topCount;
    mine.both = *both;
    mine.moved = static_cast<int>(*moved);
    mine.letGos = static_cast<int>(*letGos);
    mine.heavy = *heavySeen ? 1 : 0;
    mine.pulled = *pulled;
    auto letGo = [&] {
        Step("the let go", [player, prop](std::atomic<int>& d) {
            if (*prop && R::IsLive(*prop)) E::ReleaseMainPlayerGrabIfHolding(*player, *prop);
            d.store(1);
        });
    };
    if (!isHost) {
        PS::Mark("client_result", Format(mine));
        // The host's watch may still be running and the hold outlasts it: the host marks its own result when
        // that watch is over.
        const bool hostDone = PS::Await("host_result");
        letGo();
        if (!hostDone) return;
        UE_LOGI("grab-race: DONE");
        return;
    }
    PS::Mark("host_result");
    // The host's hold outlasts the client's watch: the client's result is written when that watch is over.
    std::string clientText;
    Result theirs;
    const bool got = PS::AwaitText("client_result", clientText);
    letGo();
    if (!got) return;
    if (!Parse(clientText, theirs)) {
        UE_LOGW("grab-race: VERDICT ABORT -- the client's result is unreadable ('%s')", clientText.c_str());
        return;
    }
    const char* winner = "host";
    const char* const failed = Judge(control, mine, theirs, winner);
    // One holder, and yet the rule took nothing: the other grab never ran, so there was no race and no let-go to judge.
    const Result& other = winner[0] == 'h' ? theirs : mine;
    const bool wantsHeavy = coop::config::ReadEnv("VOTVCOOP_RACE_THING") == "heavy";
    if (!failed && !control && (other.letGos < 1 || (wantsHeavy && !other.heavy))) {
        UE_LOGW("grab-race: VERDICT ABORT -- %s; host=%s client=%s",
                other.letGos < 1 ? "nothing was taken out of the other peer's hand" : "the other peer did not carry it as a heavy thing",
                Format(mine).c_str(), Format(theirs).c_str());
        return;
    }
    if (failed) {
        UE_LOGW("grab-race: VERDICT FAIL %s host=%s client=%s", failed, Format(mine).c_str(), Format(theirs).c_str());
    } else {
        UE_LOGI("grab-race: VERDICT PASS winner=%s", winner);
    }
    UE_LOGI("grab-race: DONE");   // after the verdict: a run ends on DONE
}

DWORD WINAPI GrabRaceThread(LPVOID /*arg*/) {
    RunGrabRace();
    return 0;
}

}  // namespace coop::director
