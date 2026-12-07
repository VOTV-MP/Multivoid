// coop/dev/prop_act_fire_drill.cpp -- see coop/dev/prop_act_fire_drill.h.
//
// One host and one client. The host spawns what the arm needs, names it to the client by its element id (a marker word on the lane's
// own ordered stream, DevDrillMarker), and runs its own verb; the client judges its copy at the state engine's write of the host's
// fire or at the host's word behind it. Every verdict is decided by an event; a bound only says INVALID.

#include "coop/dev/prop_act_fire_drill.h"

#include "explosion_drill_source.h"   // HeldOf, WriteBool, WriteInt, ResolveClass (co-located private header)

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/director/aim_fan.h"
#include "coop/dev/drill_hand.h"
#include "coop/dev/drill_marker.h"
#include "coop/element/registry.h"
#include "coop/net/session.h"
#include "coop/player/player_damage.h"
#include "coop/player/players_registry.h"
#include "coop/player/puppet_drive.h"
#include "coop/player/remote_player.h"
#include "coop/props/prop_act_fire.h"
#include "coop/props/prop_act_fire_ask.h"
#include "coop/props/prop_act_state.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"
#include "coop/world/world_actor_fire.h"

#include "ue_wrap/actors/prop_fire.h"
#include "ue_wrap/actors/vitals.h"
#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/class_resolve.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/engine/hit_result.h"

#include <windows.h>

