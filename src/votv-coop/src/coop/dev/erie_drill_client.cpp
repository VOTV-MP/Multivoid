// coop/dev/erie_drill_client.cpp -- the client's half of the Erie drill's arms that judge what a client sees: mirror, join,
// join-drag and saved. The other half is erie_drill_host.cpp. See coop/dev/erie_drill.h.
//
// It waits for the host's Erie (join-drag: drag) to stand here as a mirror, and the hold's copy to be gone, counts the
// instances of its world, and in the mirror arm burns its copy.

#include "erie_drill_detail.h"

#include "coop/net/session.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/reflection.h"

namespace coop::dev::erie_drill::detail {

namespace R = ue_wrap::reflection;

namespace {

enum class CSt { WaitReady, WaitWord, WaitMirror, Finished };
CSt g_c = CSt::WaitReady;
uint32_t g_eid = 0;
Wait g_wait;

bool Drag() { return CurrentArm() == Arm::JoinDrag; }
void* Copy() { return MirrorOf(g_eid, Drag() ? kDragType : kErieType); }

void Go(CSt s) {
    g_c = s;
    g_wait.Start();
}

// The mirror arm's second half: the copy's own fireDamage past its life, the burn that on every machine running it mints a
// trash clump and ends that machine's Erie. Refused on a client, the copy stands; a copy that ended ran it here.
void Burn(void* copy) {
    ue_wrap::ParamFrame pf(R::FindDispatchFunctionCached(R::ClassOf(copy), L"fireDamage"));
    if (!pf.valid()) return Invalid("the copy has no fireDamage");
    pf.Set<float>(L"damage", 100000.f);
    if (!ue_wrap::Call(copy, pf)) return Invalid("the copy's fireDamage did not run");
    const bool stands = Copy() != nullptr;
    Fact("the copy's fireDamage past its life ran; the copy %s", stands ? "stands" : "ended");
    if (!stands) return Fail("this client's copy of the host's Erie burned out on its own");
    Pass("the client holds the host's Erie as its one living Erie, and its copy stands through the burn");
}

// One instance in this world, the host's mirror.
void Judge(void* copy) {
    const Counted n = Drag() ? CountDrags() : CountLiving();
    const char* const what = Drag() ? "Erie drag" : "living Erie";
    Fact("the host's %s eid %u stands here; in this world: %d, %d of them no element names", what, g_eid, n.all, n.unnamed);
    if (n.unnamed > 0) return Fail("this client holds %d %s of its own beside the host's", n.unnamed, what);
    if (n.all != 1) return Invalid("this world holds %d named ones, not the one the drill laid", n.all);
    if (CurrentArm() == Arm::Mirror) return Burn(copy);
    Pass("the joiner holds the host's one as a mirror and none of its own");
}

}  // namespace

void LookClientTick(coop::net::Session&) {
    switch (g_c) {
    case CSt::WaitReady:
        if (!ClientMayStart()) return;
        Fact("in the host's world");
        Go(CSt::WaitWord);
        return;
    case CSt::WaitWord:
        g_eid = NamedEid();
        if (!g_eid) {
            // saved: the host's word with no name is said once this client's join is over, so what stands here is final.
            if (CurrentArm() == Arm::Saved && Heard(kGo)) {
                const Counted n = CountLiving();
                g_c = CSt::Finished;
                return Fail("the host's standing Erie never reached this client: it holds %d living Erie, %d of them its own",
                            n.all, n.unnamed);
            }
            g_wait.Late("the host never named its Erie", kBoundMs * 2);
            return;
        }
        Go(CSt::WaitMirror);
        return;
    case CSt::WaitMirror: {
        void* const copy = Copy();
        // A hold copy still standing is one the host's destroy of its hold has not reached yet.
        if (!copy || CountClass(L"prop_erieHold_C") > 0) {
            g_wait.Late("the host's Erie never stood here as a mirror");
            return;
        }
        g_c = CSt::Finished;
        Judge(copy);
        return;
    }
    case CSt::Finished:
        return;
    }
}

}  // namespace coop::dev::erie_drill::detail
