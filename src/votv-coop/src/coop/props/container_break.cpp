// coop/props/container_break.cpp -- see coop/props/container_break.h.

#include "coop/props/container_break.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/creatures/kerfur_entity.h"  // IsKerfurPropClass: the kerfurs' props are their lane's
#include "coop/dev/guest_acts_red.h"       // [dev] the guest's acts drill's red arm
#include "coop/element/registry.h"   // a cut's prop by its id
#include "coop/net/intent_bucket.h"   // a sender's budget of breaks, and of replies
#include "coop/net/net_clock.h"       // NowMs: the budgets' clock
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/net/wire_key_util.h"
#include "coop/player/hand_item.h"    // a hacksaw in the sender's hand, as the hand lane has applied it
#include "coop/player/hit_judge.h"    // kReachSlackCm
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/player/roster_ledger.h"  // PerSlotState
#include "coop/props/hacksaw_cut.h"   // the client's saw learns that its cut is made, or refused
#include "coop/props/named_child.h"      // IsNamedKey: a part of the base computer
#include "coop/props/prop_drive_host.h"  // ClientSyncerOf: the client whose row stands on a prop
#include "coop/props/prop_element_tracker.h"
#include "coop/props/prop_key_index.h"
#include "coop/props/prop_syncer_host.h"  // kSyncerDistanceCm: how far a syncer may stand from its prop
#include "coop/props/remote_prop.h"      // IsDrivenBy: whether a slot's held-pose stream moves a prop
#include "coop/session/net_pump.h"

#include "ue_wrap/actors/container_inventory.h"
#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/obj_keyed_cache.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