#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace coop::dev::prop_act_fire_drill {
namespace {

namespace RV  = coop::rig_verdict;
namespace DM  = coop::dev::drill_marker;
namespace E   = ue_wrap::engine;
namespace R   = ue_wrap::reflection;
namespace OI  = ue_wrap::object_index;
namespace F   = ue_wrap::prop;
namespace V   = ue_wrap::vitals;
namespace EL  = coop::element;
namespace PAS = coop::prop_act_state;
namespace PAF = coop::prop_act_fire;
namespace PFA = coop::prop_act_fire_ask;
namespace WAF = coop::world_actor_fire;
namespace XD  = coop::dev::explosion_drill::detail;

enum class Arm : uint8_t { Off, Fire, FireC, FirePlayer, FireAsk, FireJoin, FireHit };

Arm CurrentArm() {
    static const Arm arm = [] {
        const std::string v = coop::config::ResolveEnum(::coop::config_registry::rows::prop_act_fire_drill);
        return v == "fire" ? Arm::Fire : v == "firec" ? Arm::FireC : v == "fireplayer" ? Arm::FirePlayer
             : v == "fireask" ? Arm::FireAsk : v == "firejoin" ? Arm::FireJoin : v == "firehit" ? Arm::FireHit : Arm::Off;
    }();
    return arm;
}

const char* TagOf(Arm a) {
    switch (a) {
    case Arm::Fire:       return "actfire-fire";
    case Arm::FireC:      return "actfire-firec";
    case Arm::FirePlayer: return "actfire-fireplayer";
    case Arm::FireAsk:    return "actfire-fireask";
    case Arm::FireJoin:   return "actfire-firejoin";
    case Arm::FireHit:    return "actfire-firehit";
    default:              return "actfire";
    }
}

constexpr const wchar_t* kBoxPath = L"/Game/objects/prop_box.prop_box_C";
// The fireask arm's prop: the lighter calls ignite(10) only on a hit whose physical material lib.isFlammable lists, and a box's
// is not (the lighter on the host's box lit nothing). The paper is the prop the foam drill lights.
constexpr const wchar_t* kPaperPath = L"/Game/objects/prop_paper.prop_paper_C";
// A burning paper is ended by its own fire damage in about 2 s: its physicsImpact health is raised, as the foam drill does.
constexpr float kPaperHealth = 100000.f;
constexpr const wchar_t* kBottlePath = L"/Game/objects/prop_bombBottle.prop_bombBottle_C";
constexpr const wchar_t* kFirePath = L"/Game/objects/fire.fire_C";
// The firehit arm's prop: a party demon, whose own hit (its addDamage) lights it.
constexpr const wchar_t* kDemonCls = L"prop_partydemon_C";
constexpr float kHitDamage = 10.f;
constexpr const wchar_t* kLighterCls = L"prop_lighter_C";
constexpr const wchar_t* kLighterPath = L"/Game/objects/prop_lighter.prop_lighter_C";
constexpr float kLightFuel = 60.f;
constexpr float kAheadCm = 150.f;
constexpr uint64_t kBoundMs = 90000;   // every wait that ends on no event says INVALID after this
constexpr uint8_t kClientSlot = 1;

// The words of the DevDrillMarker lane (tag kPropActFire). A control word is below kEidTag; an eid word is kEidTag | eid; a birth
// word is kBirthTag | which << 24 | value (24 bits): the host's fire_C extent X in cm, its size and its rate in thousandths.
constexpr uint32_t kCopyUp = 1;     // client to host: its copy is bound
constexpr uint32_t kLitSeen = 2;    // client to host (fire): its copy shows the host's fire and ran none of its own
constexpr uint32_t kEnded = 3;      // either peer: it said its verdict, the other stops
constexpr uint32_t kJudge = 4;      // host to joiner (firejoin): the host's fire stands, judge the copy
constexpr uint32_t kEidTag = 0x10000000u, kBirthTag = 0x20000000u;
constexpr uint32_t kBirthWords = 3;

coop::net::Session* g_s = nullptr;
bool g_started = false, g_ended = false;
uint32_t g_markBase = 0, g_read = 0;

uint64_t Now() { return ::GetTickCount64(); }
bool IsHost() { return g_s && g_s->role() == coop::net::Role::Host; }

void Fact(const char* fmt, ...) {
    char buf[500];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    UE_LOGI("[ACTFIRE-DRILL] [%c] %s", IsHost() ? 'H' : 'C', buf);
}

void Finish(RV::Outcome outcome, const char* fmt, ...) {
    char buf[500];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    if (g_ended) return;
    RV::Say(TagOf(CurrentArm()), outcome, "%s", buf);
    if (g_s) DM::Send(*g_s, DM::Tag::kPropActFire, kEnded);
    g_ended = true;
}

// A wait that ends on no event: INVALID, never a verdict on the lane.
bool Late(uint64_t since, const char* why) {
    if (Now() - since <= kBoundMs) return false;
    Finish(RV::Outcome::Invalid, "%s", why);
    return true;
}

bool NextWord(uint32_t& word) {
    const uint32_t n = DM::Count(DM::Tag::kPropActFire) - g_markBase;
    if (g_read >= n) return false;
    word = DM::TokenAt(DM::Tag::kPropActFire, g_markBase + g_read++);
    if (word == kEnded) {
        Fact("the other peer said its verdict -- this one stops");
        if (IsHost() && g_s) DM::Send(*g_s, DM::Tag::kPropActFire, kEnded);   // a client's verdict reaches the host alone
        g_ended = true;
    }
    return true;
}

void SendWord(uint32_t word) { if (g_s) DM::Send(*g_s, DM::Tag::kPropActFire, word); }

uint32_t EidOf(void* actor) {
    const EL::ElementId eid = EL::Registry::Get().EidForActor(actor);
    return eid == EL::kInvalidId ? 0u : static_cast<uint32_t>(eid);
}

// ---- reads and writes on a prop or a component, by name ----

void* ObjectField(void* o, const wchar_t* field) {
    const int32_t off = o ? R::FindPropertyOffset(R::ClassOf(o), field) : -1;
    void* v = nullptr;
    if (off >= 0) std::memcpy(&v, static_cast<const uint8_t*>(o) + off, sizeof(v));
    return v && R::IsLive(v) ? v : nullptr;
}

bool WriteFloat(void* o, const wchar_t* field, float v) {
    const int32_t off = o ? R::FindPropertyOffset(R::ClassOf(o), field) : -1;
    if (off < 0) return false;
    std::memcpy(static_cast<uint8_t*>(o) + off, &v, sizeof(v));
    return true;
}

bool WriteVector(void* o, const wchar_t* field, float x, float y, float z) {
    const int32_t off = o ? R::FindPropertyOffset(R::ClassOf(o), field) : -1;
    if (off < 0) return false;
    const float f[3] = {x, y, z};
    std::memcpy(static_cast<uint8_t*>(o) + off, f, sizeof(f));
    return true;
}

bool CompActive(void* comp, bool& on) {
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(comp), L"IsActive"));
    if (!f.valid() || !ue_wrap::Call(comp, f)) return false;
    on = f.Get<bool>(L"ReturnValue");
    return true;
}

// The prop's flame particle as the engine reads it: false when there is no flame component or particle, or it did not read.
bool FlameParticleActive(void* prop, bool& on) {
    void* const particle = ObjectField(ObjectField(prop, L"flameBase"), L"particle");
    return particle && CompActive(particle, on);
}

bool CallBody(void* o, const wchar_t* fn) {
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(o), fn));
    return f.valid() && ue_wrap::Call(o, f);
}

