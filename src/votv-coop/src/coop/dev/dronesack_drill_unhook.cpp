// coop/dev/dronesack_drill_unhook.cpp -- the drone sack drill's arm 5 (see coop/dev/dronesack_drill.h): the host unhooks its
// parked drone's sack with the drone's own dropSack, and the client's copy of the drone must hide its sack mesh once the
// host's state reaches it. Each step ends on an event: the client's word that its copy shows a sack, the host's unhook, the
// client's copy reading hasSack false. The host says `rig: VERDICT dronesack-arm5 PASS|FAIL|INVALID`; a time bound only
// says INVALID. Red arm: drone_sack_hide_off (the client's copy never hides its mesh).

#include "dronesack_drill_detail.h"  // co-located private header (src tree, not include/)

#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/devices/drone.h"

#include <cstdint>
#include <cstdlib>
#include <string>

namespace coop::dev::dronesack_drill::detail {
namespace {

namespace DR = ue_wrap::drone;
using coop::rig_verdict::Outcome;

constexpr const char* kTag = "dronesack-arm5";

enum class Hp : uint8_t { Wait, AwaitReady, AwaitHid, Done };
enum class Cp : uint8_t { Wait, Ready, AwaitUnhook, AwaitState, Done };
Hp g_hp = Hp::Wait;
Cp g_cp = Cp::Wait;
uint64_t g_hostMs = 0, g_clientMs = 0;

void HostEnd(Outcome o, const char* what) {
    coop::rig_verdict::Say(kTag, o, "%s", what);
    g_hp = Hp::Done;
}

void HostGo(Hp p) {
    g_hp = p;
    g_hostMs = NowMs();
}

void ClientGo(Cp p) {
    g_cp = p;
    g_clientMs = NowMs();
}

}  // namespace

void UnhookReset() {
    g_hp = Hp::Wait;
    g_cp = Cp::Wait;
    g_hostMs = g_clientMs = 0;
}

void UnhookHostTick(coop::net::Session* s) {
    const uint64_t now = NowMs();
    void* const drone = DR::Find();
    switch (g_hp) {
    case Hp::Wait:
        if (!coop::players::Registry::Get().Local() || !s->AnyWorldReadyPeer()) return;
        if (!g_hostMs) g_hostMs = now;
        if (!drone) {
            if (now - g_hostMs > kParkBoundMs) HostEnd(Outcome::Invalid, "this world holds no drone");
            return;
        }
        if (DR::IsActive(drone)) {   // a flying drone has no sack to unhook yet
            if (now - g_hostMs > kParkBoundMs) HostEnd(Outcome::Invalid, "the drone was not parked at world-ready and nothing here calls it (this arm assumes a parked drone with its sack)");
            return;
        }
        if (!(DR::ReadFxBits(drone) & DR::kFxHasSack)) {
            HostEnd(Outcome::Invalid, "the parked drone holds no sack to unhook (this arm assumes a drone parked with its sack)");
            return;
        }
        UE_LOGI("[SACK-DRILL] host: the drone is parked with its sack; waiting for the client's copy to show it");
        HostGo(Hp::AwaitReady);
        return;
    case Hp::AwaitReady:
        if (!Heard(kReadyLine)) {
            if (now - g_hostMs > kBoundBoundMs) HostEnd(Outcome::Invalid, "the client never said its drone shows the sack");
            return;
        }
        if (!drone || !DR::DropSack(drone)) { HostEnd(Outcome::Invalid, "the drone's dropSack did not dispatch"); return; }
        if (DR::ReadFxBits(drone) & DR::kFxHasSack) { HostEnd(Outcome::Invalid, "dropSack left hasSack set on the host"); return; }
        UE_LOGI("[SACK-DRILL] host: dropSack ran, hasSack is clear");
        Say(kUnhookLine);
        HostGo(Hp::AwaitHid);
        return;
    case Hp::AwaitHid: {
        std::string rest;
        if (!Rest(kHidPrefix, &rest)) {
            if (now - g_hostMs > kMirrorBoundMs) HostEnd(Outcome::Invalid, "the client never said whether its drone hid the sack");
            return;
        }
        const int hid = std::atoi(rest.c_str());
        UE_LOGI("[SACK-DRILL] host: the client's drone hid=%d", hid);
        if (hid == 1) HostEnd(Outcome::Pass, "the client's drone hid its sack when the host unhooked it");
        else if (hid == 0) HostEnd(Outcome::Fail, "the host unhooked the sack and the client's drone still shows it");
        else HostEnd(Outcome::Invalid, "the client could not read its drone's sack mesh");
        return;
    }
    case Hp::Done:
        return;
    }
}

void UnhookClientTick() {
    const uint64_t now = NowMs();
    void* const drone = DR::Find();
    switch (g_cp) {
    case Cp::Wait:
        if (!coop::net_pump::HasAnnouncedWorldReady() ||
            coop::join_progress::CurrentPhase() != coop::join_progress::Phase::Idle)
            return;
        ClientGo(Cp::Ready);
        return;
    case Cp::Ready: {
        // The host's stream has told this copy the drone carries its sack, and the copy shows it.
        bool visible = false;
        if (!drone || !(DR::ReadFxBits(drone) & DR::kFxHasSack) || !DR::IsSackVisible(drone, visible) || !visible) {
            if (now - g_clientMs > kMirrorBoundMs) {
                coop::rig_verdict::Say(kTag, Outcome::Invalid, "this copy's drone never showed a sack to hide");
                g_cp = Cp::Done;
            }
            return;
        }
        UE_LOGI("[SACK-DRILL] client: this copy's drone shows its sack");
        Say(kReadyLine);
        ClientGo(Cp::AwaitUnhook);
        return;
    }
    case Cp::AwaitUnhook:
        if (Heard(kUnhookLine)) ClientGo(Cp::AwaitState);
        return;
    case Cp::AwaitState: {
        // The host's state reaches this copy as hasSack false, and its sack mesh follows in the same call: read it there.
        if (!drone || (DR::ReadFxBits(drone) & DR::kFxHasSack)) {
            if (now - g_clientMs > kMirrorBoundMs) {
                Say(std::string(kHidPrefix) + "-1");
                g_cp = Cp::Done;
            }
            return;
        }
        bool visible = true;
        const bool read = DR::IsSackVisible(drone, visible);
        UE_LOGI("[SACK-DRILL] client: hasSack is clear here, the sack mesh is %s", !read ? "unread" : visible ? "shown" : "hidden");
        Say(std::string(kHidPrefix) + (!read ? "-1" : visible ? "0" : "1"));
        g_cp = Cp::Done;
        return;
    }
    case Cp::Done:
        return;
    }
}

}  // namespace coop::dev::dronesack_drill::detail
