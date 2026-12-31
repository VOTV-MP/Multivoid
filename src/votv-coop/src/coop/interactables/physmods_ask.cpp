// coop/interactables/physmods_ask.cpp -- see coop/interactables/physmods_ask.h.
//
// A module that touches a slot in the world is the host's to decide, by the game's own overlap in its world. A
// client asks for four things its own player does: a module used from the hand, one it carries into a slot, one it
// has just let go of that has no id yet, and one in the flight its own throw or kick gave it.

#include "coop/interactables/physmods_ask.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/element/registry.h"
#include "coop/interactables/physmods_panels.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/notice/hint_feed.h"
#include "coop/player/hand_item.h"  // IsLocalHandViewActor
#include "coop/player/players_registry.h"
#include "coop/props/prop_drop_intent.h"  // DropWouldBeSuppressed
#include "coop/props/prop_echo_suppress.h"  // IsMirrorSpawn
#include "coop/props/prop_lifecycle.h"  // ClientDestroyWindowOpen
#include "coop/props/prop_syncer.h"  // AuthorsActorHere
#include "coop/props/prop_throw.h"  // IsPending
#include "coop/props/remote_prop.h"
#include "l10n/l10n.h"

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/desk/desk_press.h"  // Pressed
#include "ue_wrap/desk/phys_mods.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/engine/engine_player_verbs.h"  // simulateDrop

#include <algorithm>
#include <vector>

namespace coop::physmods_ask {
namespace {

namespace E  = ue_wrap::engine;
namespace PM = ue_wrap::phys_mods;
namespace PS = coop::physmods_panels;
namespace R  = ue_wrap::reflection;
namespace N  = coop::net;
namespace sg = ue_wrap::script_gate;

// A module let go with no id yet, and the slot it was used on or touched: asked when it binds. It ends by that, by
// its actor's end, or at the session's end.
struct Waiting {
    ue_wrap::CachedObjRef actor;
    int slot = 0;
};
constexpr size_t kWaitingMax = 8;
std::vector<Waiting> g_waiting;  // oldest first

// The asks not yet answered: one per module for a plug, one per slot for an unplug.
std::vector<uint32_t> g_plugAsked;
bool g_unplugAsked[PS::kWireSlots] = {};

// A slot just emptied, right before a player who grips the module from it: nothing of this player's goes back into
// it until that grip has ended, the module was not taken, or the module seen here is gone. A module whose Hold
// Object the host refused stays in the grip, and its slot stays held until the player lets go: that is wanted.
struct Held {
    uint32_t eid = 0;  // the module, 0 none
    bool seen = false, begun = false, ended = false;  // seen: it has been an actor here
};
Held g_held[PS::kWireSlots];

int g_dropping = -1;  // the slot a module in the hand is being dropped for, inside that drop
dev::Asks g_asks;     // the drill's read

void* Local() { return coop::players::Registry::Get().Local(); }

bool Send(N::ModulesOp op, int slot, uint8_t byte, uint32_t eid) {
    N::PhysModsStatePayload p{};
    p.op = static_cast<uint8_t>(op);
    p.slot = static_cast<uint8_t>(slot);
    p.byte = byte;
    p.eid = eid;
    auto* s = PS::Session();
    return s && s->SendReliableToSlot(0, N::ReliableKind::PhysModsState, &p, sizeof(p));
}

// A guard names the module just taken out: until it ends, that module goes into no slot, a neighbour's neither.
bool Guarded(uint32_t eid) {
    return std::any_of(std::begin(g_held), std::end(g_held), [eid](const Held& h) { return h.eid && h.eid == eid; });
}

void AskPlug(int slot, uint32_t eid) {
    if (g_held[slot].eid || Guarded(eid) ||
        std::find(g_plugAsked.begin(), g_plugAsked.end(), eid) != g_plugAsked.end())
        return;
    const bool sent = Send(N::ModulesOp::PlugAsk, slot, 0, eid);
    if (sent) {
        g_plugAsked.push_back(eid);
        ++g_asks.asked;
    }
    UE_LOGI("physmods: asked the host to plug eid=%u into slot=%d (sent=%d)", eid, slot, sent ? 1 : 0);
}

// An actor's first slot stays: a module used from the hand names the slot used, whatever it touches after.
void Wait(void* actor, int slot) {
    g_waiting.erase(std::remove_if(g_waiting.begin(), g_waiting.end(),
                                   [](const Waiting& w) { return !w.actor.Alive(); }),
                    g_waiting.end());
    for (const Waiting& w : g_waiting)
        if (w.actor.Is(actor)) return;
    if (g_waiting.size() >= kWaitingMax) {
        UE_LOGW("physmods: %zu modules wait for their ids -- the oldest, for slot=%d, is not asked for",
                g_waiting.size(), g_waiting.front().slot);
        g_waiting.erase(g_waiting.begin());
    }
    ++g_asks.waited;
    g_waiting.emplace_back();
    g_waiting.back().actor.Set(actor);
    g_waiting.back().slot = slot;
    UE_LOGI("physmods: a module let go at slot=%d waits for its id", slot);
}

// The player's own line for a refusal; null where the slot as it now stands says it.
const char* RefusalLine(N::ModuleReason why) {
    switch (why) {
    case N::ModuleReason::OutOfReach: return l10n::T("That item is too far away.");
    case N::ModuleReason::Held: return l10n::T("Someone else has that item.");
    case N::ModuleReason::Busy: return l10n::T("That is busy right now.");
    case N::ModuleReason::Rate: return l10n::T("Too many requests, try again in a moment.");
    case N::ModuleReason::Ok:
    case N::ModuleReason::Gone:
    case N::ModuleReason::Filled: return nullptr;
    }
    return nullptr;
}

void Show(N::ModuleReason why) {
    if (const char* line = RefusalLine(why)) coop::hint_feed::Say(line, coop::hint_feed::Kind::Refusal);
}

// The module used from the hand, dropped by the game's own drop. It makes a new actor and ends the hand's, so that
// actor is what waits for an id, with the slot used. Every touch inside the drop is cancelled and records nothing.
// A drop that did not happen leaves the module in the hand, unasked. So does a drop inside a load or a reconcile
// window: a destroy in one reaches no peer, and the module dropped there would get no id.
void DropForSlot(void* player, int slot) {
    if (coop::prop_drop_intent::DropWouldBeSuppressed() || coop::prop_lifecycle::ClientDestroyWindowOpen()) {
        Show(N::ModuleReason::Busy);
        return;
    }
    g_dropping = slot;
    const bool ran = E::InvokeMainPlayerSimulateDrop(player, /*dontWakeup=*/false, /*place=*/true,
                                                     /*dontCollect=*/true);
    void* const item = E::ReadMainPlayerDroppedItem(player);
    g_dropping = -1;
    E::MainPlayerGrabState after{};
    if (!ran || !item || !R::IsLive(item) || !E::ReadMainPlayerGrabState(player, after) || after.holdingActor) {
        UE_LOGW("physmods: the module in the hand was not dropped for slot=%d -- not asked", slot);
        return;
    }
    Wait(item, slot);
}

// [dev] the red: a module let go, thrown or kicked is not asked for.
bool AskOff() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::module_ask_off);
    return s;
}

}  // namespace

