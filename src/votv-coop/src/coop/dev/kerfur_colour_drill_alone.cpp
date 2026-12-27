// coop/dev/kerfur_colour_drill_alone.cpp -- see coop/dev/kerfur_colour_drill.h: the alone arm, a host no guest has
// joined. Its own presses give a kerfur a marked disc and take it back as in the game alone. Each press is judged as it
// returns.

#include "kerfur_colour_drill_steps.h"  // co-located private header (src tree, not include/)

#include "coop/creatures/npc_sync.h"  // GetDevSpawnRefs
#include "coop/net/session.h"
#include "coop/session/host_world_settle.h"

#include "ue_wrap/actors/kerfur.h"
#include "ue_wrap/engine/engine_mainplayer.h"

namespace coop::dev::kerfur_colour_drill::detail {
namespace {

namespace E = ue_wrap::engine;
namespace K = ue_wrap::kerfur;
namespace S = coop::dev::kerfur_colour_drill::detail::steps;

bool HandRead(void* me, void*& item) {
    E::MainPlayerGrabState hands{};
    if (!E::ReadMainPlayerGrabState(me, hands)) return false;
    item = hands.holdingActor;
    return true;
}

}  // namespace

void AloneBegin() {
    coop::npc_sync::DevSpawnRefs refs;
    void* const me = Me();
    if (!me || !coop::host_world_settle::Settled() || !coop::npc_sync::GetDevSpawnRefs(refs) || !AwardWatchLive()) return;
    if (Sess()->connected()) return Invalid("a guest is in, the host is not alone");
    void* const omega = S::Spawn(kOmega, 200.f, 0.f);
    void* item = nullptr;
    if (!omega || !HoldNew(me, kDisc, true)) return Invalid("no kerfur, or no marked disc in the hand");
    const size_t discs = Live(kDisc).size();
    if (!K::RunActionName(omega, me, L"take_object") || !HandRead(me, item)) return Invalid("the give did not run");
    void* const held = K::HeldObject(omega);
    if (item || !held || !IsMarked(held))
        return Fail("alone: the host's give left the hand %s and the kerfur with %s", item ? "full" : "empty",
                    held ? "another disc" : "nothing");
    if (!K::RunActionName(omega, me, L"take_object") || !HandRead(me, item)) return Invalid("the take back did not run");
    if (K::HeldObject(omega) || !item || !IsMarked(item))
        return Fail("alone: the host's take back left the kerfur with %s and the hand with %s",
                    K::HeldObject(omega) ? "something" : "nothing", item ? "another item" : "nothing");
    if (Live(kDisc).size() != discs)
        return Fail("alone: %zu red discs before the give, %zu after the take back", discs, Live(kDisc).size());
    Pass("alone: with no guest the host's kerfur took the marked disc from its hand and gave it back into it");
}

}  // namespace coop::dev::kerfur_colour_drill::detail
