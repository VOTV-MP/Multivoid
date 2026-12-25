// coop/dev/opening_drill_press.cpp -- one whole tap of the use key on a box or a burger: the look is found first, then
// 38, 41 and 42 go in one game-thread tick, so the release always comes before any answer. Alt is held across the tap.

#include "opening_drill_detail.h"

#include "coop/dev/director/aim_fan.h"
#include "coop/dev/director/input_stub.h"
#include "coop/net/protocol.h"
#include "coop/props/prop_act_port_dev.h"
#include "coop/props/prop_act_request.h"

#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_mainplayer.h"

#include <algorithm>

namespace coop::dev::opening_drill::detail {

namespace {

namespace E = ue_wrap::engine;
namespace D = coop::director;
namespace KD = coop::prop_act_kit::dev;

D::InputStub g_use38{L"InpActEvt_use_K2Node_InputActionEvent_38"};
D::InputStub g_usePress{L"InpActEvt_use_K2Node_InputActionEvent_41"};
D::InputStub g_useRelease{L"InpActEvt_use_K2Node_InputActionEvent_42"};

}  // namespace

void Presser::Start(void* target, uint32_t eid, Tap tap) {
    target_.Set(target);
    aim_ = std::make_shared<D::AimFan>();
    eid_ = eid;
    tap_ = tap;
    faced_ = said_ = false;
    result_ = Tapped{};
    WatchTarget(target);
}

void Presser::Reset() {
    target_.Reset();
    aim_.reset();
    faced_ = said_ = false;
    result_ = Tapped{};
}

bool Presser::Tick() {
    void* const target = target_.Get();
    void* const me = Me();
    if (!target || !me || !aim_) {
        Invalid(Miss::NeverCopied);
        return false;
    }
    if (!faced_) {
        Face(target);
        faced_ = true;
        return false;
    }
    ue_wrap::FVector at{};
    E::TryGetActorLocation(target, at);
    // The look is what the release takes (a burger is opened by it), the level line what 38 opens: a box needs both.
    const bool line = !IsBox(target) || UseLineHit() == target;
    const bool looks = line && E::ReadMainPlayerLookAtActor(me) == target && OffDeg(target) <= kBodyOffDeg;
    if (!looks && !said_ && aim_->Poses() == 2) {   // what the pose straight at the target met
        said_ = true;
        SayLook(target);
    }
    const D::AimFan::State state = aim_->Tick(me, at, looks);
    if (state == D::AimFan::State::Failed) {
        ue_wrap::FVector mine{};
        E::TryGetActorLocation(me, mine);
        Fact("no aim: line=%d off=%.0f target (%.0f,%.0f,%.0f) from me", line ? 1 : 0, OffDeg(target), at.X - mine.X,
             at.Y - mine.Y, at.Z - mine.Z);
        Invalid(line ? Miss::Aim : Miss::LineMissed);
    }
    if (state != D::AimFan::State::Aimed) return false;

    const bool alt = tap_ != Tap::Plain;
    const float off = OffDeg(target);   // before the tap, which may end the target
    std::vector<void*> before;
    Items(before);
    const uint32_t entries = Entries(), asked = KD::Read().asked;
    if (!SetAlt(alt)) {
        Invalid(Miss::AltField);
        return false;
    }
    bool ran = D::PressInputEvent(me, g_use38);
    if (tap_ == Tap::AltTwice) ran = D::PressInputEvent(me, g_use38) && ran;
    ran = D::PressInputEvent(me, g_usePress) && ran;
    ran = D::PressInputEvent(me, g_useRelease) && ran;
    SetAlt(false);
    BornNear(before, nullptr, result_.born);
    result_.entries = Entries() - entries;
    result_.asks = KD::Read().asked - asked;
    result_.held = Holds(target_.Raw());
    result_.pending = eid_ != 0 && coop::prop_act_request::NewestWanted(
                                       static_cast<uint8_t>(coop::net::PropActFamily::Opening), eid_) != nullptr;
    Fact("tap alt=%d twice=%d entered=%u asks=%u pending=%d born-here=%zu held=%d off=%.0f", alt ? 1 : 0,
         tap_ == Tap::AltTwice ? 1 : 0, result_.entries, result_.asks, result_.pending ? 1 : 0, result_.born.size(),
         result_.held ? 1 : 0, off);
    if (!ran) {
        Invalid(Miss::PressStub);
        return false;
    }
    return true;
}

}  // namespace coop::dev::opening_drill::detail