void* SpawnAt(const wchar_t* path, void* anchor, float ahead) {
    void* const cls = ue_wrap::asset_load::LoadObjectByPath(path);
    ue_wrap::FVector at{};
    if (!cls || !anchor || !E::TryGetActorLocation(anchor, at)) return nullptr;
    const ue_wrap::FVector fwd = E::GetActorForwardVector(anchor);
    return E::SpawnActor(cls, {at.X + fwd.X * ahead, at.Y + fwd.Y * ahead, at.Z + 30.f});
}

// The host's flame stands for the arm: no fuel burns, so the host's own extinguish is what ends it.
bool HoldFire(void* prop) { return WriteFloat(ObjectField(prop, L"flameBase"), L"fuelSpeed", 0.f); }

// Each live fire_C but the class default.
void CollectFireCs(std::vector<void*>& out) {
    out.clear();
    void* const cls = OI::ClassByName(L"fire_C");
    if (!cls) return;
    OI::ForEachInstance(cls, [](void* ctx, void* obj, int32_t) {
        if (!R::NameStartsWith(R::NameOf(obj), L"Default__")) static_cast<std::vector<void*>*>(ctx)->push_back(obj);
    }, &out);
}

// The flammable a fire_C made (its owner is the fire).
void* FlammableOf(void* owner) {
    struct Ctx { void* owner; void* found; } ctx{owner, nullptr};
    void* const cls = OI::ClassByName(L"comp_flammable_C");
    if (!cls) return nullptr;
    OI::ForEachInstance(cls, [](void* c, void* comp, int32_t) {
        Ctx& x = *static_cast<Ctx*>(c);
        if (!R::NameStartsWith(R::NameOf(comp), L"Default__") && F::FlammableOwner(comp) == x.owner) x.found = comp;
    }, &ctx);
    return ctx.found;
}

bool FlammableBurning(void* comp) {
    static R::BoolOffset s_burning(L"isBurning");
    int32_t off = -1;
    uint8_t mask = 0;
    return comp && s_burning.Of(comp, off, mask) && (*(static_cast<const uint8_t*>(comp) + off) & mask) != 0;
}

uint32_t RefusedTotal(const PFA::Counters& c) {
    uint32_t n = 0;
    for (int r = 0; r < static_cast<int>(PFA::Refusal::Count); ++r) n += c.refused[r];
    return n;
}

// ======================================================================================================================
// the host
// ======================================================================================================================

enum class HSt : uint8_t { WaitPeers, Spawn, WaitEid, Run };
HSt g_hst = HSt::WaitPeers;
uint64_t g_hAt = 0;
int g_phase = 0, g_lives = 0;
bool g_slotReady = false;
ue_wrap::CachedObjRef g_prop;
std::vector<void*> g_baseFires, g_fires;
uint32_t g_performedBase = 0, g_refusedBase = 0, g_ignitesBase = 0, g_firehitsBase = 0;

void HGo(HSt s) {
    g_hst = s;
    g_hAt = Now();
}

void* HostAnchor() {
    const Arm a = CurrentArm();
    if (a == Arm::FireAsk || a == Arm::FirePlayer || a == Arm::FireHit) {
        coop::RemotePlayer& rp = coop::puppet_drive::Puppet(kClientSlot);
        return rp.valid() ? rp.GetActor() : nullptr;
    }
    return coop::players::Registry::Get().Local();
}

const wchar_t* HostPath() {
    switch (CurrentArm()) {
    case Arm::FireC:      return kBottlePath;
    case Arm::FirePlayer: return kFirePath;
    case Arm::FireAsk:    return kPaperPath;
    default:              return kBoxPath;
    }
}

// The demon has no fixed asset path here: its class is resolved by name, loaded at once.
void* SpawnDemon(void* anchor) {
    namespace CR = ue_wrap::class_resolve;
    const CR::Resolved r = CR::ResolveClass(kDemonCls, CR::AnyFamily(), CR::Load::Immediate);
    ue_wrap::FVector at{};
    if (r.state != CR::ClassState::Found || !r.cls || !E::TryGetActorLocation(anchor, at)) return nullptr;
    const ue_wrap::FVector fwd = E::GetActorForwardVector(anchor);
    return E::SpawnActor(r.cls, {at.X + fwd.X * kAheadCm, at.Y + fwd.Y * kAheadCm, at.Z + 30.f});
}

void HostSpawn() {
    void* const anchor = HostAnchor();
    if (!anchor) return void(Late(g_hAt, "the anchor body never appeared"));
    void* const prop = CurrentArm() == Arm::FireHit ? SpawnDemon(anchor) : SpawnAt(HostPath(), anchor, kAheadCm);
    if (!prop) return Finish(RV::Outcome::Invalid, "the arm's prop could not be spawned");
    if (CurrentArm() == Arm::FireAsk && !F::WriteImpactHealth(prop, kPaperHealth))
        return Finish(RV::Outcome::Invalid, "the paper's physicsImpact health could not be raised");
    g_prop.Set(prop);
    HGo(HSt::WaitEid);
}