namespace coop::props::container_break {
namespace {

namespace R  = ue_wrap::reflection;
namespace ci = ue_wrap::container_inventory;
using Payload = coop::net::ContainerBreakPayload;

// A cut's reach. The saw takes its target from the player's own `hitResult`, a trace along the camera as long as
// mainPlayer's `armLength`, which is 200 cm when the hand holds no weapon row (a saw is none: mainPlayer.offsets.txt
// :11130). The surface point it hits lies within that, plus the slack the host allows a pose it holds a moment behind
// (kReachSlackCm, which a swing's judge allows the same way). The host measures from the puppet's eye (MeasureSawReach).
constexpr float kSawArmCm = 200.f;
constexpr float kSawReachCm = kSawArmCm + coop::hit_judge::kReachSlackCm;
constexpr float kLethal = 1000000.f;   // a damage past any container's health and resistance
constexpr float kBreakReachUU = 1000.f;   // from the thing broken to its sender, for a break with no row: a throw's carry
// A client's requests wait in a queue of its own: one sender's flood cannot drop another's (the nametag lane's shape).
constexpr size_t kSlotQueue = 4;
constexpr size_t kOutboxCap = 16;
// A hit or a fire sent stands for the same container's repeats this long: one blow fires the impact event twice in a frame
// or two, and the second, sent after the first left the outbox, reached a host that had already broken the container and
// came back refused (measured, the container-gaps drill on three peers). A refusal of it from the host ends that.
constexpr auto kSentStandsFor = std::chrono::milliseconds(2000);
// A sender's budget is our addition: MTA bounds only a join's flood (reference/mtasa-blue/Server/mods/deathmatch/logic/CGame.cpp:163).
constexpr coop::net::IntentBudget kBreakBudget{2.0f, 1.0f};
// The replies a sender is owed: a hostile flood loses its replies (counted), an honest client asks once per cut.
constexpr coop::net::IntentBudget kReplyBudget{4.0f, 2.0f};
constexpr const wchar_t* kSawClass = L"prop_hacksaw_C";

std::atomic<coop::net::Session*> g_session{nullptr};
CutFn g_cut = nullptr;   // set before the session a request is served with; game thread
std::vector<Payload> g_outbox;                                         // CLIENT
std::vector<std::pair<Payload, std::chrono::steady_clock::time_point>> g_sent;   // CLIENT: hits and fires sent lately, not refused
coop::roster_ledger::PerSlotState<std::vector<Payload>> g_inbox;       // HOST: each client's requests, in arrival order
coop::roster_ledger::PerSlotState<coop::net::IntentBucket> g_budget;   // HOST: spent by every request judged
coop::roster_ledger::PerSlotState<coop::net::IntentBucket> g_replyBudget;   // HOST: spent by every reply sent
uint32_t g_asked = 0, g_broken = 0, g_cuts = 0, g_refused = 0, g_malformed = 0, g_refusedAnswers = 0;
uint32_t g_doneAnswers = 0, g_droppedImpacts = 0, g_repliesDropped = 0, g_outboxFull = 0;
uint8_t g_lastRefusal = 0;

std::wstring KeyOf(void* a) {
    std::wstring key = ue_wrap::prop::GetInteractableKeyString(a);
    if (key.empty() || key == L"None" || key.size() >= sizeof(coop::net::WireKey::data)) return {};
    return key;
}

coop::net::Session* Live() {
    coop::net::Session* s = g_session.load(std::memory_order_acquire);
    return s && s->connected() ? s : nullptr;
}

bool SameRequest(const Payload& a, const Payload& b) {
    return a.op == b.op && a.key.len == b.key.len && a.fire == b.fire && a.sawn == b.sawn && a.elementId == b.elementId &&
           std::memcmp(a.key.data, b.key.data, a.key.len) == 0;
}

// The host's prop a request names. A cut's element id comes first, and the key it also carries has to be that prop's:
// the key alone would answer with whichever prop shares it. A request with no id is found by its key.
void* NamedProp(const Payload& p, const std::wstring& key) {
    if (!p.sawn || p.elementId == 0u || p.elementId == coop::element::kInvalidId) return coop::prop_key_index::Find(key);
    if (!coop::element::Registry::IsAllowedHostAllocatedEid(p.elementId) &&
        !coop::element::Registry::IsAllowedPeerAllocatedEid(p.elementId))
        return nullptr;
    void* prop = coop::element::LivePropActor(static_cast<coop::element::ElementId>(p.elementId));
    return prop && KeyOf(prop) == key ? prop : nullptr;
}

// The prop's own physicsImpact component.
void* ImpactOf(void* prop) {
    static int32_t s_off = -2;
    if (s_off == -2) {
        void* cls = R::FindClass(L"prop_C");
        if (!cls) return nullptr;
        s_off = R::FindPropertyOffset(cls, L"physicsImpact");
    }
    if (s_off < 0) return nullptr;
    void* comp = *reinterpret_cast<void**>(static_cast<uint8_t*>(prop) + s_off);
    return comp && R::IsLive(comp) ? comp : nullptr;
}

// Whether `cls` has a `broken` or a `broken_fire` of its own, not prop_C's empty ones. Asked once per class.
bool HasOwnBreak(void* cls) {
    static ue_wrap::ObjKeyedCache<bool, 32> s_asked;
    if (const bool* known = s_asked.Find(cls)) return *known;
    bool own = false;
    for (const wchar_t* name : {L"broken", L"broken_fire"}) {
        void* declaring = nullptr;
        if (R::FindDispatchFunction(cls, name, &declaring) && !R::NameEquals(R::NameOf(declaring), L"prop_C")) own = true;
    }
    return s_asked.Insert(cls, own);
}

// What a hit or a fire of its author breaks on the host: a prop with a break body of its own -- a container spills there, a
// barrel blasts, a goose plush bears its Rufus, and a present rolls its loot from the player of the machine that
// breaks it, so from the host's state. The kerfurs' props are their own lane's.
bool BreaksOnHost(void* prop) {
    if (!ue_wrap::prop::IsDescendantOfProp(prop)) return false;
    void* const cls = R::ClassOf(prop);
    return !coop::kerfur_entity::IsKerfurPropClass(cls) && HasOwnBreak(cls);
}

// The host's own copy breaks by the same lethal call: its `broken` runs, its component destroys it. True when the prop is
// ending after the call: a component that did not take it down broke nothing.
bool Break(void* prop, bool fire) {
    void* comp = ImpactOf(prop);
    void* fn = comp ? R::FindDispatchFunction(R::ClassOf(comp), fire ? L"fireDamage" : L"impactDamage", nullptr) : nullptr;
    ue_wrap::ParamFrame f(fn);
    if (!fn || !f.valid()) return false;
    f.Set<float>(L"damage", kLethal);
    ue_wrap::CachedObjRef broken;
    broken.Set(prop);
    return ue_wrap::Call(comp, f) && !broken.Alive();
}

// A cut's reach as the saw measures it: its trace runs from the player's CAMERA to the prop's SURFACE, so the host measures
// from the puppet's eye to the nearest point of the host copy's colliding bounds, never origin to origin (a desk is wide
// and its origin is not on the surface the trace hits). The numbers are kept for the log.
struct SawReach {
    bool ok = false;
    float dist = 0;
    ue_wrap::FVector body{}, eye{}, origin{}, extent{}, nearest{};
};

SawReach MeasureSawReach(int slot, void* prop) {
    SawReach r;
    coop::RemotePlayer* rp = coop::players::Registry::Get().Puppet(static_cast<uint8_t>(slot));
    void* body = rp && rp->valid() ? rp->GetActor() : nullptr;
    if (!body || !ue_wrap::engine::TryGetActorLocation(body, r.body) ||
        !ue_wrap::engine::GetActorBounds(prop, true, r.origin, r.extent))
        return r;
    if (!rp->TryGetEyePosition(r.eye)) r.eye = r.body;
    auto clampTo = [](float v, float c, float e) { return v < c - e ? c - e : v > c + e ? c + e : v; };
    r.nearest = {clampTo(r.eye.X, r.origin.X, r.extent.X), clampTo(r.eye.Y, r.origin.Y, r.extent.Y),
                 clampTo(r.eye.Z, r.origin.Z, r.extent.Z)};
    const float dx = r.nearest.X - r.eye.X, dy = r.nearest.Y - r.eye.Y, dz = r.nearest.Z - r.eye.Z;
    r.dist = std::sqrt(dx * dx + dy * dy + dz * dz);
    r.ok = true;
    return r;
}

const char* SawReachLine(const SawReach& r, char* buf, size_t n) {
    std::snprintf(buf, n,
                  "body %.0f,%.0f,%.0f eye %.0f,%.0f,%.0f prop origin %.0f,%.0f,%.0f extent %.0f,%.0f,%.0f nearest bounds point "
                  "%.0f,%.0f,%.0f -> %.0f cm from the eye, the bound is %.0f",
                  r.body.X, r.body.Y, r.body.Z, r.eye.X, r.eye.Y, r.eye.Z, r.origin.X, r.origin.Y, r.origin.Z, r.extent.X,
                  r.extent.Y, r.extent.Z, r.nearest.X, r.nearest.Y, r.nearest.Z, r.dist, kSawReachCm);
    return buf;
}

bool InReach(int slot, void* prop, float reachCm) {
    coop::RemotePlayer* rp = coop::players::Registry::Get().Puppet(static_cast<uint8_t>(slot));
    void* body = rp && rp->valid() ? rp->GetActor() : nullptr;
    ue_wrap::FVector at{}, by{};
    if (!body || !ue_wrap::engine::TryGetActorLocation(prop, at) || !ue_wrap::engine::TryGetActorLocation(body, by))
        return false;
    const float dx = at.X - by.X, dy = at.Y - by.Y, dz = at.Z - by.Z;
    return dx * dx + dy * dy + dz * dz <= reachCm * reachCm;
}

// Whether a row of `slot`'s own stands on the prop, by the host's election (a throw, a push): its copy is where the prop
// is, however far it flew.
bool SyncsIt(void* prop, int slot) {
    const coop::element::ElementId eid = coop::prop_element_tracker::GetPropElementIdForActor(prop);
    return eid != coop::element::kInvalidId && coop::prop_drive_host::ClientSyncerOf(eid) == slot;
}

}  // namespace

// The two are separate tables (prop_drive_host's rows, remote_prop's drives), and an elected throw's row ends at rest, so
// a break that arrives after the host took the throw back is refused (the client logs it).
bool Authors(void* prop, int slot) {
    return SyncsIt(prop, slot) || coop::remote_prop::IsDrivenBy(prop, slot);
}

float BreakReach(void* prop, int slot) {
    return SyncsIt(prop, slot) ? coop::prop_syncer_host::kSyncerDistanceCm : kBreakReachUU;
}

namespace {

const char* ReasonName(uint8_t reason) {
    switch (reason) {
    case coop::net::kContainerBreakNotFound:    return "the host holds no live prop of that key";
    case coop::net::kContainerBreakNotAuthor:   return "the sender neither syncs nor holds it";
    case coop::net::kContainerBreakNoSaw:       return "no hacksaw in the sender's hand";
    case coop::net::kContainerBreakOutOfReach:  return "the prop is out of the sender's reach";
    case coop::net::kContainerBreakTooFast:     return "the sender is past its budget";
    case coop::net::kContainerBreakNotReady:    return "the sender's world is not ready";
    case coop::net::kContainerBreakNotTaken:    return "the host's call did not run, or the game does not saw it";
    case coop::net::kContainerBreakNotBroken:   return "it did not break";
    default:                                    return "a reason this build does not know";
    }
}

// HOST: a word to one sender, under its budget of replies. A slot whose world is not up cannot be sent to (the pre-world
// gate), so it is counted only.
bool Reply(coop::net::Session& s, int slot, const std::wstring& key, Payload p, uint8_t op, uint8_t reason) {
    if (!s.IsSlotWorldReady(slot)) return false;
    if (!g_replyBudget[slot].Take(kReplyBudget, coop::net::NowMs())) {
        ++g_repliesDropped;
        return false;
    }
    p.op = op;
    p.reason = reason;
    if (s.SendReliableToSlot(slot, coop::net::ReliableKind::ContainerBreakRequest, &p, sizeof(p))) return true;
    UE_LOGW("container_break: the reply to slot %d about '%ls' did not send", slot, key.c_str());
    return false;
}

// HOST: an answer to a cut's request that could not be sent (the reply budget, the lane) is owed: kept, and sent at the next
// Tick, so the client's saw never waits on a reply that was dropped. An impact is not owed an answer.
struct Owed {
    Payload ask;
    uint8_t op = 0, reason = 0;
};
coop::roster_ledger::PerSlotState<std::vector<Owed>> g_owed;   // HOST: each client's unsent answers, in order

void Answer(coop::net::Session& s, int slot, const std::wstring& key, const Payload& ask, uint8_t op, uint8_t reason) {
    if (Reply(s, slot, key, ask, op, reason) || !ask.sawn) return;
    std::vector<Owed>& owed = g_owed[slot];
    if (owed.size() >= kOutboxCap) {
        ++g_repliesDropped;
        UE_LOGW("container_break: slot %d is owed %zu answers -- the one about '%ls' is dropped", slot, owed.size(), key.c_str());
        return;
    }
    owed.push_back({ask, op, reason});
}

// HOST: the owed answers of one slot, sent in order.
void SendOwed(coop::net::Session& s, int slot) {
    std::vector<Owed>& owed = g_owed[slot];
    while (!owed.empty()) {
        const Owed& o = owed.front();
        if (!Reply(s, slot, coop::net::StringFromWireKey(o.ask.key), o.ask, o.op, o.reason)) return;
        owed.erase(owed.begin());
    }
}

// HOST: a request that is not taken is answered to its sender alone, with the reason, so the hit is not lost without a
// word. A refused cut changes nothing on the client (its prop is whole and its saw waits for this word), and the saw
// ends the cut itself on it.
// MTA answers a refused request with the server's own correction (reference/mtasa-blue/Server/mods/deathmatch/logic/CGame.cpp:
// 3363-3366); a cancelled hit or a waiting saw left this copy as it was, so the reason is all a client is owed.
void Refuse(coop::net::Session& s, int slot, const std::wstring& key, const Payload& ask, uint8_t reason) {
    ++g_refused;
    if (g_refused <= 20 || g_refused % 50 == 0)
        UE_LOGW("container_break: slot %d's %s of '%ls' is refused (%s)", slot, ask.sawn ? "cut" : "break", key.c_str(),
                ReasonName(reason));
    Answer(s, slot, key, ask, coop::net::kContainerBreakRefused, reason);
}

// HOST: one request, judged in the order the checks cost. An impact is taken when the sender authors the container; a
// cut when the sender lives and a hacksaw is in its hand as the hand lane applied it (its target is the saw's, which need
// not be authored, and any keyed prop may be sawn). Both stand within reach. A cut that passes is made here, whole
// (Install's `cut`), and answered Done.
// A budget or a queue spent by an impact is dropped without a word (the bucket's contract: a sender past its budget
// costs no answer); a cut's request is answered, since its saw waits for the word, and a reply has a budget of its own.
void Judge(coop::net::Session& s, int slot, const Payload& p) {
    const std::wstring key = coop::net::StringFromWireKey(p.key);
    if (!g_budget[slot].Take(kBreakBudget, coop::net::NowMs())) {
        if (p.sawn) Refuse(s, slot, key, p, coop::net::kContainerBreakTooFast);
        else ++g_droppedImpacts;
        return;
    }
    if (!s.IsSlotWorldReady(slot)) { Refuse(s, slot, key, p, coop::net::kContainerBreakNotReady); return; }
    // The hacksaw drill's refused arm: every cut a client asks is refused.
    static const bool s_refuseAll = coop::config::ResolveFlag(coop::config_registry::rows::sawn_refuse_all);
    if (p.sawn && s_refuseAll) { Refuse(s, slot, key, p, coop::net::kContainerBreakNotTaken); return; }
    // A dead player cuts nothing: it has no body to measure the saw's reach from, so the answer is that one.
    if (p.sawn && coop::players::Registry::Get().LifeOf(static_cast<uint8_t>(slot)) == coop::players::PuppetLife::Dead) {
        UE_LOGW("container_break: slot %d is dead -- its cut of '%ls' is not made", slot, key.c_str());
        Refuse(s, slot, key, p, coop::net::kContainerBreakOutOfReach);
        return;
    }
    void* c = NamedProp(p, key);
    if (!c || !R::IsLive(c) || (!p.sawn && !BreaksOnHost(c))) {
        Refuse(s, slot, key, p, coop::net::kContainerBreakNotFound);
        return;
    }
    // A part of the base computer is not cut: its destroy for a guest is refused (remote_prop), so the scraps would be made
    // beside a part that stands. [dev] cut: the drill's red arm leaves the test out.
    if (p.sawn && coop::named_child::IsNamedKey(key) && !coop::named_child::Red("cut")) {
        Refuse(s, slot, key, p, coop::net::kContainerBreakNotTaken);
        return;
    }
    if (p.sawn) {
        // The saw was held for the seconds it took to cut; the owed hand state, announced ahead of this request on the one
        // ordered lane, is applied now, so a request that rests on the hand it was sent from is judged against it.
        coop::hand_item::ApplyOwedNow(s, static_cast<uint8_t>(slot));
        if (!coop::hand_item::HeldClassIs(static_cast<uint8_t>(slot), kSawClass)) {
            Refuse(s, slot, key, p, coop::net::kContainerBreakNoSaw);
            return;
        }
    } else if (!Authors(c, slot)) {
        Refuse(s, slot, key, p, coop::net::kContainerBreakNotAuthor);
        return;
    }
    SawReach reach;
    if (p.sawn) {
        reach = MeasureSawReach(slot, c);
        if (!reach.ok || reach.dist > kSawReachCm) {
            char line[400];
            UE_LOGW("container_break: slot %d's cut of '%ls' is out of reach: %s", slot, key.c_str(),
                    reach.ok ? SawReachLine(reach, line, sizeof(line)) : "the puppet's or the prop's position did not read");
            Refuse(s, slot, key, p, coop::net::kContainerBreakOutOfReach);
            return;
        }
    } else if (!InReach(slot, c, BreakReach(c, slot))) {
        // A syncer's copy may have flown far, so its reach is the distance a syncer may stand at. A false claim on a prop
        // it syncs gains a break, or a blast, at most that far from its own puppet, whose place is the sender's own pose.
        Refuse(s, slot, key, p, coop::net::kContainerBreakOutOfReach);
        return;
    }
    if (p.sawn) {
        const uint8_t refused = g_cut(s, slot, c, key);
        if (refused != 0) { Refuse(s, slot, key, p, refused); return; }
        ++g_cuts;
        char line[400];
        UE_LOGI("container_break: slot %d's cut of '%ls' is made (#%u)%s%s", slot, key.c_str(), g_cuts, g_cuts <= 5 ? ": " : "",
                g_cuts <= 5 ? SawReachLine(reach, line, sizeof(line)) : "");
        Answer(s, slot, key, p, coop::net::kContainerBreakDone, 0);
        return;
    }
    if (!Break(c, p.fire != 0)) { Refuse(s, slot, key, p, coop::net::kContainerBreakNotBroken); return; }
    {
        ++g_broken;
        UE_LOGI("container_break: slot %d broke '%ls' -- the host's copy breaks (%s, #%u)", slot, key.c_str(),
                p.fire ? "fire" : "impact", g_broken);
    }
}

void HostServe(coop::net::Session& s) {
    for (int slot = 1; slot < g_inbox.size(); ++slot) {
        SendOwed(s, slot);
        if (g_inbox[slot].empty()) continue;
        std::vector<Payload> queued;
        queued.swap(g_inbox[slot]);
        for (const Payload& p : queued) Judge(s, slot, p);
    }
}

// A message this peer does not act on, at the first twenty and each fiftieth after: no honest peer sends one. MTA
// disconnects a peer whose packet is impossible (reference/mtasa-blue/Server/mods/deathmatch/logic/CRPCFunctions.cpp:98-103);
// a client of ours is bounded by the budgets and the checks and the host may relay, so a malformed message is counted and
// dropped, never a disconnect.
void Drop(const char* why, int slot) {
    ++g_malformed;
    if (g_malformed <= 20 || g_malformed % 50 == 0)
        UE_LOGW("container_break: a message from slot %d dropped (%s); %u so far", slot, why, g_malformed);
}

// A request already waiting stands for the hit that repeats (a bouncing container takes several in a second).
enum class Put { Full, Fresh, Repeat };

Put Enqueue(const Payload& p) {
    for (const Payload& q : g_outbox)
        if (SameRequest(q, p)) return Put::Repeat;
    if (p.op == coop::net::kContainerBreakAsk && !p.sawn) {
        const auto now = std::chrono::steady_clock::now();
        g_sent.erase(std::remove_if(g_sent.begin(), g_sent.end(),
                                    [&](const auto& e) { return now - e.second >= kSentStandsFor; }),
                     g_sent.end());
        for (const auto& e : g_sent)
            if (SameRequest(e.first, p)) return Put::Repeat;
    }
    if (g_outbox.size() >= kOutboxCap) return Put::Full;
    g_outbox.push_back(p);
    if (p.op == coop::net::kContainerBreakAsk) ++g_asked;
    return Put::Fresh;
}

}  // namespace

void Install(coop::net::Session* session, CutFn cut) {
    g_cut = cut;
    g_session.store(session, std::memory_order_release);
}

// An unkeyed one is not shared state (no peer holds a copy to agree with), so its local break stays. A keyed one
// never breaks on this copy: with the queue full the hit is dropped and logged, not run (a client-first break would put
// its spill on this client alone while its destroy took the host's copy). MTA's vehicle damage takes no client verdict
// either (reference/mtasa-blue/Server/mods/deathmatch/logic/CGame.cpp:2430-2431: applied only for the element's syncer).
bool RequestFromClient(void* owner, bool fire) {
    // The drill's red: the hit runs on this copy and asks the host nothing.
    static const bool s_breakOff = coop::config::ResolveFlag(coop::config_registry::rows::break_request_off);
    if (s_breakOff) return false;
    // [dev] the guest's acts drill's red arm: this client asks for a container only.
    if (!owner || !R::IsLive(owner) || !(coop::dev::guest_acts_red::Is("break") ? ci::IsContainer(owner) : BreaksOnHost(owner)))
        return false;
    const std::wstring key = KeyOf(owner);
    if (key.empty()) return false;
    Payload p{};
    coop::net::WireKeyFromString(key, p.key);
    p.op = coop::net::kContainerBreakAsk;
    p.fire = fire ? 1 : 0;
    switch (Enqueue(p)) {
    case Put::Full:
        ++g_outboxFull;
        if (g_outboxFull <= 20 || g_outboxFull % 50 == 0)
            UE_LOGW("container_break: this client's %zu requests are waiting for the host -- the %s of '%ls' is dropped (%u)",
                    kOutboxCap, fire ? "fire" : "hit", key.c_str(), g_outboxFull);
        break;
    case Put::Fresh:
        UE_LOGI("container_break: this player broke '%ls' (%s) -- the host breaks it (#%u)", key.c_str(),
                fire ? "fire" : "impact", g_asked);
        break;
    case Put::Repeat: break;
    }
    return true;
}

bool RequestSaw(const std::wstring& propKey, uint32_t elementId) {
    if (propKey.empty() || propKey.size() >= sizeof(coop::net::WireKey::data)) return false;
    Payload p{};
    coop::net::WireKeyFromString(propKey, p.key);
    p.elementId = elementId;
    p.op = coop::net::kContainerBreakAsk;
    p.sawn = 1;
    const Put put = Enqueue(p);
    if (put == Put::Full) return false;
    if (put == Put::Fresh)
        UE_LOGI("container_break: this player's saw asks the host to make the cut of '%ls' (#%u)", propKey.c_str(), g_asked);
    return true;
}

uint32_t AskedCount() { return g_asked; }

uint32_t DoneAnswerCount() { return g_doneAnswers; }
uint32_t RefusedAnswerCount() { return g_refusedAnswers; }
uint8_t LastRefusalReason() { return g_lastRefusal; }

void Tick() {
    coop::net::Session* s = Live();
    if (!s) return;
    if (s->role() == coop::net::Role::Host) {
        HostServe(*s);
        return;
    }
    if (g_outbox.empty() || !coop::net_pump::HasAnnouncedWorldReady()) return;
    for (auto it = g_outbox.begin(); it != g_outbox.end();) {
        if (!s->SendReliable(coop::net::ReliableKind::ContainerBreakRequest, &*it, sizeof(*it))) break;
        if (it->op == coop::net::kContainerBreakAsk && !it->sawn) g_sent.push_back({*it, std::chrono::steady_clock::now()});
        it = g_outbox.erase(it);
    }
}

void OnMessage(coop::net::Session& s, int senderSlot, const void* payload, size_t payloadLen) {
    if (senderSlot < 0 || senderSlot >= coop::players::kMaxPeers) { Drop("a slot outside the table", senderSlot); return; }
    if (!payload || payloadLen != sizeof(Payload)) { Drop("a payload that is not a break request's size", senderSlot); return; }
    Payload p{};
    std::memcpy(&p, payload, sizeof(p));
    if (p.key.len == 0 || p.key.len > sizeof(p.key.data)) { Drop("a key length the wire does not carry", senderSlot); return; }
    if (p.fire > 1 || p.sawn > 1 || (p.fire && p.sawn)) {
        Drop("a fire or sawn flag the wire does not carry", senderSlot);
        return;
    }
    if (s.role() == coop::net::Role::Host) {
        if (senderSlot == 0 || p.reason != 0 || p.op != coop::net::kContainerBreakAsk) {
            Drop("a client may only ask, with no reason", senderSlot);
            return;
        }
        std::vector<Payload>& queue = g_inbox[senderSlot];
        for (const Payload& q : queue)
            if (SameRequest(q, p)) return;   // the request that waits answers this one too
        for (const Owed& o : g_owed[senderSlot])
            if (SameRequest(o.ask, p)) return;   // so does the answer that is owed
        if (queue.size() < kSlotQueue) { queue.push_back(p); return; }
        // A queue past its size: an impact is dropped without a word, a cut is answered (its saw waits for it).
        if (p.sawn) Refuse(s, senderSlot, coop::net::StringFromWireKey(p.key), p, coop::net::kContainerBreakTooFast);
        else ++g_droppedImpacts;
        return;
    }
    const bool refusal = p.op == coop::net::kContainerBreakRefused && p.reason >= coop::net::kContainerBreakNotFound &&
                         p.reason <= coop::net::kContainerBreakNotBroken;
    const bool done = p.op == coop::net::kContainerBreakDone && p.reason == 0 && p.sawn == 1 && p.fire == 0;
    if (senderSlot != 0 || !(refusal || done)) {
        Drop("the host's word is a refusal with a known reason or a cut made", senderSlot);
        return;
    }
    const std::wstring key = coop::net::StringFromWireKey(p.key);
    if (done) {
        ++g_doneAnswers;
        coop::props::hacksaw_cut::OnDone(key);
        return;
    }
    ++g_refusedAnswers;
    g_lastRefusal = p.reason;
    UE_LOGW("container_break: the host refused this client's %s of '%ls' (%s) -- nothing was broken there",
            p.sawn ? "cut" : p.fire ? "fire" : "hit", key.c_str(), ReasonName(p.reason));
    if (p.sawn) {
        coop::props::hacksaw_cut::OnRefused(key);
        return;
    }
    // A refused hit or fire broke nothing, so the next blow is a new request.
    Payload asked = p;
    asked.op = coop::net::kContainerBreakAsk;
    g_sent.erase(std::remove_if(g_sent.begin(), g_sent.end(),
                                [&](const auto& e) { return SameRequest(e.first, asked); }),
                 g_sent.end());
}

void OnDisconnect() {
    if (g_asked || g_broken || g_cuts || g_refused || g_malformed || g_refusedAnswers || g_doneAnswers)
        UE_LOGI("container_break: session end -- asked=%u, host broke=%u cut=%u refused=%u (impacts dropped=%u, replies "
                "dropped=%u), answers seen: done=%u refused=%u, queue full=%u, malformed=%u", g_asked, g_broken, g_cuts,
                g_refused, g_droppedImpacts, g_repliesDropped, g_doneAnswers, g_refusedAnswers, g_outboxFull, g_malformed);
    g_asked = g_broken = g_cuts = g_refused = g_malformed = g_refusedAnswers = 0;
    g_lastRefusal = 0;
    g_doneAnswers = g_droppedImpacts = g_repliesDropped = g_outboxFull = 0;
    g_outbox.clear();
    g_sent.clear();
    for (int i = 0; i < g_inbox.size(); ++i) g_inbox[i].clear();
    for (int i = 0; i < g_owed.size(); ++i) g_owed[i].clear();
    for (int i = 0; i < g_budget.size(); ++i) g_budget[i].Reset();
    for (int i = 0; i < g_replyBudget.size(); ++i) g_replyBudget[i].Reset();
    g_session.store(nullptr);
}

}  // namespace coop::props::container_break
