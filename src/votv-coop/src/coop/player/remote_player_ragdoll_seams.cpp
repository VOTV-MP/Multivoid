// coop/player/remote_player_ragdoll_seams.cpp -- the puppet's three seams onto its ragdoll display: the pose stream in, the
// identity of the body it shows, and the bone its head anchor reads (RemotePlayer, second translation unit).

#include "coop/player/remote_player.h"

#include "ue_wrap/actors/puppet.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"

namespace coop {

namespace R = ue_wrap::reflection;
namespace E = ue_wrap::engine;
namespace Pup = ue_wrap::puppet;

bool RemotePlayer::OwnsBody(void* actor) const {
    if (!actor) return false;
    if (actor_ == actor) return true;
    return ragdoll_.OwnsBody(actor);
}

void RemotePlayer::SetRagdollPose(const coop::net::RagdollPoseSnapshot& snap) {
    // The ragdoll physics stream (coop/player/peer_ragdoll.h): the first packet after the bit's edge completes the rise, the
    // rest drive the display. Applied to a live display it marks dirty, so ApplyToEngine keeps running its ragdoll head. A
    // rise that failed, or timed out while pending, tells the seat owner, which applies the seat change the pending display
    // swallowed and seats the puppet again.
    switch (ragdoll_.SetPose(snap, actor_, internalIdx_, slot_)) {
    case PeerRagdoll::PoseResult::Shown:
        dirty_ = true;
        break;
    case PeerRagdoll::PoseResult::GaveUp:
        NoteRagdollStopped();
        break;
    case PeerRagdoll::PoseResult::NotShown:
        break;
    }
}

// The head bone of whatever mesh renders the peer right now: the simulating mesh of the displayed fall (the plush's, or the
// puppet's own `Mesh` under a body; the actor does not follow it, which is why a pivot anchor went wild in a flop), else the
// visible skin mesh (the native kel, the built-in skins and the converted client models all carry a head bone). One
// GetSocketLocation dispatch. False when no bone reads.
bool RemotePlayer::TryReadHeadBone(ue_wrap::FVector& raw) const {
    raw = {};
    if (!valid()) return false;
    void* mesh = ragdoll_.FlopComponent();
    if (!mesh) mesh = Pup::GetSkeletalMeshComponent(actor_);
    return mesh && R::IsLive(mesh) && E::GetBoneWorldLocationByName(mesh, L"head", raw);
}

}  // namespace coop
