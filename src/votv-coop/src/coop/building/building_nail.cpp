// coop/building/building_nail.cpp -- see coop/building/building_nail.h.

#include "coop/building/building_nail.h"

#include "coop/building/building_birth.h"  // MarkChanged
#include "coop/building/building_enrol.h"  // WalkLivePieces
#include "coop/building/building_inert.h"  // ClientMustCancel
#include "coop/building/building_session.h"
#include "coop/building/building_watch.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/building_state_drill.h"
#include "coop/element/bind_wait.h"
#include "coop/net/protocol.h"  // ReliableKind
#include "coop/element/registry.h"
#include "coop/props/hung_props.h"  // OnNailed: what the host nails is followed to its rest
#include "coop/props/host_spawn_watcher.h"  // IsPendingSpawn
#include "ue_wrap/actors/nail.h"
#include "ue_wrap/actors/prop.h"  // IsDescendantOfProp
#include "ue_wrap/actors/prop_rest.h"  // a link wakes no resting end
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine_attach.h"
#include "ue_wrap/facts/function_row.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace coop::building_nail {
namespace {

namespace BS  = coop::building_state;
namespace BSD = coop::dev::building_state_drill;
namespace BWT = coop::element::bind_wait;
namespace BW  = coop::building_watch;
namespace NL  = ue_wrap::nail;
namespace SG  = ue_wrap::script_gate;
namespace R   = ue_wrap::reflection;

constexpr uint16_t kHoldKind = static_cast<uint16_t>(coop::net::ReliableKind::BuildingState);  // the holds are this lane's
constexpr float kPoseTolerance = 0.01f;  // cm and degrees: a copy within it of the host's attachment is left alone

// The bodies this lane watches. nail_C owns the first six and no subclass overrides them; the balloon's setNail ties it to a nail.
UE_FACT_FN(kRowAea, "building_nail", L"nail_C", L"aea", Declared);
UE_FACT_FN(kRowNailNail, "building_nail", L"nail_C", L"nailNail", Declared);
UE_FACT_FN(kRowAddDamage, "building_nail", L"nail_C", L"addDamage", Declared);
UE_FACT_FN(kRowD1, "building_nail", L"nail_C", L"d1", Declared);
UE_FACT_FN(kRowD2, "building_nail", L"nail_C", L"d2", Declared);
// One literal on one line: the fact-row tools read a row's function name from a single string.
UE_FACT_FN(kRowBroken, "building_nail", L"nail_C", L"BndEvt__PhysicsConstraint_K2Node_ComponentBoundEvent_0_ConstraintBrokenSignature__DelegateSignature", Declared);
UE_FACT_FN(kRowSetNail, "building_nail", L"prop_balloon_C", L"setNail", Declared);

constexpr int kTagAea = 0x424E4C30;  // 'BNL0'
constexpr int kTagNailNail = 0x424E4C31;
constexpr int kTagAddDamage = 0x424E4C32;
constexpr int kTagD1 = 0x424E4C33;
constexpr int kTagD2 = 0x424E4C34;
constexpr int kTagBroken = 0x424E4C35;
constexpr int kTagSetNail = 0x424E4C36;

// A copy of the host's nail: the host's last suffix, which ends are not bound here yet, and where its link stands.
struct Copy {
    ue_wrap::CachedObjRef actor;
    BS::NailSuffix        suffix;
    uint8_t               waiting = 0;      // bit 0: end A is not bound here, bit 1: end B
    bool                  linking = false;  // processKeys ran: the copy's aea POST completes the link
    bool                  linked = false;
    bool                  linkFailed = false;  // processKeys did not run: the next state links the copy again, whatever its ends
    bool                  broken = false;      // the host's last record said the nail is broken
};
std::unordered_map<uint32_t, Copy> g_copies;  // by the nail's element id

// The pin answers' generation (Pinned): a nail's birth, its break, its ends paired or re-traced and a copy's host record
// each move it on, and the cached answers are dropped at the next ask.
uint64_t g_pinGen = 1;
void Repinned() { ++g_pinGen; }

// The copies waiting on one end id, and whether this module marked the id deferred (another module's mark is not ours to end).
struct EndWait {
    std::vector<uint32_t> nails;
    bool                  marked = false;
};
std::unordered_map<uint32_t, EndWait> g_ends;  // by the end's element id

// The end ids building_apply gave up on: no bind will come, so a nail that names one is left unlinked and takes no hold.
// Bounded by the ids the session has seen; cleared with the rest of the module's state.
std::unordered_set<uint32_t> g_givenUp;

uint32_t g_holdsTaken = 0, g_linked = 0, g_unconstrained = 0;

// [dev] Whether the building state drill's red `arm` is the setting: said once per arm.
bool Red(BSD::Arm arm, const char* name) {
    if (BSD::CurrentArm() != arm) return false;
    static bool sSaid[BSD::kArmCount] = {};
    bool& said = sSaid[static_cast<size_t>(arm)];
    if (!said) {
        said = true;
        UE_LOGW("building_nail: [dev] building_state_drill=%s -- that step of the lane is skipped", name);
    }
    return true;
}

// ---- the engine reads and actions the link makes (the selftest replaces them) ----

void* BoundActor(uint32_t eid) {
    const coop::element::Element* e = coop::element::Registry::Get().Get(eid);
    return e ? e->LiveActor() : nullptr;
}

bool DefaultEndBound(uint32_t eid) { return BoundActor(eid) != nullptr; }

bool DefaultCopyLive(uint32_t nailEid) {
    const auto it = g_copies.find(nailEid);
    return it != g_copies.end() && it->second.actor.Get() != nullptr;
}

bool DefaultLink(uint32_t nailEid) {
    const auto it = g_copies.find(nailEid);
    return it != g_copies.end() && NL::ProcessKeys(it->second.actor.Get());
}

selftest::Hooks g_hooks = {&DefaultEndBound, &DefaultCopyLive, &DefaultLink};

// The host element id of `actor` on this peer, 0 when it is null or no element.
uint32_t EidOf(void* actor) {
    if (!actor) return 0;
    const coop::element::ElementId eid = coop::element::Registry::Get().EidForActor(actor);
    return coop::element::Registry::IsAllowedHostAllocatedEid(eid) ? eid : 0;
}

bool ActiveClient() { return coop::building_session::ActiveSession(coop::net::Role::Client) != nullptr; }

// ---- the link ----

uint8_t UnboundMask(const BS::NailSuffix& s) {
    uint8_t m = 0;
    if (s.eidA != 0 && !g_hooks.endBound(s.eidA)) m |= 1;
    if (s.eidB != 0 && !g_hooks.endBound(s.eidB)) m |= 2;
    return m;
}

void OnEndBound(const uint8_t* bytes, size_t n, int senderSlot);

// The copy waits on `end`: the first one marks it deferred and holds one replay, which the end's bind runs. An end given up
// never binds: the copy stays unlinked (its waiting bit stays set) and no hold or mark is taken.
void WaitOn(uint32_t nailEid, uint32_t end) {
    if (g_givenUp.count(end) != 0) return;
    EndWait& w = g_ends[end];
    if (w.nails.empty()) {
        w.marked = !BWT::IsDeferred(end);
        // Other lanes' messages for this id now wait for its bind; MTA drops what names a missing element (CRPCFunctions.cpp:156-164).
        if (w.marked) BWT::MarkDeferred(end, "a nail's end whose birth is not here yet");
        if (BWT::Hold(end, kHoldKind, 0, &OnEndBound, &end, sizeof(end), /*coalesce=*/true)) ++g_holdsTaken;
        else UE_LOGW("building_nail: the hold for end eid=%u was refused -- the copy of nail eid=%u stays unlinked", end, nailEid);
    }
    w.nails.push_back(nailEid);
}

// The copy no longer waits on `end`; the last copy to go drops the hold and ends the mark this module took.
void StopWaiting(uint32_t nailEid, uint32_t end, const char* why) {
    const auto it = g_ends.find(end);
    if (it == g_ends.end()) return;
    auto& v = it->second.nails;
    for (size_t i = 0; i < v.size(); ++i)
        if (v[i] == nailEid) {
            v.erase(v.begin() + static_cast<std::ptrdiff_t>(i));
            break;
        }
    if (!v.empty()) return;
    BWT::Drop(end, kHoldKind, why);
    if (it->second.marked) BWT::Unmark(end);
    g_ends.erase(it);
}

void StopWaitingAll(uint32_t nailEid, const Copy& c, const char* why) {
    if (c.waiting & 1) StopWaiting(nailEid, c.suffix.eidA, why);
    if ((c.waiting & 2) && !((c.waiting & 1) && c.suffix.eidB == c.suffix.eidA)) StopWaiting(nailEid, c.suffix.eidB, why);
}

// Every end is bound: the game resolves the keys, and the copy's own aea completes the link (OnAeaPost).
void Link(uint32_t nailEid, Copy& c) {
    c.waiting = 0;
    c.linked = false;
    c.linking = false;
    c.linkFailed = false;
    if (!g_hooks.copyLive(nailEid)) return;  // the copy is gone: nothing to link
    c.linking = g_hooks.link(nailEid);
    if (!c.linking) {
        c.linkFailed = true;
        UE_LOGW("building_nail: processKeys did not run on the copy of nail eid=%u -- the host's next state links it again", nailEid);
    }
}

// The replay of an end's hold: it bound here. Each copy waiting on it clears that end, and links when none is left.
void OnEndBound(const uint8_t* bytes, size_t n, int) {
    uint32_t end = 0;
    if (n != sizeof(end)) return;
    std::memcpy(&end, bytes, sizeof(end));
    const auto it = g_ends.find(end);
    if (it == g_ends.end()) return;
    std::vector<uint32_t> nails;
    nails.swap(it->second.nails);
    g_ends.erase(it);
    for (uint32_t nailEid : nails) {
        const auto c = g_copies.find(nailEid);
        if (c == g_copies.end()) continue;
        if (c->second.suffix.eidA == end) c->second.waiting &= static_cast<uint8_t>(~1);
        if (c->second.suffix.eidB == end) c->second.waiting &= static_cast<uint8_t>(~2);
        if (c->second.waiting == 0) Link(nailEid, c->second);
    }
}

// Whether the copy's actual ends are the suffix's: an end the host names by element id is that element's actor here, and
// an end it does not name is no element here.
bool EndsMatch(void* actor, const BS::NailSuffix& s) {
    void* a = nullptr;
    void* b = nullptr;
    NL::EndActors(actor, a, b);
    return EidOf(a) == s.eidA && EidOf(b) == s.eidB;
}

// The ends of a copy that rest as the game links or this lane attaches it: both wake them (the game's `assign` switches the
// simulation off and on, a constraint is made and broken, a weld is redone), and an end that hangs would fall, since the
// copy's nail holds nothing. What moves them is the host's stream alone, so they sleep again where they are.
struct RestingEnds {
    void* actor[2] = {};
    void* mesh[2] = {};

