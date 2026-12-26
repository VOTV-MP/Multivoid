// coop/dev/hs_drill_host.cpp -- the host walk's verdict of the host-start drill (see coop/dev/hs_drill.h): what each tick of the wait
// after the window's Host reads of the host intent, the host notices and the session, and the one end it decides at the event.
//
// Every end is decided where its cause is said, never by the bound: a failed notice (a start refused, failed or discarded), a drop of
// the intent, a world ready with no intent, the intent's script-gate hold read after its consume, or the consume plus `rig: READY
// hosting`. The bound is the last arm and ends INVALID only. The alone arm (hs_drill_expect_alone) expects a drop and is decided at
// the world's Gameplay edge, where the play-alone notice is due. The walk itself (the presses, the steps) stays in hs_drill.cpp.

#include "coop/dev/hs_drill.h"

#include "hs_drill_detail.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/end_reason.h"
#include "coop/net/ice_policy.h"
#include "coop/session/host_code.h"
#include "coop/session/host_intent.h"
#include "coop/session/host_start.h"
#include "coop/session/host_state.h"
#include "coop/session/rig_ready.h"
#include "l10n/l10n.h"
#include "ui/native_screen.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/bound_event.h"
#include "ue_wrap/engine/ui_menu.h"

#include <atomic>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