sg::Verdict OnPlug(void* module, void* component) {
    if (g_dropping >= 0) return sg::Verdict::Cancel;
    if (!PM::EnsureResolved()) return sg::Verdict::Run;
    const int slot = PS::SlotOfComponent(component);
    const PS::Panel* const panel = PS::PanelAt(slot);
    const uint8_t byte = PM::ModuleByte(module);
    uint8_t there = 0;
    // The game writes nothing for these: no module, no slot, a type the slot does not take, a filled slot.
    if (!byte || !panel || !panel->takes(byte) || !PS::ReadSlot(slot, there) || there) return sg::Verdict::Run;
    void* const player = Local();
    E::MainPlayerGrabState hands{};
    if (!player || g_held[slot].eid || !E::ReadMainPlayerGrabState(player, hands)) return sg::Verdict::Cancel;
    const bool inHand = coop::hand_item::IsLocalHandViewActor(module);
    const bool carried = hands.grabbingActor == module;
    const coop::element::ElementId eid = coop::element::Registry::Get().EidForActor(module);
    // This player's own drop, or its throw before the id came: a mirror's spawn is marked, a world load's is not ours.
    const bool letGo = !inHand && eid == coop::element::kInvalidId &&
                       !coop::prop_echo_suppress::IsMirrorSpawn(module) &&
                       !coop::prop_drop_intent::DropWouldBeSuppressed();
    // A module this player threw or kicked: the copy here is the one that flies. The host's is parked from the first row
    // on, so its own touch comes only before that, and the ask is then refused as gone. A throw counts before its grant
    // too, which a short flight overtakes. A flight that brushes two slots asks once (AskPlug goes by the id).
    const bool flies = !inHand && !carried && eid != coop::element::kInvalidId &&
                       (coop::prop_syncer::AuthorsActorHere(module) || coop::prop_throw::IsPending(module));
    // A hot panel's explosion is the game's for this player's own module; a copy moved by others hurts nobody here.
    if (panel->hot()) return inHand || carried || letGo || flies ? sg::Verdict::Run : sg::Verdict::Cancel;
    if (inHand) DropForSlot(player, slot);
    else if (letGo) Wait(module, slot);
    else if ((carried && eid != coop::element::kInvalidId) || (flies && !AskOff()))
        AskPlug(slot, static_cast<uint32_t>(eid));
    return sg::Verdict::Cancel;
}