    void Ask(const BS::NailSuffix& s) {
        actor[0] = s.eidA != 0 ? BoundActor(s.eidA) : nullptr;
        actor[1] = s.eidB != 0 && s.eidB != s.eidA ? BoundActor(s.eidB) : nullptr;
        for (int i = 0; i < 2; ++i) mesh[i] = ue_wrap::prop_rest::RestingMesh(actor[i]);
    }
    void SleepAgain(uint32_t nailEid) const {
        for (int i = 0; i < 2; ++i)
            if (ue_wrap::prop_rest::SleepAgain(actor[i], mesh[i]))
                UE_LOGI("building_nail: the nail eid=%u woke a resting end, put back to sleep", nailEid);
    }
};
RestingEnds g_linkRest;            // asked as the copy's aea starts, put back as it ends
uint32_t    g_linkRestNail = 0;    // the copy they are of

// The copy attached to the element the host's is attached to, at the host's relative transform: neither a carry in flight
// nor a settle moves it off the host's spot, and a broken copy rides the host's end. A parent not bound here leaves it where it is.
void Reattach(const Copy& c) {
    if (Red(BSD::Arm::NailAttachOff, "nail_attach_off")) return;
    void* const nail = c.actor.Get();
    void* const parent = c.suffix.parentEid != 0 ? BoundActor(c.suffix.parentEid) : nullptr;
    if (!nail || !parent) return;
    void* now = nullptr;
    ue_wrap::FVector loc{};
    ue_wrap::FRotator rot{};
    if (ue_wrap::engine::GetAttachParentActor(nail, now) && now == parent && NL::ReadRelativeTransform(nail, loc, rot) &&
        std::fabs(loc.X - c.suffix.relLoc[0]) <= kPoseTolerance && std::fabs(loc.Y - c.suffix.relLoc[1]) <= kPoseTolerance &&
        std::fabs(loc.Z - c.suffix.relLoc[2]) <= kPoseTolerance && std::fabs(rot.Pitch - c.suffix.relRot[0]) <= kPoseTolerance &&
        std::fabs(rot.Yaw - c.suffix.relRot[1]) <= kPoseTolerance && std::fabs(rot.Roll - c.suffix.relRot[2]) <= kPoseTolerance)
        return;
    const ue_wrap::FVector hostLoc{c.suffix.relLoc[0], c.suffix.relLoc[1], c.suffix.relLoc[2]};
    const ue_wrap::FRotator hostRot{c.suffix.relRot[0], c.suffix.relRot[1], c.suffix.relRot[2]};
    if (!NL::AttachToWithRelative(nail, parent, hostLoc, hostRot))
        UE_LOGW("building_nail: the copy %p could not be attached to its host parent (eid=%u)", nail, c.suffix.parentEid);
}

// ---- the constraint ----

// A nail whose two ends are both props holds no constraint on a client: the host's is the only one, and it streams the pair.
void UnconstrainIfProps(void* nail) {
    void* a = nullptr;
    void* b = nullptr;
    if (!NL::EndActors(nail, a, b) || !a || Red(BSD::Arm::NailUnconstrainOff, "nail_unconstrain_off")) return;
    // [dev] nail_pin_break: a nail pinned to anything else is unconstrained too, so a pinned box falls.
    const bool bothProps = b && ue_wrap::prop::IsDescendantOfProp(a) && ue_wrap::prop::IsDescendantOfProp(b);
    if (!bothProps && !Red(BSD::Arm::NailPinBreak, "nail_pin_break")) return;
    if (NL::BreakConstraintOf(nail, L"PhysicsConstraint")) ++g_unconstrained;
    else UE_LOGW("building_nail: BreakConstraint did not run on the nail %p between two props", nail);
}

// The host's nail broke (its record says so). A pair of props holds no constraint here, but a pin to anything else keeps
// one, and the delegate body that would break it is cancelled on a client: the break crosses as a state and is made here,
// so the pinned box is freed where the host's is.
void BreakHeldPin(void* nail) {
    void* a = nullptr;
    void* b = nullptr;
    if (!NL::EndActors(nail, a, b)) return;
    if (a && b && ue_wrap::prop::IsDescendantOfProp(a) && ue_wrap::prop::IsDescendantOfProp(b)) return;  // UnconstrainIfProps's
    if (NL::BreakConstraintOf(nail, L"PhysicsConstraint")) ++g_unconstrained;
    else UE_LOGW("building_nail: BreakConstraint did not run on the broken nail %p", nail);
}

// The copy's aea starts: which of its ends rest.
SG::Verdict OnAeaPre(const SG::Call& c) {
    g_linkRestNail = 0;
    if (!ActiveClient()) return SG::Verdict::Run;
    const uint32_t eid = coop::element::Registry::Get().EidForActor(c.object);
    const auto it = g_copies.find(eid);
    if (it == g_copies.end() || !it->second.linking) return SG::Verdict::Run;
    g_linkRest.Ask(it->second.suffix);
    g_linkRestNail = eid;
    return SG::Verdict::Run;
}

// The copy's aea ran, which is the game's own link of the ends: the constraint goes, then the host's attachment is set.
void OnAeaPost(const SG::Call& c) {
    Repinned();
    if (!ActiveClient()) return;
    UnconstrainIfProps(c.object);
    const uint32_t eid = coop::element::Registry::Get().EidForActor(c.object);
    const auto it = g_copies.find(eid);
    if (it == g_copies.end() || !it->second.linking) return;
    if (it->second.broken) BreakHeldPin(c.object);
    it->second.linking = false;
    it->second.linked = true;
    Reattach(it->second);
    if (g_linkRestNail == eid) g_linkRest.SleepAgain(eid);
    g_linkRestNail = 0;
    ++g_linked;
    UE_LOGI("building_nail: LINKED eid=%u (ends %u,%u parent %u)", eid, it->second.suffix.eidA, it->second.suffix.eidB,
            it->second.suffix.parentEid);
}

// A nail built on a client (the projectile's, the held prop's) is a pair of props too.
void OnNailNailPost(const SG::Call& c) {
    Repinned();
    if (ActiveClient()) UnconstrainIfProps(c.object);
    else coop::hung_props::OnNailed(c.object);
}

// The balloon's constraint ties it to the nail's A root: both props, so the host's is the only one.
R::ParamOffset g_nailParam{L"nail"};
void OnSetNailPost(const SG::Call& c) {
    if (!ActiveClient()) return;
    const int32_t off = g_nailParam.Of(c.function);
    void* nail = nullptr;
    if (off < 0 || !c.locals) return;
    std::memcpy(&nail, c.locals + off, sizeof(nail));
    void* a = nullptr;
    void* b = nullptr;
    if (!nail || !NL::EndActors(nail, a, b) || !a || !ue_wrap::prop::IsDescendantOfProp(a) ||
        !ue_wrap::prop::IsDescendantOfProp(c.object))
        return;
    if (NL::BreakConstraintOf(c.object, L"PhysicsConstraint")) ++g_unconstrained;
    else UE_LOGW("building_nail: BreakConstraint did not run on the balloon %p tied to a prop", c.object);
}

// ---- the host's changes, the client's cancels ----

// The host's `broken` body set the flag and moved the attachment to A; addDamage re-traces and may pair or end the nail.
void OnChangePost(const SG::Call& c) {
    Repinned();
    coop::building_birth::MarkChanged(c.object, false);
}

void OnAddDamagePost(const SG::Call& c) {
    if (R::IsLive(c.object)) OnChangePost(c);  // a nail that ended in its own addDamage is announced as a destroy
}

// The host's destroy is the only one: a client's addDamage and the destroy of an end (d1, d2) do not end or change a nail,
// and a local PhysX break of a kept pin does not run the broken body (it would set `broken`, move the attachment and let
// nail_pin_C destroy itself): the host's break arrives as a state. A client's own swing at a nail is also claimed
// (coop/building/hit_target_building): the claim asks the host, which runs the nail's addDamage, and this row cancels the client's
// call beside it, as it does on every other route.
SG::Verdict OnClientPre(const SG::Call&) {
    return coop::building_inert::ClientMustCancel() ? SG::Verdict::Cancel : SG::Verdict::Run;
}

// d1 and d2 are the destroy of an end: [dev] nail_dcancel_off lets them run, so the end's destroy takes the copy and its drop.
SG::Verdict OnClientPreEnd(const SG::Call& c) {
    return Red(BSD::Arm::NailDcancelOff, "nail_dcancel_off") ? SG::Verdict::Run : OnClientPre(c);
}

BW::Row g_rows[] = {
    {&kRowAea, kTagAea, &OnAeaPre, &OnAeaPost},
    {&kRowNailNail, kTagNailNail, nullptr, &OnNailNailPost},
    {&kRowBroken, kTagBroken, &OnClientPre, &OnChangePost},
    {&kRowAddDamage, kTagAddDamage, &OnClientPre, &OnAddDamagePost},
    {&kRowD1, kTagD1, &OnClientPreEnd, nullptr},
    {&kRowD2, kTagD2, &OnClientPreEnd, nullptr},
    {&kRowSetNail, kTagSetNail, nullptr, &OnSetNailPost},
};
BW::Set g_set{g_rows, sizeof(g_rows) / sizeof(g_rows[0]), "building_nail"};

void CollectLiveNail(void* ctx, void* actor) {
    static_cast<std::vector<ue_wrap::CachedObjRef>*>(ctx)->emplace_back().Set(actor);
}

void CollectNail(void* ctx, void* actor, void* cls) {
    if (NL::IsNailClass(cls)) static_cast<std::vector<ue_wrap::CachedObjRef>*>(ctx)->emplace_back().Set(actor);
}

// Forgets the copy's table entry and what it alone waited on.
void Forget(uint32_t nailEid, const char* why) {
    const auto it = g_copies.find(nailEid);
    if (it == g_copies.end()) return;
    StopWaitingAll(nailEid, it->second, why);
    g_copies.erase(it);
}

}  // namespace

