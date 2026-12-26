// coop/dev/photo_delivery_drill.cpp -- see coop/dev/photo_delivery_drill.h.

#include "coop/dev/photo_delivery_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/session.h"
#include "coop/photo/photo_delivery_hold.h"
#include "coop/photo/photography_plus_sync.h"
#include "coop/session/rig_verdict.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/devices/drone.h"
#include "ue_wrap/devices/photography_plus.h"
#include "ue_wrap/world/order_economy.h"

#include <windows.h>

#include <string>
#include <vector>

namespace coop::dev::photo_delivery_drill {
namespace {

namespace D  = ue_wrap::drone;
namespace OE = ue_wrap::order_economy;
namespace PP = ue_wrap::photography_plus;
namespace R  = ue_wrap::reflection;
namespace RV = coop::rig_verdict;

constexpr const char*    kTag = "photo_delivery";
constexpr const wchar_t* kDone = L"taskCompleted";
constexpr const wchar_t* kWares = L"shrimp";
constexpr ULONGLONG      kAfterLeavingMs = 5000;  // the mod's loop runs four times a second
constexpr ULONGLONG      kBoundMs = 180000;       // INVALID past it

enum class Step { Wait, Flying, Left, Done };
Step      g_step = Step::Wait;
ULONGLONG g_start = 0, g_left = 0;

const std::string& Mode() {
    static const std::string mode = coop::config::ResolveEnum(::coop::config_registry::rows::photo_delivery_drill);
    return mode;
}

void Say(RV::Outcome o, const char* why) {
    RV::Say(kTag, o, "%s", why);
    g_step = Step::Done;
}

bool Flag(const wchar_t* id, bool& out) {
    std::vector<PP::Value> all;
    PP::ReadAll(all);
    for (const PP::Value& v : all)
        if (v.id == id) {
            out = v.flag;
            return true;
        }
    return false;
}

bool SetFlag(const wchar_t* id, bool on) {
    PP::Value v;
    v.id = id;
    v.flag = on;
    return PP::Write(v);
}

template <class T>
bool Put(void* obj, const wchar_t* field, T value) {
    const int32_t off = R::FindPropertyOffset(R::ClassOf(obj), field);
    if (off < 0) return false;
    *reinterpret_cast<T*>(static_cast<uint8_t*>(obj) + off) = value;
    return true;
}

// The state triggerFly leaves a loaded drone in, at the leg's last point: the next thing its tick does is arrive and sell.
bool SendHome(void* drone) {
    void* const fn = R::FindDispatchFunctionCached(R::ClassOf(drone), L"makePoint");
    ue_wrap::ParamFrame f(fn);
    return fn && f.valid() && Put<bool>(drone, L"direction", true) && Put<bool>(drone, L"pickedup", true) &&
           Put<int32_t>(drone, L"ind", 0) && Put<bool>(drone, L"active", true) && Put<int32_t>(drone, L"flyingType", 0) &&
           ue_wrap::Call(drone, f);
}

void HostTick(void* drone) {
    if (g_step == Step::Wait) {
        bool done = false;
        if (!drone || !D::IsIdle(drone) || !OE::CanCommit() || !Flag(kDone, done)) return;
        coop::photo_delivery_hold::DevSetOff(Mode() == "red");
        if (OE::OrderCount() != 0) return Say(RV::Outcome::Invalid, "this save has an order waiting already");
        if (done) return Say(RV::Outcome::Invalid, "this save's photo task is done already");
        OE::OrderData order;
        order.rowNames.push_back(kWares);
        // The drone is on its way first: an idle one would leave with the order at once, and an idle one with a photograph
        // aboard is what the mod pays for. The mod's two gifts for a first photograph are orders of its own, which
        // send the drone off without us: both count as given.
        if (!SendHome(drone) || !SetFlag(L"digcamGrantAcquired", true) || !SetFlag(L"photoTipsDelivered", true) || !SetFlag(L"photoDeliveryOngoing", true) || !OE::CommitOrder(order, 150.f, true))
            return Say(RV::Outcome::Invalid, "the flight, the mod's mark or the order was not made");
        UE_LOGI("photo-delivery-drill: the drone flies out with a photograph, %d order(s) wait", OE::OrderCount());
        g_step = OE::OrderCount() == 1 && PP::DeliveryWaiting() && !D::IsIdle(drone) ? Step::Flying : Step::Wait;
        if (g_step == Step::Wait) Say(RV::Outcome::Invalid, "the stage did not stand");
        return;
    }
    if (!drone) return;
    bool pickedup = false, done = false;
    const int32_t off = R::FindPropertyOffset(R::ClassOf(drone), L"pickedup");
    if (off >= 0) pickedup = *(static_cast<const uint8_t*>(drone) + off) != 0;
    if (g_step == Step::Flying) {
        if (pickedup || D::IsIdle(drone)) return;   // not sold yet, or sold and held
        g_step = Step::Left;
        g_left = ::GetTickCount64();
        UE_LOGI("photo-delivery-drill: the drone sold and left with the order, held %u time(s)", coop::photo_delivery_hold::DevHeld());
    }
    Flag(kDone, done);
    if (done && !PP::DeliveryWaiting()) return Say(RV::Outcome::Pass, "the task was paid at the sale and the drone left with the order");
    if (::GetTickCount64() - g_left > kAfterLeavingMs) Say(RV::Outcome::Fail, "the drone left with the order and the task is not paid");
}

}  // namespace

void Tick(coop::net::Session* session) {
    if (Mode() == "off" || !session || g_step == Step::Done || !session->running() || !session->connected()) return;
    const bool host = session->role() == coop::net::Role::Host;
    if (host ? !session->AnyWorldReadyPeer() : !coop::photography_plus_sync::Read().whole) return;
    if (!PP::Present()) return;
    if (g_start == 0) g_start = ::GetTickCount64();
    if (::GetTickCount64() - g_start > kBoundMs) return Say(RV::Outcome::Invalid, "a step never came");
    if (host) return HostTick(D::Find());
    bool done = false;
    if (Flag(kDone, done) && done) {
        UE_LOGI("photo-delivery-drill: the client reads the task as done");
        g_step = Step::Done;
    }
}

void OnDisconnect() {
    if (Mode() == "off") return;
    coop::photo_delivery_hold::DevSetOff(false);
    g_step = Step::Wait;
    g_start = g_left = 0;
}

}  // namespace coop::dev::photo_delivery_drill
