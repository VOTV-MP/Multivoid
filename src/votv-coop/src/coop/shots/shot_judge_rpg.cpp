// coop/shots/shot_judge_rpg.cpp -- see shot_judge_rpg.h.

#include "shot_judge_rpg.h"

#include "coop/dev/rpg_hardening_drill.h"
#include "coop/net/net_clock.h"
#include "coop/net/peer_lag.h"
#include "coop/net/protocol.h"
#include "coop/shots/shot_counters.h"
#include "coop/shots/shot_judge.h"
#include "coop/shots/shot_ring.h"
#include "coop/shots/shot_rows.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/types.h"

namespace coop::shots::judge::rpg_flight {
namespace {

namespace H = dev::rpg_hardening_drill;
namespace PL = coop::net::peer_lag;
using ue_wrap::FVector;

constexpr float kFlightReachSlackCm = 500.0f;

// Poses are unreliable datagrams of the newest sample: one arrives late by the network's jitter at most, which the round
// trip bounds, plus this for the host's own frame.
constexpr float kPoseJitterMs = 250.0f;

FVector At(const net::RpgRocketPose& pose) { return {pose.pos[0], pose.pos[1], pose.pos[2]}; }

bool Note(bool& noted, uint64_t& counter) {
    if (noted) return false;
    noted = true;
    ++counter;
    return true;
}

}  // namespace

const char* WhyName(Why why) {
    switch (why) {
    case Why::Envelope: return "outside its flight envelope";
    case Why::Step: return "a leap from its last pose";
    default: return "none";
    }
}

Why Judge(ring::Entry& e, const net::RpgRocketPose& pose, uint64_t nowMs, float rttMs, bool& first) {
    const float speed = FindRow(kRpgRow)->speedCmS;
    const float sinceShot = static_cast<float>(nowMs - e.judgedAtMs) + rttMs + PL::kRetransmitSlackMs;
    if (!(PL::Dist(At(pose), e.origin) <= speed * sinceShot / 1000.f + kFlightReachSlackCm) &&
        !H::Red(H::Fault::Envelope)) {  // [dev] the envelope arm's red
        first = Note(e.rpgEnvelopeNoted, detail::MutCounters().rpgEnvelopeRefused);
        return Why::Envelope;
    }
    if (e.rpgHaveLast) {
        const float sinceLast = static_cast<float>(nowMs - e.rpgLastMs) + rttMs + kPoseJitterMs;
        if (!(PL::Dist(At(pose), e.rpgLast) <= speed * sinceLast / 1000.f + kFlightReachSlackCm) &&
            !H::Red(H::Fault::PoseStep)) {  // [dev] the pose_step arm's red
            first = Note(e.rpgStepNoted, detail::MutCounters().rpgStepRefused);
            return Why::Step;
        }
    }
    for (int i = 0; i < 3; ++i) e.rpgLast[i] = pose.pos[i];
    e.rpgLastMs = nowMs;
    e.rpgHaveLast = true;
    return Why::None;
}

}  // namespace coop::shots::judge::rpg_flight

namespace coop::shots::judge {

// The envelope arm or the pose_step arm on an entry of its own, through the judge the host runs on every client pose.
dev::rpg_hardening_drill::Verdict CheckRpgFlightForDrill(bool step) {
    using dev::rpg_hardening_drill::Verdict;
    using rpg_flight::Why;
    ring::Entry entry{};
    entry.seq = 1;
    entry.row = kRpgRow;
    entry.judgedAtMs = net::NowMs();
    const uint64_t t = entry.judgedAtMs;
    bool first = false;
    auto& counters = detail::MutCounters();
    const auto before = step ? counters.rpgStepRefused : counters.rpgEnvelopeRefused;
    net::RpgRocketPose pose{entry.seq, {100.f, 0.f, 0.f}, {}};
    bool ok = false;
    if (!step) {
        pose.pos[0] = 1000000.f;
        const bool firstOut = rpg_flight::Judge(entry, pose, t, 0.f, first) == Why::Envelope;
        const bool repeated = rpg_flight::Judge(entry, pose, t, 0.f, first) == Why::Envelope && !first;
        pose.pos[0] = 100.f;
        const bool recovered = rpg_flight::Judge(entry, pose, t, 0.f, first) == Why::None;
        ok = firstOut && repeated && recovered;
        UE_LOGI("[RPG-HARDENING] envelope refused=%d repeated=%d recovered=%d", firstOut, repeated, recovered);
    } else {
        // 33 ms after a pose, 3000 cm on is inside the envelope (5000 cm/s for 1 s of slack) and past the step (about
        // 1900 cm); 150 cm on is a rocket's own step.
        const bool taken = rpg_flight::Judge(entry, pose, t, 0.f, first) == Why::None;
        pose.pos[0] = 3100.f;
        const bool leap = rpg_flight::Judge(entry, pose, t + 33, 0.f, first) == Why::Step;
        pose.pos[0] = 250.f;
        const bool onward = rpg_flight::Judge(entry, pose, t + 66, 0.f, first) == Why::None;
        ok = taken && leap && onward;
        UE_LOGI("[RPG-HARDENING] step taken=%d leap_refused=%d onward=%d", taken, leap, onward);
    }
    auto& counter = step ? counters.rpgStepRefused : counters.rpgEnvelopeRefused;
    const auto counted = counter - before;
    counter = before;
    UE_LOGI("[RPG-HARDENING] %s counted=%llu", step ? "step" : "envelope", static_cast<unsigned long long>(counted));
    return ok && counted == 1 ? Verdict::Pass : Verdict::Fail;
}

}  // namespace coop::shots::judge
