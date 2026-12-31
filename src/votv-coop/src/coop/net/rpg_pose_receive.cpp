// coop/net/rpg_pose_receive.cpp -- see coop/net/rpg_pose_receive.h.
#include "coop/net/rpg_pose_receive.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/rpg_hardening_drill.h"

#include "ue_wrap/core/log.h"

#include <atomic>
#include <cmath>
#include <cstring>
#include <limits>

namespace coop::net {
namespace {

bool ValidVector(const float (&values)[3], float limit) {
    for (float value : values)
        if (!std::isfinite(value) || std::fabs(value) > limit) return false;
    return true;
}

std::atomic<bool> g_rotationCheckOff{false};

bool Valid(const RpgPoseBody& pose, int bytes, bool fromClient) {
    const bool rotationOff = g_rotationCheckOff.load(std::memory_order_relaxed);  // [dev] the malformed arm's red
    if (pose.group >= kRpgPoseGroups || pose.count > kRpgPoseRowsPerGroup || bytes != RpgPacketBytes(pose.count) ||
        pose.pad != 0 || pose.laserState > RpgLaser::Unavailable ||
        (pose.group != 0 && pose.laserState != RpgLaser::Off)) return false;
    const float positionLimit = fromClient ? kMaxCoord : std::numeric_limits<float>::max();
    if (pose.laserState == RpgLaser::On && !ValidVector(pose.laser, positionLimit)) return false;
    for (int i = 0; i < pose.count; ++i) {
        const RpgRocketPose& rocket = pose.rockets[i];
        if (!rocket.shotSeq || !ValidVector(rocket.pos, positionLimit) ||
            (!rotationOff && !ValidVector(rocket.rot, 180.f))) return false;
        for (int j = 0; j < i; ++j)
            if (pose.rockets[j].shotSeq == rocket.shotSeq) return false;
    }
    return true;
}

bool InjectDrillFaults() {
    static const auto mode = config::ResolveString(config_registry::rows::rpg_guidance_drill);
    static const bool enabled = mode == "flight" || mode == "red";
    return enabled;
}

void OfferDrillPose(StreamSlot<RpgPoseBody>& store, uint32_t seq, const RpgPoseBody& pose) {
    // Only a measuring client runs this hook. Each new receiver starts with a fresh socket thread.
    struct Injection { unsigned n = 0; uint32_t delayedSeq = 0; RpgPoseBody delayed{}; };
    static thread_local Injection injection;
    ++injection.n;
    if (injection.n == 4) {
        UE_LOGI("[RPG-DRILL] drop sample=%u", pose.sample);
        return;
    }
    if (injection.n == 6) {
        injection.delayedSeq = seq;
        injection.delayed = pose;
        return;
    }
    const bool accepted = store.Offer(seq, pose);
    if (injection.n == 7) {
        const bool stale = store.Offer(injection.delayedSeq, injection.delayed);
        UE_LOGI("[RPG-DRILL] reorder newer=%u accepted=%d older=%u accepted=%d",
                pose.sample, int(accepted), injection.delayed.sample, int(stale));
        if (!accepted || stale) UE_LOGW("[RPG-DRILL] FAIL reordered delivery");
    }
}

}  // namespace

bool ReadRpgPose(const void* data, int len, bool fromClient, int shooter, RpgPosePacket& out) {
    if (len >= kRpgPacketFixedBytes && len <= static_cast<int>(sizeof(out))) {
        std::memcpy(&out, data, static_cast<size_t>(len));
        if (Valid(out.body, len, fromClient)) return true;
    }
    static std::atomic<uint32_t> malformed{0};
    const uint32_t count = ++malformed;
    if ((count & (count - 1)) == 0)
        UE_LOGW("rpg: refused malformed pose from slot %d (#%u)", shooter, count);
    return false;
}

void OfferRpgPose(StreamSlot<RpgPoseBody>& store, uint32_t seq, const RpgPoseBody& pose, bool fromHostGun) {
    if (fromHostGun && pose.count && InjectDrillFaults()) OfferDrillPose(store, seq, pose);
    else store.Offer(seq, pose);
}

void SetRpgRotationCheckOffForDrill(bool on) { g_rotationCheckOff.store(on); }

dev::rpg_hardening_drill::Verdict CheckRpgPacketForDrill() {
    using dev::rpg_hardening_drill::Verdict;
    RpgPoseBody body{};
    const auto accepts = [&](int bytes, bool fromClient = true) { return Valid(body, bytes, fromClient); };
    body.count = 2;
    body.rockets[0].shotSeq = 1;
    body.rockets[1].shotSeq = 2;
    const int bytes = RpgPacketBytes(body.count);
    if (!accepts(bytes)) return Verdict::Invalid;
    if (accepts(bytes - 1) || accepts(bytes + 1)) return Verdict::Fail;
    body.rockets[1].shotSeq = 1;
    if (accepts(bytes)) return Verdict::Fail;
    body.rockets[1].shotSeq = 2;
    body.rockets[1].pos[1] = 2.f * kMaxCoord;
    if (accepts(bytes) || !accepts(bytes, false)) return Verdict::Fail;
    body.rockets[1].pos[1] = 0.f;
    body.rockets[1].rot[2] = std::numeric_limits<float>::quiet_NaN();
    if (accepts(bytes) || accepts(bytes, false)) return Verdict::Fail;
    body.rockets[1].rot[2] = 180.1f;
    if (accepts(bytes) || accepts(bytes, false)) return Verdict::Fail;
    body.rockets[1].rot[2] = 180.f;
    body.group = 1;
    body.laserState = RpgLaser::On;
    if (accepts(bytes)) return Verdict::Fail;
    body.laserState = RpgLaser::Off;
    return accepts(bytes) ? Verdict::Pass : Verdict::Fail;
}

}  // namespace coop::net
