// coop/interactables/physmods_sync.cpp -- see coop/interactables/physmods_sync.h. The watches on each panel's two
// verbs, the canonical array's way into a client's panels, and the join.

#include "coop/interactables/physmods_sync.h"

#include "coop/interactables/physmods_ask.h"
#include "coop/interactables/physmods_judge.h"
#include "coop/interactables/physmods_panels.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/element/element.h"
#include "coop/net/session.h"
#include "coop/props/module_hand.h"
#include "coop/props/prop_element_tracker.h"  // GetPropElementIdForActor
#include "coop/props/prop_hold.h"             // WhoHolds
#include "coop/props/prop_syncer_host.h"      // AuthorsOrJustDid

#include "ue_wrap/desk/console_desk.h"
#include "ue_wrap/desk/phys_mods.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/facts/function_row.h"

#include <chrono>
#include <cstring>
#include <vector>

namespace coop::physmods_sync {

using namespace coop::physmods_panels;

namespace {

namespace PM = ue_wrap::phys_mods;
namespace CD = ue_wrap::console_desk;
namespace N  = coop::net;
namespace sg = ue_wrap::script_gate;
using Clock = std::chrono::steady_clock;

// The parked canonical's wait for the desk and its radar: nothing announces their placing, so they are read once a second.
constexpr auto kParkedRetry = std::chrono::milliseconds(1000);
Clock::time_point g_nextParkedTry{};

// A canonical array that arrived before every panel could take it (a joiner's replay
// racing its world load) parks here and applies when they can.
uint8_t g_pendingCanon[kWireSlots] = {};
bool    g_havePendingCanon = false;

// The drill's reads, game thread: canonical arrays written into this peer's desk, and on the host the calls of a
// panel's plug function by wire slot.
uint64_t g_adopted = 0;
uint32_t g_plugCalls[kWireSlots] = {};

bool AdoptCanonical(const uint8_t* bytes, bool live) {
    bool all = true;
    for (const Panel& panel : Panels()) {
        uint8_t before[kWireSlots] = {};
        const bool had = panel.read(before);
        const uint8_t* const now = bytes + panel.first;
        if (!panel.write(now)) {
            all = false;
            continue;
        }
        panel.repaint(had ? before : nullptr, now);
        for (int i = 0; live && had && i < panel.count; ++i)
            if (before[i] != now[i]) PlaySlotSound(panel.first + i, now[i] != 0);
    }
    if (all) ++g_adopted;
    return all;
}

// ---- the watches ---------------------------------------------------------------------------------------------------
// The edits from play are each panel's two verbs that write its array (its ubergraph's control flow): the
// plug (the desk's plugInModule, the radar's setUpgSlot), a module into an empty slot, which the in-hand use
// (playerUsedOn) and a module dropped onto a slot (the slots' overlap events) both run; and
// actionOptionIndex, the E press, whose one write is the unplug: the slot's module is reborn into the hand
// and the slot goes to 0. setData writes the arrays wholesale on a save load and is not an edit, so a
// joiner's load sends nothing; nor are this lane's own applies, which write an array and run its consumers,
// never a verb. A connected client's verb is judged at its entry (physmods_ask). The host's runs, but for a plug
// that is a guest's to make (LeftToGuest, and a module being made): its body
// snapshots every array at entry, and a change sends the canonical at exit. Neither verb runs the other; a
// module reborn onto a slot's trigger would plug inside the press, so after a send every enclosing body's
// snapshot moves to the arrays as sent, and a change is sent once.
UE_FACT_FN(kRowPlugInModule, "physmods_sync", L"analogDScreenTest_C", L"plugInModule", Declared);
UE_FACT_FN(kRowActionOptionIndex, "physmods_sync", L"analogDScreenTest_C", L"actionOptionIndex", Declared);
UE_FACT_FN(kRowRadarSetUpgSlot, "physmods_sync", L"panel_radar_C", L"setUpgSlot", Declared);
UE_FACT_FN(kRowRadarActionOptionIndex, "physmods_sync", L"panel_radar_C", L"actionOptionIndex", Declared);
constexpr int kTagPlug  = 0x504C5547;  // 'PLUG'
constexpr int kTagPress = 0x50505253;  // 'PPRS'
constexpr int kTagRadarPlug  = 0x52504C47;  // 'RPLG'
constexpr int kTagRadarPress = 0x52505253;  // 'RPRS'
bool g_watchTried = false;

struct InFlight {
    int     depth;  // the body's place on the gate's chain of watched bodies
    void*   stack;
    uint8_t before[kWireSlots];
};
std::vector<InFlight> g_inFlight;  // game thread only

// The gate's own chain is the scope: a body at depth d has only its ancestors below it, so an entry
// at d or deeper belongs to a body that ended without its post (another watcher's Cancel, or a fault
// the firewall absorbed, skips every post). Such an entry goes, and the stack never outgrows the chain.
void DropFrom(int depth) {
    while (!g_inFlight.empty() && g_inFlight.back().depth >= depth) g_inFlight.pop_back();
}

// A plug call's slot component and module; the two panels name their parameters differently.
void* PluggedInto(const sg::Call& call) { return ObjectParam(call, call.tag == kTagPlug ? L"slot" : L"slotComponent"); }
void* Plugged(const sg::Call& call) { return ObjectParam(call, call.tag == kTagPlug ? L"holdActor" : L"upgrade"); }

// ---- the host's own touch of a guest's module ----------------------------------------------------------------------
// A desk that is on blasts at the player a plug names, and a slot's own touch names the machine's own player: on the
// host, a guest's module brought to a slot by this machine's world would blast at the host. Such a touch is
// cancelled; what the guest does itself at a slot blasts from the guest's machine (physmods_ask). A cold desk, a
// press and a module of the host's own run the game.

// The module last said cancelled at each slot, so the overlaps of one lying module are one line. A plug the game runs
// at the slot forgets it.
ue_wrap::CachedObjRef g_saidTouch[kWireSlots];

// Why `module` is a client's, or null when it is not: someone else holds it, a client syncs it or just did, or a
// client moved it last.
const char* ClientsModule(void* module) {
    if (!PM::ModuleByte(module)) return nullptr;
    if (coop::prop_hold::WhoHolds(module, 0) != coop::prop_hold::Holder::None) return "a guest holds it";
    const coop::element::ElementId eid = coop::prop_element_tracker::GetPropElementIdForActor(module);
    for (int slot = 1; eid != coop::element::kInvalidId && slot < N::kMaxPeers; ++slot)
        if (coop::prop_syncer_host::AuthorsOrJustDid(static_cast<uint32_t>(eid), static_cast<uint8_t>(slot)))
            return "a guest syncs it";
    return coop::module_hand::ClientMovedLast(module) ? "a guest moved it last" : nullptr;
}

// Whether this machine, the host with a client connected, leaves a plug at `slot` undone. A cold desk costs nothing
// past the panel's own test.
bool LeftToGuest(const sg::Call& call, int slot) {
    // [dev] the desk blast drill's red: the rule is not asked.
    static const bool s_off = coop::config::ResolveFlag(coop::config_registry::rows::desk_touch_off);
    const Panel* const panel = PanelAt(slot);
    if (s_off || !panel) return false;
    void* const module = panel->hot() ? Plugged(call) : nullptr;
    const char* const why = module ? ClientsModule(module) : nullptr;
    if (!why) {
        g_saidTouch[slot].Reset();
        return false;
    }
    if (!g_saidTouch[slot].Is(module)) {
        g_saidTouch[slot].Set(module);
        UE_LOGI("physmods: slot %d -- this machine's touch of a module at a desk that is on is left undone (%s)", slot,
                why);
    }
    return true;
}

sg::Verdict OnEditPre(const sg::Call& call) {
    auto* s = Session();
    const bool plug = call.tag == kTagPlug || call.tag == kTagRadarPlug;
    const int slot = plug ? SlotOfComponent(PluggedInto(call)) : -1;
    if (slot >= 0) ++g_plugCalls[slot];
    if (s && s->role() == N::Role::Client) {
        if (!s->connected()) return sg::Verdict::Run;
        if (!plug) return coop::physmods_ask::OnPress(call);
        return coop::physmods_ask::OnPlug(Plugged(call), PluggedInto(call));
    }
    if (plug && coop::physmods_judge::MakingModule::Active()) return sg::Verdict::Cancel;
    if (s && s->connected() && LeftToGuest(call, slot)) return sg::Verdict::Cancel;
    DropFrom(call.depth);
    InFlight f{call.depth, call.stack, {}};
    if (ReadPanels(f.before)) g_inFlight.push_back(f);
    return sg::Verdict::Run;
}

void OnEditPost(const sg::Call& call) {
    DropFrom(call.depth + 1);
    if (g_inFlight.empty() || g_inFlight.back().depth != call.depth || g_inFlight.back().stack != call.stack)
        return;  // its entry read no array
    uint8_t before[kWireSlots];
    std::memcpy(before, g_inFlight.back().before, kWireSlots);
    g_inFlight.pop_back();
    uint8_t live[kWireSlots] = {};
    if (!ReadPanels(live) || std::memcmp(before, live, kWireSlots) == 0) return;
    auto* s = Session();
    if (s && s->connected()) SendCanonical(-1, true);
    RepaintCapLabelIfModuleChanged(before, live);
    for (InFlight& outer : g_inFlight) std::memcpy(outer.before, live, kWireSlots);
}

}  // namespace

void Install(N::Session* session) {
    SetSession(session);
    if (g_watchTried) return;
    g_watchTried = true;
    const bool plug = sg::WatchName(kRowPlugInModule, kTagPlug, &OnEditPre, &OnEditPost);
    const bool press = sg::WatchName(kRowActionOptionIndex, kTagPress, &OnEditPre, &OnEditPost);
    const bool radarPlug = sg::WatchName(kRowRadarSetUpgSlot, kTagRadarPlug, &OnEditPre, &OnEditPost);
    const bool radarPress = sg::WatchName(kRowRadarActionOptionIndex, kTagRadarPress, &OnEditPre, &OnEditPost);
    if (plug && press && radarPlug && radarPress)
        UE_LOGI("physmods_sync: the plug-in and press watches of the desk and its radar are registered");
    else
        UE_LOGE("physmods_sync: a watch was refused (desk plug=%d press=%d, radar plug=%d press=%d) -- a client's module "
                "edit runs on the client", plug ? 1 : 0, press ? 1 : 0, radarPlug ? 1 : 0, radarPress ? 1 : 0);
}

void Tick() {
    auto* s = Session();
    if (!s || !s->running()) return;
    if (s->role() == N::Role::Host) coop::physmods_judge::Tick();
    else coop::physmods_ask::Tick();
    if (!g_havePendingCanon) return;
    const auto now = Clock::now();
    if (now < g_nextParkedTry) return;
    g_nextParkedTry = now + kParkedRetry;
    if (!PM::EnsureResolved() || !CD::Instance()) return;
    if (!AdoptCanonical(g_pendingCanon, false)) return;  // a panel is not there yet: the next try writes both again
    g_havePendingCanon = false;
    UE_LOGI("physmods: parked canonical applied");
}

void OnPhysMods(const N::PhysModsStatePayload& p, uint8_t senderSlot) {
    auto* s = Session();
    if (!s) return;
    const bool isHost = (s->role() == N::Role::Host);
    const auto op = static_cast<N::ModulesOp>(p.op);
    if (op == N::ModulesOp::PlugAsk || op == N::ModulesOp::UnplugAsk) {
        if (isHost) coop::physmods_judge::OnAsk(senderSlot, p);
        else UE_LOGW("physmods: ask op=%u reached a client -- protocol violation, dropping", p.op);
        return;
    }
    if (isHost) return;  // the canonical and the answers are the host's to send
    if (senderSlot != 0) {
        UE_LOGW("physmods: op=%u from non-host slot=%u -- dropping", p.op, senderSlot);
        return;
    }
    if (op == N::ModulesOp::Answer) {
        coop::physmods_ask::OnAnswer(p);
        return;
    }
    if (op != N::ModulesOp::Canonical) return;
    // A client's own verbs write nothing, so adopting the canonical eats nothing. One that a panel did not take (the
    // desk or its radar is not there yet) is parked whole, the newest in place of an older one.
    if (PM::EnsureResolved() && CD::Instance() && AdoptCanonical(p.bytes, p.byte != 0)) {
        g_havePendingCanon = false;
        if ((g_adopted % 8) == 1) UE_LOGI("physmods: canonical adopted (n=%llu)", (unsigned long long)g_adopted);
        return;
    }
    if (!g_havePendingCanon) UE_LOGI("physmods: canonical parked, a panel is not there yet");
    std::memcpy(g_pendingCanon, p.bytes, kWireSlots);
    g_havePendingCanon = true;
}

void QueueConnectBroadcastForSlot(int slot) {
    auto* s = Session();
    if (!s || s->role() != N::Role::Host) return;
    if (!PM::EnsureResolved() || !CD::Instance()) return;
    SendCanonical(slot, false);
    UE_LOGI("physmods: canonical -> joiner slot %d", slot);
}

bool IsUnpanelledModuleClass(void* cls) {
    if (!PM::EnsureResolved() || !PM::IsModuleClass(cls)) return false;
    const uint8_t byte = PM::ByteForClass(cls);
    for (const Panel& panel : Panels())
        if (panel.takes(byte)) return false;
    return true;
}

namespace dev {
uint64_t CanonicalsAdopted() { return g_adopted; }
uint32_t PlugCalls(int slot) { return slot >= 0 && slot < kWireSlots ? g_plugCalls[slot] : 0; }
}  // namespace dev

void OnClientWorldReady() { coop::physmods_ask::OnClientWorldReady(); }

void OnDisconnect() {
    g_havePendingCanon = false;
    g_inFlight.clear();
    for (ue_wrap::CachedObjRef& said : g_saidTouch) said.Reset();
    g_nextParkedTry = {};
    coop::physmods_ask::OnDisconnect();
    coop::physmods_judge::OnDisconnect();
}

}  // namespace coop::physmods_sync