// The fireplayer arm's fire: a ground fire at the puppet's feet whose spread always rolls and whose box covers the body.
bool ArmGroundFire(void* fire) {
    void* const comp = FlammableOf(fire);
    if (!comp) return false;
    const bool a = WriteFloat(comp, L"igniteChance", 1.f), b = WriteFloat(comp, L"fuelSpeed", 0.f);
    const bool c = WriteVector(comp, L"b_ext", 150.f, 150.f, 200.f);
    Fact("the ground fire is armed: chance %d, fuelSpeed %d, box %d", a ? 1 : 0, b ? 1 : 0, c ? 1 : 0);
    return a && b && c;
}

// The host's own light on its box, held so the fire stays until the host's own extinguish.
bool LightBox(void* box) { return F::CallIgnite(box, kLightFuel) && F::PropBurning(box) && HoldFire(box); }

// The prop has its element id: the baselines are taken, the prop is named to the client, and the arm's own wait begins.
void HostNamed() {
    void* const prop = g_prop.Get();
    if (!prop) return Finish(RV::Outcome::Invalid, "the host's prop is gone before it was named");
    if (EidOf(prop) == 0) return void(Late(g_hAt, "the spawned prop never took an element id"));
    const PFA::Counters c = PFA::GetCounters();
    g_performedBase = c.performed[CurrentArm() == Arm::FireHit ? 2 : 1];
    g_refusedBase = RefusedTotal(c);
    g_ignitesBase = coop::player_damage::RefusedIgnites();
    g_firehitsBase = coop::player_damage::FireHitsDelivered();
    if (CurrentArm() == Arm::FirePlayer && !ArmGroundFire(prop)) return Finish(RV::Outcome::Invalid, "the ground fire could not be armed");
    if (CurrentArm() == Arm::FireJoin) {
        if (!LightBox(prop)) return Finish(RV::Outcome::Invalid, "the host's own light on its box did not burn it");
        Fact("the host lit its box for the joiner");
    } else {
        SendWord(kEidTag | EidOf(prop));   // the joiner's eid word waits for its second life
    }
    Fact("the eid %u is named; arm %d", EidOf(prop), static_cast<int>(CurrentArm()));
    g_phase = 0;
    HGo(HSt::Run);
}

void HostOnWord(uint32_t w) {
    void* const prop = g_prop.Get();
    if (!prop) return;
    if (CurrentArm() == Arm::Fire) {
        if (w == kCopyUp) {
            if (!LightBox(prop)) return Finish(RV::Outcome::Invalid, "the host's own light on its box did not burn it");
            Fact("the host lit its box: it burns");
            g_phase = 1;
            g_hAt = Now();
        } else if (w == kLitSeen) {
            if (!F::CallExtinguishFire(prop)) return Finish(RV::Outcome::Invalid, "the host's extinguishFire did not run");
            Fact("the host put its box out: it %s", F::PropBurning(prop) ? "still burns" : "is out");
            g_phase = 2;
            g_hAt = Now();
        }
    } else if (CurrentArm() == Arm::FireC && w == kCopyUp && g_phase == 0) {
        CollectFireCs(g_baseFires);
        if (!CallBody(prop, L"broken")) return Finish(RV::Outcome::Invalid, "the host's bomb bottle could not be broken");
        Fact("the host broke its bomb bottle");
        g_phase = 1;
    }
}

// The first fire_C the break minted: its spawn vars, said to the client in words behind the world-actor lane's own spawn.
void HostFireCBorn() {
    CollectFireCs(g_fires);
    for (void* fire : g_fires) {
        bool known = false;
        for (void* old : g_baseFires) known = known || old == fire;
        if (known || EidOf(fire) == 0) continue;
        uint8_t blob[WAF::kBirthBytes] = {};
        float f[5] = {};
        if (!WAF::ReadBirth(fire, blob)) return Finish(RV::Outcome::Invalid, "the host's fire_C spawn vars did not read");
        std::memcpy(f, blob, sizeof(f));
        const auto pack = [](uint32_t which, float v) { return kBirthTag | (which << 24) | (static_cast<uint32_t>(std::lround(v)) & 0xFFFFFFu); };
        SendWord(pack(0, f[0]));
        SendWord(pack(1, f[3] * 1000.f));
        SendWord(pack(2, f[4] * 1000.f));
        Fact("the host's fire_C eid %u: extent %.0f, size %.3f, rate %.3f", EidOf(fire), f[0], f[3], f[4]);
        g_phase = 2;
        return;
    }
    Late(g_hAt, "the bottle's break minted no fire_C with an element id");
}

