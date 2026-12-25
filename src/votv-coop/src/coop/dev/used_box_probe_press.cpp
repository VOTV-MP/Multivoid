// coop/dev/used_box_probe_press.cpp -- the two use presses on one box, each said in one line: the level use event
// alone, then the key's press and release with the look on the box. Alt is held from the press to its reading.

#include "used_box_probe_detail.h"

#include "coop/dev/director/aim_fan.h"
#include "coop/dev/director/input_stub.h"

#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_attach.h"
#include "ue_wrap/engine/engine_mainplayer.h"

namespace coop::dev::used_box_probe::detail {

namespace {

namespace E = ue_wrap::engine;
namespace D = coop::director;

D::InputStub g_use38{L"InpActEvt_use_K2Node_InputActionEvent_38"};
D::InputStub g_usePress{L"InpActEvt_use_K2Node_InputActionEvent_41"};
D::InputStub g_useRelease{L"InpActEvt_use_K2Node_InputActionEvent_42"};

bool Holds(void* box) {
    E::MainPlayerGrabState grab{};
    return box && E::ReadMainPlayerGrabState(Me(), grab) && (grab.grabbingActor == box || grab.holdingActor == box);
}

}  // namespace

void Presser::Start(void* box, const char* peer, int which) {
    box_.Set(box);
    peer_ = peer;
    case_ = which;
    aim_ = std::make_shared<D::AimFan>();
    WatchBox(box);
    Go(St::Face);
}

void Presser::Reset() {
    box_.Reset();
    aim_.reset();
    st_ = St::Idle;
}

// One press's line: what was read at the press, and what it left.
bool Presser::Read(const char* event) {
    void* const box = box_.Get();
    const bool there = Live(box);
    const bool holds = there && Holds(box);
    Fact("press peer=%s place=%s alt=%s event=%s look=%d simulates=%d entered=%d holds=%d there=%d off=%.0f", peer_,
         CaseStanding(case_) ? "standing" : "floor", CaseAlt(case_) ? "down" : "up", event, look_ ? 1 : 0,
         simulates_ ? 1 : 0, UseEntries() > entries_ ? 1 : 0, holds ? 1 : 0, there ? 1 : 0, off_);
    if (holds) E::ReleaseMainPlayerGrabIfHolding(Me(), box);
    return there;
}

bool Presser::Tick() {
    void* const box = box_.Get();
    void* const me = Me();
    if (st_ == St::Idle || !me) return st_ == St::Idle;
    // What a press is read against, taken as it is made.
    const auto before = [&] {
        look_ = E::ReadMainPlayerLookAtActor(me) == box;
        simulates_ = E::IsActorRootSimulatingPhysics(box);
        off_ = OffDeg(box);
        entries_ = UseEntries();
        if (!SetAlt(CaseAlt(case_))) Missed(Miss::AltField);
    };
    const auto over = [&] {
        Reset();
        return true;
    };
    ++ticks_;
    switch (st_) {
    case St::Idle: return true;
    case St::Face:
        if (!box) return over();
        if (ticks_ == 1) Face(box);
        if (ticks_ >= kSettle) Go(St::Press38);
        return false;
    case St::Press38:
        if (!box) return over();
        before();
        if (!D::PressInputEvent(me, g_use38)) Missed(Miss::PressStub);
        Go(St::Read38);
        return false;
    case St::Read38:
        if (ticks_ < kSettle) return false;
        {
            const bool there = Read("38");
            SetAlt(false);
            if (!there) return over();   // a box that opened ends its case
        }
        Go(St::Aim);
        return false;
    case St::Aim: {
        if (!box) return over();
        ue_wrap::FVector at{};
        E::TryGetActorLocation(box, at);
        if (aim_->Tick(me, at, E::ReadMainPlayerLookAtActor(me) == box) != D::AimFan::State::Working) Go(St::Press41);
        return false;
    }
    case St::Press41:
        if (!box) return over();
        before();
        if (!D::PressInputEvent(me, g_usePress)) Missed(Miss::PressStub);
        Go(St::Press42);
        return false;
    case St::Press42:
        if (!D::PressInputEvent(me, g_useRelease)) Missed(Miss::PressStub);
        Go(St::Read42);
        return false;
    case St::Read42:
        if (ticks_ < kSettle) return false;
        Read("41+42");
        SetAlt(false);
        return over();
    }
    return false;
}

}  // namespace coop::dev::used_box_probe::detail
