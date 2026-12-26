// coop/dev/hs_drill_port_busy.cpp -- the busy-port arm of the host-start drill (coop/dev/hs_drill): the drill holds net.port with
// a plain IPv4 UDP socket, the kind a session's listen binds happily beside, and the window's Host must be refused with the port
// named. The socket is this process's, so the host's own-process exclusion is switched off for the run (PortHeldByDrill). Its
// red leaves the check out (PortCheckOff): the walk then reaches `rig: READY hosting` on the held port, which is the FAIL.

#include <winsock2.h>   // before windows.h

#include "coop/dev/hs_drill.h"

#include "hs_drill_detail.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/session/host_start.h"
#include "harness/screenshot.h"
#include "ui/host_session_settings.h"
#include "ui/mod_settings/mod_settings_calls.h"
#include "ue_wrap/core/log.h"

#include <cstdint>
#include <string>

namespace coop::dev::hs_drill {

bool PortHeldByDrill() {
    static const bool s = coop::config::ResolveFlag(::coop::config_registry::rows::hs_drill_port_busy);
    return s;
}

bool PortCheckOff() {
    static const bool s = coop::config::ResolveFlag(::coop::config_registry::rows::hs_drill_port_busy_red);
    return s;
}

namespace detail {
namespace {

namespace HSS = ui::host_session_settings;

constexpr int kShotSettleTicks = 30;   // the ticks the refusal's picture is given to be drawn
int g_refusedTicks = 0;                // ticks the status line has named the held port

}  // namespace

bool PortBusyArm() { return PortHeldByDrill(); }

bool PortBusyHold(std::string& why) {
    if (coop::config::ResolveEnum(::coop::config_registry::rows::net_lobby_hosting) != "direct") {
        why = "the busy-port arm needs net.lobby_hosting direct: a NAT traversal host does not listen on the port";
        return false;
    }
    const uint16_t port = coop::host_start::PlayerListenPort();
    // Winsock is the game process's: the drill starts none of its own, and a process without it ends INVALID here with the
    // error. Held for the process's life: nothing closes the socket.
    const SOCKET sock = ::socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = ::htons(port);
    if (sock == INVALID_SOCKET || ::bind(sock, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr)) != 0) {
        why = "the drill could not bind UDP port " + std::to_string(port) + " (error " + std::to_string(::WSAGetLastError()) + ")";
        return false;
    }
    UE_LOGI("hs_drill: the drill holds UDP port %u with a plain IPv4 socket", static_cast<unsigned>(port));
    return true;
}

ArmResult PortBusyTick() {
    ArmResult result;
    if (PortCheckOff()) return result;   // nothing is refused: the host walk's own verdict decides at hosting
    void* const status = HSS::IsOpen() ? HSS::StatusText() : nullptr;
    std::wstring text;
    if (!status || !ui::mod_settings::calls::GetText(status, L"TextBlock", L"GetText", text)) return result;
    // The rig reads its UI in English; before the press the line holds the window's own hint.
    const bool wrapped = text.find(L"Could not start") != std::wstring::npos;
    if (!wrapped && text.find(L"UDP port ") == std::wstring::npos) return result;
    const std::wstring named = L"UDP port " + std::to_wstring(coop::host_start::PlayerListenPort()) +
                               L" is used by another copy of the game.";
    if (wrapped || text.find(named) != 0) {
        result.end = ArmEnd::Fail;
        result.reason = "the window refused the Host without the port's own sentence: the held port and its holder, first";
        return result;
    }
    if (++g_refusedTicks < kShotSettleTicks) return result;
    // A picture for a person; the verdict is the line's text.
    if (!harness::screenshot::CaptureNamed(L"host-window-busy.png")) UE_LOGW("hs_drill: the window's picture was not taken");
    result.end = ArmEnd::Pass;
    result.reason = "the window's Host was refused and its status line names the held port and its holder";
    return result;
}

}  // namespace detail
}  // namespace coop::dev::hs_drill
