// coop/dev/kerfur_colour_drill_steps.cpp -- see kerfur_colour_drill_steps.h.

#include "kerfur_colour_drill_steps.h"  // co-located private header (src tree, not include/)

#include "../creatures/creature_look.h"        // Read and Same, what a look sends
#include "../creatures/npc_mirror_families.h"  // ParkedFamilyOf, a creature's looks

#include "coop/creatures/creature_show_host.h"  // SetSentObserver
#include "coop/dev/spawn_npc.h"
#include "coop/element/element.h"
#include "coop/element/registry.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/props/prop_snapshot.h"
#include "coop/save/join_window_baseline.h"
#include "coop/session/host_world_settle.h"

#include "ue_wrap/core/class_resolve.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_pawn.h"

#include <windows.h>

#include <algorithm>
#include <map>
#include <vector>

namespace coop::dev::kerfur_colour_drill::detail::steps {
namespace {

namespace E  = ue_wrap::engine;
namespace R  = ue_wrap::reflection;
namespace EL = coop::element;
namespace B  = coop::npc_mirror_brain;
using ue_wrap::CachedObjRef;

constexpr const char* kStartWait = "the guest's ready word, the end of the join, the host's settle and the watches";

const char* g_what = kStartWait;
Done        g_done = nullptr;
Then        g_then = nullptr;
uint64_t    g_since = 0, g_bound = kBoundMs;
bool        g_ready = false, g_back = false, g_picked = false;
int         g_refused = -1;
uint32_t    g_oks = 0;  // the legs the guest said held, a bit each
Leg         g_leg = Leg::Brain;

CachedObjRef* g_waitRef = nullptr;     // the object a step waits for
const wchar_t* g_waitClass = nullptr;  // and, of a birth, its class
std::vector<void*> g_before;           // the live instances of that class before the verb

// What this host last sent of each creature's looks where the guest takes it, by element id and place. Emptied once
// the guest left, so what it holds after a rejoin reached the joiner.
std::map<uint64_t, int32_t> g_sent;

uint64_t SentKey(uint32_t eid, uint32_t place) { return (static_cast<uint64_t>(eid) << 16) | place; }

void OnSent(const coop::net::CreatureShowPayload& p, int slot, bool held) {
    if (held || p.op != coop::net::kCreatureShowLook || (slot >= 0 && slot != kGuest)) return;
    const uint32_t eid = p.eid;
    const uint32_t place = p.section;
    g_sent[SentKey(eid, place)] = p.value;
}

bool OkCame() { return (g_oks & (1u << static_cast<unsigned>(g_leg))) != 0; }

bool EidCame() {
    uint32_t eid = 0;
    return EidOf(g_waitRef->Get(), eid);
}

bool NewCame() {
    uint32_t eid = 0;
    for (void* obj : Live(g_waitClass)) {
        if (std::find(g_before.begin(), g_before.end(), obj) != g_before.end() || !EidOf(obj, eid)) continue;
        g_waitRef->Set(obj);
        return true;
    }
    return false;
}

bool LooksCame() { return LooksSent(g_waitRef->Get()); }

void ReadWords() {
    Word w;
    uint32_t v = 0;
    while (NextWord(w, v)) {
        switch (w) {
        case Word::kReady:   g_ready = true; break;
        case Word::kBack:    g_back = true; break;
        case Word::kOk:
            g_oks |= 1u << (v & 31u);
            UE_LOGI("[KCOL] held: %s", LegName(static_cast<Leg>(v)));
            break;
        case Word::kPicked:  g_picked = true; break;
        case Word::kRefused: g_refused = static_cast<int>(v); break;
        case Word::kStop:    Stop(); break;
        case Word::kInvalid:
            Invalid("guest: %s", v == static_cast<uint32_t>(Why::NoHand)   ? "its item did not come into the hand"
                                 : v == static_cast<uint32_t>(Why::NoFace) ? "its copy had no face to lose"
                                 : v == static_cast<uint32_t>(Why::NoHit)  ? "no hit was sent"
                                                                           : "a call did not dispatch");
            break;
        default: break;
        }
    }
}

}  // namespace

void Until(const char* what, Done done, Then then, uint64_t bound) {
    g_what = what;
    g_done = done;
    g_then = then;
    g_since = ::GetTickCount64();
    g_bound = bound;
}

void AwaitOk(Leg leg, Then then) {
    g_oks &= ~(1u << static_cast<unsigned>(leg));  // the answer to an earlier ask of that leg
    g_leg = leg;
    Until(LegName(leg), &OkCame, then);
}

void AwaitEid(CachedObjRef& ref, const char* what, Then then) {
    g_waitRef = &ref;
    Until(what, &EidCame, then);
}

void MarkLive(const wchar_t* className) {
    g_waitClass = className;
    g_before = Live(className);
}

void AwaitNew(CachedObjRef& into, const char* what, Then then) {
    g_waitRef = &into;
    Until(what, &NewCame, then);
}

void AwaitLooks(CachedObjRef& creature, const char* what, Then then) {
    g_waitRef = &creature;
    Until(what, &LooksCame, then);
}

bool LooksSent(void* creature) {
    uint32_t eid = 0;
    const B::Family* const family = creature ? B::ParkedFamilyOf(R::ClassOf(creature)) : nullptr;
    if (!family || !EidOf(creature, eid)) return false;
    for (size_t i = 0; i < family->lookCount; ++i) {
        int32_t value = 0;
        if (!coop::creature_look::Read(creature, family->looks[i], nullptr, value)) continue;
        const auto it = g_sent.find(SentKey(eid, static_cast<uint32_t>(i)));
        if (it == g_sent.end() || !coop::creature_look::Same(family->looks[i].kind, it->second, value)) return false;
    }
    return true;
}

void ForgetSent() { g_sent.clear(); }

bool EidOf(void* actor, uint32_t& eid) {
    if (!actor) return false;
    const EL::ElementId id = EL::Registry::Get().EidForActor(actor);
    if (id == EL::kInvalidId) return false;
    eid = static_cast<uint32_t>(id);
    return true;
}

void* Spawn(const wchar_t* className, float ahead, float right, void* beside) {
    namespace CR = ue_wrap::class_resolve;
    void* const me = Me();
    if (!me || CR::ResolveClass(className, CR::AnyFamily(), CR::Load::Immediate).state != CR::ClassState::Found)
        return nullptr;
    ue_wrap::FVector at{};
    if (!E::TryGetActorLocation(beside ? beside : me, at)) return nullptr;
    const ue_wrap::FVector f = E::GetActorForwardVector(me);
    return coop::dev::spawn_npc::SpawnAt(className, ue_wrap::FVector{at.X + f.X * ahead - f.Y * right,
                                                                     at.Y + f.Y * ahead + f.X * right, at.Z + 40.f});
}

void JudgeColour(Leg leg, void* actor, Then then) {
    uint32_t eid = 0, hsv = 0;
    ue_wrap::FLinearColor paint{};
    if (!EidOf(actor, eid) || !ReadColour(actor, hsv, paint))
        return Invalid("%s: the host's colour did not read", LegName(leg));
    Send(Word::kEid, eid);
    Send(Word::kHsvHi, hsv >> 16);
    Send(Word::kHsvLo, hsv & 0xFFFFu);
    Send(Word::kPaint, PackPaint(paint));
    Send(Word::kJudge, static_cast<uint32_t>(leg));
    AwaitOk(leg, then);
}

void JudgeLooks(Leg leg, void* creature, Then then) {
    uint32_t eid = 0, looks = 0;
    if (!EidOf(creature, eid) || !ReadLooks(creature, looks))
        return Invalid("%s: the host's looks did not read", LegName(leg));
    Send(Word::kEid, eid);
    Send(Word::kLooks, looks);
    Send(Word::kJudge, static_cast<uint32_t>(leg));
    AwaitOk(leg, then);
}

void Act(Word word, void* actor, Leg leg, Then then) {
    uint32_t eid = 0;
    if (!EidOf(actor, eid)) return Invalid("%s: the object has no element id", LegName(leg));
    Send(word, eid);
    AwaitOk(leg, then);
}

void* GuestBody() {
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(kGuest);
    return rp && rp->valid() ? rp->GetActor() : nullptr;
}

bool PutBesideGuest(void* actor) {
    void* const body = GuestBody();
    ue_wrap::FVector at{};
    return body && E::TryGetActorLocation(body, at) && E::SetActorLocation(actor, {at.X + 100.f, at.Y, at.Z});
}

bool GuestIn() {
    coop::net::Session* const s = Sess();
    return s->connected() && s->IsSlotWorldReady(kGuest) && coop::prop_snapshot::IsBracketClosed(kGuest) &&
           !coop::join_window_baseline::IsLateWindowOpen(kGuest) && coop::host_world_settle::Settled();
}

bool Ready() { return g_ready; }
bool Back() { return g_back; }
void ExpectPick() { g_picked = false; }
bool PickSaid() { return g_picked; }
void ExpectRefusal() { g_refused = -1; }
int Refused() { return g_refused; }

void Listen() {
    static bool listening = false;
    if (listening) return;
    listening = true;
    coop::creature_show_host::SetSentObserver(&OnSent);
}

void Run(Then begin) {
    ReadWords();
    if (Ended()) return;
    if (!g_done) {
        coop::net::Session* const s = Sess();
        if (!g_since && s->connected() && s->IsSlotWorldReady(kGuest)) g_since = ::GetTickCount64();
        begin();
    } else if (g_done()) {
        const Then then = g_then;
        then();
        return;
    }
    if (!Ended() && g_since && ::GetTickCount64() - g_since > g_bound) Invalid("%s did not come", g_what);
}

void Reset() {
    g_what = kStartWait;
    g_done = nullptr;
    g_then = nullptr;
    g_since = 0;
    g_bound = kBoundMs;
    g_ready = g_back = g_picked = false;
    g_refused = -1;
    g_oks = 0;
    g_before.clear();
    g_sent.clear();
}

}  // namespace coop::dev::kerfur_colour_drill::detail::steps