bool SuffixOf(void* nail, BS::NailSuffix& out) {
    out = BS::NailSuffix{};
    void* a = nullptr;
    void* b = nullptr;
    void* parent = nullptr;
    ue_wrap::FVector loc{};
    ue_wrap::FRotator rot{};
    if (!NL::EndActors(nail, a, b) || !ue_wrap::engine::GetAttachParentActor(nail, parent) ||
        !NL::ReadRelativeTransform(nail, loc, rot))
        return false;
    out.eidA = EidOf(a);
    out.eidB = EidOf(b);
    out.parentEid = EidOf(parent);
    out.relLoc[0] = loc.X;
    out.relLoc[1] = loc.Y;
    out.relLoc[2] = loc.Z;
    out.relRot[0] = rot.Pitch;
    out.relRot[1] = rot.Yaw;
    out.relRot[2] = rot.Roll;
    return true;
}

bool EndPending(void* nail) {
    if (!NL::IsNailClass(R::ClassOf(nail))) return false;
    void* a = nullptr;
    void* b = nullptr;
    if (!NL::EndActors(nail, a, b)) return false;
    return (a && EidOf(a) == 0 && coop::host_spawn_watcher::IsPendingSpawn(a)) ||
           (b && EidOf(b) == 0 && coop::host_spawn_watcher::IsPendingSpawn(b));
}