sg::Verdict OnPress(const sg::Call& call) {
    if (!PM::EnsureResolved()) return sg::Verdict::Run;
    const int slot = PS::SlotOfComponent(ue_wrap::desk_press::Pressed(call.function, call.locals));
    const PS::Panel* const panel = PS::PanelAt(slot);
    uint8_t byte = 0;
    // A press with a panel under the eye is that panel's; an empty slot and a hot panel are the game's.
    if (!panel || panel->onScreen(call.object) || !PS::ReadSlot(slot, byte) || !byte || panel->hot())
        return sg::Verdict::Run;
    if (!g_unplugAsked[slot]) {
        g_unplugAsked[slot] = Send(N::ModulesOp::UnplugAsk, slot, byte, 0);
        if (g_unplugAsked[slot]) ++g_asks.asked;
        UE_LOGI("physmods: asked the host to unplug slot=%d byte=%u (sent=%d)", slot, byte, g_unplugAsked[slot] ? 1 : 0);
    }
    return sg::Verdict::Cancel;
}

void OnBound(uint32_t eid, void* actor) {
    for (size_t i = 0; i < g_waiting.size(); ++i) {
        if (!g_waiting[i].actor.Is(actor)) continue;
        const int slot = g_waiting[i].slot;
        g_waiting.erase(g_waiting.begin() + static_cast<std::ptrdiff_t>(i));
        if (!AskOff()) AskPlug(slot, eid);
        return;
    }
}

void OnAnswer(const N::PhysModsStatePayload& p) {
    const auto why = static_cast<N::ModuleReason>(p.reason);
    const bool unplug = p.byte == static_cast<uint8_t>(N::ModulesOp::UnplugAsk);
    static const bool s_noGuard = coop::config::ResolveFlag(coop::config_registry::rows::module_guard_off);  // [dev] red
    ++g_asks.answered;
    g_asks.eid = p.eid;
    g_asks.reason = p.reason;
    if (!unplug) {
        g_plugAsked.erase(std::remove(g_plugAsked.begin(), g_plugAsked.end(), p.eid), g_plugAsked.end());
    } else if (p.slot < PS::kWireSlots) {
        g_unplugAsked[p.slot] = false;
        // The module's give is behind this answer on the same lane: the slot is held before the grip begins.
        if (why == N::ModuleReason::Ok && p.eid && !s_noGuard) g_held[p.slot] = Held{p.eid};
    }
    UE_LOGI("physmods: the host answered the %hs of slot=%u eid=%u: reason=%u", unplug ? "unplug" : "plug", p.slot,
            p.eid, p.reason);
    Show(why);
}

void OnTaken(uint32_t eid, bool gripped) {
    for (Held& h : g_held) {
        if (!eid || h.eid != eid) continue;
        if (gripped) h.seen = h.begun = true;
        else h = {};
    }
}

// Read on the tick because nothing announces a grip's end, and only while a slot is held.
void Tick() {
    void* grabbing = nullptr;
    bool read = false;
    for (Held& h : g_held) {
        if (!h.eid) continue;
        if (!read) {
            E::MainPlayerGrabState hands{};
            void* const player = Local();
            if (!player || !E::ReadMainPlayerGrabState(player, hands)) return;
            grabbing = hands.grabbingActor;
            read = true;
        }
        void* const module = coop::remote_prop::ResolveLiveActorByEid(h.eid);
        if (!module) {
            if (h.seen) h = {};  // gone; one not yet bound here keeps the slot held
            continue;
        }
        h.seen = true;
        if (grabbing == module) {
            h.begun = true;
            h.ended = false;
        } else if (h.begun) {
            if (h.ended) h = {};  // the tick after the one that saw the grip gone
            else h.ended = true;
        }
    }
}

void OnClientWorldReady() {
    g_plugAsked.clear();
    for (bool& asked : g_unplugAsked) asked = false;
    for (Held& h : g_held) h = {};
}

void OnDisconnect() {
    OnClientWorldReady();
    g_waiting.clear();
    g_dropping = -1;
}

namespace dev {
Asks Read() { return g_asks; }
bool Held(int slot) { return slot >= 0 && slot < PS::kWireSlots && g_held[slot].eid != 0; }
}  // namespace dev

}  // namespace coop::physmods_ask
