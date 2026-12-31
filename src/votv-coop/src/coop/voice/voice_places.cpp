// coop/voice/voice_places.cpp -- see coop/voice/voice_places.h.

#include "coop/voice/voice_places.h"

#include "coop/interactables/atv_sync.h"
#include "coop/net/session.h"
#include "coop/player/hand_carry.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/props/remote_prop.h"
#include "coop/voice/voice_gain.h"
#include "coop/voice/voice_playback.h"
#include "coop/voice/voice_walls.h"

#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/engine/engine_pawn.h"

#include <cmath>

namespace coop::voice::places {
namespace {

// The ears: the view's own place and yaw, where the engine hears the game's sounds from, so a voice's loudness, side and walls agree
// with its panning (a lean, a seat, a crouch and a free camera included). Without a camera, the body's.
bool ReadEars(void* local, ue_wrap::FVector& at, float& yaw) {
    at = ue_wrap::engine::GetCameraLocation();   // zero when it did not read, which no view is at
    if (at.X != 0.f || at.Y != 0.f || at.Z != 0.f) {
        yaw = ue_wrap::engine::GetCameraRotation().Yaw;
        return true;
    }
    ue_wrap::FRotator r{};
    if (!ue_wrap::engine::TryGetActorLocation(local, at) || !ue_wrap::engine::TryGetActorRotation(local, r)) return false;
    at.Z += 65.f;   // the capsule's centre to the head
    yaw = r.Yaw;
    return true;
}

}  // namespace

void Place(Playback& playback, const bool (&speaks)[kChannels], uint8_t localSlot, bool loopback) {
    auto& reg = coop::players::Registry::Get();
    void* const local = reg.Local();
    if (!local) return;
    bool any = loopback;
    bool heard[kChannels] = {};
    for (int channel = 0; channel < kChannels; ++channel) {
        heard[channel] = channel != MouthOf(localSlot) && (speaks[channel] || playback.IsTalking(channel));
        any = any || heard[channel];
    }
    if (!any) return;
    ue_wrap::FVector ear{};
    float yaw = 0.f;
    if (!ReadEars(local, ear, yaw)) return;
    playback.SetListener(ear.X, ear.Y, ear.Z, yaw);
    if (loopback && localSlot != coop::players::kPeerIdUnknown)
        playback.SetSpeaker(MouthOf(localSlot), ear.X, ear.Y, ear.Z, true);

    const bool walls = playback.Walls();
    void* bodies[coop::net::kMaxPeers] = {};
    ue_wrap::FVector heads[coop::net::kMaxPeers] = {};
    // Every heard mouth is placed; `heard` stays set only for those a wall can matter for.
    for (int slot = 0; slot < coop::net::kMaxPeers; ++slot) {
        const int channel = MouthOf(slot);
        if (!heard[channel]) continue;
        coop::RemotePlayer* const rp = reg.Puppet(static_cast<uint8_t>(slot));
        if (!rp || !rp->GetActor()) {
            playback.SetSpeaker(channel, 0, 0, 0, false);
            coop::voice::walls::Reset(channel);
            heard[channel] = false;
            continue;
        }
        ue_wrap::FVector head{};
        if (!rp->TryGetHeadPosition(head)) {
            heard[channel] = false;
            continue;
        }
        playback.SetSpeaker(channel, head.X, head.Y, head.Z, true);
        const float dx = head.X - ear.X, dy = head.Y - ear.Y, dz = head.Z - ear.Z;
        const bool whispering = playback.Whispering(channel);
        const float range = playback.DistanceCm();
        // No wall is asked about for a voice that has no distance either (an unlimited range, the radio) or is out of reach.
        if (!walls || !coop::voice::HasReach(range, whispering) || playback.IsOnRadio(channel) ||
            coop::voice::DistanceGain(std::sqrt(dx * dx + dy * dy + dz * dz), dz, range, whispering, walls) <= 0.f) {
            playback.SetObstruction(channel, 0.f);
            coop::voice::walls::Reset(channel);
            heard[channel] = false;
            continue;
        }
        bodies[slot] = rp->GetActor();
        heads[slot] = head;
    }
    // A toy has no place yet, so no wall is asked about it: left in `heard`, it would take the turn and never use it.
    for (int slot = 0; slot < coop::net::kMaxPeers; ++slot) heard[ToyOf(slot)] = false;
    // One speaker is traced a tick (coop/voice/voice_walls); the others ease toward their last answer.
    const int due = coop::voice::walls::Due(heard);
    for (int slot = 0; slot < coop::net::kMaxPeers; ++slot) {
        const int channel = MouthOf(slot);
        if (!heard[channel]) continue;
        void* ignore[7];
        int n = 0;
        if (channel == due) {   // what either player holds or drives is not between them
            ignore[n++] = bodies[slot];
            if (void* held = coop::remote_prop::DrivenActorOf(slot)) ignore[n++] = held;
            ue_wrap::engine::MainPlayerGrabState theirs{};   // the host carries a client's clump in the hand of its puppet
            if (ue_wrap::engine::ReadMainPlayerGrabState(bodies[slot], theirs) && theirs.grabbingActor) ignore[n++] = theirs.grabbingActor;
            if (void* seat = coop::atv_sync::ActorSeatedBy(static_cast<uint8_t>(slot))) ignore[n++] = seat;
            if (void* held = coop::hand_carry::LocalHeld()) ignore[n++] = held;
            ue_wrap::engine::MainPlayerGrabState grab{};
            if (ue_wrap::engine::ReadMainPlayerGrabState(local, grab) && grab.grabbingActor) ignore[n++] = grab.grabbingActor;
            if (localSlot != coop::players::kPeerIdUnknown)
                if (void* seat = coop::atv_sync::ActorSeatedBy(localSlot)) ignore[n++] = seat;
        }
        playback.SetObstruction(channel, coop::voice::walls::Update(channel, local, ear, heads[slot], ignore, n, channel == due));
    }
}

}  // namespace coop::voice::places
