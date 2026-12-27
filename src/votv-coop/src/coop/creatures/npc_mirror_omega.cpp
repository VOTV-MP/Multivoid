// coop/creatures/npc_mirror_omega.cpp -- see npc_mirror_omega.h.

#include "npc_mirror_omega.h"

#include "coop/dev/omega_red.h"  // [dev] the red arms of the Omega's copy

#include "ue_wrap/actors/kerfur.h"
#include "ue_wrap/core/log.h"

namespace coop::npc_mirror_omega {

namespace K = ue_wrap::kerfur;

bool SetUp(void* actor, bool adopted) {
    // [dev] omega_red=row: the copy ran its own BeginPlay, as a twin did.
    if (adopted || coop::dev::omega_red::RowOff()) {
        const bool cleared = K::ClearOwnTimers(actor);
        // A twin its save made sentient has had its material made anew since, without the glow, and the look brings none:
        // its value is the twin's already.
        return (!K::ReadSentient(actor) || K::ShowSentient(actor)) && cleared;
    }
    // BeginPlay's steps in its order, `anim` apart, which the row's animClass keeps. Its list of kerfurs is read by
    // nobody, and a copy takes no timers.
    bool ran = K::WriteGamemode(actor);
    ran = K::SetUpHeadCamera(actor) && ran;
    return K::MakeFace(actor) && ran;
}

void OnEnd(void* actor) {
    if (coop::dev::omega_red::RowOff()) return;  // [dev] its own ReceiveDestroyed runs
    // The object first: the guest's own "take the object" runs on the copy alone, and its item comes back here.
    const bool dropped = K::DropHeld(actor);
    const bool faceGone = K::DestroyFace(actor);
    if (!dropped || !faceGone)
        UE_LOGW("npc_mirror_omega: a copy's end did not run whole (held object dropped=%d, face destroyed=%d)",
                dropped ? 1 : 0, faceGone ? 1 : 0);
}

void ShownSentient(void* actor, int32_t value) {
    if (value != 1) return;
    if (!K::ShowSentient(actor)) UE_LOGW("npc_mirror_omega: a copy was not shown sentient whole");
}

// makeFace makes the face of the copy's `type`; the murder mode's face is angry, which the new one is told again.
void ShownFaceType(void* actor, int32_t /*value*/) {
    bool ran = K::DestroyFace(actor);
    ran = K::MakeFace(actor) && ran;
    if (K::ReadKill(actor)) ran = K::SetFaceAngry(actor) && ran;
    if (!ran) UE_LOGW("npc_mirror_omega: a copy's face was not remade whole");
}

// What startKill shows of the kerfur. Its program's window (kerfurEXE) is the show lane's: its Activate is relayed.
void ShownKill(void* actor, int32_t value) {
    if (value != 1) return;
    bool ran = K::ShowKillMesh(actor);
    ran = K::SetFaceAngry(actor) && ran;
    if (!ran) UE_LOGW("npc_mirror_omega: a copy was not shown in the murder mode whole");
}

}  // namespace coop::npc_mirror_omega