void OnApplied(uint32_t nailEid, void* actor, const BS::NailSuffix& s, bool broken, bool built) {
    Repinned();
    auto it = g_copies.find(nailEid);
    if (it != g_copies.end() && actor && it->second.actor.Get() != actor) Forget(nailEid, "the copy's actor changed");
    it = g_copies.find(nailEid);
    const bool fresh = it == g_copies.end();
    Copy& c = fresh ? g_copies[nailEid] : it->second;
    if (fresh) c.actor.Set(actor);
    const BS::NailSuffix before = c.suffix;
    const bool relink = fresh ? (built || (actor && !EndsMatch(actor, s)))
                              : (before.eidA != s.eidA || before.eidB != s.eidB || c.linkFailed);
    if (relink && !fresh) StopWaitingAll(nailEid, c, "the host's nail changed its ends");
    c.suffix = s;
    const bool brokeNow = broken && (fresh || !c.broken);  // a copy's first record that says broken counts as turning it
    c.broken = broken;
    if (relink) {
        c.waiting = Red(BSD::Arm::NailHoldOff, "nail_hold_off") ? 0 : UnboundMask(s);  // [dev] the red links at once
        c.linked = false;
        c.linking = false;
        c.linkFailed = false;
        if ((c.waiting & 1) != 0) WaitOn(nailEid, s.eidA);
        if ((c.waiting & 2) != 0 && !((c.waiting & 1) != 0 && s.eidB == s.eidA)) WaitOn(nailEid, s.eidB);
        if (c.waiting == 0) Link(nailEid, c);
        return;
    }
    if (fresh) c.linked = true;  // linked by the game's own load; only the attachment is the host's to set
    if (c.linked) {
        RestingEnds rest;
        rest.Ask(s);
        Reattach(c);
        rest.SleepAgain(nailEid);
        if (brokeNow) BreakHeldPin(c.actor.Get());  // an unlinked copy's aea POST does it once the ends resolve
    }
}