void HostRunPolls() {
    void* const prop = g_prop.Get();
    switch (CurrentArm()) {
    case Arm::Fire:   // each wait is on the client's next word, bounded from the word before it
        if (g_phase == 0) Late(g_hAt, "the client never said its copy of the box is bound");
        else if (g_phase == 1) Late(g_hAt, "the client never said its copy shows the host's fire");
        else Late(g_hAt, "the client never judged the host's end of the fire");
        break;
    case Arm::FireC:
        if (g_phase == 1) HostFireCBorn();
        break;
    case Arm::FirePlayer: {
        // The told edge: the host's fire reached the puppet (its ignite was refused there), so the hit must have been delivered.
        const bool reached = coop::player_damage::RefusedIgnites() > g_ignitesBase;
        if (reached && coop::player_damage::FireHitsDelivered() == g_firehitsBase)
            Finish(RV::Outcome::Fail, "the host's fire reached the client's puppet and no hit was delivered to its owner");
        else if (!reached) Late(g_hAt, "the host's fire never reached the client's puppet");
        break;
    }
    case Arm::FireAsk:
    case Arm::FireHit: {
        const PFA::Counters c = PFA::GetCounters();
        const int verb = CurrentArm() == Arm::FireHit ? 2 : 1;
        if (RefusedTotal(c) > g_refusedBase) return Finish(RV::Outcome::Fail, "the host refused the client's light");
        if (g_phase == 0 && c.performed[verb] > g_performedBase) {
            if (!F::PropBurning(prop)) return Finish(RV::Outcome::Fail, "the host ran the client's light and its prop does not burn");
            HoldFire(prop);
            Fact("the host ran the client's light (verb %d): its prop burns", verb);
            g_phase = 1;
        } else if (g_phase == 0) {
            Late(g_hAt, "the client's light never reached the host");
        }
        break;
    }
    default:
        break;
    }
}

// The join arm: each time the client's world is made ready again, the host names its fire and says judge.
void JoinLife() {
    const bool ready = g_s->IsSlotWorldReady(kClientSlot);
    if (ready && !g_slotReady && ++g_lives >= 2 && g_hst == HSt::Run && g_prop.Get()) {
        DM::SendToSlot(*g_s, kClientSlot, DM::Tag::kPropActFire, kEidTag | EidOf(g_prop.Get()));
        DM::SendToSlot(*g_s, kClientSlot, DM::Tag::kPropActFire, kJudge);
        Fact("life %d of the client: its snapshot is behind it, the host's fire is named", g_lives);
    }
    g_slotReady = ready;
}

void HostTick() {
    if (CurrentArm() == Arm::FireJoin) JoinLife();
    uint32_t w = 0;
    while (NextWord(w)) HostOnWord(w);
    if (g_ended) return;
    switch (g_hst) {
    case HSt::WaitPeers:
        if (!g_s->IsSlotWorldReady(kClientSlot)) return;
        HGo(HSt::Spawn);
        return;
    case HSt::Spawn:
        return HostSpawn();
    case HSt::WaitEid:
        return HostNamed();
    case HSt::Run:
        return HostRunPolls();
    }
}

// ======================================================================================================================
// the client
// ======================================================================================================================

uint32_t g_eid = 0, g_births = 0, g_birth[kBirthWords] = {};
uint64_t g_cAt = 0;
bool g_clockSet = false, g_up = false, g_seenSent = false, g_judge = false, g_litWritten = false, g_outWritten = false;
bool g_ready1 = false;
uint32_t g_ranBase = 0;
enum class AskSt : uint8_t { Find, Take, Hold, Aim, Watch };
AskSt g_ask = AskSt::Find;
uint64_t g_askAt = 0;
coop::director::AimFan g_fan;
PFA::Counters g_ask0{};

void* Copy() { return g_eid ? EL::LiveActorOfType(static_cast<EL::ElementId>(g_eid), EL::ElementType::Prop) : nullptr; }

// The state engine's write of the host's fire onto a copy of the named prop.
// A write that comes before the eid word (a joiner's snapshot is sent at its ready edge, the word with it) is kept and applied when
// the word names the prop.
struct Early {
    uint32_t eid;
    uint8_t burning;
};
std::vector<Early> g_early;

void ApplyWrite(uint8_t burning, bool join) {
    Fact("the host's fire written onto the copy: burning %u (%s)", static_cast<unsigned>(burning), join ? "a snapshot" : "live");
    if (burning) g_litWritten = true;
    else if (g_litWritten) g_outWritten = true;
}

