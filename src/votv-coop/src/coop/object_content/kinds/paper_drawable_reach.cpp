// coop/object_content/kinds/paper_drawable_reach.cpp -- who may reach a paper (see paper_drawable.h): the judgement the claim
// class's validator (at the grant) and the kind's mayWrite (at the apply) both ask, on the game thread.
//
// A client's claim and a client's picture are judged by the HOST against its own view of that player: the pose stream's place of
// the puppet (read from the puppet object, no engine call) and the paper's location, read when asked. Both reads are of this
// frame, so no published view is kept. A puppet or a paper the host has no place for is out of reach: the judgement fails
// closed. The host's own slot is never judged (bounds apply to clients).

#include "coop/object_content/kinds/paper_drawable.h"
#include "paper_drawable_detail.h"

#include "coop/object_content/content_dev.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/player/slot_count.h"
#include "ue_wrap/engine/engine.h"

namespace coop::object_content::paper_drawable::impl {

bool WithinReach(const ue_wrap::FVector* body, const ue_wrap::FVector* paper) {
    if (!body || !paper) return false;
    const float dx = body->X - paper->X, dy = body->Y - paper->Y, dz = body->Z - paper->Z;
    return dx * dx + dy * dy + dz * dz <= kReachCm * kReachCm;
}

bool Reaches(int slot, Key key) {
    if (slot < 0 || slot >= coop::players::kMaxPeers) return false;
    if (slot == 0) return true;
    if (dev::Red().reachOff) return true;   // the drill's red (never set in play): every client is within reach
    void* const paper = PaperListed(key);
    if (!paper) return false;
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(static_cast<uint8_t>(slot));
    ue_wrap::FVector body, at;
    if (!rp || !rp->valid() || !rp->TryGetStreamedLocation(body)) return false;
    if (!ue_wrap::engine::TryGetActorLocation(paper, at)) return false;
    return WithinReach(&body, &at);
}

void ReachSelfTest(const std::function<void(bool, const char*)>& check) {
    const ue_wrap::FVector origin{0.f, 0.f, 0.f}, inside{799.f, 0.f, 0.f}, edge{800.f, 0.f, 0.f}, outside{801.f, 0.f, 0.f},
        corner{500.f, 500.f, 500.f};
    check(WithinReach(&origin, &inside) && WithinReach(&origin, &edge), "a player within 8 m of a paper reaches it");
    check(!WithinReach(&origin, &outside), "a player past 8 m of a paper does not");
    check(!WithinReach(&origin, &corner), "the paper's reach is measured in all three axes");
    check(!WithinReach(nullptr, &origin) && !WithinReach(&origin, nullptr), "a place the host has none of is out of a paper's reach");
    check(Reaches(0, 0x77), "the host's own slot is never judged against a paper");
    check(!Reaches(-1, 0x77) && !Reaches(coop::players::kMaxPeers, 0x77), "a slot outside the table is out of a paper's reach");
}

}  // namespace coop::object_content::paper_drawable::impl