void OnAdopted(void* actor) {
    if (ActiveClient() && NL::IsNailClass(R::ClassOf(actor))) UnconstrainIfProps(actor);
}

void OnCopyEnd(uint32_t nailEid) { Forget(nailEid, "the copy ended"); }

void OnEndGivenUp(uint32_t endEid) {
    g_givenUp.insert(endEid);
    const auto it = g_ends.find(endEid);
    if (it == g_ends.end()) return;
    // A Drop and an Unmark: the hold and the mark this module took go, nothing replays; the copies waiting stay unlinked.
    BWT::Drop(endEid, kHoldKind, "the end will not be built here");
    if (it->second.marked) BWT::Unmark(endEid);
    g_ends.erase(it);
}

void OnClientWorldReady() {
    if (!ActiveClient()) return;
    std::vector<ue_wrap::CachedObjRef> nails;
    // The nail classes' own instance lists; only while the object index cannot answer, the walk of every piece answers.
    if (!NL::ForEachLiveNail(&CollectLiveNail, &nails)) {
        static bool sSaid = false;
        if (!sSaid) {
            sSaid = true;
            UE_LOGI("building_nail: the object index cannot list the nail classes now -- the world-ready sweep walks every piece");
        }
        if (!coop::building_enrol::WalkLivePieces(&CollectNail, &nails)) return;
    }
    const uint32_t before = g_unconstrained;
    for (const ue_wrap::CachedObjRef& ref : nails)
        if (void* nail = ref.Get()) UnconstrainIfProps(nail);
    UE_LOGI("building_nail: world-ready sweep: %zu nail(s) live, %u constraint(s) broken", nails.size(), g_unconstrained - before);
}

