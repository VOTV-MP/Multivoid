// coop/photo/photo_delivery_hold.cpp -- see coop/photo/photo_delivery_hold.h.

#include "coop/photo/photo_delivery_hold.h"

#include "coop/net/session.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/devices/drone.h"
#include "ue_wrap/devices/photography_plus.h"

#include <chrono>

namespace coop::photo_delivery_hold {
namespace {

namespace D  = ue_wrap::drone;
namespace PP = ue_wrap::photography_plus;
namespace sg = ue_wrap::script_gate;
using Clock = std::chrono::steady_clock;

constexpr int kTag = 0x50444C56;  // 'PDLV'
constexpr std::chrono::milliseconds kHoldMost{3000};  // the mod's loop takes a quarter of a second

UE_FACT_FN(kRowCheckOrders, "mod.photography_plus", L"drone_C", L"checkOrders", Declared);

coop::net::Session* g_session = nullptr;
bool                g_watched = false;
bool                g_held = false;
Clock::time_point   g_since{};
unsigned            g_count = 0;
bool                g_off = false;  // [dev]

bool Hosting() {
    return g_session && g_session->running() && g_session->connected() && g_session->role() == coop::net::Role::Host;
}

sg::Verdict OnCheckOrders(const sg::Call& call) {
    if (call.fromOurCode || g_off || !Hosting() || !D::IsIdle(call.object) || !PP::DeliveryWaiting()) return sg::Verdict::Run;
    if (!g_held) {
        g_held = true;
        g_since = Clock::now();
        ++g_count;
    }
    return sg::Verdict::Cancel;
}

void Release(const char* why) {
    g_held = false;
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - g_since).count();
    void* const drone = D::Find();
    const bool asked = drone && D::IsIdle(drone) && D::CheckOrders(drone);
    UE_LOGI("photo_delivery_hold: the drone was held %lld ms for a photograph's delivery (%s), its orders %s", static_cast<long long>(ms), why,
            asked ? "are asked for now" : "wait for its next return");
}

}  // namespace

void Install(coop::net::Session* session) {
    g_session = session;
    if (g_watched) return;
    g_watched = true;
    if (!sg::WatchName(kRowCheckOrders, kTag, &OnCheckOrders, nullptr))
        UE_LOGE("photo_delivery_hold: the watch was refused -- a photograph sold with an order waiting is paid flights later");
}

void Tick() {
    if (!g_held) return;
    if (!PP::DeliveryWaiting()) Release("the mod has it");
    else if (Clock::now() - g_since >= kHoldMost) Release("the mod did not take it");
}

void OnDisconnect() {
    if (g_held) Release("the session ended");
}

unsigned DevHeld() { return g_count; }
void DevSetOff(bool off) { g_off = off; }

}  // namespace coop::photo_delivery_hold
