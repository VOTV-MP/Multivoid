// RPG poses cross the game thread on the same per-occupant stores as hand poses, but relay only after judgement.
#include "coop/net/session_rpg.h"

#include "coop/net/packet_header.h"
#include "coop/net/session.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/rpg_hardening_drill.h"

#include "ue_wrap/core/log.h"

#include <steam/steamnetworkingsockets.h>

#include <atomic>
#include <cmath>
#include <cstring>
#include <limits>
#include <mutex>

namespace coop::net {
namespace {

constexpr int kFixedBytes = sizeof(PacketHeader) + offsetof(RpgPoseBody, rockets);

int PacketSize(uint8_t count) { return kFixedBytes + count * static_cast<int>(sizeof(RpgRocketPose)); }

bool ValidVector(const float (&values)[3], float limit) {
    for (float value : values)
        if (!std::isfinite(value) || std::fabs(value) > limit) return false;
    return true;
}

std::atomic<bool> g_rotationCheckOff{false};

bool Valid(const RpgPoseBody& pose, int bytes, bool fromClient) {
    const bool rotationOff = g_rotationCheckOff.load(std::memory_order_relaxed);  // [dev] the malformed arm's red
    if (pose.group >= kRpgPoseGroups || pose.count > kRpgPoseRowsPerGroup || bytes != PacketSize(pose.count) ||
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
void OfferDrillPose(net::StreamSlot<net::RpgPoseBody>& store, uint32_t seq, const net::RpgPoseBody& pose) {
    // Only a measuring client runs this hook. Each new receiver starts with a fresh socket thread.
    struct Injection { unsigned n = 0; uint32_t delayedSeq = 0; net::RpgPoseBody delayed{}; };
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

void SetRpgRotationCheckOffForDrill(bool on) { g_rotationCheckOff.store(on); }

dev::rpg_hardening_drill::Verdict CheckRpgPacketForDrill() {
    using dev::rpg_hardening_drill::Verdict;
    RpgPoseBody body{};
    const auto accepts = [&](int bytes, bool fromClient = true) { return Valid(body, bytes, fromClient); };
    body.count = 2;
    body.rockets[0].shotSeq = 1;
    body.rockets[1].shotSeq = 2;
    const int bytes = PacketSize(body.count);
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

int RpgWire::SampleIntervalMs(const Session& s) {
    return s.cfg_.sendHz > 0 ? (1000 + s.cfg_.sendHz - 1) / s.cfg_.sendHz : 33;
}

bool RpgWire::Send(Session& s, int shooter, int to, const RpgPoseBody& pose) {
    if (to < 0 || to >= kMaxPeers || !s.IsSlotWorldReady(to)) return false;
    const uint32_t conn = s.peerConns_[to].load();
    auto* sockets = SteamNetworkingSockets();
    if (!conn || !sockets) return false;
    RpgPosePacket packet{};
    WriteHeader(packet.header, MsgType::RpgPose, s.sendSeq_.fetch_add(1), s.ownEpoch_);
    if (s.role() == Role::Host) {
        packet.header.senderSlot = static_cast<uint8_t>(shooter);
        packet.header.originContext = s.originContext_.Stamp(shooter);
    }
    packet.body = pose;
    const int bytes = PacketSize(pose.count);
    if (sockets->SendMessageToConnection(conn, &packet, bytes, k_nSteamNetworkingSend_UnreliableNoDelay, nullptr) !=
        k_EResultOK) return false;
    net_stats::AddSent(static_cast<uint32_t>(bytes));
    s.admission_.NoteHanded(to, bytes);
    s.rateControl_.NoteUnreliableQueued(to, bytes);
    return true;
}

void RpgWire::Store(Session& s, int shooter, const void* data, int len, uint32_t seq) {
    const bool onHost = s.role() == Role::Host;
    if (onHost && (shooter == 0 || !s.IsSlotWorldReady(shooter))) return;
    RpgPosePacket packet{};
    if (len >= kFixedBytes && len <= static_cast<int>(sizeof(packet))) {
        std::memcpy(&packet, data, static_cast<size_t>(len));
        if (Valid(packet.body, len, onHost)) {
            std::lock_guard<std::mutex> lock(s.remoteMutex_);
            if (onHost || s.originContext_.Accepts(shooter, packet.header.originContext)) {
                auto& store = s.origin_[shooter].rpg[packet.body.group];
                if (!onHost && shooter == 0 && packet.body.count && InjectDrillFaults())
                    OfferDrillPose(store, seq, packet.body);
                else
                    store.Offer(seq, packet.body);
            }
            return;
        }
    }
    static std::atomic<uint32_t> malformed{0};
    const uint32_t count = ++malformed;
    // Said at the first and then at each doubling.
    if ((count & (count - 1)) == 0)
        UE_LOGW("rpg: refused malformed pose from slot %d (#%u)", shooter, count);
}

bool RpgWire::Take(Session& s, int shooter, int group, RpgPoseBody& out) {
    std::lock_guard<std::mutex> lock(s.remoteMutex_);
    return s.origin_[shooter].rpg[group].Take(out);
}

}  // namespace coop::net