namespace {
// Nails born, from the object index's own drain: the pin answers' cache follows them (Pinned). A nail's death needs no
// event: the walk skips an edge whose nail is gone.
std::unordered_map<void*, bool> g_nailClass;   // class -> is it a nail's; a class that unloads leaves it
void OnObjectBorn(void*, void*, void* cls, int32_t) {
    auto it = g_nailClass.find(cls);
    if (it == g_nailClass.end()) {
        if (!ue_wrap::object_index::ClassByName(L"nail_C")) return;   // no nail before its class; nothing kept
        it = g_nailClass.emplace(cls, NL::IsNailClass(cls)).first;
    }
    if (it->second) Repinned();
}
void OnClassUnlisted(void*, void* cls, uint64_t) { g_nailClass.erase(cls); }
}  // namespace

void InstallWatches() {
    BW::Register(g_set);
    ue_wrap::object_index::Listener births{nullptr, &OnObjectBorn, nullptr};
    births.OnClassUnlisted = &OnClassUnlisted;
    if (!ue_wrap::object_index::AddListener(births))
        UE_LOGE("building_nail: the object index refused the nail births -- a nail born later pins nothing on this peer");
}

void Clear() {
    for (auto& kv : g_ends) {
        BWT::Drop(kv.first, kHoldKind, "the world changed or the session ended");
        if (kv.second.marked) BWT::Unmark(kv.first);
    }
    g_ends.clear();
    g_givenUp.clear();
    g_copies.clear();
    Repinned();
    if (g_holdsTaken || g_linked || g_unconstrained)
        UE_LOGI("building_nail: %u end hold(s) taken, %u copy(ies) linked, %u constraint(s) broken", g_holdsTaken, g_linked,
                g_unconstrained);
    g_holdsTaken = g_linked = g_unconstrained = 0;
}