namespace coop::dev::hs_drill {

bool RelayCheckOff() {
    static const bool s = coop::config::ResolveFlag(::coop::config_registry::rows::hs_drill_relay_red);
    return s;
}

namespace detail {
namespace {

namespace NS = ui::native_screen;
namespace HI = coop::host_intent;

constexpr uint64_t kWorldBoundMs = 300000;   // the wait for the intent's end: INVALID past it

std::atomic<unsigned> g_hostings{0};   // `rig: READY hosting` said so far (any thread)
void OnMilestone(const char* milestone) {
    if (milestone && std::strcmp(milestone, "hosting") == 0) g_hostings.fetch_add(1, std::memory_order_acq_rel);
}

bool ExpectAlone() {
    static const bool s = coop::config::ResolveFlag(::coop::config_registry::rows::hs_drill_expect_alone);
    return s;
}

// A start's notice with the line about the way back to hosting, as the product words it.
std::string WithTheWayBack(std::string said) {
    said += '\n';
    said += l10n::T("To host again, leave to the main menu, open Start game and press Host this game.");
    return said;
}

// The play-alone notice, written out here so that a changed product text is caught.
std::string AloneText() {
    return WithTheWayBack(l10n::T("This game is not hosted: the world that loaded is not the one Multivoid was waiting for. "
                                  "You are playing alone."));
}

HostVerdict Say(HostEnd end, const char* fmt, ...) {
    char reason[300];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(reason, sizeof(reason), fmt, args);
    va_end(args);
    HostVerdict v;
    v.end = end;
    v.reason = reason;
    return v;
}

// The version arm: the Launch-anyways panel is open, so the slot screen's Back button is pressed through its own bound event. The drop is
// said by that call itself (the gate's POST of the Back's body), so an intent still standing after it is the FAIL.
HostVerdict PressVersionBack(HostWalk& w, const HI::Tally& t) {
    void* const menu = ue_wrap::ui_menu::GamemodeMenu();
    void* const screen = menu ? NS::DonorField(menu, L"umg_saveSlots") : nullptr;
    std::wstring stub, why;
    if (!screen) return Say(HostEnd::Invalid, "the slot screen is gone before the version panel's Back");
    if (!FindStub(screen, L"BndEvt__button_back_K2Node_ComponentBoundEvent_", L"_OnButtonClickedEvent", "the version panel's Back", stub, why))
        return Say(HostEnd::Invalid, "%ls", why.c_str());
    w.backPressed = true;
    const bool called = ue_wrap::engine::CallBoundEvent(screen, stub.c_str());
    UE_LOGI("hs_drill: the version panel is open (intent PENDING-VERSION); its Back is pressed by the bound event '%ls' (the call "
            "returned %s)", stub.c_str(), called ? "true" : "FALSE");
    if (!called) return Say(HostEnd::Invalid, "the bound event of the version panel's Back could not be called");
    if (HI::Tallies().dropped == t.dropped) return Say(HostEnd::Fail, "the version panel's Back ran and the host intent did not drop");
    return {};
}

// The relay arm: the master does not answer a NAT traversal host whose player chose the relay. Decided at hosting (the FAIL) or
// when the start's worker is through with its refusal: nothing can start after that.
HostVerdict RelayTick(const HostWalk& w, const HI::Tally& t) {
    static const bool s_measures = coop::net::ResolveIcePolicy().relayOnly &&
                                   coop::config::ResolveEnum(::coop::config_registry::rows::net_lobby_hosting) == "auto";
    if (!s_measures) return Say(HostEnd::Invalid, "the relay arm needs net.ice relay and net.lobby_hosting auto");
    if (g_hostings.load(std::memory_order_acquire) >= w.round && coop::host_code::Now().openPort == 0)
        return Say(HostEnd::Invalid, "the server list answered: the relay arm needs one that does not");
    if (g_hostings.load(std::memory_order_acquire) >= w.round)
        return Say(HostEnd::Fail, "the session is hosting by address with net.ice relay");
    std::string said;
    if (!HostStartFailed(said)) return {};
    // The relay's own reason, and under it the way back to hosting: a start refused once the world stands.
    const std::string want = WithTheWayBack(
        coop::host_notice::CouldNotStartText({coop::net::EndReason::CouldNotStart, coop::net::kRelayListSilentDetail}));
    if (said != want) return Say(HostEnd::Fail, "the host start said: %s", said.c_str());
    if (coop::host_state::g_actionBusy.load()) return {};
    if (t.consumed < w.round) return Say(HostEnd::Fail, "the start was refused and the intent was not consumed");
    coop::host_state::DeferredAnnounce kept;
    if (coop::host_state::PeekDeferredAnnounce(kept)) return Say(HostEnd::Fail, "the start was refused and an announce is still kept");
    if (HI::HoldsGate()) return Say(HostEnd::Fail, "the start was refused and the host intent still holds the script gate");
    return Say(HostEnd::Pass, "refused with the relay's own reason, nothing hosts, no announce is kept");
}

// The alone arm after its drop: the notice is due at the world's Gameplay edge and is said in that same edge, so the first tick
// that reads the edge's count decides.
HostVerdict AloneTick(const HI::Tally& t, uint64_t now, uint64_t waitedSinceMs) {
    if (t.worldReadyNoIntent == 0) {
        if (std::string early; HostStartFailed(early))
            return Say(HostEnd::Fail, "a failed notice came before the world was ready: %s", early.c_str());
        if (now - waitedSinceMs >= kWorldBoundMs)
            return Say(HostEnd::Invalid, "no world became ready after the drop within the bound");
        return {};
    }
    const coop::host_notice::Said said = coop::host_notice::SaidSoFar();
    if (said.failed == 1 && said.lastFailed == AloneText())
        return Say(HostEnd::Pass, "the drop was told once, in the world that stands");
    return Say(HostEnd::Fail, "the world is ready after the drop, failed notices: %u, the last: %s", said.failed,
               said.lastFailed.c_str());
}

}  // namespace

void HostBegin() { coop::rig_ready::milestones.Add(&OnMilestone); }

bool HostStartFailed(std::string& text) {
    const coop::host_notice::Said said = coop::host_notice::SaidSoFar();
    if (said.failed == 0) return false;
    text = said.lastFailed;
    return true;
}

std::string NoticeFail(bool beforeArm) {
    const coop::host_notice::Said said = coop::host_notice::SaidSoFar();
    if (said.failed == 0) return {};
    if (!ExpectAlone() && said.lastFailed == AloneText()) return "the play-alone notice was said, and this arm does not expect it";
    // A drop after the arm says "Could not start" too; that one is the drop's own line, judged by the world step.
    if (beforeArm && HI::Tallies().dropped == 0) return "the host start said: " + said.lastFailed;
    return {};
}

HostVerdict HostTick(HostWalk& w, const HI::Tally& t, uint64_t frame, uint64_t now, uint64_t waitedSinceMs) {
    std::string summary;
    WatchWorld(frame, now, summary);   // the world kinds still logged
    if (ExpectAlone() && !coop::config::ResolveFlag(::coop::config_registry::rows::hs_bind_red))
        return Say(HostEnd::Invalid, "the alone arm needs hs_bind_red");
    // A drop is judged first: an expected drop (the forced early return, the version panel's Back) tells the player with a
    // "Could not start" notice of its own, which is that drop's line, not a failed start.
    if (t.dropped > 0) {
        const char* const why = HI::LastDropWhy();
        const bool alone = ExpectAlone() && std::strcmp(why, "loadLevel did not bind") == 0;
        const bool expected = alone || (ForcedDrop() && std::strcmp(why, "witness") == 0) ||
                              (w.backPressed && std::strcmp(why, "version back") == 0);
        if (!expected) return Say(HostEnd::Fail, "intent dropped (%s)", why);
        if (HI::HoldsGate()) return Say(HostEnd::Fail, "the intent dropped (%s) and still holds the script gate", why);
        if (alone) return AloneTick(t, now, waitedSinceMs);
        UE_LOGI("hs_drill: the intent dropped at '%s', as it must, and released the script gate; playing a slot plain", why);
        return Say(HostEnd::Plain, "%s", why);
    }
    if (RelayArm()) {
        if (HostVerdict v = RelayTick(w, t); v.end != HostEnd::Wait) return v;
    } else if (std::string said; HostStartFailed(said)) return Say(HostEnd::Fail, "the host start said: %s", said.c_str());
    if (VersionBack() && !w.backPressed) {
        const HI::State st = HI::CurrentState();
        if (st == HI::State::PendingVersion) return PressVersionBack(w, t);
        if (st == HI::State::Bound || t.consumed > 0)
            return Say(HostEnd::Fail, "the slot's version did not open the game's Launch-anyways panel (the intent %s)",
                       st == HI::State::Bound ? "bound" : "was consumed");
    }
    if (t.worldReadyNoIntent > 0) return Say(HostEnd::Fail, "a world became ready with no intent after the host walk");
    if (t.consumed > w.consumeChecked) {
        // The drill holds no gate on a host walk, so the hold read here is the product's own.
        w.consumeChecked = t.consumed;
        const bool holds = HI::HoldsGate();
        UE_LOGI("hs_drill: M7 the intent's gate hold after consume #%u: %s", t.consumed, holds ? "STILL HELD" : "released");
        if (holds) return Say(HostEnd::Fail, "the host intent still holds the script gate after its consume");
    }
    if (t.consumed >= w.round && g_hostings.load(std::memory_order_acquire) >= w.round) {
        GateLog("at hosting", now);
        if (ExpectFallback() && coop::host_notice::SaidSoFar().unlisted == 0)
            return Say(HostEnd::Fail, "the session is hosting and the announce's fallback notice (hosting by address) never came");
        const bool holds = HI::HoldsGate();
        UE_LOGI("hs_drill: M7 the intent's gate hold at the end of round %u: %s", w.round, holds ? "STILL HELD" : "released");
        if (holds) return Say(HostEnd::Fail, "the host intent still holds the script gate with the session hosting");
        if (PortBusyArm())
            return Say(HostEnd::Fail, "the session is hosting on UDP port %u, which the drill's own socket holds",
                       static_cast<unsigned>(coop::host_start::PlayerListenPort()));
        if (PortRowArm()) {
            const unsigned open = coop::host_code::Now().openPort;
            const bool direct = coop::config::ResolveEnum(::coop::config_registry::rows::net_lobby_hosting) == "direct";
            const unsigned row = direct ? coop::host_start::PlayerListenPort() : 0u;
            if (open != row)
                return Say(HostEnd::Fail, "the hosted session's open port is %u and the window's game has %u (0: NAT traversal)", open, row);
            UE_LOGI("hs_drill: the hosted session's open port is %u, as the window said (0: NAT traversal)", open);
        }
        if (std::string why; RowsArm() && !RowsHostHolds(why)) return Say(HostEnd::Fail, "%s", why.c_str());
        if (w.round < (Rehost() ? 2u : 1u)) return Say(HostEnd::Return, "round %u is hosted", w.round);
        return Say(HostEnd::Pass, "the intent was consumed and the session is hosting (round %u, bound %u, armed %u%s)", w.round, t.bound,
                   t.armed, ExpectFallback() ? ", by address after the dead master" : "");
    }
    if (now - waitedSinceMs >= kWorldBoundMs)
        return Say(HostEnd::Invalid, "the intent neither dropped nor reached hosting within the bound (state %d, consumed %u)",
                   static_cast<int>(HI::CurrentState()), t.consumed);
    return {};
}

}  // namespace detail
}  // namespace coop::dev::hs_drill
