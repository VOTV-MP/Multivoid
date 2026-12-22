// coop/interactables/claim_deny_gate.cpp -- the InpActEvt_use deny gate, its aim memo and the busy line.
// See coop/interactables/device_occupancy.h.

#include "coop/interactables/device_occupancy.h"

#include "device_occupancy_internal.h"  // co-located private header (src tree, not include/)

#include "coop/comms/chat_feed.h"          // ToUtf8 of the device's name
#include "coop/notice/hint_feed.h"          // the host-ended and refused notices
#include "coop/comms/peer_action_feed.h"  // the busy-notice chat line (AnnounceDirect)
#include "coop/interactables/atv_passenger.h"  // IsRiderPress, TryBoard: a rider's press, and the press at a driven ATV with a free passenger seat
#include "coop/interactables/atv_sync.h"  // IsOccupiedByOther -> ATV seating deny gate
#include "coop/net/session.h"
#include "coop/props/prop_sound.h"
#include "coop/session/net_pump.h"  // TickSerial: the aim memo's freshness clock

#include "ue_wrap/desk/device_screen.h"
#include "ue_wrap/devices/atv.h"          // EnsureResolved / IsAtv
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_mainplayer.h"  // ReadMainPlayerLookAtActor
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/desk/dish.h"         // a SAT console named by its dish
#include "ue_wrap/desk/sat_console.h"  // the dish a SAT console's panel controls
#include "ue_wrap/facts/function_row.h"

#include "l10n/l10n.h"

#include <chrono>
#include <string>