bool IsLinked(uint32_t nailEid) {
    const auto it = g_copies.find(nailEid);
    return it != g_copies.end() && it->second.linked;
}

bool Tracks(uint32_t nailEid) { return g_copies.find(nailEid) != g_copies.end(); }

uint32_t HoldsTaken() { return g_holdsTaken; }

namespace {
// One unbroken nail's ends, read when the cache was built. A nail or an end that died since is skipped at the walk.
// `world`: the game marked the nail driven into the world (its `nailed` and `static` set, as nailNail sets them for a hit
// on the Landscape or a static mesh); an end with no actor is the world only then, and an unpaired nail's empty end is none.
struct NailEdge {
    void* nail;
    R::SlotId nailSlot;
    void* a;
    R::SlotId aSlot;
    void* b;
    R::SlotId bSlot;
    bool world;
};
constexpr size_t kMaxPinHops = 8;   // props nailed in a chain, walked from the asked one

// The cache of Pinned: the edges of every live nail and each asked prop's answer, built at the generation g_pinAt.
std::vector<NailEdge> g_pinEdges;
struct PinAnswer {
    R::SlotId slot;   // the prop's slot when asked: another object at the same address is asked again
    bool pinned;
};
std::unordered_map<void*, PinAnswer> g_pinAnswers;
uint64_t g_pinAt = 0;

R::BoolOffset g_brokenOff{L"broken"}, g_staticOff{L"static"}, g_nailedOff{L"nailed"};
bool NailFlag(R::BoolOffset& flag, void* nail) {
    int32_t off = -1;
    uint8_t mask = 0;
    return flag.Of(nail, off, mask) && off >= 0 && (static_cast<const uint8_t*>(nail)[off] & mask) != 0;
}
bool NailBrokenNow(void* nail) { return NailFlag(g_brokenOff, nail); }

void CollectEdge(void* ctx, void* nail) {
    void* a = nullptr;
    void* b = nullptr;
    if (!NL::EndActors(nail, a, b) || NailBrokenNow(nail) || (!a && !b)) return;
    const bool world = NailFlag(g_nailedOff, nail) && NailFlag(g_staticOff, nail);
    static_cast<std::vector<NailEdge>*>(ctx)->push_back(
        NailEdge{nail, R::SlotOf(nail), a, R::SlotOf(a), b, R::SlotOf(b), world});
}

bool WalkPinned(void* prop) {
    std::vector<void*> seen{prop};
    for (size_t i = 0; i < seen.size() && i < kMaxPinHops; ++i) {
        for (const NailEdge& e : g_pinEdges) {
            const bool isA = e.a == seen[i];
            if (!isA && e.b != seen[i]) continue;
            if (!R::IsLiveAt(e.nail, e.nailSlot) || !R::IsLiveAt(seen[i], isA ? e.aSlot : e.bSlot)) continue;
            void* const other = isA ? e.b : e.a;
            if (!other) {
                if (e.world) return true;   // the world: the Landscape, a static mesh
                continue;                   // an unpaired end pins nothing
            }
            if (!R::IsLiveAt(other, isA ? e.bSlot : e.aSlot)) continue;
            if (!ue_wrap::prop::IsDescendantOfProp(other)) return true;
            if (std::find(seen.begin(), seen.end(), other) == seen.end()) seen.push_back(other);
        }
    }
    return false;
}
}  // namespace