void OnWrite(void* prop, uint8_t kind, const uint8_t* bytes, uint8_t len, bool join) {
    if (kind != PAF::kFireKind || len != 1) return;
    const uint32_t eid = EidOf(prop);
    if (!eid) return;
    if (!g_eid) {
        if (g_early.size() < 16) g_early.push_back({eid, bytes[0]});
        return;
    }
    if (eid == g_eid) ApplyWrite(bytes[0], join);
}

void ClientFire() {
    void* const copy = Copy();
    if (!copy) return void(Late(g_cAt, "the host's box never had a copy here"));
    if (!g_up) {
        g_up = true;
        g_cAt = Now();   // each wait below is bounded from its own start
        SendWord(kCopyUp);
    }
    const PAF::Counts n = PAF::Read();
    if (n.ranOn > g_ranBase)
        return Finish(RV::Outcome::Fail, "the copy ran its own fire (a tick or spread was not cancelled): ran %u", n.ranOn - g_ranBase);
    if (!g_litWritten) return void(Late(g_cAt, "the host's lit fire never reached the copy"));
    if (!g_seenSent) {
        bool on = false;
        if (FlameParticleActive(copy, on) && on && n.spreadCancelled >= 1) {
            g_seenSent = true;
            g_cAt = Now();
            Fact("the copy shows the host's fire: its particle is active and its first spread was cancelled");
            SendWord(kLitSeen);
        } else {
            Late(g_cAt, "the copy never showed the host's fire with a cancelled spread");
        }
        return;
    }
    if (!g_outWritten) return void(Late(g_cAt, "the host's end of its fire never reached the copy"));
    if (F::PropBurning(copy)) return Finish(RV::Outcome::Fail, "the host put its box out and the copy still burns");
    Finish(RV::Outcome::Pass, "the host's fire reached the copy with its particle, the copy ran none of its own, and the host's end reached it");
}

// The host's spawn vars against the copy's, at the third word of the host: the fire_C mirror born on the world-actor lane.
void ClientFireC() {
    if (!g_up) {   // the bottle's copy is bound: the host may break it
        if (!Copy()) return void(Late(g_cAt, "the host's bomb bottle never had a copy here"));
        g_up = true;
        SendWord(kCopyUp);
    }
    if (g_births < kBirthWords) return void(Late(g_cAt, "the host's fire_C words never came"));
    std::vector<void*> fires;
    CollectFireCs(fires);
    for (void* fire : fires) {
        const EL::ElementId eid = EL::Registry::Get().EidForActor(fire);
        const EL::Element* const el = eid != EL::kInvalidId ? EL::Registry::Get().Get(eid) : nullptr;
        if (!el || !el->IsMirror()) continue;
        uint8_t blob[WAF::kBirthBytes] = {};
        float f[5] = {};
        if (!WAF::ReadBirth(fire, blob)) return Finish(RV::Outcome::Invalid, "the copy's fire_C vars did not read");
        std::memcpy(f, blob, sizeof(f));
        Fact("the fire_C mirror: extent %.0f, size %.3f, rate %.3f; the host's: extent %u, size %.3f, rate %.3f", f[0], f[3], f[4],
             g_birth[0], g_birth[1] / 1000.0, g_birth[2] / 1000.0);
        if (std::lround(f[0]) != static_cast<long>(g_birth[0]) || std::lround(f[3] * 1000.f) != static_cast<long>(g_birth[1]) ||
            std::lround(f[4] * 1000.f) != static_cast<long>(g_birth[2]))
            return Finish(RV::Outcome::Fail, "the fire_C mirror (extent %.0f, size %.3f, rate %.3f) was not made with the host's vars", f[0], f[3], f[4]);
        if (!FlammableBurning(FlammableOf(fire))) return Finish(RV::Outcome::Fail, "the fire_C mirror has the host's vars and is not lit");
        return Finish(RV::Outcome::Pass, "the host's fire_C has a mirror here with its extent, its size and its rate, lit");
    }
    Late(g_cAt, "the host's fire_C never had a mirror here");
}

// The client's own player burns: the host's fire reached its puppet and the word was applied by its own machine.
void ClientFirePlayer() {
    float burning = 0.f;
    if (V::Read(V::Field::Burning, &burning) && burning > 0.f)
        return Finish(RV::Outcome::Pass, "the host's fire reached the client's puppet and the client's own player burns");
    Late(g_cAt, "the client's own player never burned");
}

