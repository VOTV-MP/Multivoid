// coop/props/prop_act_fire_ask_host.cpp -- see coop/props/prop_act_fire_ask.h: the host half. The receive edge, the per-sender
// queues and the judge.

#include "coop/props/prop_act_fire_ask.h"

#include "prop_act_fire_ask_detail.h"  // co-located private header (src tree, not include/)

#include "coop/building/laid_candle.h"
#include "coop/element/intent_authority.h"
#include "coop/element/registry.h"
#include "coop/net/net_clock.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/net/wire_key_util.h"
#include "coop/player/hand_history.h"
#include "coop/player/hand_item.h"
#include "coop/player/players_registry.h"
#include "coop/player/roster_ledger.h"
#include "coop/props/prop_key_index.h"
#include "coop/world/salt_rocket_ignite.h"

#include "ue_wrap/actors/prop_fire.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"

#include <cstdint>
#include <cstring>
#include <string>

namespace coop::prop_act_fire_ask {
namespace {

namespace EL = coop::element;
namespace R  = ue_wrap::reflection;

uint8_t g_lighting = 0xFF;  // the slot whose light is running on the host's copy
struct Lighting {
    explicit Lighting(uint8_t slot) { g_lighting = slot; }
    ~Lighting() { g_lighting = 0xFF; }
};

coop::roster_ledger::PerSlotState<detail::Slot> g_slots;

// A sender still in its load window has no puppet and no hand state to judge against; MTA drops a packet from a
// player that has not finished joining (reference/mtasa-blue/Server/mods/deathmatch/logic/CGame.cpp:2835).
bool SenderWorldReady(uint8_t slot) {
    const coop::net::Session* s = detail::SessionPtr();
    return s && s->IsSlotWorldReady(slot);
}

// The form of the message: a known verb, the pad zero, a key that fits, and for a keyless target the host's eid (a
// client only ever names a host prop).
bool WellFormed(const coop::net::PropIgniteIntentPayload& p) {
    if (p.verb > detail::kVerbHit) return false;
    if (p.pad[0] != 0 || p.pad[1] != 0 || p.pad[2] != 0) return false;
    if (p.key.len > sizeof(p.key.data)) return false;
    if (p.key.len == 0 && !EL::Registry::IsAllowedHostAllocatedEid(p.elementId)) return false;
    return true;
}

// The prop the intent names: a key resolves by the index and never falls back to the eid, which may name another
// prop by now; only a keyless prop is named by its eid, and a laid candle, the one building piece a flame lights.
void* ResolveTarget(const coop::net::PropIgniteIntentPayload& p) {
    if (p.key.len > 0) return coop::prop_key_index::Find(coop::net::StringFromWireKey(p.key));
    const auto eid = static_cast<EL::ElementId>(p.elementId);
    if (void* const prop = EL::LivePropActor(eid)) return prop;
    void* const piece = EL::LiveActorOfType(eid, EL::ElementType::Building);
    return coop::laid_candle::IsPiece(piece) ? piece : nullptr;
}

coop::net::Served Refused(uint8_t slot, Refusal r) {
    detail::Refuse(slot, r);
    return coop::net::Served::Done;
}

// The row of a prop whose own hit lights it; none for any other class.
const detail::HitLight* HitLightOf(void* target) {
    void* const cls = target ? R::ClassOf(target) : nullptr;
    if (!cls) return nullptr;
    for (const detail::HitLight& h : detail::kHitLights)
        if (R::NameEquals(R::NameOf(cls), h.cls)) return &h;
    return nullptr;
}

// A hit's light: the host asks for a class whose own hit lights it and for the sender's hand reach, then ignites with that
// class's own fuel. No tool is asked of the hand: the hit is the light. The class and the reach are enough, since the game
// lights such a prop on a player's hit.
coop::net::Served JudgeHit(coop::net::Session& s, uint8_t slot, void* target) {
    const detail::HitLight* const h = HitLightOf(target);
    if (!h) return Refused(slot, Refusal::NotHitLit);
    if (!EL::IntentTarget::ForClientIntent(s, slot, detail::kReachUU).Authorize(target)) return Refused(slot, Refusal::Reach);
    if (!ue_wrap::prop::CallIgnite(target, h->fuel)) {
        if (!detail::NotRunSaid()) {
            detail::NotRunSaid() = true;
            UE_LOGW("[SALT] the host could not run a hit's ignite on a prop for slot %u -- the light is dropped",
                    static_cast<unsigned>(slot));
        }
        return coop::net::Served::Done;
    }
    ++detail::MutCounters().performed[detail::kVerbHit];
    return coop::net::Served::Done;
}

// The tool the sender's hand held within the window, as its place in detail::kTools; none when it held no igniting tool. The
// attempt is the lighter's alone.
int HeldTool(uint8_t slot, uint8_t verb, uint64_t recvMs) {
    for (size_t k = 0; k < detail::kToolCount; ++k) {
        if (verb == 0 && !detail::kTools[k].attempts) continue;
        if (coop::hand_history::HeldWithin(slot, detail::kTools[k].handClass, detail::kToolWindowMs, recvMs)) return static_cast<int>(k);
    }
    return -1;
}

// One intent at its sender's queue head: the target, that the sender lives, its reach, the tool its hand held, then the
// verb run on the host's copy. A hand state still owed holds the head, as the explosion lane's judge holds its launcher
// check. The shape is MTA's request, check, perform of Packet_Vehicle_InOut (see prop_act_fire_ask.h).
coop::net::Served Judge(coop::net::Session& s, uint8_t slot, const detail::Item& it) {
    const coop::net::PropIgniteIntentPayload& p = it.p;
    void* target = ResolveTarget(p);
    if (!target) return Refused(slot, Refusal::Gone);
    // The attempt is the rocket's and a laid candle's; every prop has the light of its own `ignite`.
    if (p.verb == 0 && !coop::salt_rocket_ignite::IsRocket(target) && !coop::laid_candle::IsPiece(target))
        return Refused(slot, Refusal::NotRocket);
    // The sender's puppet exists and lives (Registry::LifeOf, the explosion request judge's test too). MTA refuses a
    // sender that is not spawned (reference/mtasa-blue/Server/mods/deathmatch/logic/CGame.cpp:3096-3100).
    if (coop::players::Registry::Get().LifeOf(slot) != coop::players::PuppetLife::Alive)
        return Refused(slot, Refusal::SenderDead);
    if (p.verb == detail::kVerbHit) return JudgeHit(s, slot, target);
    // A puppet that exists but has no pose yet (NoBody) is a Reach refusal: its place cannot be measured. The reach is the held
    // tool's: a ray tool reaches further than a hand.
    const int tool = HeldTool(slot, p.verb, it.recvMs);
    const float reachUU = tool >= 0 ? detail::kTools[tool].reachUU : detail::kReachUU;
    if (!EL::IntentTarget::ForClientIntent(s, slot, reachUU).Authorize(target)) return Refused(slot, Refusal::Reach);
    if (tool < 0) {
        if (coop::hand_item::HandStateOwed(slot)) {
            ++detail::MutCounters().waited;
            return coop::net::Served::Wait;
        }
        return Refused(slot, Refusal::NoTool);
    }
    // The tool's own fuel for an ignite (the game's own 10 for the lighter's second call). Only a call that ran counts as performed.
    const Lighting lighting(slot);
    const bool ran = p.verb == 0 ? ue_wrap::prop::CallAttemptIgnite(target) : ue_wrap::prop::CallIgnite(target, detail::kToolFuel);
    if (!ran) {
        if (!detail::NotRunSaid()) {
            detail::NotRunSaid() = true;
            UE_LOGW("[SALT] the host could not run verb %u on a prop for slot %u -- the light is dropped",
                    static_cast<unsigned>(p.verb), static_cast<unsigned>(slot));
        }
        return coop::net::Served::Done;
    }
    ++detail::MutCounters().performed[p.verb];
    return coop::net::Served::Done;
}

}  // namespace

uint8_t LightingSlot() { return g_lighting; }

namespace detail {

void Refuse(uint8_t slot, Refusal r) {
    ++MutCounters().refused[static_cast<int>(r)];
    Slot& sl = g_slots[slot];
    const uint64_t now = coop::net::NowMs();
    if (now < sl.nextSayMs) return;
    sl.nextSayMs = now + kRefusalSayMs;
    UE_LOGI("[SALT] ignite intent from slot %u refused: %s", static_cast<unsigned>(slot), RefusalName(r));
}

void HostServe(coop::net::Session& s) {
    for (uint8_t slot = 1; slot < coop::net::kMaxPeers; ++slot)
        g_slots[slot].queue.Serve(kBudget, coop::net::NowMs, [&](const Item& it) { return Judge(s, slot, it); });
}

void HostReset() {
    for (int i = 0; i < g_slots.size(); ++i) g_slots[i] = Slot{};
}

}  // namespace detail

void OnIntentReceived(int senderSlot, const uint8_t* bytes, uint16_t len) {
    if (senderSlot < 1 || senderSlot >= coop::net::kMaxPeers) return;  // the dispatch's own guard, kept at this edge
    const auto slot = static_cast<uint8_t>(senderSlot);
    coop::net::PropIgniteIntentPayload p{};
    if (!SenderWorldReady(slot)) return detail::Refuse(slot, Refusal::NotWorldReady);
    if (!bytes || len != sizeof(p)) return detail::Refuse(slot, Refusal::Malformed);
    std::memcpy(&p, bytes, sizeof(p));
    if (!WellFormed(p)) return detail::Refuse(slot, Refusal::Malformed);
    if (!g_slots[slot].queue.Push(detail::Item{p, coop::net::NowMs()}, detail::kMaxPending))
        detail::Refuse(slot, Refusal::QueueFull);
}

}  // namespace coop::prop_act_fire_ask
