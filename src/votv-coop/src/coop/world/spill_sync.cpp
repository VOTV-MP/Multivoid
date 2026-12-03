// coop/world/spill_sync.cpp -- see coop/world/spill_sync.h.

#include "coop/world/spill_sync.h"

#include "coop/config/config.h"
#include "coop/interactables/grime_judge.h"
#include "coop/interactables/grime_sync.h"
#include "coop/net/protocol.h"
#include "coop/net/refusal_tally.h"
#include "coop/net/session.h"
#include "coop/net/wire_key_util.h"
#include "coop/player/hand_item.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/props/prop_sound.h"
#include "coop/props/remote_prop.h"
#include "coop/session/net_pump.h"

#include "ue_wrap/actors/grime_spill.h"
#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/gc_pin.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/ufunction_hook.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/engine/world_identity.h"
#include "ue_wrap/facts/function_row.h"

#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

namespace coop::spill_sync {
namespace {

namespace E = ue_wrap::engine;
namespace GS = ue_wrap::grime_spill;
namespace R = ue_wrap::reflection;
namespace sg = ue_wrap::script_gate;
using Payload = coop::net::SpillPayload;

UE_FACT_FN(kRowFinishSpawningActor, "spill_sync", L"GameplayStatics", L"FinishSpawningActor", Declared);
// Every blood drop is let fall through the world's one bloodDecalMaster_C; the bleeder is known only at this call (the
// decal that lands later names the master as its source), so a client's own player is told here (effect_bloodLoss_C).
UE_FACT_FN(kRowAddParticle, "spill_sync", L"bloodDecalMaster_C", L"addParticle", Declared);
constexpr int kBloodTag = 0x424C4431;   // 'BLD1'
// prop_poo_C: its physicsImpact hit over 25 and its steppedOn (the stepping player slips) each leave a grime_poo_C.
UE_FACT_FN(kRowPooStep, "spill_sync", L"prop_poo_C", L"steppedOn", Declared);

constexpr float kReachCm = 1500.f;       // a client's spill from its body: a cup tipped or thrown near it
constexpr float kSameSpotCm = 0.001f;    // a decal of the class this near is the one a state names: a copy, and the save's
                                         // own, lie at the host's floats, and a bottle's pours land a millimetre apart
constexpr size_t kCap = 64;
constexpr size_t kMaxSpills = 512;       // the host's spills kept for a joiner
constexpr size_t kMaxLeafPending = 256;  // fallen leaves seen and not yet taken by a tick
constexpr size_t kMaxLeaves = 512;       // the host's fallen leaves kept for a joiner
constexpr size_t kMaxBlood = 512;        // the host's blood marks and poo splats kept for a joiner (the bleeding drops share it)
const wchar_t* const kLeafClass = L"grime_fallenLeaves_C";

// The decal classes the lane receives, each with the /Game path of its Blueprint (research/bp_reflection/cpp/<class>.cpp, line
// 4: Content/objects/<class>.<class>_C). A word of another peer names a class; a class not loaded here (a poo's splat on a
// machine that has met no poo) is loaded once from its row, never from a path the wire names. A name not in the table is
// refused.
struct DecalRow {
    const wchar_t* name;
    const wchar_t* path;
};
constexpr DecalRow kDecalClasses[] = {
    {L"grime_coffee_C", L"/Game/objects/grime_coffee.grime_coffee_C"},
    {L"grime_beer_C", L"/Game/objects/grime_beer.grime_beer_C"},
    {L"grime_wine_C", L"/Game/objects/grime_wine.grime_wine_C"},
    {L"grime_gasoline_C", L"/Game/objects/grime_gasoline.grime_gasoline_C"},
    {L"grime_fallenLeaves_C", L"/Game/objects/grime_fallenLeaves.grime_fallenLeaves_C"},
    {L"grime_blood2_C", L"/Game/objects/grime_blood2.grime_blood2_C"},
    {L"grime_blood2_drip_C", L"/Game/objects/grime_blood2_drip.grime_blood2_drip_C"},
    {L"grime_poo_C", L"/Game/objects/grime_poo.grime_poo_C"},
};
constexpr int kDecalClassCount = static_cast<int>(sizeof(kDecalClasses) / sizeof(kDecalClasses[0]));
ue_wrap::GcPin g_decalPins[kDecalClassCount];
bool g_decalLoadTried[kDecalClassCount] = {};
// Every Blueprint that spawns grime_blood2_C (the whole pak: a spawn passes no owner, so only its class tells them apart):
//   the host's, on every machine alone (kWorldBlood: each copy stains where its own copy struck, so the host's go out and a
//   client's own go): birch_C (killer birch at its victim), fallingBody_C (impact, 3 marks), meatEater_C, murderKerfur_C
//   (two sites), npc_angryErieFlesh_C. None of them has a child class.
//   the same on every machine (begin play, left alone): actorChipPile_C (chip type 5, and its three kinds), lockerCorpse_C.
//   one player's (a line to that player's camera gates it, left alone): skerfuroWalk_C (and its four kinds), kerfusPossessor_C.
//   the lane's own: bloodDecalMaster_C (the drops of a bleeding body) and blooder_C (the blood event), taken below.
// grime_blood2_drip_C is a grime_blood2_C and rides the bloodDecalMaster_C's drops. A sixth spawner joins the table by its class.
constexpr const wchar_t* kWorldBlood[] = {L"birch_C", L"fallingBody_C", L"meatEater_C", L"murderKerfur_C",
                                          L"npc_angryErieFlesh_C"};
constexpr int kTagPooStep = 0x53504C31;   // 'SPL1'
constexpr float kGone = -1.f;            // a payload's process: the spill was wiped away (state) or taken (intent)

// CLIENT: the blood drops of another source (an NPC or a fish bleeding in this world) the lane refused to let fall here, and
// how many of them the tick has said. The host's copy of such a mark arrives over the lane; a local one would stand beside it.
std::atomic<uint32_t> g_bloodForeign{0};
uint32_t g_bloodForeignSaid = 0;
bool g_bloodWatch = false;
std::atomic<void*> g_ownBleedCls{nullptr};   // effect_bloodLoss_C, the class of this player's own bleeding, once met
coop::net::RefusalTally g_foreignBlood{"spill"};

std::atomic<coop::net::Session*> g_session{nullptr};
std::atomic<bool> g_live{false}, g_host{false};
ue_wrap::facts::Resolved g_finish;
bool g_hooked = false;
bool g_pooWatched = false, g_pooSettled = false;
ue_wrap::CachedObjRef g_pooStepFn;   // prop_poo_C.steppedOn's UFunction, as its pre last saw it
uintptr_t g_ownStepBit = 0;          // the scope bit the pre puts on a step this client's own player makes (ScopeBitFor)
uint32_t g_world = 0;

// PRE of the blood master's addParticle. HOST: every drop is the world's. CLIENT: a drop stands when this player's own bleeding
// (effect_bloodLoss_C, which only the local player has) or a call of ours lets it fall; a drop any other caller lets fall
// is another source's (an NPC, a fish), whose mark the host makes and sends, so it is not let fall here: the body is
// refused, which is what removing the mark afterwards would leave. Untested: no NPC bleed is staged anywhere.
sg::Verdict OnAddParticlePre(const sg::Call& call) {
    if (call.tag != kBloodTag || !g_live.load(std::memory_order_relaxed) || g_host.load(std::memory_order_relaxed) ||
        call.fromOurCode || !call.callerObject)
        return sg::Verdict::Run;
    void* const cls = R::ClassOf(call.callerObject);
    void* const own = g_ownBleedCls.load(std::memory_order_relaxed);
    if (own && cls == own) return sg::Verdict::Run;
    if (!own && R::ClassNameOf(call.callerObject) == L"effect_bloodLoss_C") {
        g_ownBleedCls.store(cls, std::memory_order_relaxed);
        return sg::Verdict::Run;
    }
    g_bloodForeign.fetch_add(1, std::memory_order_relaxed);
    return sg::Verdict::Cancel;
}

// Filled inside the FinishSpawningActor callback, which only reads and stamps; drained on the next tick.
struct Flight {
    ue_wrap::CachedObjRef projectile;
    bool held = false;   // CLIENT: the liquid that spilled it was in this player's hand
};
std::vector<Flight> g_flights;
// HOST: a projectile born of a prop another player's hold drives here. That player's own copy spills it and sends its
// intent, so the host's copy of the same spill is not the host's to send.
struct ForeignFlight {
    ue_wrap::CachedObjRef projectile;
    int slot = 0;
    std::wstring cls;   // the held prop's class, for the removal's line
};
std::vector<ForeignFlight> g_foreign;
// A bottle's pour, seen as its projectile is born: the bottle, and the projectile for where it was if the bottle ended.
struct Pour {
    ue_wrap::CachedObjRef bottle, projectile;
    bool held = false;
};
std::vector<Pour> g_pours;
std::vector<coop::net::SpillPourPayload> g_pourIntents;   // HOST: clients' pours to play and relay
float g_pourSize = -1.f;    // grimeProjectile_C's default size: a break leaves it, a pour writes 1
struct Landed {
    ue_wrap::CachedObjRef decal;
    bool held = false;
    bool blood = false;      // a mark (a bleeding body's blooder_C / bloodDecalMaster_C, or a poo's splat): no splash, the blood record
    bool poo = false;        // a poo's splat (the mark above, counted apart)
    bool world = false;      // a monster's or a body's blood (kWorldBlood): the host's; a client's own copy goes
    int foreignSlot = 0;     // HOST: > 0 when the projectile was a foreign flight: the slot whose hold drove its prop
    std::wstring foreignCls;
};
std::vector<Landed> g_landed;
// The fallen leaves the hook saw (autumnLeafSpawner_C's decals): no splash, and a client's own goes. Their own list and
// record: a wind burst is many decals at once, and they must neither wait behind a spill's cap nor push a spill out of a
// joiner's replay.
std::vector<ue_wrap::CachedObjRef> g_leafLanded;
size_t g_leafPeak = 0;                              // the most leaves pending at once (Leaves)
uint32_t g_leavesDropped = 0;                       // leaves past kMaxLeafPending, which no lane takes
coop::net::RefusalTally g_leafOverflow{"spill"};    // said once per window, with the count

// HOST: every spill it sent, for its end and a joiner. CLIENT: every host spill made here, for this player's wipe.
struct Sent {
    ue_wrap::CachedObjRef decal;
    Payload p{};
};
std::vector<Sent> g_spills;
std::vector<Sent> g_leafSpills;   // HOST: the fallen leaves it sent, for a joiner; a leaf's end goes by the grime lane
std::vector<Sent> g_bloodSpills;  // HOST: the blood marks it sent, for a joiner: a bleeder never pushes a spill out of g_spills
std::vector<Sent> g_copies;
struct Intent {
    int slot = 0;
    Payload p{};
};
std::vector<Intent> g_intents;
// CLIENT: the host's spills waiting to be made, and our own spills waiting to be sent.
std::vector<Payload> g_inbox, g_outbox;

uint32_t g_sent = 0, g_made = 0, g_refused = 0, g_removed = 0;
std::atomic<uint32_t> g_splashes{0}, g_poursHeard{0}, g_poursSent{0};
uint32_t g_leavesSent = 0;   // HOST: fallen leaves the lane has taken (Leaves)
uint32_t g_bloodTaken = 0, g_bloodMade = 0;   // blood marks the lane took (host: sent; client: queued for the host), and made here from another peer's
uint32_t g_pooTaken = 0, g_pooMade = 0;       // the same for a poo's splats
uint32_t g_classesLoaded = 0;                 // decal classes this process had not met and the lane loaded from its table

// The clean drill's red arm: the lane does not take fallen leaves, so each peer keeps the ones its own spawner made.
bool LeavesLaneOff() {
    static const bool off = ::coop::config::ResolveFlag(::coop::config_registry::rows::leaves_lane_off);
    return off;
}

// The spill drill's blood step red arm: the lane does not take a bleeding body's marks, so each peer keeps its own.
bool BloodLaneOff() {
    static const bool off = ::coop::config::ResolveFlag(::coop::config_registry::rows::blood_lane_off);
    return off;
}

// The spill drill's world blood step red arm: a monster's or a body's blood is left to each peer's own copy.
bool WorldBloodOff() {
    static const bool off = ::coop::config::ResolveFlag(::coop::config_registry::rows::world_blood_off);
    return off;
}

// The spill drill's poo steps' red arms: the impact's splat is left to each peer's own copy, and the watch on a step is not made.
bool PooLaneOff() {
    static const bool off = ::coop::config::ResolveFlag(::coop::config_registry::rows::poo_lane_off);
    return off;
}
bool PooStepWatchOff() {
    static const bool off = ::coop::config::ResolveFlag(::coop::config_registry::rows::poo_step_watch_off);
    return off;
}

// The spill drill's class-load red arm: a decal class this process has not met is not loaded from the lane's table.
bool ClassLoadOff() {
    static const bool off = ::coop::config::ResolveFlag(::coop::config_registry::rows::spill_class_load_off);
    return off;
}

// The spill drill's rejoin red arm: a joiner is not sent the host's recorded blood and poo marks.
bool BloodReplayOff() {
    static const bool off = ::coop::config::ResolveFlag(::coop::config_registry::rows::blood_replay_off);
    return off;
}

// A host is live while its session runs, with or without a client: the spills it records are its world's, and a
// client that joins later is sent them (measured: a spill made while the only client was away never reached it).
coop::net::Session* Live() {
    coop::net::Session* s = g_session.load(std::memory_order_acquire);
    if (!s) return nullptr;
    if (s->role() == coop::net::Role::Host) return s->running() ? s : nullptr;
    return s->connected() ? s : nullptr;
}

bool Finite3(const float* v, float bound) {
    for (int i = 0; i < 3; ++i)
        if (!std::isfinite(v[i]) || std::fabs(v[i]) > bound) return false;
    return true;
}

bool Valid(const Payload& p) {
    if (!Finite3(p.loc, coop::net::kMaxCoord) || !Finite3(p.rot, 1000.f) || !Finite3(p.decalRot, 1000.f) ||
        !Finite3(p.scale, 20.f) || !std::isfinite(p.process) || (p.process < 0.f && p.process != kGone) ||
        p.process > 10000.f)
        return false;
    for (float s : p.scale)
        if (s < 0.01f) return false;
    return p.cls.len > 0 && p.cls.len < sizeof(p.cls.data) && p.splash <= 1;
}

Payload ToWire(const GS::Spill& s) {
    Payload p{};
    coop::net::WireKeyFromString(s.className, p.cls);
    p.loc[0] = s.location.X; p.loc[1] = s.location.Y; p.loc[2] = s.location.Z;
    p.rot[0] = s.rotation.Pitch; p.rot[1] = s.rotation.Yaw; p.rot[2] = s.rotation.Roll;
    p.scale[0] = s.scale.X; p.scale[1] = s.scale.Y; p.scale[2] = s.scale.Z;
    p.decalRot[0] = s.decalRotation.Pitch; p.decalRot[1] = s.decalRotation.Yaw; p.decalRot[2] = s.decalRotation.Roll;
    p.process = s.process;
    p.type = s.type;
    return p;
}

GS::Spill FromWire(const Payload& p) {
    GS::Spill s;
    s.className = coop::net::StringFromWireKey(p.cls);
    s.location = {p.loc[0], p.loc[1], p.loc[2]};
    s.rotation = {p.rot[0], p.rot[1], p.rot[2]};
    s.scale = {p.scale[0], p.scale[1], p.scale[2]};
    s.decalRotation = {p.decalRot[0], p.decalRot[1], p.decalRot[2]};
    s.process = p.process;
    s.type = p.type;
    return s;
}

// The grab state's two hands: a liquid in either is this player's.
bool HeldHere(void* actor) {
    void* me = coop::players::Registry::Get().Local();
    E::MainPlayerGrabState gs{};
    return actor && me && E::ReadMainPlayerGrabState(me, gs) && (gs.holdingActor == actor || gs.grabbingActor == actor);
}

// The slot of another player whose hold this copy is: a prop its hold drives through the pose stream, or the
// mirror of the item in its hand (measured: a client's cup in hand spilled on the host through the hand mirror, which
// no pose drive names). 0 when no other player holds it. Game thread, reads only.
int RemoteHolderOf(void* source) {
    if (!source) return 0;
    const int driving = coop::remote_prop::DrivingSlotOf(source);
    if (driving > 0) return driving;
    for (uint8_t s = 1; s < coop::net::kMaxPeers; ++s)
        if (coop::hand_item::MirrorActorForSlot(s) == source) return s;
    return 0;
}

// A poo of any kind: its class or an ancestor is prop_poo_C. Reads only.
bool IsPoo(void* actor) {
    for (void* c = actor ? R::ClassOf(actor) : nullptr; c; c = R::SuperStructOf(c))
        if (R::NameEquals(R::NameOf(c), L"prop_poo_C")) return true;
    return false;
}

// PRE of prop_poo_C.steppedOn. CLIENT: a step this client's own player makes is marked on the body's scope, which the
// gate unwinds on every path out of the body (a cancel, a fault the firewall absorbs), so the mark cannot outlive the
// step; a poo another player's body steps on is that player's to tell.
ue_wrap::script_gate::Verdict OnPooStepPre(const ue_wrap::script_gate::Call& c) {
    if (c.tag != kTagPooStep) return sg::Verdict::Run;
    if (!g_pooStepFn.Is(c.function)) g_pooStepFn.Set(c.function);
    static R::ParamOffset sPlayer(L"player");
    const int32_t off = c.function ? sPlayer.Of(c.function) : -1;
    void* stepper = nullptr;
    if (off >= 0 && c.locals) std::memcpy(&stepper, c.locals + off, sizeof(stepper));
    if (g_ownStepBit && !g_host.load(std::memory_order_relaxed) && stepper &&
        stepper == coop::players::Registry::Get().Local())
        sg::MarkScope(c, g_ownStepBit);
    return sg::Verdict::Run;
}

// Whether this client's own player's step on a poo is running now.
bool InOwnPooStep() {
    void* const fn = g_pooStepFn.Get();
    return fn && g_ownStepBit && (sg::ScopeBits(fn) & g_ownStepBit) != 0;
}

// Inside FinishSpawningActor: reads and stamps only, no engine call.
void OnFinishSpawnPost(void* /*context*/, void* source, void* spawned) {
    if (!g_live.load(std::memory_order_relaxed) || !spawned) return;
    if (GS::IsProjectile(spawned)) {
        float size = 0.f;
        // A bottle's pour plays its sound where it pours; its break, which leaves the default size, plays none.
        if (GS::IsBottle(source) && g_pours.size() < kCap && GS::ReadProjectileSize(spawned, size) &&
            (g_pourSize == 1.f || size == 1.f)) {
            Pour p;
            p.bottle.Set(source);
            p.projectile.Set(spawned);
            p.held = HeldHere(source);
            g_pours.push_back(p);
        }
        if (g_host.load(std::memory_order_relaxed)) {
            // The holder authors this spill through its intent; the host's copy only flew because the hold turned it over.
            const int slot = RemoteHolderOf(source);
            if (slot > 0 && g_foreign.size() < kCap) {
                ForeignFlight ff;
                ff.projectile.Set(spawned);
                ff.slot = slot;
                ff.cls = R::ClassNameOf(source);
                g_foreign.push_back(std::move(ff));
            }
            return;
        }
        if (g_flights.size() >= kCap) return;
        Flight f;
        f.projectile.Set(spawned);
        f.held = HeldHere(source);
        g_flights.push_back(f);
        return;
    }
    // Fallen leaves: the wind's timer (directionalWind_C::timer_spawnLeaves) has every autumnLeafSpawner_C trace a random
    // spot and spawn a grime_fallenLeaves_C there, on each machine, so each peer grew its own leaves. The host's go out as
    // its spills do; a client's own are removed and the host's made here.
    if (source && GS::IsDecal(spawned) && !LeavesLaneOff() && R::ClassNameOf(source) == L"autumnLeafSpawner_C") {
        if (g_leafLanded.size() >= kMaxLeafPending) {   // never dropped silently: counted, and said once a window
            ++g_leavesDropped;
            g_leafOverflow.Note(0, "a fallen leaf past the pending cap is taken by no lane", coop::net::RefusalTally::Clock::now());
            return;
        }
        ue_wrap::CachedObjRef leaf;
        leaf.Set(spawned);
        g_leafLanded.push_back(leaf);
        if (g_leafLanded.size() > g_leafPeak) g_leafPeak = g_leafLanded.size();
        coop::grime_sync::IndexNow(spawned);   // a leaf raked at once still has its end sent: the lane has it as it is born
        return;
    }
    // A poo's splat (prop_poo_C and its kinds): an impact's is the host's, each machine's copy having struck where its own
    // copy fell, so a client's own copy's goes; a client's own step on one (its player slips) leaves it where it stepped,
    // and the host makes it. No splash: it is a mark, as blood is.
    if (source && GS::IsDecal(spawned) && !PooLaneOff() && g_landed.size() < kCap && IsPoo(source)) {
        Landed l;
        l.decal.Set(spawned);
        l.blood = true;
        l.poo = true;
        if (InOwnPooStep()) l.held = true;
        else l.world = true;
        g_landed.push_back(l);
        return;
    }
    // Blood: the falling drops' marks (bloodDecalMaster_C, any bleeding body: on a client, its own player's bleeding) and
    // the blood event's (blooder_C, the host's) were each machine's alone. The host's go out as its
    // spills do, and a client's drops go to the host; the blood event runs on the host alone.
    // A monster's or a body's blood (kWorldBlood) is the host's too: each machine's copy made its own where its own copy
    // struck or fell, so the host sends its marks and a client's own copy's go. Not here: a chip pile's and a locker
    // corpse's begin-play stains (the same place on every machine) and the Skerfuro's and the possessor's (one player's).
    if (source && GS::IsDecal(spawned) && !BloodLaneOff() && g_landed.size() < kCap) {
        const std::wstring src = R::ClassNameOf(source);
        bool world = false;
        for (const wchar_t* w : kWorldBlood) world = world || src == w;
        if (world && !WorldBloodOff()) {
            Landed l;
            l.decal.Set(spawned);
            l.blood = true;
            l.world = true;
            g_landed.push_back(l);
            return;
        }
        const bool event = src == L"blooder_C", drops = src == L"bloodDecalMaster_C";
        if (event || drops) {
            if (event && !g_host.load(std::memory_order_relaxed)) return;
            Landed l;
            l.decal.Set(spawned);
            l.held = true;
            l.blood = true;
            g_landed.push_back(l);
            return;
        }
    }
    if (!source || !GS::IsProjectile(source) || !GS::IsDecal(spawned) || g_landed.size() >= kCap) return;
    Landed l;
    l.decal.Set(spawned);
    for (const Flight& f : g_flights)
        if (f.projectile.Is(source)) l.held = f.held;
    for (const ForeignFlight& f : g_foreign)
        if (f.projectile.Is(source)) {
            l.foreignSlot = f.slot;
            l.foreignCls = f.cls;
        }
    g_landed.push_back(l);
}

// A decal that was never this world's own: gone, and its going is no wipe of this peer's.
void RemoveOwn(void* decal) {
    coop::grime_sync::ForgetDecal(decal);
    const coop::grime_judge::AllowDestroy allow;   // the spill lane's own removal: the client's destroy hold lets it through
    E::DestroyActor(decal);
    ++g_removed;
}

void* Body(int slot) {
    coop::RemotePlayer* rp = coop::players::Registry::Get().Puppet(static_cast<uint8_t>(slot));
    void* body = rp && rp->valid() ? rp->GetActor() : nullptr;
    return body && R::IsLive(body) ? body : nullptr;
}

// The class a word names, as this process holds it: the loaded class, else the one its table row loads now (once; a load that
// found nothing is not tried again, one that found it is pinned). Null: not in the table, not loadable, or the red arm.
void* DecalClassOf(const std::wstring& name) {
    if (void* cls = ue_wrap::object_index::ClassByName(name.c_str())) return cls;
    for (int i = 0; i < kDecalClassCount; ++i) {
        if (name != kDecalClasses[i].name) continue;
        if (ClassLoadOff() || g_decalLoadTried[i]) return nullptr;
        g_decalLoadTried[i] = true;
        void* loaded = ue_wrap::asset_load::LoadObjectByPath(kDecalClasses[i].path);
        if (loaded) g_decalPins[i].Pin(loaded);
        UE_LOGI("spill: the %ls class was not loaded here; loading %ls by its table path %s", kDecalClasses[i].name,
                kDecalClasses[i].path, loaded ? "found it" : "did not find it");
        if (!loaded) return nullptr;
        ++g_classesLoaded;
        return ue_wrap::object_index::ClassByName(name.c_str());
    }
    return nullptr;
}

// A decal of a blood or poo class: a mark with no splash, kept in the blood record (a spill is a pour, which a mark never
// pushes out of its own record). The one class test the host's intent receive and the client's state receive share.
bool IsMarkClass(const std::wstring& cls) { return cls.rfind(L"grime_blood", 0) == 0 || cls.rfind(L"grime_poo", 0) == 0; }

enum class Rec { Spill, Leaf, Blood };

void Broadcast(coop::net::Session& s, void* decal, const Payload& p, Rec which = Rec::Spill) {
    // The record first: it is the host's world, replayed to every joiner; the send is only its delivery to the
    // clients connected now, and with none connected it fails. A leaf and a blood mark have a record of their own,
    // so a wind burst or a bleeder never pushes a spill out of it.
    std::vector<Sent>& record = which == Rec::Leaf ? g_leafSpills : which == Rec::Blood ? g_bloodSpills : g_spills;
    const size_t cap = which == Rec::Leaf ? kMaxLeaves : which == Rec::Blood ? kMaxBlood : kMaxSpills;
    if (record.size() >= cap) record.erase(record.begin());
    Sent row;
    row.decal.Set(decal);
    row.p = p;
    record.push_back(row);
    if (s.SendReliable(coop::net::ReliableKind::SpillState, &p, sizeof(p))) ++g_sent;
    UE_LOGI("spill: a %ls landed at (%.0f %.0f %.0f)", coop::net::StringFromWireKey(p.cls).c_str(), p.loc[0], p.loc[1],
            p.loc[2]);
}

// Where a pour was heard: its bottle, or the projectile it poured if the bottle has ended since.
bool PourAt(const Pour& p, ue_wrap::FVector& at) {
    void* b = p.bottle.Get();
    if (b && E::TryGetActorLocation(b, at)) return true;
    void* pr = p.projectile.Get();
    return pr && E::TryGetActorLocation(pr, at);
}

coop::net::SpillPourPayload PourWire(const ue_wrap::FVector& at, uint8_t origin) {
    coop::net::SpillPourPayload w{};
    w.loc[0] = at.X; w.loc[1] = at.Y; w.loc[2] = at.Z;
    w.cue = 1;
    w.origin = origin;
    return w;
}

void HostTick(coop::net::Session& s) {
    std::vector<Pour> pours;
    pours.swap(g_pours);
    for (const Pour& p : pours) {
        ue_wrap::FVector at{};
        if (!PourAt(p, at)) continue;
        const auto w = PourWire(at, 0);   // the host poured it and heard it
        if (s.SendReliable(coop::net::ReliableKind::SpillPour, &w, sizeof(w))) ++g_poursSent;
    }
    std::vector<coop::net::SpillPourPayload> relay;
    relay.swap(g_pourIntents);
    for (const auto& w : relay) {
        if (void* me = coop::players::Registry::Get().Local()) {
            coop::prop_sound::PlayBottlePourAt(me, {w.loc[0], w.loc[1], w.loc[2]});
            ++g_poursHeard;
        }
        if (s.SendReliable(coop::net::ReliableKind::SpillPour, &w, sizeof(w))) ++g_poursSent;
    }
    std::vector<Landed> landed;
    landed.swap(g_landed);
    for (const Landed& l : landed) {
        if (l.foreignSlot > 0) {   // the host's copy of a prop another player holds: that player's intent makes the spill
            if (void* d = l.decal.Get()) {
                RemoveOwn(d);
                UE_LOGI("spill: the host's copy of slot %d's held %ls spilled -- removed, the holder's intent makes it",
                        l.foreignSlot, l.foreignCls.c_str());
            }
            continue;
        }
        GS::Spill sp;
        if (void* d = l.decal.Get(); d && GS::ReadSpill(d, sp)) {
            Payload p = ToWire(sp);
            p.splash = l.blood ? 0 : 1;
            p.origin = 0;   // the host's own flight: it heard its splash
            Broadcast(s, d, p, l.blood ? Rec::Blood : Rec::Spill);
            if (l.blood) ++(l.poo ? g_pooTaken : g_bloodTaken);
        }
    }
    std::vector<ue_wrap::CachedObjRef> leaves;
    leaves.swap(g_leafLanded);
    for (const ue_wrap::CachedObjRef& leaf : leaves) {
        GS::Spill sp;
        if (void* d = leaf.Get(); d && GS::ReadSpill(d, sp)) {
            Payload p = ToWire(sp);
            p.splash = 0;   // nothing splashes
            p.origin = 0;
            Broadcast(s, d, p, Rec::Leaf);
            ++g_leavesSent;
        }
    }
    // A leaf's end is the grime lane's (every peer destroys its own on the ended mark), so it leaves the record unsaid.
    for (auto it = g_leafSpills.begin(); it != g_leafSpills.end();) it = it->decal.Get() ? std::next(it) : g_leafSpills.erase(it);
    std::vector<Intent> intents;
    intents.swap(g_intents);
    for (const Intent& in : intents) {
        void* body = Body(in.slot);
        ue_wrap::FVector by{};
        if (!s.IsSlotWorldReady(in.slot) || !body || !E::TryGetActorLocation(body, by)) {
            ++g_refused;   // a refused intent is counted and said, never dropped silently
            UE_LOGW("spill: slot %d's %ls dropped (its world is not ready or its body is unread)", in.slot,
                    coop::net::StringFromWireKey(in.p.cls).c_str());
            continue;
        }
        const float dx = in.p.loc[0] - by.X, dy = in.p.loc[1] - by.Y, dz = in.p.loc[2] - by.Z;
        const GS::Spill sp = FromWire(in.p);
        if (in.p.process == kGone) {   // the client wiped the host's spill away: the host's goes, and its end says so
            void* d = GS::FindSpill(sp.className, sp.location, kSameSpotCm);
            if (d && dx * dx + dy * dy + dz * dz <= kReachCm * kReachCm) {
                E::DestroyActor(d);
                UE_LOGI("spill: slot %d wiped a %ls away -- gone on the host", in.slot, sp.className.c_str());
            }
            continue;
        }
        void* const cls = DecalClassOf(sp.className);
        if (dx * dx + dy * dy + dz * dz > kReachCm * kReachCm || !GS::IsDecalClass(cls)) {
            ++g_refused;
            UE_LOGW("spill: slot %d's %ls refused (class or reach)", in.slot, sp.className.c_str());
            continue;
        }
        void* d = GS::SpawnSpill(sp);
        if (!d) continue;
        ++g_made;
        const bool poo = sp.className.rfind(L"grime_poo", 0) == 0;
        const bool quiet = IsMarkClass(sp.className);
        if (quiet) ++(poo ? g_pooMade : g_bloodMade);
        UE_LOGI("spill: slot %d spilled a %ls -- made on the host", in.slot, sp.className.c_str());
        if (!quiet) {
            coop::prop_sound::PlaySpillSplashAt(d, sp.location);   // the client's flight splashed there alone
            ++g_splashes;
        }
        GS::Spill made;
        Payload out = GS::ReadSpill(d, made) ? ToWire(made) : in.p;
        out.splash = quiet ? 0 : 1;
        out.origin = static_cast<uint8_t>(in.slot);
        Broadcast(s, d, out, quiet ? Rec::Blood : Rec::Spill);
    }
    g_flights.clear();   // the host flies its own: nothing to remember of them
    for (auto it = g_foreign.begin(); it != g_foreign.end();) it = it->projectile.Get() ? std::next(it) : g_foreign.erase(it);
    for (std::vector<Sent>* record : {&g_spills, &g_bloodSpills})
        for (auto it = record->begin(); it != record->end();) {
            if (it->decal.Get()) {
                ++it;
                continue;
            }
            Payload gone = it->p;
            gone.process = kGone;
            gone.splash = 0;
            if (!s.SendReliable(coop::net::ReliableKind::SpillState, &gone, sizeof(gone))) break;
            UE_LOGI("spill: a %ls was wiped away", coop::net::StringFromWireKey(gone.cls).c_str());
            it = record->erase(it);
        }
}

void ClientTick(coop::net::Session& s) {
    std::vector<Landed> landed;
    landed.swap(g_landed);
    for (const Landed& l : landed) {
        void* d = l.decal.Get();
        if (!d) continue;
        GS::Spill sp;
        if (l.held && GS::ReadSpill(d, sp) && g_outbox.size() < kCap) {
            g_outbox.push_back(ToWire(sp));
            if (l.blood) ++(l.poo ? g_pooTaken : g_bloodTaken);
            UE_LOGI("spill: this player %s a %ls -- the host makes it", l.poo ? "stepped on" : l.blood ? "bled" : "spilled",
                    sp.className.c_str());
        }
        // This player's own blood stays where it fell; the host's copy of it finds it there and is not made twice. A
        // monster's own copy's blood goes: the host's marks come instead.
        if (!l.blood || l.world) RemoveOwn(d);
    }
    std::vector<ue_wrap::CachedObjRef> leaves;   // a client's own fallen leaves: the host's are the world's
    leaves.swap(g_leafLanded);
    for (const ue_wrap::CachedObjRef& leaf : leaves)
        if (void* d = leaf.Get()) RemoveOwn(d);
    for (auto it = g_flights.begin(); it != g_flights.end();) it = it->projectile.Get() ? std::next(it) : g_flights.erase(it);
    if (!coop::net_pump::HasAnnouncedWorldReady()) return;
    for (auto it = g_copies.begin(); it != g_copies.end();) {
        if (it->decal.Get()) {
            ++it;
            continue;
        }
        Payload wiped = it->p;   // this player wiped the host's spill away here
        wiped.process = kGone;
        wiped.splash = 0;
        if (g_outbox.size() < kCap) g_outbox.push_back(wiped);
        UE_LOGI("spill: this player wiped a %ls away -- the host wipes its own", coop::net::StringFromWireKey(wiped.cls).c_str());
        it = g_copies.erase(it);
    }
    std::vector<Pour> pours;
    pours.swap(g_pours);
    for (const Pour& p : pours) {   // a copy's own pour is parked away; one in this player's hand goes to the host
        ue_wrap::FVector at{};
        if (!p.held || !PourAt(p, at)) continue;
        const auto w = PourWire(at, 0);
        if (s.SendReliable(coop::net::ReliableKind::SpillPourIntent, &w, sizeof(w))) ++g_poursSent;
    }
    for (auto it = g_outbox.begin(); it != g_outbox.end();) {
        if (!s.SendReliable(coop::net::ReliableKind::SpillIntent, &*it, sizeof(*it))) break;
        it = g_outbox.erase(it);
    }
    std::vector<Payload> inbox;
    inbox.swap(g_inbox);
    for (const Payload& p : inbox) {
        const GS::Spill sp = FromWire(p);
        void* here = GS::FindSpill(sp.className, sp.location, kSameSpotCm);
        if (p.process == kGone) {
            for (auto it = g_copies.begin(); it != g_copies.end();) it = it->decal.Is(here) ? g_copies.erase(it) : std::next(it);
            if (here) {
                coop::grime_sync::ForgetDecal(here);   // the host's end, not a wipe of this peer's
                const coop::grime_judge::AllowDestroy allow;   // the host's end applied here
                E::DestroyActor(here);
                UE_LOGI("spill: the host's %ls was wiped away here", sp.className.c_str());
            }
            continue;
        }
        if (here && !p.splash) continue;   // a replay of a spill the save already gave this world
        DecalClassOf(sp.className);   // loads the class from its table row when this process has not met it
        if (void* d = GS::SpawnSpill(sp)) {
            if (sp.className != kLeafClass) {   // a leaf's end is the grime lane's, so no wipe of it is asked of the host
                Sent copy;
                copy.decal.Set(d);
                copy.p = p;
                g_copies.push_back(copy);
            }
            ++g_made;
            if (IsMarkClass(sp.className)) ++(sp.className.rfind(L"grime_poo", 0) == 0 ? g_pooMade : g_bloodMade);
            if (p.splash && p.origin != coop::players::Registry::Get().LocalPeerId()) {
                coop::prop_sound::PlaySpillSplashAt(d, sp.location);
                ++g_splashes;
            }
            UE_LOGI("spill: the host's %ls made here at (%.0f %.0f %.0f)", sp.className.c_str(), p.loc[0], p.loc[1],
                    p.loc[2]);
        } else {
            ++g_refused;   // a class this process has not loaded is not made: counted and said, never dropped silently
            UE_LOGW("spill: the host's %ls at (%.0f %.0f %.0f) was not made here (its class is not loaded here and its table row did not load it, or it is not a decal)",
                    sp.className.c_str(), p.loc[0], p.loc[1], p.loc[2]);
        }
    }
}

void Reset() {
    g_pours.clear();
    g_pourIntents.clear();
    g_flights.clear();
    g_foreign.clear();
    g_landed.clear();
    g_leafLanded.clear();
    g_spills.clear();
    g_leafSpills.clear();
    g_bloodSpills.clear();
    g_copies.clear();
    g_intents.clear();
    g_inbox.clear();
    g_outbox.clear();
}

}  // namespace

void Install(coop::net::Session* session) { g_session.store(session, std::memory_order_release); }

void Tick() {
    coop::net::Session* s = Live();
    g_live.store(s != nullptr, std::memory_order_relaxed);
    if (!s) return;
    g_host.store(s->role() == coop::net::Role::Host, std::memory_order_relaxed);
    g_leafOverflow.Flush(coop::net::RefusalTally::Clock::now());
    if (!g_bloodWatch && sg::WatchName(kRowAddParticle, kBloodTag, &OnAddParticlePre, nullptr)) g_bloodWatch = true;
    for (uint32_t n = g_bloodForeign.load(std::memory_order_relaxed); g_bloodForeignSaid < n; ++g_bloodForeignSaid)
        g_foreignBlood.Note(0, "a blood drop of another source is left to the host's mark", coop::net::RefusalTally::Clock::now());
    g_foreignBlood.Flush(coop::net::RefusalTally::Clock::now());
    if (!GS::EnsureResolved()) return;
    if (!g_hooked) {
        static uint32_t sTry = 0;
        if (sTry++ % 125u != 0u) return;   // GameplayStatics resolves by a walk of the whole array
        if (!g_finish) g_finish = ue_wrap::facts::Resolve(kRowFinishSpawningActor);
        if (!g_finish || !ue_wrap::ufunction_hook::InstallPostHook(g_finish, &OnFinishSpawnPost)) return;
        g_hooked = true;
        g_pourSize = GS::DefaultProjectileSize();
        UE_LOGI("spill: watching FinishSpawningActor for spilled decals (projectile default size %.2f)", g_pourSize);
    }
    if (!g_pooWatched && !PooStepWatchOff()) {
        g_pooWatched = true;
        g_ownStepBit = sg::ScopeBitFor(&g_ownStepBit);
        if (!g_ownStepBit) UE_LOGE("spill: no scope bit for a poo's step -- a client's step on a poo leaves its splat there alone");
        if (!sg::WatchName(kRowPooStep, kTagPooStep, &OnPooStepPre, nullptr))
            UE_LOGE("spill: the watch on prop_poo_C.steppedOn was refused -- a client's step on a poo leaves its splat there alone");
    }
    if (g_pooWatched && !g_pooSettled) {
        ue_wrap::script_gate::ResolvePendingNames();
        if (ue_wrap::script_gate::NameWatchSettled(kRowPooStep, kTagPooStep)) {
            g_pooSettled = true;
            if (!ue_wrap::script_gate::NameWatchLive(kRowPooStep, kTagPooStep))
                UE_LOGE("spill: the watch on prop_poo_C.steppedOn is not live -- a client's step on a poo leaves its splat there alone");
        }
    }
    const uint32_t world = ue_wrap::world_identity::Generation();
    if (world != g_world) {
        g_world = world;
        Reset();
    }
    if (s->role() == coop::net::Role::Host) HostTick(*s);
    else if (s->role() == coop::net::Role::Client) ClientTick(*s);
}

void OnState(const coop::net::SpillPayload& p) {
    if (Valid(p) && g_inbox.size() < kMaxSpills) g_inbox.push_back(p);
}

void OnIntent(int senderSlot, const coop::net::SpillPayload& p) {
    if (senderSlot <= 0 || senderSlot >= static_cast<int>(coop::net::kMaxPeers) || !Valid(p) || g_intents.size() >= kCap) return;
    g_intents.push_back({senderSlot, p});
}

void QueueConnectBroadcastForSlot(int slot) {
    coop::net::Session* s = Live();
    if (!s || s->role() != coop::net::Role::Host) return;
    size_t sent = 0, leaves = 0, blood = 0;
    for (const std::vector<Sent>* record : {&g_spills, &g_leafSpills, &g_bloodSpills})
        for (const Sent& row : *record) {
            if (record == &g_bloodSpills && BloodReplayOff()) break;
            if (!row.decal.Get()) continue;   // wiped away: the next tick says so to everyone (a leaf's, the grime lane)
            Payload again = row.p;
            again.splash = 0;   // a replay: it landed long ago
            if (s->SendReliableToSlot(slot, coop::net::ReliableKind::SpillState, &again, sizeof(again)))
                (record == &g_leafSpills ? leaves : record == &g_bloodSpills ? blood : sent)++;
        }
    if (sent || leaves || blood)
        UE_LOGI("spill: %zu spills, %zu fallen leaves and %zu blood marks again for slot %d", sent, leaves, blood, slot);
}

void OnDisconnect() {
    if (g_sent || g_made || g_refused || g_removed)
        UE_LOGI("spill: session end -- sent=%u made=%u refused=%u own removed=%u", g_sent, g_made, g_refused, g_removed);
    g_sent = g_made = g_refused = g_removed = 0;
    Reset();
    g_live.store(false);
    g_session.store(nullptr);
}

BloodTally Blood() {
    uint32_t pending = 0;
    for (const Landed& l : g_landed) pending += l.blood ? 1u : 0u;
    return BloodTally{pending, g_bloodTaken, g_bloodMade, g_bloodForeign.load(), g_removed, g_made, g_refused, g_pooTaken, g_pooMade, g_classesLoaded};
}

bool LoadedFromTable(const wchar_t* className) {
    for (int i = 0; i < kDecalClassCount; ++i)
        if (className && std::wstring(className) == kDecalClasses[i].name) return g_decalPins[i].Held();
    return false;
}

LeafTally Leaves() {
    return LeafTally{g_hooked, static_cast<uint32_t>(g_leafLanded.size()), g_leavesSent,
                     static_cast<uint32_t>(g_leafPeak), g_leavesDropped};
}

uint32_t SplashesPlayed() { return g_splashes.load(); }
uint32_t PoursHeard() { return g_poursHeard.load(); }
uint32_t PoursSent() { return g_poursSent.load(); }

void OnPour(const coop::net::SpillPourPayload& p) {
    if (p.cue != 1 || !Finite3(p.loc, coop::net::kMaxCoord)) return;
    if (p.origin == coop::players::Registry::Get().LocalPeerId()) return;   // this player poured it and heard it
    void* me = coop::players::Registry::Get().Local();
    if (!me || !coop::net_pump::HasAnnouncedWorldReady()) return;
    coop::prop_sound::PlayBottlePourAt(me, {p.loc[0], p.loc[1], p.loc[2]});
    ++g_poursHeard;
}

void OnPourIntent(int senderSlot, const coop::net::SpillPourPayload& p) {
    if (senderSlot <= 0 || senderSlot >= static_cast<int>(coop::net::kMaxPeers) || p.cue != 1 ||
        !Finite3(p.loc, coop::net::kMaxCoord) || g_pourIntents.size() >= kCap)
        return;
    coop::RemotePlayer* rp = coop::players::Registry::Get().Puppet(static_cast<uint8_t>(senderSlot));
    void* body = rp && rp->valid() ? rp->GetActor() : nullptr;
    ue_wrap::FVector by{};
    if (!body || !E::TryGetActorLocation(body, by)) return;
    const float dx = p.loc[0] - by.X, dy = p.loc[1] - by.Y, dz = p.loc[2] - by.Z;
    if (dx * dx + dy * dy + dz * dz > kReachCm * kReachCm) return;   // a bottle in a hand is by its holder
    auto w = p;
    w.origin = static_cast<uint8_t>(senderSlot);
    g_pourIntents.push_back(w);
}

}  // namespace coop::spill_sync