// The client's lighter on the host's paper, as fire_ignite_drill does it for the rocket: take a lighter, hold it open, turn the trace
// onto the copy and press the lighter's own left click.
void ClientAsk() {
    void* const copy = Copy();
    void* const player = coop::players::Registry::Get().Local();
    if (!copy || !player) return void(Late(g_cAt, "the host's paper never had a copy here"));
    const PFA::Counters now = PFA::GetCounters();
    if (now.notAnnounced + now.pendingDead + now.unspawned + now.askOff > g_ask0.notAnnounced + g_ask0.pendingDead + g_ask0.unspawned + g_ask0.askOff)
        return Finish(RV::Outcome::Fail, "the client's light was dropped before it was sent");
    switch (g_ask) {
    case AskSt::Find:
        if (!coop::net_pump::HasAnnouncedWorldReady()) return;
        g_ask0 = now;
        g_askAt = Now();
        g_ask = AskSt::Take;
        return;
    case AskSt::Take:
        if (!XD::ResolveClass(kLighterCls, kLighterPath)) return Finish(RV::Outcome::Invalid, "the lighter class did not resolve");
        if (!coop::dev::drill_hand::TakeIntoHandNow(L"lighter", kLighterCls)) return Finish(RV::Outcome::Invalid, "the lighter could not be taken");
        g_askAt = Now();
        g_ask = AskSt::Hold;
        return;
    case AskSt::Hold: {
        void* const lighter = XD::HeldOf(player, kLighterCls);
        if (!lighter) return void(Late(g_askAt, "the lighter never reached the hand"));
        XD::WriteBool(lighter, L"opened", true);
        XD::WriteInt(lighter, L"uses", 100);
        g_fan = coop::director::AimFan();
        g_ask = AskSt::Aim;
        return;
    }
    case AskSt::Aim: {
        ue_wrap::FVector at{};
        if (!E::TryGetActorLocation(copy, at)) return Finish(RV::Outcome::Invalid, "the copy's place did not read");
        const auto st = g_fan.Tick(player, at, E::ReadMainPlayerHitActor(player) == copy);
        if (st == coop::director::AimFan::State::Failed) return Finish(RV::Outcome::Invalid, "the trace never found the copy");
        if (st != coop::director::AimFan::State::Aimed) return;
        void* const lighter = XD::HeldOf(player, kLighterCls);
        if (!lighter) return Finish(RV::Outcome::Invalid, "the lighter left the hand");
        ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(lighter), L"playerHandUse_LMB"));
        if (!f.valid() || !f.Set<void*>(L"player", player) || !ue_wrap::Call(lighter, f))
            return Finish(RV::Outcome::Invalid, "the lighter's left click could not be pressed");
        // The lighter reads this very hitResult (prop_lighter.cpp:113-170), the one ReadMainPlayerHitActor read above.
        ue_wrap::hit_result::Hit hit;
        if (!ue_wrap::hit_result::ReadField(player, L"hitResult", &hit) || !hit.physMaterial)
            return Finish(RV::Outcome::Invalid, "the trace on the copy carries no physical material, so the lighter lights nothing");
        Fact("the lighter's trace on the copy: physical material %ls", R::ToString(R::NameOf(hit.physMaterial)).c_str());
        Fact("the client lit its lighter on the copy");
        if (PFA::GetCounters().playerRefused <= g_ask0.playerRefused)
            return Finish(RV::Outcome::Fail, "the lighter's light on the copy was not taken as the player's own (it ran on the copy)");
        g_ask = AskSt::Watch;
        return;
    }
    case AskSt::Watch:
        if (g_litWritten) {
            if (!F::PropBurning(copy)) return Finish(RV::Outcome::Fail, "the host's fire was written onto the copy and the copy does not burn");
            return Finish(RV::Outcome::Pass, "the client's light was asked of the host, its paper burns there, and the copy shows it");
        }
        Late(g_askAt, "the host's fire never reached the copy after the client's light");
        return;
    }
}

// The client's hit on the host's party demon, as a swing ends: the copy's own addDamage (the demon's takes no damager). Its ignite
// must be taken as the player's light and asked; the host's fire then reaches the copy.
bool g_hit = false;
void ClientHit() {
    void* const copy = Copy();
    void* const player = coop::players::Registry::Get().Local();
    if (!copy || !player) return void(Late(g_cAt, "the host's party demon never had a copy here"));
    if (!g_hit) {
        if (!coop::net_pump::HasAnnouncedWorldReady()) return;
        const PFA::Counters before = PFA::GetCounters();
        ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(copy), L"addDamage"));
        if (!f.valid() || !f.Set<float>(L"damage", kHitDamage)) return Finish(RV::Outcome::Invalid, "the demon's addDamage could not be framed");
        if (!ue_wrap::Call(copy, f)) return Finish(RV::Outcome::Invalid, "the client's hit on the demon's copy did not run");
        g_hit = true;
        g_cAt = Now();
        Fact("the client hit the demon's copy");
        if (PFA::GetCounters().hitAsked <= before.hitAsked)
            return Finish(RV::Outcome::Fail, "the demon's hit on the copy was not taken as the player's light");
        return;
    }
    if (g_litWritten) {
        if (!F::PropBurning(copy)) return Finish(RV::Outcome::Fail, "the host's fire was written onto the copy and the copy does not burn");
        return Finish(RV::Outcome::Pass, "the client's hit on the demon was asked of the host, its demon burns there, and the copy shows it");
    }
    Late(g_cAt, "the host's fire never reached the copy after the client's hit");
}