namespace coop::device_occupancy::claim_deny_gate {
namespace {

UE_FACT_FN(kRowUseInput, "device_occupancy", L"mainPlayer_C", L"InpActEvt_use_K2Node_InputActionEvent_41", Declared);

namespace R  = ue_wrap::reflection;
namespace P  = ue_wrap::profile;
namespace DS = ue_wrap::device_screen;
namespace GT = ue_wrap::game_thread;

using claim_table::BusyByOther;

// The deny-gate dispatch state (game thread only; a pre and post pair within one dispatch).
bool g_denyPending = false;
std::wstring g_denyKey;   // log + the busy-line cooldown key
uint8_t g_denyHolder = 0xFF;  // holder slot captured in PRE (drives the busy line's nick)
std::wstring g_denyName;      // the aimed unit's native object name captured in PRE
std::chrono::steady_clock::time_point g_lastDenySound{};
constexpr auto kDenyDebounce = std::chrono::milliseconds(300);  // press+release double-fire

// The aim memo (game thread only): the last use-press device classification. The individual
// unit is only knowable at the aim seam (several device families render one shared widget
// instance, so widget to owning unit is underivable at the force-exit surfaces), so capture
// the native name and key at every device aim, unconditionally, so the rising-edge and
// lost-race denies can name the unit the player just entered. A freshness bound limits
// staleness, in session ticks (five seconds of play), since the deny that reads it runs on a tick; a
// miss falls back to the claim-key text (cosmetic only).
std::wstring g_memoName;
std::wstring g_memoKey;
uint64_t g_memoLastTick = 0;
constexpr uint64_t kMemoFreshTicks = 300;

// The per-key busy-line cooldown: a masher keeps the deny click cadence but must not flood
// the chat feed (one line per device per few seconds).
std::wstring g_lastLineKey;
std::chrono::steady_clock::time_point g_lastLineTime{};
constexpr auto kLineCooldown = std::chrono::seconds(3);

// A SAT console by the dish its panel controls, as its terminal's title names it; the ROOT console has none.
std::wstring SatConsoleName(void* panel) {
    void* dish = ue_wrap::sat_console::PanelDish(panel);
    const int32_t i = dish ? ue_wrap::dish::IndexOf(dish) : -1;
    return i >= 0 ? L"the SAT console " + ue_wrap::dish::TechName(i) : std::wstring(L"the ROOT SAT console");
}

// Whether a press at `aimed` would open the device's screen. The signal desk (analogDScreenTest_C, the "desk" claim) is
// one actor for every console on it, and only its coordinates button (`button_coords`) enters the screen: its
// actionOptionIndex compares the pressed component with each button. Its other buttons -- the import and export, the
// processing and analyzer controls -- are plain presses, so they stay usable while another player is in the
// coordinates view. Every other device is entered by any press on it. Game thread.
bool PressOpensScreen(void* self, void* aimed, const std::wstring& key) {
    if (key != kDeskClaim) return true;
    static int32_t s_offLookComp = -2, s_offCoords = -2;
    if (s_offLookComp == -2) s_offLookComp = R::FindPropertyOffset(R::ClassOf(self), L"lookAtComponent");
    if (s_offCoords == -2) s_offCoords = R::FindPropertyOffset(R::ClassOf(aimed), L"button_coords");
    if (s_offLookComp < 0 || s_offCoords < 0) return true;  // unread: the whole desk stays guarded, as before
    void* const pressed = *reinterpret_cast<void* const*>(static_cast<const uint8_t*>(self) + s_offLookComp);
    void* const coords = *reinterpret_cast<void* const*>(static_cast<const uint8_t*>(aimed) + s_offCoords);
    return pressed && pressed == coords;
}

// The use-input deny gate (pre clears the aim, post restores). Both roles: any peer aiming
// the use key at a device the wire says another peer holds gets the native chain no-opped
// and the deny click. The door's discipline: leak-restore first in pre (a faulted dispatch
// skips post), restore first on every post path.

void OnUseInputPre(void* self, void*, void*) {
    if (DS::HasClearedAim()) DS::RestoreAim();  // leak-heal
    if (!self) return;
    auto* s = ActiveSession();
    if (!s || !s->connected()) return;

    // Only the local player processes input (puppets are unpossessed), so `self` is the local
    // pawn by construction.
    void* aimed = ue_wrap::engine::ReadMainPlayerLookAtActor(self);
    if (!aimed) return;

    // The ATV occupancy gate: if another peer is already seated on this ATV, deny seating.
    if (ue_wrap::atv::EnsureResolved() && ue_wrap::atv::IsAtv(aimed)) {
        // A rider's press at any ATV is consumed, whether or not anyone drives it: the native chain would run the driver's sit
        // on a player that already sits. No request goes out and no deny is shown.
        if (coop::atv_passenger::IsRiderPress()) {
            DS::ClearAimForDispatch(self);
            return;
        }
        uint8_t holder = 0xFF;
        if (coop::atv_sync::IsOccupiedByOther(aimed, &holder)) {
            // The press is the boarding's when a passenger seat is free: the native chain is no-opped and no deny is shown.
            if (coop::atv_passenger::TryBoard(aimed)) {
                DS::ClearAimForDispatch(self);
                return;
            }
            g_memoName = L"the ATV";
            g_memoKey = L"atv";
            g_memoLastTick = coop::net_pump::TickSerial() + kMemoFreshTicks;
            if (DS::ClearAimForDispatch(self)) {
                g_denyPending = true;
                g_denyKey = L"atv";
                g_denyHolder = holder;
                g_denyName = L"the ATV";
            }
            return;
        }
    }

    if (!DS::EnsureResolved()) return;
    const std::wstring key = ConsoleKey(DS::ClassifyDeviceActorClaimKey(aimed));
    if (key.empty()) return;  // not aiming at an enterable device
    // The aim memo is written unconditionally, before the busy check: the rising-edge and
    // lost-race denies see the table free at this press, so a deny-gated write would leave
    // exactly those surfaces nameless.
    g_memoName = key.rfind(L"sat_", 0) == 0 ? SatConsoleName(aimed) : R::ToString(R::NameOf(aimed));
    g_memoKey = key;
    g_memoLastTick = coop::net_pump::TickSerial() + kMemoFreshTicks;
    uint8_t holder = 0xFF;
    if (!BusyByOther(key, LocalSlot(), &holder)) return;  // free or our own
    if (!PressOpensScreen(self, aimed, key)) return;  // a desk button beside the screen: a plain press
    if (DS::ClearAimForDispatch(self)) {
        g_denyPending = true;
        g_denyKey = key;
        g_denyHolder = holder;
        g_denyName = g_memoName;
    }
}

void OnUseInputPost(void* self, void*, void*) {
    // Restore first: every exit path must leave the aim fields intact.
    if (DS::HasClearedAim()) DS::RestoreAim();
    if (!g_denyPending) return;
    g_denyPending = false;
    const auto now = std::chrono::steady_clock::now();
    if (now - g_lastDenySound < kDenyDebounce) return;  // press+release = one click
    g_lastDenySound = now;
    UE_LOGI("device_occupancy: DENIED E at busy device '%ls' ('%ls' held by slot %u)",
            g_denyKey.c_str(), g_denyName.c_str(), static_cast<unsigned>(g_denyHolder));
    if (self) coop::prop_sound::PlayDenyClick(self);
    PushLoseLine(LoseWhy::Race, g_denyKey, g_denyName, g_denyHolder);
}

bool g_observersInstalled = false;

}  // namespace

// Push the local-only deny notice. A lost race says "<nick> is using <device>", through the feed's direct
// announce, ungated by the cosmetic peer-actions chat toggle: deny feedback is functional, since without it the
// deny is a bare click. The host's end and its refusal name no peer, so they are this peer's own transient notice.
// An empty device name falls back to the claim key in a lost race, and to "this device" in the other two.
void PushLoseLine(LoseWhy why, const std::wstring& key, const std::wstring& deviceName, uint8_t holder) {
    const auto now = std::chrono::steady_clock::now();
    if (key == g_lastLineKey && now - g_lastLineTime < kLineCooldown) return;
    g_lastLineKey = key;
    g_lastLineTime = now;
    // A SAT console's key is a hash: without the aimed panel's name the line says what it is.
    const std::wstring fallback = key.rfind(L"sat_", 0) == 0 ? std::wstring(L"a SAT console") : key;
    const std::wstring& name = deviceName.empty() ? fallback : deviceName;
    if (why == LoseWhy::Race) {
        coop::peer_action_feed::AnnounceDirect(holder, coop::peer_action_feed::Action::UsingDevice, name);
        return;
    }
    const std::string utf8 = deviceName.empty() ? std::string(l10n::T("this device")) : coop::chat_feed::ToUtf8(deviceName);
    char line[256];
    const char* const fmt = why == LoseWhy::EndedByHost ? l10n::T("The host ended your use of %s.")
                                                        : l10n::T("%s can't be used now.");
    if (l10n::Fmt(line, sizeof(line), fmt, utf8.c_str()) < 0) return;
    // "this device can't be used now." opens the sentence.
    if (why == LoseWhy::Refused && deviceName.empty() && line[0] >= 'a' && line[0] <= 'z') line[0] = static_cast<char>(line[0] - 'a' + 'A');
    coop::hint_feed::Say(std::string(line), coop::hint_feed::Kind::Refusal);
}

void InstallObservers() {
    if (g_observersInstalled) return;
    void* playerCls = R::FindClass(P::name::MainPlayerClass);
    if (!playerCls) return;  // retry until mainPlayer_C loads
    const ue_wrap::facts::Resolved fn = ue_wrap::facts::Resolve(kRowUseInput);
    if (!fn) {
        UE_LOGW("device_occupancy: InpActEvt_use UFunction not found -- busy devices "
                "cannot be denied on this peer");
        g_observersInstalled = true;  // don't retry forever
        return;
    }
    if (!GT::RegisterPreObserver(fn, &OnUseInputPre)) {
        UE_LOGW("device_occupancy: InpActEvt_use PRE observer register failed");
        return;
    }
    if (!GT::RegisterPostObserver(fn, &OnUseInputPost)) {
        UE_LOGW("device_occupancy: InpActEvt_use POST observer register failed");
        return;
    }
    g_observersInstalled = true;
    UE_LOGI("device_occupancy: InpActEvt_use PRE+POST deny gate installed (both roles)");
}

const std::wstring& MemoName() { return g_memoName; }

const std::wstring& MemoKey() { return g_memoKey; }

uint64_t MemoLastTick() { return g_memoLastTick; }

void ResetOnDisconnect() {
    g_denyPending = false;
    g_denyHolder = 0xFF;
    g_denyName.clear();
    g_memoName.clear();      // busy-notice aim memo (session-end full teardown)
    g_memoKey.clear();
    g_memoLastTick = 0;
    g_lastLineKey.clear();
    g_lastLineTime = {};
}

}  // namespace coop::device_occupancy::claim_deny_gate