bool Pinned(void* prop, bool election) {
    if (!prop || !R::IsLive(prop)) return false;
    // [dev] the nail drill's two reds: the election's guard has its own, so the claim's can be reached with it on.
    if (election ? Red(BSD::Arm::NailGuardSwingOff, "nail_guard_swing_off") : Red(BSD::Arm::NailGuardOff, "nail_guard_off"))
        return false;
    if (g_pinAt != g_pinGen) {
        g_pinEdges.clear();
        g_pinAnswers.clear();
        // The nail classes' own instance lists; while the object index cannot answer, nothing is kept and the prop is free.
        if (!NL::ForEachLiveNail(&CollectEdge, &g_pinEdges)) return false;
        g_pinAt = g_pinGen;
    }
    const auto it = g_pinAnswers.find(prop);
    if (it != g_pinAnswers.end() && R::IsLiveAt(prop, it->second.slot)) return it->second.pinned;
    const bool pinned = WalkPinned(prop);
    g_pinAnswers[prop] = PinAnswer{R::SlotOf(prop), pinned};
    return pinned;
}

void selftest::SetHooks(const Hooks* hooks) {
    // While test hooks stand, this module's counters are scratch: the selftest leaves no trace for a drill that reads them.
    static uint32_t sSaved[3] = {};
    static bool sHooked = false;
    if (hooks && !sHooked) {
        sSaved[0] = g_holdsTaken;
        sSaved[1] = g_linked;
        sSaved[2] = g_unconstrained;
    } else if (!hooks && sHooked) {
        g_holdsTaken = sSaved[0];
        g_linked = sSaved[1];
        g_unconstrained = sSaved[2];
    }
    sHooked = hooks != nullptr;
    g_hooks = hooks ? *hooks : Hooks{&DefaultEndBound, &DefaultCopyLive, &DefaultLink};
}

}  // namespace coop::building_nail
