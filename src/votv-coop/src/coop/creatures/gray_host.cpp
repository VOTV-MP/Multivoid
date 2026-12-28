// coop/creatures/gray_host.cpp -- see coop/creatures/gray_host.h.

#include "coop/creatures/gray_host.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/creatures/served_player.h"
#include "coop/interactables/atv_host_sync.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/devices/atv.h"
#include "ue_wrap/facts/function_row.h"

#include <atomic>
#include <cstdint>
#include <cstring>
#include <string>

namespace coop::gray_host {
namespace {

namespace A  = ue_wrap::atv;
namespace AH = coop::atv_host_sync;
namespace R  = ue_wrap::reflection;
namespace SP = coop::served_player;
namespace sg = ue_wrap::script_gate;

UE_FACT_FN(kRowTouch, "creatures.gray_host", L"grayTest_C",
           L"BndEvt__grayTest_Sphere_K2Node_ComponentBoundEvent_0_ComponentBeginOverlapSignature__DelegateSignature",
           Declared);
UE_FACT_FN(kRowBegin, "creatures.gray_host", L"grayEventController_C", L"begin", Declared);
UE_FACT_FN(kRowEnd, "creatures.gray_host", L"grayEventController_C", L"ReceiveDestroyed", Declared);
constexpr int kTagTouch = 0x47524854;  // 'GRHT'
constexpr int kTagLock  = 0x4752484C;  // 'GRHL'

std::atomic<coop::net::Session*> g_session{nullptr};
void* g_served = nullptr;   // the controller recorded for the touch now running

// The story ATV and its vitals ahead of the controller's write, for the state's publish after it.
struct Before {
    void*        atv = nullptr;
    std::wstring key;
    AH::Vitals   vitals;
};
Before g_before;

bool OnHost() {
    auto* const s = g_session.load(std::memory_order_acquire);
    return s && s->connected() && s->role() == coop::net::Role::Host;
}

void EndServe() {
    if (!g_served) return;
    SP::Unserve(g_served);
    g_served = nullptr;
}

// The controller this Gray names, or null.
void* ControllerOf(void* gray) {
    static R::InstanceOffset sController{L"grayController"};
    const int32_t off = sController.Of(gray);
    if (off < 0) return nullptr;
    void* const c = *reinterpret_cast<void* const*>(static_cast<const uint8_t*>(gray) + off);
    return c && R::IsLive(c) ? c : nullptr;
}

sg::Verdict OnTouchPre(const sg::Call& call) {
    // [dev] red: the touch is not served, so the controller knocks down the host's player whoever took the Gray.
    static const bool s_off = coop::config::ResolveEnum(::coop::config_registry::rows::gray_red) == "touch";
    EndServe();  // a touch whose post was skipped
    if (s_off || !OnHost() || !call.object || !call.locals) return sg::Verdict::Run;
    static R::ParamOffset sOther{L"OtherActor"};
    const int32_t off = sOther.Of(call.function);
    if (off < 0) return sg::Verdict::Run;
    void* other = nullptr;
    std::memcpy(&other, call.locals + off, sizeof(other));
    auto& reg = coop::players::Registry::Get();
    if (!other || !reg.IsPuppet(other)) return sg::Verdict::Run;
    const uint8_t slot = reg.PeerIdOfActor(other);
    if (slot == coop::players::kPeerIdHost || slot >= coop::players::kMaxPeers) return sg::Verdict::Run;
    void* const controller = ControllerOf(call.object);
    if (!controller || !SP::Serve(controller, slot, SP::kMainPlayer)) return sg::Verdict::Run;
    g_served = controller;
    UE_LOGI("gray_host: slot %u's body took a Gray -- the knock-down is theirs", static_cast<unsigned>(slot));
    return sg::Verdict::Run;
}

void OnTouchPost(const sg::Call&) { EndServe(); }

sg::Verdict OnLockPre(const sg::Call&) {
    g_before = Before{};
    if (!OnHost() || !A::EnsureResolved()) return sg::Verdict::Run;
    void* const atv = A::StoryAtv();
    Before b;
    if (!atv || !AH::ReadVitals(atv, b.vitals)) return sg::Verdict::Run;
    b.key = A::GetKeyString(atv);
    b.atv = b.key.empty() ? nullptr : atv;
    g_before = b;
    return sg::Verdict::Run;
}

void OnLockPost(const sg::Call&) {
    const Before b = g_before;
    g_before = Before{};
    if (b.atv && OnHost() && R::IsLive(b.atv)) AH::PublishIfChanged(b.key, b.atv, b.vitals);
}

}  // namespace

bool IsController(void* actor) { return actor && R::ClassNameOf(actor) == L"grayEventController_C"; }

void Install(coop::net::Session* session) {
    g_session.store(session, std::memory_order_release);
    static bool s_asked = false;
    if (s_asked) return;
    s_asked = true;
    if (!sg::WatchName(kRowTouch, kTagTouch, &OnTouchPre, &OnTouchPost))
        UE_LOGE("gray_host: the gate refused the watch on a Gray's touch -- the host is knocked down for a guest");
    if (!sg::WatchName(kRowBegin, kTagLock, &OnLockPre, &OnLockPost) ||
        !sg::WatchName(kRowEnd, kTagLock, &OnLockPre, &OnLockPost))
        UE_LOGE("gray_host: the gate refused a watch on the Grays' controller -- a guest's ATV is not locked with the host's");
}

}  // namespace coop::gray_host
