// coop/dev/laptop_power_drill.cpp -- the shared half; see coop/dev/laptop_power_drill.h.

#include "coop/dev/laptop_power_drill.h"

#include "laptop_power_drill_detail.h"  // co-located private header (src tree, not include/)

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_marker.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/devices/appliance.h"
#include "ue_wrap/devices/laptop.h"

#include <cstdarg>
#include <cstdio>
#include <string>

namespace coop::dev::laptop_power_drill {
namespace {

namespace DM = coop::dev::drill_marker;
namespace LP = coop::laptop_power;
namespace L  = ue_wrap::laptop;
namespace RV = coop::rig_verdict;

constexpr DM::Tag kMarker = DM::Tag::kPcPower;

bool     g_host = false;
bool     g_stopped = false;
uint32_t g_read = 0;  // the markers consumed

void Drain() {
    for (uint32_t count = DM::Count(kMarker); g_read < count; ++g_read) {
        const uint32_t token = DM::TokenAt(kMarker, g_read);
        const auto word = static_cast<detail::Word>(token >> 24);
        const uint32_t arg = token & 0xFFFFFF;
        if (g_host) detail::host::OnWord(word, arg);
        else detail::client::OnWord(word, arg);
    }
}

// The lane's one observer, inside the VM's call.
void OnFollowed(const LP::Followed& f) {
    if (g_host) detail::host::OnFollowed(f);
    else detail::client::OnFollowed(f);
}

}  // namespace

namespace detail {

Arm ArmNow() {
    static const Arm arm = [] {
        const std::string v = coop::config::ResolveEnum(::coop::config_registry::rows::laptop_power_drill);
        return v == "walk" ? Arm::Walk : v == "join-on" ? Arm::JoinOn : v == "join-mid" ? Arm::JoinMid
             : v == "alone" ? Arm::Alone : Arm::Off;
    }();
    return arm;
}

void SendWord(coop::net::Session& s, Word word, uint32_t arg) {
    const uint32_t token = (static_cast<uint32_t>(word) << 24) | (arg & 0xFFFFFF);
    const bool sent = g_host ? DM::SendToSlot(s, 1, kMarker, token) : DM::Send(s, kMarker, token);
    if (!sent)
        Finish(RV::Outcome::Invalid, "the drill's word %u was not sent", static_cast<unsigned>(word));
}

void Finish(RV::Outcome outcome, const char* fmt, ...) {
    if (g_stopped) return;
    g_stopped = true;
    char why[360] = {};
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(why, sizeof(why), fmt, args);
    va_end(args);
    UE_LOGI("pc-power-drill: %s ends the run: %s", g_host ? "host" : "client", why);
    RV::Say("pc-power", outcome, "%s", why);
}

bool Press(uint8_t action) {
    void* const computer = L::Instance();
    void* const player = coop::players::Registry::Get().Local();
    if (!computer || !player || !ue_wrap::appliance::CallAction(computer, player, action)) {
        Finish(RV::Outcome::Invalid, "the computer's action %u did not run", static_cast<unsigned>(action));
        return false;
    }
    const LP::View v = LP::Read();
    UE_LOGI("pc-power-drill: %s pressed action %u (isOpened=%d powered=%d anim=%d, tracker p15=%d p315=%d)",
            g_host ? "host" : "client", static_cast<unsigned>(action), v.power.isOpened, v.power.powered,
            v.power.anim, v.tracker.FirstPending(), v.tracker.SecondPending());
    return true;
}

}  // namespace detail

void Install(coop::net::Session& session) {
    if (detail::ArmNow() == detail::Arm::Off) return;
    g_host = session.role() == coop::net::Role::Host;
    DM::Enable();
    LP::DevSetObserver(&OnFollowed);
    detail::host::Install();
}

void Tick(coop::net::Session* session) {
    if (detail::ArmNow() == detail::Arm::Off || !session || !session->running()) return;
    g_host = session->role() == coop::net::Role::Host;
    Drain();
    if (g_stopped) return;
    // The host ticks with nobody connected too: its alone arm and the steps after a leave have no peer.
    if (g_host) detail::host::Tick(*session);
    else if (session->connected()) detail::client::Tick(*session);
}

void OnDisconnect() {
    if (detail::ArmNow() == detail::Arm::Off) return;
    if (g_host) {
        detail::host::OnDisconnect();
        return;
    }
    g_read = DM::Count(kMarker);
    g_stopped = false;
    detail::client::Reset();
}

}  // namespace coop::dev::laptop_power_drill
