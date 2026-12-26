// coop/dev/erie_drill_measure.cpp -- the Erie drill's measure arm: two facts a later step stands on. See
// coop/dev/erie_drill.h.
//
// MEASURE a (HOST): does a copy built in a guest's puppet's hand from a record of class and name alone stand
// (coop/player/hand_carry), for a food and for a prop that is none. MEASURE c (CLIENT): does a player's press reach an Erie's
// drag it mirrors: the director walks to it, the camera turns until the interaction trace takes it, then the drop key is
// held and let go (the game picks an object up on a held press) and the use key pressed. Each fact is one line; the verdict
// PASS says only that both were measured.

#include "erie_drill_detail.h"

#include "coop/dev/director/director.h"
#include "coop/net/session.h"
#include "coop/player/hand_carry.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"

#include "ue_wrap/actors/save_record.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/engine/engine_pawn.h"

#include <windows.h>

#include <memory>
#include <string>

namespace coop::dev::erie_drill::detail {

namespace E = ue_wrap::engine;
namespace R = ue_wrap::reflection;

namespace {

constexpr float kWalkReachCm = 150.f;
constexpr int kWalkDeadlineS = 120;
constexpr int kTicksPerPose = 6;        // the game settles its trace on a later tick than the camera turns
constexpr float kFanStepDeg = 5.f;
constexpr int kFanPoses = 25;           // five pitches by five yaws
constexpr uint64_t kPressWindowMs = 3000;   // the game's own held press acts well inside this

enum class HS { Start, WaitNamed, WaitVerdict };
HS g_h = HS::Start;
Wait g_hostWait;

enum class CSt { WaitReady, WaitWord, WaitMirror, Walk, Aim, Settle, Held, Done };
CSt g_c = CSt::WaitReady;
Wait g_clientWait;
std::shared_ptr<coop::director::BackgroundWalk> g_walk;
uint32_t g_eid = 0;
int g_pose = 0, g_ticks = 0;
uint64_t g_pressedAt = 0;

void ClientGo(CSt s) {
    g_c = s;
    g_clientWait.Start();
}

void CopyStands(const wchar_t* cls, const wchar_t* name) {
    if (!PropClass(cls)) {
        Fact("MEASURE a: the class %ls did not load", cls);
        return;
    }
    ue_wrap::save_record::SaveRecord record;
    record.className = cls;
    record.names = {{std::wstring(name)}};
    coop::hand_carry::HandScope hand(static_cast<uint8_t>(kSlot), record);
    const bool stands = hand.ok();
    hand.Close();
    Fact("MEASURE a: a copy of %ls built from class and name alone %s; %u prop messages left over its span", cls,
         stands ? "stands" : "does not stand", hand.Published());
}

bool PuppetStands() {
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(static_cast<uint8_t>(kSlot));
    return rp && rp->valid() && rp->HasPose();
}

// The facts of one moment: what the look takes, and what the drag and the hand are.
void Report(const char* when, void* me) {
    void* const drag = MirrorOf(g_eid, kDragType);
    void* const held = coop::hand_carry::LocalHeld();
    Fact("MEASURE c: %s: the drag %s; the trace is %s the drag, lookAtActor is %s it, a selected action %s; the hand holds %ls",
         when, drag ? "stands" : "ended", drag && E::ReadMainPlayerHitActor(me) == drag ? "on" : "off",
         drag && E::ReadMainPlayerLookAtActor(me) == drag ? "on" : "off",
         E::MainPlayerHasSelectedAction(me) ? "stands" : "does not stand",
         held ? R::ClassNameOf(held).c_str() : L"nothing");
}

bool PressDrop(void* me, const wchar_t* event) {
    ue_wrap::ParamFrame pf(R::FindDispatchFunctionCached(R::ClassOf(me), event));
    return pf.valid() && ue_wrap::Call(me, pf);
}

void Aim(void* me) {
    void* const drag = MirrorOf(g_eid, kDragType);
    if (!drag) return Invalid("the drag left this client's world before the press");
    if (E::ReadMainPlayerHitActor(me) == drag) {
        g_ticks = 0;
        ClientGo(CSt::Settle);
        return;
    }
    if (g_ticks++ % kTicksPerPose != 0) return;
    if (g_pose >= kFanPoses) {
        Fact("MEASURE c: no heading of the fan put the interaction trace on the drag");
        return Pass("measured: see the MEASURE lines");
    }
    ue_wrap::FVector at{};
    if (!E::TryGetActorLocation(drag, at)) return Invalid("the drag's place did not read");
    ue_wrap::FRotator r = coop::director::LookAt(E::GetCameraLocation(), at);
    r.Pitch += kFanStepDeg * static_cast<float>(g_pose / 5 - 2);
    r.Yaw += kFanStepDeg * static_cast<float>(g_pose % 5 - 2);
    E::SetControlRotation(E::GetController(me), r);
    ++g_pose;
}

}  // namespace

void MeasureHostTick(coop::net::Session& s) {
    switch (g_h) {
    case HS::Start:
        if (!HostMayStart(s) || !PuppetStands()) return;
        CopyStands(L"prop_food_cheese_C", L"cheese");
        CopyStands(L"prop_crowbar_C", L"crowbar");
        if (!LayDrag()) return Invalid("the Erie drag could not be laid");
        g_h = HS::WaitNamed;
        g_hostWait.Start();
        return;
    case HS::WaitNamed: {
        const Counted n = CountDrags();
        if (!n.eid) {
            g_hostWait.Late("no drag with an element id stood where it was laid");
            return;
        }
        Say(s, kData | n.eid);
        Fact("laid an Erie drag, named to the client as eid %u", n.eid);
        g_h = HS::WaitVerdict;
        g_hostWait.Start();
        return;
    }
    case HS::WaitVerdict:
        g_hostWait.Late("the client never finished its measure", kBoundMs * 3);
        return;
    }
}

void MeasureClientTick(coop::net::Session&) {
    void* const me = coop::players::Registry::Get().Local();
    if (!me || !R::IsLive(me)) return;
    switch (g_c) {
    case CSt::WaitReady:
        if (!ClientMayStart()) return;
        ClientGo(CSt::WaitWord);
        return;
    case CSt::WaitWord:
        g_eid = NamedEid();
        if (!g_eid) {
            g_clientWait.Late("the host never named its drag", kBoundMs * 2);
            return;
        }
        ClientGo(CSt::WaitMirror);
        return;
    case CSt::WaitMirror: {
        void* const drag = MirrorOf(g_eid, kDragType);
        ue_wrap::FVector at{};
        if (!drag || !E::TryGetActorLocation(drag, at)) {
            g_clientWait.Late("the host's drag never stood here as a mirror");
            return;
        }
        g_walk = coop::director::StartBackgroundWalk(at, kWalkReachCm, kWalkDeadlineS);
        if (!g_walk) return Invalid("the walk to the drag did not start");
        Fact("walking to the mirrored drag by the director");
        ClientGo(CSt::Walk);
        return;
    }
    case CSt::Walk:
        if (g_walk && g_walk->state.load() == 1) {
            ClientGo(CSt::Aim);
            return;
        }
        if (g_walk && g_walk->state.load() == 2) return Invalid("the walk to the drag did not arrive");
        g_clientWait.Late("the walk to the drag never ended", static_cast<uint64_t>(kWalkDeadlineS) * 1000 + 30000);
        return;
    case CSt::Aim:
        return Aim(me);
    case CSt::Settle:
        // The selected action settles on a later tick than the trace; a few ticks are given to it, not more.
        if (!E::MainPlayerHasSelectedAction(me) && g_ticks++ < kTicksPerPose * 3) return;
        Report("the look on the drag", me);
        if (!PressDrop(me, L"InpActEvt_drop_K2Node_InputActionEvent_0")) return Invalid("the drop key's press did not dispatch");
        g_pressedAt = ::GetTickCount64();
        ClientGo(CSt::Held);
        return;
    case CSt::Held:
        if (MirrorOf(g_eid, kDragType) && ::GetTickCount64() - g_pressedAt < kPressWindowMs) return;
        if (!PressDrop(me, L"InpActEvt_drop_K2Node_InputActionEvent_1")) return Invalid("the drop key's release did not dispatch");
        Report("after the held drop key", me);
        if (MirrorOf(g_eid, kDragType)) {
            if (!E::CallMainPlayerUseSelectedAction(me)) return Invalid("the use press did not dispatch");
            Report("after the use press", me);
        }
        g_c = CSt::Done;
        return Pass("measured: see the MEASURE lines");
    case CSt::Done:
        return;
    }
}

void MeasureOnDisconnect() {
    if (g_walk) coop::director::CancelBackgroundWalk(*g_walk);
    g_walk.reset();
}

}  // namespace coop::dev::erie_drill::detail
