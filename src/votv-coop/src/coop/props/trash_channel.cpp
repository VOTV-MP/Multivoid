// coop/props/trash_channel.cpp -- see coop/props/trash_channel.h. The client-initiated grab and
// throw intent lane (the senders, the host executors, the holder registry and the client carry
// toggles) lives in trash_grab_intent.cpp; this core reaches the holder registry only through
// the ops in trash_channel_detail.h.

#include "coop/props/trash_channel.h"

#include "trash_channel_detail.h"  // co-located private header (src tree, not include/)

#include "coop/dev/end_red.h"   // [dev] end_drill's mute of the end handler, and its red of the land commit's test
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/element/death_seam.h"  // a carried clump's end of play
#include "coop/element/mirror_managers.h"  // PropMirrors: whether an ended clump's element is still registered
#include "coop/element/registry.h"    // EidForActor (birth prune) + Get(eid) (the ended and resting clumps)
#include "coop/player/puppet_carry_drive.h"  // OnTakenOver: a taker ends a client's carry drive
#include "coop/props/pile_look.h"
#include "coop/props/remote_prop.h"   // RegisterPropMirror (the single rebind entry point)
#include "ue_wrap/engine/engine.h"      // the per-form scale and the transform and velocity reads
#include "ue_wrap/core/log.h"
#include "ue_wrap/actors/prop.h"        // IsGarbageClump (rest detection)
#include "ue_wrap/core/reflection.h"  // ClassNameOf / InternalIndexOf / IsLiveByIndex
#include "ue_wrap/core/types.h"       // FVector / FRotator / NormalizeAxis

#include <atomic>
#include <cstdint>
#include <cstring>
#include <string>
#include <unordered_map>