// The joiner: the copy took the host's fire in the snapshot, and shows it.
void ClientJoin() {
    if (!g_judge) return;
    void* const copy = Copy();
    if (!copy) return void(Late(g_cAt, "the joiner never had a copy of the host's box"));
    bool on = false;
    const bool particle = FlameParticleActive(copy, on) && on;
    const bool burns = F::PropBurning(copy);
    if (!g_litWritten || !burns || !particle)
        return Finish(RV::Outcome::Fail, "the joiner's copy of the host's fire: written %d, burns %d, particle %d (the snapshot did not carry it)",
                      g_litWritten ? 1 : 0, burns ? 1 : 0, particle ? 1 : 0);
    Finish(RV::Outcome::Pass, "the joiner's copy took the host's fire in the snapshot, burning, with its particle");
}

void ClientOnWord(uint32_t w) {
    if ((w & 0xF0000000u) == kEidTag) {
        g_eid = w & 0x0FFFFFFFu;
        g_cAt = Now();
        for (const Early& e : g_early)
            if (e.eid == g_eid) ApplyWrite(e.burning, true);
        g_early.clear();
    } else if ((w & 0xF0000000u) == kBirthTag) {
        const uint32_t which = (w >> 24) & 0xFu;
        if (which < kBirthWords) {
            g_birth[which] = w & 0xFFFFFFu;
            ++g_births;
        }
    } else if (w == kJudge) {
        g_judge = true;
    }
}

void ClientTick() {
    if (!g_clockSet) {
        g_clockSet = true;
        g_cAt = Now();
        g_ranBase = PAF::Read().ranOn;
        PAS::dev::SetOnWrite(&OnWrite);
    }
    uint32_t w = 0;
    while (NextWord(w)) ClientOnWord(w);
    if (g_ended) return;
    if (CurrentArm() == Arm::FireJoin && !g_ready1 && coop::net_pump::HasAnnouncedWorldReady()) {
        g_ready1 = true;
        Fact("the client's life is ready: the host names its fire at the next one");   // the rig's --rejoin-marker
    }
    // The joiner's first life has no word to wait for; the host names its fire at the next one.
    if (!g_eid && CurrentArm() != Arm::FirePlayer) {
        if (CurrentArm() != Arm::FireJoin) Late(g_cAt, "the host never named its prop");
        return;
    }
    switch (CurrentArm()) {
    case Arm::Fire:       return ClientFire();
    case Arm::FireC:      return ClientFireC();
    case Arm::FirePlayer: return ClientFirePlayer();
    case Arm::FireAsk:    return ClientAsk();
    case Arm::FireJoin:   return ClientJoin();
    case Arm::FireHit:    return ClientHit();
    default:              return;
    }
}

}  // namespace

void Tick(coop::net::Session* session) {
    if (!session || CurrentArm() == Arm::Off) return;
    g_s = session;
    if (!g_started) {
        g_started = true;
        DM::Enable();
        g_markBase = DM::Count(DM::Tag::kPropActFire);
        g_read = 0;
    }
    if (g_ended) return;
    if (IsHost()) HostTick();
    else ClientTick();
}

void OnDisconnect() {
    if (CurrentArm() == Arm::Off) return;
    g_ended = false;
    g_markBase = DM::Count(DM::Tag::kPropActFire);
    g_read = 0;
    g_eid = 0;
    g_births = 0;
    g_clockSet = g_up = g_seenSent = g_judge = g_litWritten = g_outWritten = g_ready1 = g_hit = false;
    g_early.clear();
    g_ask = AskSt::Find;
    g_fan = coop::director::AimFan();
    if (g_hst != HSt::Run) g_hst = HSt::WaitPeers;   // a host that lit its fire for a joiner keeps it
    g_phase = 0;
    g_slotReady = false;
}

}  // namespace coop::dev::prop_act_fire_drill