namespace coop::trash_channel {
namespace {

namespace R = ue_wrap::reflection;

// The session the end-of-play handler sends through: cached by Install, it lives for the process.
std::atomic<coop::net::Session*> g_session{nullptr};

// The per-eid sync-time context. The host is the authority (the bump writes it through the
// convert); a client is a pure mirror (the inbound adopt writes it). Both game thread only,
// and the two never run on the same machine for the same eid, so there is no contention.
std::unordered_map<uint32_t, uint8_t> g_ctx;  // eid -> current generation (0 = never transitioned)

// The wrap-aware generation compare: is `a` at least as new as `b`? A byte context will not
// realistically wrap within one eid's grab sequence, but the signed-difference test is correct
// across the wrap.
inline bool AtLeast(uint8_t a, uint8_t b) {
    return static_cast<int8_t>(static_cast<uint8_t>(a - b)) >= 0;
}

// Advance E's generation, skipping the 0 no-enforcement sentinel on wrap.
uint8_t Bump(uint32_t E) {
    uint8_t& c = g_ctx[E];
    c = static_cast<uint8_t>(c + 1);
    if (c == 0) c = 1;
    return c;
}

// Re-skin eid E onto `actor` in place. The mirror registration is the single rebind entry
// point: it routes on the Element's authoritative mirror flag (a mirror is re-pointed; a host's
// own local element rebinds through the tracker, keeping the forward map consistent), so it is
// correct for a host re-pointing its own pile or clump.
void RebindE(coop::element::ElementId E, void* actor) {
    coop::remote_prop::RegisterPropMirror(E, actor, L"", R::ClassNameOf(actor), /*senderSlot=*/0,
                                          /*rebindInPlace=*/true);
}

// The clump birth certificates (see trash_channel.h): clump actor to the source pile's eid and
// chip type, recorded by the deferred-spawn thunk at the clump's spawn, consumed by the held
// edge (or by the grab intent for a puppet grab). TTL-pruned in the tick; an expiring
// certificate whose clump is still live and tracked gets its conversion expressed there, since
// a denied grab still converted the world. The index is the clump's object-array index at
// birth, for the liveness check across the multi-tick TTL; never a raw check on a possibly
// freed pointer.
struct ClumpBirth { uint32_t eid = 0; uint8_t chipType = 0; uint32_t bornTick = 0; int32_t idx = -1; };
std::unordered_map<void*, ClumpBirth> g_clumpBirths;
constexpr uint32_t kClumpBirthTtlTicks = 60;  // ~1s; the grab's clump enters the hand within a few frames

// The carry latch and the land settle, host side; see trash_channel.h for the model. Presence
// in the map is carrying; the rest tick count drives the guaranteed-termination pass, and a
// clump's end of play closes its lane (OnPropEnd).
struct CarryLane {
    uint32_t lastTick  = 0;  // last activity (diagnostic)
    int      restTicks = 0;  // ticks the clump lay free (un-held) below the rest speed, counted in steps of 3
    bool     isClump   = false;  // the lane's actor was a garbage clump when the lane opened
    bool     bornRow   = false;  // opened by a birth or census row (OpenPushedCarry's why is not "push")
};
std::unordered_map<uint32_t, CarryLane> g_carry;
struct LandSettle {
    int               countdown;  // ticks until COMMIT (a re-grab CANCELS first)
    int               sincePile;  // ticks since the held ToPile (the ToPile->ToClump gap, logged on CANCEL)
    uint8_t           chipType;
    // The spawned pile actor and its object-array index. At the deferred-spawn POST the pile is
    // not yet positioned (the finish runs later), so the location, rotation and scale captured
    // then are the clump fallback; at the commit, after the finish, the pile's real transform is
    // re-read through this pointer, liveness-checked since it is cached across the multi-tick
    // settle. A committing settle always has a live, settled pile, so the re-read is the
    // authoritative source and the fallback covers a pile that somehow died.
    void*             pileActor = nullptr;
    int32_t           pileIdx   = -1;
    ue_wrap::FVector  scale{1.f, 1.f, 1.f};  // FALLBACK scale (clump/default at the thunk; re-read at COMMIT)
    ue_wrap::FVector  loc;                    // FALLBACK loc  (the clump's -- ~radius high; re-read at COMMIT)
    ue_wrap::FRotator rot;                    // FALLBACK rot  (the clump's tumble; re-read at COMMIT)
    std::string       cls;        // the pile class to broadcast at COMMIT
    bool              carried = true;  // a carry's land, which a re-grab can still prove churn
    bool              fallbackKnown = true;  // false: the clump's location or rotation was unread at the thunk
};
std::unordered_map<uint32_t, LandSettle> g_settle;

uint32_t g_tick = 0;
int g_reopenBirthSeen = 0, g_reopenCensusSeen = 0;   // the pushed-carry opens by those two routes, for the log's rate
constexpr int kLandSettleTicks = 6;   // K: > a synchronous churn re-grab (~1 frame). TUNE from the CANCEL-gap log.

std::string NarrowAscii(const std::wstring& w) {          // BP class names are ASCII -> lossless narrowing.
    std::string s; s.reserve(w.size());
    for (wchar_t c : w) s.push_back(static_cast<char>(c));
    return s;
}

// The one convert payload: every field a convert carries, at the context given.
coop::net::PropConvertPayload BuildConvert(coop::element::ElementId E, uint8_t kind, uint8_t ctx,
                                           const ue_wrap::FVector& loc, const ue_wrap::FRotator& rot,
                                           const ue_wrap::FVector& scale, uint8_t chipType,
                                           const std::string& cls) {
    coop::net::PropConvertPayload p{};
    p.oldEid = static_cast<uint32_t>(E);                  // bind model: oldEid == newEid == E
    p.newEid = static_cast<uint32_t>(E);
    p.pileClass.len = 0;
    for (size_t i = 0; i < cls.size() && i < 63; ++i) p.pileClass.data[p.pileClass.len++] = cls[i];
    p.locX = loc.X; p.locY = loc.Y; p.locZ = loc.Z;
    p.rotPitch = ue_wrap::NormalizeAxis(rot.Pitch);
    p.rotYaw   = ue_wrap::NormalizeAxis(rot.Yaw);
    p.rotRoll  = ue_wrap::NormalizeAxis(rot.Roll);
    // The host's real per-form scale (a clump and a pile differ), so the mirror is host-sized.
    p.scaleX = scale.X; p.scaleY = scale.Y; p.scaleZ = scale.Z;
    p.chipType = chipType;
    p.kind     = kind;
    p.ctx      = ctx;
    // A land carries the look the game just drew for the new pile (coop/props/pile_look.h). E's
    // actor is that pile by now: the re-pile thunk re-pointed the element in the tick it spawned.
    if (kind == coop::net::propconvert_kind::kToPile) {
        coop::element::Element* el = coop::element::Registry::Get().Get(E);
        void* pile = el ? el->GetActor() : nullptr;
        if (pile && R::IsLiveByIndex(pile, el->GetInternalIdx())) {
            // Absent when E is a clump again by the commit (the fallback land below): that land
            // names no pile, and the next one carries the look.
            p.look = coop::pile_look::Capture(pile);
            if (p.look.sclX != 0) coop::pile_look::LogLandLook("HOST", static_cast<uint32_t>(E), pile);
        }
    }
    return p;
}

// The single convert BROADCAST, which bumps the context. OnHostConvert calls it for the open
// (the real grab) and the not-carrying land; the tick calls it for the settle commit (the real
// land). `why` is a log tag.
uint8_t BroadcastConvert(coop::net::Session& s, coop::element::ElementId E, uint8_t kind,
                         const ue_wrap::FVector& loc, const ue_wrap::FRotator& rot,
                         const ue_wrap::FVector& scale, uint8_t chipType, const std::string& cls,
                         const char* why) {
    const uint8_t ctx = Bump(static_cast<uint32_t>(E));
    const coop::net::PropConvertPayload p = BuildConvert(E, kind, ctx, loc, rot, scale, chipType, cls);
    s.SendReliable(coop::net::ReliableKind::PropConvert, &p, sizeof(p));
    UE_LOGI("[TRASH-CH] HOST BROADCAST %s eid=%u ctx=%u (%s) at (%.1f,%.1f,%.1f) variant=%u",
            kind == coop::net::propconvert_kind::kToClump ? "ToClump" : "ToPile",
            static_cast<unsigned>(E), static_cast<unsigned>(ctx), why,
            p.locX, p.locY, p.locZ, static_cast<unsigned>(chipType));
    return ctx;
}

// Cancel E's pending land settle: a re-grab arrived, so the preceding re-pile was churn, not
// the land. Logs the to-pile-to-to-clump gap, the churn re-grab latency, which is what the
// settle window is tuned from.
void CancelSettle(uint32_t eid, const char* why) {
    auto it = g_settle.find(eid);
    if (it == g_settle.end()) return;
    UE_LOGI("[TRASH-CH] HOST land-settle CANCEL eid=%u gap=%d ticks (%s) -- ToPile->ToClump latency (tune K from this)",
            eid, it->second.sincePile, why);
    g_settle.erase(it);
}

// Hold E's to-pile until the settle commits it: the pile is not positioned at the deferred-spawn
// POST, so its transform is read at the commit. `carried` for a carry's land, which a re-grab
// within the window proves churn; an uncarried land only waits for its pile to be placed.
void StartSettle(uint32_t eid, void* pile, const ue_wrap::FVector& loc, const ue_wrap::FRotator& rot,
                 const ue_wrap::FVector& scale, uint8_t chipType, const std::string& cls, bool carried,
                 bool fallbackKnown) {
    LandSettle ls{};
    ls.countdown = kLandSettleTicks; ls.sincePile = 0;
    ls.chipType  = chipType; ls.loc = loc; ls.rot = rot; ls.cls = cls; ls.scale = scale;
    ls.pileActor = pile; ls.pileIdx = R::InternalIndexOf(pile);
    ls.carried = carried;
    ls.fallbackKnown = fallbackKnown;
    g_settle[eid] = ls;
}

// Open E's carry: the one to-clump broadcast and the latch that suppresses the churn until the
// real land. A grab's clump and a broom's swept clump both open here; `why` tags the broadcast. A
// land still settling for E is over: its pile has just become this clump.
void OpenCarry(coop::net::Session& s, coop::element::ElementId E, void* actor, const ue_wrap::FVector& loc,
               const ue_wrap::FRotator& rot, const ue_wrap::FVector& scale, uint8_t chipType,
               const std::string& cls, const char* why) {
    const uint32_t eid = static_cast<uint32_t>(E);
    CancelSettle(eid, why);
    // A new carry of E: a puppet drive still streaming an EARLIER carry's flight is over.
    coop::puppet_carry_drive::OnTakenOver(E);
    CarryLane& lane = g_carry[eid];
    lane.lastTick = g_tick;
    lane.isClump  = ue_wrap::prop::IsGarbageClump(actor);
    BroadcastConvert(s, E, coop::net::propconvert_kind::kToClump, loc, rot, scale, chipType, cls, why);
    UE_LOGI("[TRASH-CH] HOST carry OPEN eid=%u -- churn re-pile/re-grab suppressed until the land", eid);
}

dev::EndCloseFn g_endCloseObserver = nullptr;   // [dev] end_drill's: told of each carry closed below

// A Prop element's end of play, handed out by the death seam's drain: a carried clump that ended with no
// land -- consumed, or destroyed with no re-pile rebind -- closes its carry here. A settle in flight owns
// its own closure (the commit in TickCarry). The drain comes after the frame's spawns, so a re-pile or a
// re-grab has already moved the element onto its new actor. A local element's end is told by
// coop/props/prop_end; a mirror's is told here.
void OnPropEnd(const coop::element::death_seam::Death& death) {
    namespace ER = coop::dev::end_red;
    if (ER::Armed() && ER::Is(ER::Red::Prop, death.actor)) return;   // [dev] end_drill's control
    const uint32_t eid = static_cast<uint32_t>(death.eid);
    const auto it = g_carry.find(eid);
    if (it == g_carry.end()) return;   // nearly every prop has none
    auto* s = g_session.load(std::memory_order_acquire);
    if (!s || !s->running() || s->role() != coop::net::Role::Host) return;
    if (g_settle.find(eid) != g_settle.end()) return;
    coop::element::Element* e = coop::element::Registry::Get().Get(death.eid);
    void* const now = LiveActorOf(death.eid);
    if (now && (now != death.actor || e->GetInternalIdx() != death.actorIndex)) return;   // the entity lives on
    // An element already gone was told by whoever took it.
    const bool tell = death.mirror && s->connected() && coop::element::PropMirrors().Get(death.eid) != nullptr;
    const bool bornRow = it->second.bornRow;
    g_carry.erase(it);   // no settle to drop with it: this is ForgetEid's whole work here
    ClearHeldBy(eid);
    if (g_endCloseObserver) g_endCloseObserver(eid);
    if (tell) {
        coop::net::PropDestroyPayload dp{};
        dp.key.len   = 0;
        dp.elementId = eid;
        s->SendPropDestroy(dp);
    }
    // A birth or census row's clump the game consumes is a normal end; a carried one dying unexpectedly is not.
    const char* const told = tell ? "PropDestroy(eid) sent" : "no PropDestroy from the channel";
    if (bornRow)
        UE_LOGI("[TRASH-CH] HOST carry eid=%u born clump ENDED with no re-pile -- lane CLOSED, %s", eid, told);
    else
        UE_LOGW("[TRASH-CH] HOST carry eid=%u actor ENDED with no re-pile -- lane CLOSED, %s", eid, told);
}

}  // namespace

void Install(coop::net::Session* session) {
    g_session.store(session, std::memory_order_release);
    static bool s_endsHeard = false;
    if (!s_endsHeard)
        s_endsHeard = coop::element::death_seam::Subscribe(coop::element::ElementType::Prop, &OnPropEnd);
}

void OnHostConvert(coop::net::Session& s, coop::element::ElementId E, uint8_t kind, void* newActor,
                   const ue_wrap::FVector& loc, const ue_wrap::FRotator& rot, uint8_t chipType,
                   bool transformKnown) {
    if (E == 0u || E == coop::element::kInvalidId || !newActor) return;
    const uint32_t eid     = static_cast<uint32_t>(E);
    const bool     toClump = (kind == coop::net::propconvert_kind::kToClump);
    const bool     carrying = (g_carry.find(eid) != g_carry.end());

    RebindE(E, newActor);                                 // ALWAYS track the live actor locally (keep the rebind)
    const std::string cls = NarrowAscii(R::ClassNameOf(newActor));
    const ue_wrap::FVector scale = ue_wrap::engine::GetActorScale3D(newActor);  // the new form's real scale

    if (toClump) {
        if (!carrying) {
            // Open: the real grab (pile to clump, through the clump adoption). Broadcast the one
            // to-clump and start the carry; the host's churn (the re-pile and auto-re-grab) is
            // suppressed until the real land.
            OpenCarry(s, E, newActor, loc, rot, scale, chipType, cls, "GRAB OPEN");
        } else {
            // Defensive: a to-clump reaching here while carrying (the held edge's re-grab is the
            // normal path, and the thunk skips pile sources, so it should not). Folded as churn:
            // rebound already, any pending settle cancelled, the broadcast and the context bump
            // suppressed.
            g_carry[eid].lastTick = g_tick;
            CancelSettle(eid, "re-grab(convert)");
            UE_LOGI("[TRASH-CH] HOST SUPPRESS ToClump eid=%u (carry re-grab) -- rebound, no broadcast/ctx", eid);
        }
    } else {  // kToPile
        if (!carrying) {
            // A re-pile not tracked as a carry (an ambient or untracked clump, or a land after the
            // carry closed at rest): no churn to fold, but the pile is unpositioned at this POST and
            // the captured transform is the clump's, a radius high. The broadcast waits for the
            // settle's commit to read the placed pile, as a carried land's does, or every peer sets
            // its pile down where the clump was.
            StartSettle(eid, newActor, loc, rot, scale, chipType, cls, /*carried=*/false, transformKnown);
        } else {
            // Carrying: this re-pile is either a churn re-pile (a re-grab follows within the window
            // and cancels the settle) or the real land (no re-grab, and the tick commits it). Hold
            // the broadcast and the context bump and capture the payload; a later to-pile before
            // the commit refreshes the settle, latest wins.
            g_carry[eid].lastTick = g_tick;
            StartSettle(eid, newActor, loc, rot, scale, chipType, cls, /*carried=*/true, transformKnown);
            UE_LOGI("[TRASH-CH] HOST land-settle START eid=%u K=%d -- holding the ToPile (re-grab within K = "
                    "churn; no re-grab = the real land)", eid, kLandSettleTicks);
        }
    }
}

void OnHostRegrab(coop::net::Session& s, coop::element::ElementId E, void* newClump) {
    if (E == 0u || E == coop::element::kInvalidId || !newClump) return;
    const uint32_t eid = static_cast<uint32_t>(E);
    if (g_carry.find(eid) == g_carry.end()) return;       // not carrying -> not a churn re-grab of E
    g_carry[eid].lastTick = g_tick;
    RebindE(E, newClump);                                 // keep E on the live held clump (the carry stream continues)
    CancelSettle(eid, "re-grab");                         // a re-grab proves the preceding re-pile was churn
    // The host's hand or a broom took E. A client still holding it (the host's hand can take a
    // clump out of a puppet's: it is a simulating body like any other) holds it no longer and is
    // told so, and its puppet's handle lets go, or two handles pull one body and the clump's re-pile
    // gate keeps reading the puppet as its holder. A drive still streaming E's flight ends too: kept,
    // it would find its clump gone with no settle and retire E.
    EndHoldTakenOver(s, eid);
    coop::puppet_carry_drive::OnTakenOver(E);
    UE_LOGI("[TRASH-CH] HOST carry re-grab eid=%u -- rebound onto the new held clump, settle cancelled "
            "(churn, not the land)", eid);
}

void ExpressClumpGeneration(coop::net::Session& s, coop::element::ElementId E, void* clump, int slot) {
    if (E == 0u || E == coop::element::kInvalidId || !clump) return;
    ue_wrap::FVector clumpLoc{};
    ue_wrap::FRotator clumpRot{};
    if (!ue_wrap::engine::TryGetActorLocation(clump, clumpLoc) ||
        !ue_wrap::engine::TryGetActorRotation(clump, clumpRot)) {
        UE_LOGW("[TRASH-CH] HOST clump generation eid=%u not expressed -- the clump's location or rotation could "
                "not be read", static_cast<unsigned>(E));
        return;
    }
    uint8_t& ctx = g_ctx[static_cast<uint32_t>(E)];
    if (ctx == 0) ctx = 1;   // born here, with the expression below: never a generation nobody was told of
    const coop::net::PropConvertPayload p = BuildConvert(
        E, coop::net::propconvert_kind::kToClump, ctx, clumpLoc, clumpRot, ue_wrap::engine::GetActorScale3D(clump),
        ue_wrap::prop::GetChipType(clump), NarrowAscii(R::ClassNameOf(clump)));
    if (slot >= 0) s.SendReliableToSlot(slot, coop::net::ReliableKind::PropConvert, &p, sizeof(p));
    else           s.SendReliable(coop::net::ReliableKind::PropConvert, &p, sizeof(p));
    UE_LOGI("[TRASH-CH] HOST clump generation eid=%u ctx=%u -> %s (behind its row; no bump)",
            static_cast<unsigned>(E), static_cast<unsigned>(ctx), slot >= 0 ? "the joining slot" : "every ready peer");
}

void* LiveActorOf(coop::element::ElementId E) {
    coop::element::Element* e = coop::element::Registry::Get().Get(E);
    void* a = e ? e->GetActor() : nullptr;
    return (a && R::IsLiveByIndex(a, e->GetInternalIdx())) ? a : nullptr;
}

bool IsCarrying(coop::element::ElementId E) {
    return g_carry.find(static_cast<uint32_t>(E)) != g_carry.end();
}

bool HasPendingSettle(coop::element::ElementId E) {
    return g_settle.find(static_cast<uint32_t>(E)) != g_settle.end();
}

void NoteClumpBorn(void* clump, coop::element::ElementId E, uint8_t chipType) {
    if (!clump || E == 0u || E == coop::element::kInvalidId) return;
    g_clumpBirths[clump] = ClumpBirth{static_cast<uint32_t>(E), chipType, g_tick,
                                      R::InternalIndexOf(clump)};
    // Migration first: identity moves to the successor at birth, before the pile husk's destroy
    // fires microseconds later in the same grab call. Without it the husk died still owning E,
    // the destroy seam treated the morph-husk death as element death (the keyed-prop unmark took
    // the row into the deleter, flushed after the held-edge rebind, so the row was gone), and a
    // destroy broadcast raced ahead of the to-clump: the client's mirror died, the carry lane
    // closed as for a dead clump, and the host's kinematic clump froze mid-air. The re-pile
    // direction already migrates at its thunk; this makes the grab symmetric.
    RebindE(E, clump);
    UE_LOGI("[PILE] HOST clump BORN %p from pile eid=%u variant=%u (BeginDeferred thunk -- the "
            "deterministic grab certificate; identity MIGRATED to the clump at birth; held-edge "
            "consumes it)", clump, static_cast<unsigned>(E), static_cast<unsigned>(chipType));
}

bool TakeClumpBorn(void* clump, coop::element::ElementId* outE, uint8_t* outChipType) {
    auto it = g_clumpBirths.find(clump);
    if (it == g_clumpBirths.end()) return false;
    // The recycled-slot guard: the map key is a bare pointer, so a certificate whose clump died
    // can match a different actor recycled into the same address. The reaper validates by the
    // stored birth index, and the consume path must too, or a recycled stranger walks off with a
    // dead clump's identity.
    if (!R::IsLiveByIndex(clump, it->second.idx)) {
        UE_LOGW("[PILE] TakeClumpBorn: certificate for %p is STALE (actor recycled; "
                "birth idx=%d dead) -- dropping it unconsumed", clump, it->second.idx);
        g_clumpBirths.erase(it);
        return false;
    }
    if (outE)        *outE        = static_cast<coop::element::ElementId>(it->second.eid);
    if (outChipType) *outChipType = it->second.chipType;
    g_clumpBirths.erase(it);
    return true;
}

coop::element::ElementId AdoptBornClump(coop::net::Session& s, coop::element::ElementId E,
                                        void* heldClump, const ue_wrap::FVector& clumpLoc,
                                        const ue_wrap::FRotator& clumpRot, uint8_t chipType) {
    if (!heldClump || E == 0u || E == coop::element::kInvalidId) return coop::element::kInvalidId;
    UE_LOGI("[PILE] HOST GRAB ADOPT eid=%u -- clump %p entered the hand -> binding it to the grabbed pile's "
            "eid + broadcasting convert", static_cast<unsigned>(E), heldClump);
    OnHostConvert(s, E, coop::net::propconvert_kind::kToClump, heldClump, clumpLoc, clumpRot, chipType);
    return E;
}

BornCarry OpenBornCarry(coop::net::Session& s, void* clump, const char* why) {
    const auto cert = g_clumpBirths.find(clump);
    if (cert == g_clumpBirths.end()) return BornCarry::NoCertificate;   // a hand edge took it first
    // The pile was taken inside its own land settle: the re-pile folds as the churn a re-grab is,
    // which needs no position. An open carry expresses the clump where it is, so an unreadable one
    // opens nothing and keeps its certificate for the birth-orphan express.
    const bool regrab = IsCarrying(static_cast<coop::element::ElementId>(cert->second.eid));
    ue_wrap::FVector clumpLoc{};
    ue_wrap::FRotator clumpRot{};
    if (!regrab && (!ue_wrap::engine::TryGetActorLocation(clump, clumpLoc) ||
                    !ue_wrap::engine::TryGetActorRotation(clump, clumpRot))) {
        UE_LOGW("[TRASH-CH] HOST carry for clump %p (pile eid=%u) not opened -- its location or rotation could not "
                "be read", clump, static_cast<unsigned>(cert->second.eid));
        return BornCarry::Unplaceable;
    }
    coop::element::ElementId E = coop::element::kInvalidId;
    uint8_t chipType = 0;
    if (!TakeClumpBorn(clump, &E, &chipType)) return BornCarry::NoCertificate;   // stale: the take dropped it
    if (regrab) {
        OnHostRegrab(s, E, clump);
        return BornCarry::Opened;
    }
    RebindE(E, clump);   // bound at birth already; the rebind is idempotent and keeps the row current
    OpenCarry(s, E, clump, clumpLoc, clumpRot, ue_wrap::engine::GetActorScale3D(clump), chipType,
              NarrowAscii(R::ClassNameOf(clump)), why);
    return BornCarry::Opened;
}

bool OpenPushedCarry(void* clump, const char* why) {
    const coop::element::ElementId E = coop::element::Registry::Get().EidForActor(clump);
    if (E == 0u || E == coop::element::kInvalidId) return false;   // a clump the game made of no pile
    const uint32_t eid = static_cast<uint32_t>(E);
    if (g_carry.count(eid) || g_settle.count(eid) || HeldByAny(eid)) return false;
    const uint8_t ctx = CtxForEid(E);
    if (ctx == 0) return false;   // never expressed as a clump, so no peer holds one to move
    // Its last convert made it a clump everywhere and nothing has re-skinned it since, so the roll
    // streams under that context; no convert, no bump.
    CarryLane& lane = g_carry[eid];
    lane.lastTick = g_tick;
    lane.isClump  = ue_wrap::prop::IsGarbageClump(clump);
    // A push is said each time; a birth or a census open comes in bursts, so it is said for the first three and then
    // every 64th, as the sweep's own counters are.
    const bool push = std::strcmp(why, "push") == 0;
    lane.bornRow = !push;
    int& seen = std::strcmp(why, "birth") == 0 ? g_reopenBirthSeen : g_reopenCensusSeen;
    if (push || ++seen <= 3 || seen % 64 == 0)
        UE_LOGI("[TRASH-CH] HOST carry REOPEN eid=%u ctx=%u why=%s -- the clump's roll streams until the land",
                eid, static_cast<unsigned>(ctx), why);
    return true;
}

// The client-initiated grab and throw intent lane lives in trash_grab_intent.cpp.

void TickCarry(coop::net::Session& s, void* localHeldActor) {
    ++g_tick;
    // Prune the expired birth certificates (a grab whose clump never reached the hand: hands
    // full, denied, or consumed mid-morph). Birth already migrated identity to the clump and the
    // pile husk is gone, so an expiring certificate with a live, still-tracked, un-carried clump
    // means the world did convert but no hand edge expressed it: broadcast the to-clump here, at
    // the clump's rest transform, so peers re-skin their stale pile form.
    for (auto it = g_clumpBirths.begin(); it != g_clumpBirths.end(); ) {
        if (g_tick - it->second.bornTick > kClumpBirthTtlTicks) {
            const uint32_t beid = it->second.eid;
            void* clump = it->first;
            const bool live = R::IsLiveByIndex(clump, it->second.idx);
            const bool stillOwns =
                live && coop::element::Registry::Get().EidForActor(clump) ==
                            static_cast<coop::element::ElementId>(beid);
            const bool unowned = g_carry.find(beid) == g_carry.end() &&
                                 !HeldByAny(beid);
            ue_wrap::FVector orphanLoc{};
            ue_wrap::FRotator orphanRot{};
            const bool orphanRead = stillOwns && unowned && ue_wrap::engine::TryGetActorLocation(clump, orphanLoc) &&
                                    ue_wrap::engine::TryGetActorRotation(clump, orphanRot);
            if (stillOwns && unowned && !orphanRead) {
                UE_LOGW("[PILE] HOST birth-orphan express skipped for clump %p (pile eid=%u) -- its location or "
                        "rotation could not be read", clump, static_cast<unsigned>(beid));
            } else if (stillOwns && unowned) {
                BroadcastConvert(s, static_cast<coop::element::ElementId>(beid),
                                 coop::net::propconvert_kind::kToClump,
                                 orphanLoc,
                                 orphanRot,
                                 ue_wrap::engine::GetActorScale3D(clump),
                                 it->second.chipType, NarrowAscii(R::ClassNameOf(clump)),
                                 "BIRTH-ORPHAN EXPRESS (grab denied; world converted)");
            } else {
                UE_LOGI("[PILE] HOST clump-birth certificate expired (clump %p, pile eid=%u -- "
                        "never reached the hand; live=%d stillOwns=%d unowned=%d)",
                        clump, beid, live ? 1 : 0, stillOwns ? 1 : 0, unowned ? 1 : 0);
            }
            it = g_clumpBirths.erase(it);
        } else {
            ++it;
        }
    }
    // The land settles: count down, and commit on timeout (broadcast the held to-pile and close
    // the latch). A re-grab cancels a settle before it can commit, so only a re-pile with no
    // following re-grab survives the window here, the real land (a drop, a throw, a force).
    for (auto it = g_settle.begin(); it != g_settle.end(); ) {
        LandSettle& ls = it->second;
        ++ls.sincePile;
        if (--ls.countdown <= 0) {
            const coop::element::ElementId E = static_cast<coop::element::ElementId>(it->first);
            // Only a local element goes with its pile's end; a mirror's stays and takes the path below. A local
            // pile that ended inside the window took its element with it, and that end is told: there is
            // no land to report, and a to-pile sent now would arrive behind the destroy.
            if (!coop::dev::end_red::Ghost() && !coop::element::PropMirrors().Get(E)) {   // [dev] ghost: test off
                UE_LOGI("[TRASH-CH] HOST LAND COMMIT eid=%u -- the pile ended inside the window; no convert, "
                        "settle and carry closed", static_cast<unsigned>(it->first));
                g_carry.erase(it->first);
                ClearHeldBy(it->first);
                it = g_settle.erase(it);
                continue;
            }
            // Re-read the pile's real transform now, after the finish, when the pile is positioned;
            // the thunk-captured values are the clump fallback, the pile having been unpositioned
            // at the POST. A committing settle is the real land, so its pile is alive and settled;
            // the liveness check guards the cross-tick cached pointer.
            ue_wrap::FVector  cloc   = ls.loc;
            ue_wrap::FRotator crot   = ls.rot;
            ue_wrap::FVector  cscale = ls.scale;
            const bool reread = (ls.pileActor && R::IsLiveByIndex(ls.pileActor, ls.pileIdx));
            if (!reread && !ls.carried) {
                // An uncarried re-pile whose pile went within the window -- grabbed, or morphed by a
                // grab the host denied -- has no land to report; whatever took it reports itself.
                UE_LOGI("[TRASH-CH] HOST uncarried land eid=%u dropped -- its pile is gone before the "
                        "commit", static_cast<unsigned>(it->first));
                it = g_settle.erase(it);
                continue;
            }
            ue_wrap::FVector settled{};
            ue_wrap::FRotator settledRot{};
            const bool settledRead = reread && ue_wrap::engine::TryGetActorLocation(ls.pileActor, settled) &&
                                     ue_wrap::engine::TryGetActorRotation(ls.pileActor, settledRot);
            if (!settledRead && !ls.fallbackKnown) {
                // Neither the settled pile nor the thunk's clump could be placed: no land convert goes
                // out, and the settle closes (with the carry, if one is open).
                UE_LOGW("[TRASH-CH] HOST LAND COMMIT eid=%u -- no readable transform (the pile %s, the clump "
                        "unread at the thunk); settle closed with no convert", static_cast<unsigned>(it->first),
                        reread ? "unread" : "not live");
                g_carry.erase(it->first);
                ClearHeldBy(it->first);
                it = g_settle.erase(it);
                continue;
            }
            if (settledRead) {   // unread: the fallback stands
                cloc   = settled;
                // The root's rotation. What a player sees is the child mesh's random turn on top
                // of it, which BroadcastConvert sends as the pile's look.
                crot   = settledRot;
                cscale = ue_wrap::engine::GetActorScale3D(ls.pileActor);
            }
            BroadcastConvert(s, E, coop::net::propconvert_kind::kToPile, cloc, crot, cscale, ls.chipType,
                             ls.cls, ls.carried ? "LAND COMMIT" : "LAND COMMIT (not carrying)");
            UE_LOGI("[TRASH-CH] HOST LAND COMMIT eid=%u -- %s (transform %s)", static_cast<unsigned>(E),
                    ls.carried ? "no re-grab within K -> the real land; carry CLOSED"
                               : "an uncarried re-pile, placed",
                    settledRead ? "re-read from the settled pile"
                                : (reread ? "FALLBACK (the settled pile's location or rotation unread -- clump transform)"
                                          : "FALLBACK (pile not live -- clump transform)"));
            g_carry.erase(it->first);                     // CLOSE the carry latch
            ClearHeldBy(it->first);                       // defensive: a hold ends at its let-go, before any land
            it = g_settle.erase(it);
        } else {
            ++it;
        }
    }
    // Guaranteed carry termination: every open lane must eventually close. A clump re-piles only on
    // a hit its own gate passes -- its re-pile armed, a random 0.5 to 1 s after its birth; its last
    // holder's hand empty; ground within about 41 degrees of level; the body hit not simulating --
    // so a thrown clump whose thrower's hand is busy at the land, or one whose roll ends before it
    // arms or with no such hit after, lies as a clump for good and no to-pile ever closes the lane.
    // A clump that ends is OnPropEnd's. A settle in flight owns its own closure (the commit above), so
    // those are skipped.
    constexpr int   kRestCloseTicks = 45;   // ~0.75s of stillness = the clump has landed for good
    constexpr float kRestSpeedSq    = 25.f; // (5 cm/s)^2
    for (auto it = g_carry.begin(); it != g_carry.end(); ) {
        const uint32_t eid = it->first;
        CarryLane& lane = it->second;
        if (g_settle.find(eid) != g_settle.end()) { lane.restTicks = 0; ++it; continue; }
        coop::element::Element* e = coop::element::Registry::Get().Get(
            static_cast<coop::element::ElementId>(eid));
        void* a = e ? e->GetActor() : nullptr;
        // Nothing is read off an actor that is not live; its end of play closes the lane.
        if (!a || !R::IsLiveByIndex(a, e->GetInternalIdx())) { lane.restTicks = 0; ++it; continue; }
        // Rest detection: only a clump lying free counts, not the local player's held clump (a
        // still hold has no velocity) and not a puppet-held one. A hold ends at the let-go, so a
        // thrown clump is free here from the throw on.
        // The speed is a reflected call, so a lane reads it on every third tick, offset by its eid so the lanes
        // spread across the ticks, and counts its stillness in threes: the rule stays about kRestCloseTicks ticks.
        if (lane.isClump && a != localHeldActor && !HeldByAny(eid)) {
            if ((g_tick + eid) % 3 == 0) {
                const ue_wrap::FVector v = ue_wrap::engine::GetActorVelocity(a);
                const float sp2 = v.X * v.X + v.Y * v.Y + v.Z * v.Z;
                if (sp2 < kRestSpeedSq) {
                    lane.restTicks += 3;
                    if (lane.restTicks >= kRestCloseTicks) {
                        UE_LOGI("[TRASH-CH] HOST carry eid=%u clump AT REST un-held, no re-pile -- lane "
                                "CLOSED; the clump stays world-tracked + re-grabbable (the SP end state)", eid);
                        it = g_carry.erase(it);
                        continue;
                    }
                } else {
                    lane.restTicks = 0;
                }
            }
        } else {
            lane.restTicks = 0;
        }
        ++it;
    }
}

void CloseCarry(coop::element::ElementId E) {
    if (g_carry.erase(static_cast<uint32_t>(E)))
        UE_LOGI("[TRASH-CH] HOST CloseCarry eid=%u -- the latch closed by its roll's time limit; a settle, if any, stays",
                static_cast<unsigned>(E));
}

bool IsHeld(coop::element::ElementId E) { return HeldByAny(static_cast<uint32_t>(E)); }

void ForgetEid(coop::element::ElementId E) {
    const uint32_t eid = static_cast<uint32_t>(E);
    const size_t a = g_carry.erase(eid);
    const size_t b = g_settle.erase(eid);                 // erase BOTH (no short-circuit) so neither leaks
    if (a || b)
        UE_LOGI("[TRASH-CH] HOST ForgetEid eid=%u -- carry latch + settle dropped (entity retired/destroyed)",
                static_cast<unsigned>(eid));
}

uint8_t CtxForEid(coop::element::ElementId E) {
    auto it = g_ctx.find(static_cast<uint32_t>(E));
    return (it == g_ctx.end()) ? uint8_t{0} : it->second;
}

bool AdoptInboundConvertCtx(coop::element::ElementId E, uint8_t ctx) {
    if (ctx == 0) return true;                            // legacy/non-trash -> no enforcement
    auto it = g_ctx.find(static_cast<uint32_t>(E));
    if (it != g_ctx.end() && it->second != 0 && !AtLeast(ctx, it->second)) {
        UE_LOGI("[PILE] CLIENT DROP stale convert eid=%u ctx=%u < known=%u (out-of-order / duplicate)",
                E, static_cast<unsigned>(ctx), static_cast<unsigned>(it->second));
        return false;                                    // an older convert than we've already applied
    }
    g_ctx[static_cast<uint32_t>(E)] = ctx;               // adopt the host's authoritative generation
    return true;
}

bool IsInboundStreamCtxFresh(coop::element::ElementId E, uint8_t ctx, bool requireCurrentGen) {
    if (ctx == 0) return true;                            // legacy/non-trash keyed prop -> no enforcement
    auto it = g_ctx.find(static_cast<uint32_t>(E));
    // A trash carry or throw for an eid with no convert seen yet: the to-clump convert on the
    // reliable lane has not landed, so E still renders as a pile here, and applying the clump's
    // carry pose would drive the pile to the carry point and fire its grab cue before the
    // re-skin, the double grab sound and the pre-convert pile jump (the unreliable pose beating
    // the reliable convert). Hold until the convert arrives, which it will; then the context is
    // set and poses apply to the clump.
    if (it == g_ctx.end() || it->second == 0) return false;
    // `requireCurrentGen` splits the gate by packet kind. A carry pose applies only the current
    // generation: a pose for generation N drives the gen-N rendering, which exists only after
    // convert N is adopted, and a pose ahead of its convert is held, or it drives the still
    // pre-convert old rendering (the pile jump, and a second grab cue when the convert then swaps
    // the actor and a fresh grab-in re-fires it). The reliable convert always lands, so the held
    // pose is superseded by the continuous stream and the carry just starts at the convert. A
    // release applies if not stale: a throw legitimately leads the last convert, since it is not a
    // re-skin (the clump stays a clump), so it applies at once to the current rendering, and only
    // a throw delayed past a re-pile drops.
    return requireCurrentGen ? (ctx == it->second) : AtLeast(ctx, it->second);
}

void OnDisconnect() {
    g_ctx.clear();
    g_clumpBirths.clear();  // drop unconsumed birth certificates
    g_carry.clear();    // drop all carry latches and settles
    g_settle.clear();
    ResetIntentState();  // HELD_BY + the client pending-grab/carry toggles (trash_grab_intent.cpp)
    g_tick = 0;
    g_reopenBirthSeen = g_reopenCensusSeen = 0;
}

namespace dev {
void SetEndCloseObserver(EndCloseFn fn) { g_endCloseObserver = fn; }
}  // namespace dev

}  // namespace coop::trash_channel
