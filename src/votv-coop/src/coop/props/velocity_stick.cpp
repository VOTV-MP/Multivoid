// coop/props/velocity_stick.cpp -- see coop/props/velocity_stick.h.

#include "coop/props/velocity_stick.h"

#include "prop_drive_rows.h"  // FindByEid: whose row drives the prop on the host
#include "coop/config/config.h"
#include "coop/config/config_registry.h"  // the velocity_stick_* red rows
#include "coop/element/death_seam.h"
#include "coop/element/element.h"
#include "coop/element/registry.h"
#include "coop/net/intent_bucket.h"
#include "coop/net/intent_queue.h"
#include "coop/net/net_clock.h"
#include "coop/net/protocol.h"
#include "coop/net/refusal_tally.h"
#include "coop/net/session.h"
#include "coop/net/wire_key_util.h"
#include "coop/player/players_registry.h"  // LifeOf: a dead sender's ask is refused
#include "coop/player/roster_ledger.h"     // PerSlotState
#include "coop/props/prop_damage_gate.h"  // AuthoredHere
#include "coop/props/prop_key_index.h"
#include "coop/props/prop_syncer_host.h"  // AuthorsOrJustDid
#include "coop/props/prop_throw.h"         // MarkPending
#include "coop/props/remote_prop.h"
#include "ue_wrap/actors/prop.h"
#include "ue_wrap/actors/prop_events.h"
#include "ue_wrap/actors/prop_flags.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/component_template.h"  // Has
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_attach.h"
#include "ue_wrap/engine/engine_audio.h"
#include "ue_wrap/engine/world_identity.h"
#include "ue_wrap/facts/function_row.h"

#include <cmath>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace coop::velocity_stick {
namespace {

namespace CT = ue_wrap::component_template;
namespace DS = coop::element::death_seam;
namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace SG = ue_wrap::script_gate;

UE_FACT_FN(kRowHit, "velocity_stick", L"velocityStuck_C", L"Hit", Declared);
UE_FACT_FN(kRowUber, "velocity_stick", L"velocityStuck_C", L"ExecuteUbergraph_velocityStuck", Declared);
UE_FACT_FN(kRowAwake, "velocity_stick", L"prop_C", L"awakeUnfreeze", Declared);
constexpr int kTag = 0x56535431;   // 'VST1'

// A stick a sender asks lies this near the host's copy of the prop: a thrown blade the client runs is ahead of the
// host's copy by its rows' delay at most (a 15 m/s throw at 200 ms is 300 cm). No reach to the sender's body: a thrown
// prop sticks where it lands, far from its thrower.
constexpr float kAskNearCm = 600.f;

// A stick is a throw's end: a few a second is a sender emptying a quiver. Only a flooding client meets the bound.
constexpr N::IntentBudget kBudget{4.0f, 2.0f};
constexpr size_t kMaxPending = 8;

enum class Why : uint8_t { NoProp, NoBlade, Dead, NotDriver, Far, Frozen, Unstick, QueueFull };
const char* WhyName(Why w) {
    switch (w) {
    case Why::NoProp:    return "the key names no live prop on the host";
    case Why::NoBlade:   return "the prop carries no velocityStuck component";
    case Why::Dead:      return "the sender's player is dead";
    case Why::NotDriver: return "the sender does not drive the prop";
    case Why::Far:       return "the stick lies far from the host's copy";
    case Why::Frozen:    return "the host's copy is frozen already";
    case Why::Unstick:   return "an unstick is the host's alone";
    case Why::QueueFull: return "the sender's queue is full";
    }
    return "?";
}

struct Slot {
    N::IntentQueue<N::VelocityStickPayload> queue;
};
coop::roster_ledger::PerSlotState<Slot> g_slots;
N::RefusalTally g_refusals{"velocity_stick"};

N::Session* g_session = nullptr;
bool g_installed = false;
bool g_applying = false;                  // our own apply runs the game's verbs: their watches pass it through
// Props stuck by velocityStuck, as this peer last saw or made them, each with what it struck (a joiner's attach). The
// ref tells the prop from a later object at the same address.
struct Stuck {
    ue_wrap::CachedObjRef prop;
    N::WireKey struck{};
};
std::unordered_map<void*, Stuck> g_stuck;
// HOST: a client's granted blade and the element id of the prop it is hung from. The asker's component frees its own copy
// when that prop ends (its `dd`, bound by its own Hit), and the host's component ran no Hit, so the host frees it itself.
struct Hung { uint32_t on = 0; ue_wrap::CachedObjRef blade; };
std::vector<Hung> g_hung;
ue_wrap::CachedObjRef g_watched;   // [dev] the drill's prop (dev::WatchHit)
int g_watchHit = 0;
// Components whose Hit ran here and has not committed yet: only their ubergraph's frozen prop is a stick made here. A
// prop loaded stuck from the save is frozen too (measured: the host told nine sticks at load, a client asked of them).
std::unordered_map<void*, ue_wrap::CachedObjRef> g_hitRan;
// CLIENT: rows whose prop, or the prop they hang it from, is not here yet, by the blade's element id; the newest of an
// element waits for the binds.
std::unordered_map<uint32_t, N::VelocityStickPayload> g_parked;
constexpr size_t kMaxParked = 512;   // a backstop; each row leaves at the last bind it waits for or its element's end
Counts g_counts{};

bool IsHost() { return g_session && g_session->role() == N::Role::Host; }

bool KnownStuck(void* prop) {
    const auto it = g_stuck.find(prop);
    return it != g_stuck.end() && it->second.prop.Is(prop);
}

// A new stick: whatever the prop was hung from before no longer holds it.
void NoteStuck(void* prop, const N::WireKey& struck) {
    std::erase_if(g_hung, [prop](const Hung& h) { return h.blade.Is(prop); });
    Stuck& s = g_stuck[prop];
    s.prop.Set(prop);
    s.struck = struck;
}

// Whether the component's Hit ran here and has not committed; taken once.
bool TakeHitRan(void* component) {
    const auto it = g_hitRan.find(component);
    if (it == g_hitRan.end()) return false;
    const bool same = it->second.Is(component);
    g_hitRan.erase(it);
    return same;
}

// The component's prop (its `prop` field, set by its Init from the owner) and the actor it struck (`oac`).
R::InstanceOffset g_propField(L"prop"), g_struckField(L"oac");
void* ObjectField(void* obj, R::InstanceOffset& field) {
    if (!obj) return nullptr;
    const int32_t off = field.Of(obj);
    if (off < 0) return nullptr;
    void* const v = *reinterpret_cast<void**>(static_cast<uint8_t*>(obj) + off);
    return v && R::IsLive(v) ? v : nullptr;
}

// The component's stick sound, found once by name. A miss is latched for the world: the walk of every cue is not paid at
// each stick that arrives.
ue_wrap::CachedObjRef g_stickCue;
bool g_cueMissed = false;
void* StickCue() {
    if (void* const cue = g_stickCue.Get()) return cue;
    if (g_cueMissed) return nullptr;
    g_stickCue.Reset();
    for (void* o : R::FindObjectsByClass(L"SoundCue"))
        if (o && R::IsLive(o) && R::NameEquals(R::NameOf(o), L"stick_Cue")) { g_stickCue.Set(o); break; }
    g_cueMissed = !g_stickCue.Get();
    if (g_cueMissed) UE_LOGW("velocity_stick: the cue stick_Cue is not loaded -- sticks are silent in this world (said once)");
    return g_stickCue.Get();
}

N::VelocityStickPayload Build(void* prop, uint8_t stuck, void* struck) {
    N::VelocityStickPayload p{};
    N::WireKeyFromString(ue_wrap::prop::GetInteractableKeyString(prop), p.key);
    const coop::element::ElementId e = coop::element::Registry::Get().EidForActor(prop);
    p.eid = e == coop::element::kInvalidId ? 0u : static_cast<uint32_t>(e);
    p.stuck = stuck;
    ue_wrap::FVector at{};
    ue_wrap::FRotator rot{};
    E::TryGetActorLocation(prop, at);
    E::TryGetActorRotation(prop, rot);
    p.x = at.X; p.y = at.Y; p.z = at.Z;
    p.pitch = rot.Pitch; p.yaw = rot.Yaw; p.roll = rot.Roll;
    if (struck && ue_wrap::prop::IsDescendantOfProp(struck)) {
        const std::wstring k = ue_wrap::prop::GetInteractableKeyString(struck);
        if (!k.empty() && k != L"None") N::WireKeyFromString(k, p.struckKey);
    }
    return p;
}

void* Resolve(const N::WireKey& key, uint32_t eid) {
    const std::wstring k = N::StringFromWireKey(key);
    void* a = k.empty() ? nullptr : coop::prop_key_index::Find(k);
    if (!a && eid) a = coop::remote_prop::ResolveLiveActorByEid(eid);
    return a;
}

// The copy of the prop a row names as struck; null when it names none or it is not here.
void* StruckOf(const N::VelocityStickPayload& p) {
    const std::wstring sk = N::StringFromWireKey(p.struckKey);
    return sk.empty() ? nullptr : coop::prop_key_index::Find(sk);
}

// Whether a stick row hangs its prop from one that is not here.
bool AwaitsStruck(const N::VelocityStickPayload& p, void* struck) {
    return p.stuck != N::kVelocityFreed && p.struckKey.len && !struck;
}

// Makes this copy's stick the payload's: frozen at its pose, hung from the struck prop's copy (`struck`, else the one the
// row names), and with a live stick its cue. An unstick runs the prop's own awakeUnfreeze (frozen and sleep off,
// detached, init).
void Apply(void* prop, const N::VelocityStickPayload& p, void* struck = nullptr) {
    g_applying = true;
    if (p.stuck != N::kVelocityFreed) {
        E::SetActorLocation(prop, ue_wrap::FVector{p.x, p.y, p.z});
        E::SetActorRotation(prop, ue_wrap::FRotator{p.pitch, p.yaw, p.roll});
        if (!ue_wrap::prop::IsFrozen(prop))
            ue_wrap::prop::CallBaseSetPropProps(prop, ue_wrap::prop::IsStatic(prop), true, ue_wrap::prop::IsSleeping(prop));
        if (void* const onto = struck ? struck : StruckOf(p)) E::AttachActorToActorKeepWorld(prop, onto, false);
        NoteStuck(prop, p.struckKey);
        if (p.stuck == N::kVelocityStuck)
            if (void* const cue = StickCue())
                E::PlaySoundAtLocation(prop, cue, ue_wrap::FVector{p.x, p.y, p.z}, nullptr);
    } else {
        if (ue_wrap::prop::IsFrozen(prop)) ue_wrap::prop::CallAwakeUnfreeze(prop);
        g_stuck.erase(prop);
    }
    g_applying = false;
}

// A level change announces no element's end: what waited and what hung belong to the world that ended.
void ForgetParked() noexcept {
    g_parked.clear();
    g_hung.clear();
    g_cueMissed = false;
}

void Park(const N::VelocityStickPayload& p) {
    if (g_parked.size() >= kMaxParked && !g_parked.count(p.eid)) {
        UE_LOGW("velocity_stick: %zu rows wait for a copy to bind -- the row of eid=%u is dropped", kMaxParked, p.eid);
        return;
    }
    g_parked[p.eid] = p;
}

uint32_t EidOf(void* prop) {
    const coop::element::ElementId e = coop::element::Registry::Get().EidForActor(prop);
    return e == coop::element::kInvalidId ? 0u : static_cast<uint32_t>(e);
}

// The client that drives `prop` on the host (its throw's row, its push), 0 if the host does.
uint8_t ClientDriverOf(void* prop) {
    const coop::element::ElementId e = coop::element::Registry::Get().EidForActor(prop);
    if (e == coop::element::kInvalidId) return 0;
    const coop::prop_drive_host::Driven* const d = coop::prop_drive_host::FindByEid(static_cast<uint32_t>(e));
    return d ? d->syncer : 0;
}

// Hit's pre: on a client, a copy this client does not author never sticks itself (the host's stick comes as
// VelocityStick); on the host, a copy a client's row drives waits for that client's ask.
SG::Verdict OnHitPre(const SG::Call& c) {
    if (!g_session || g_applying) return SG::Verdict::Run;
    void* const prop = ObjectField(c.object, g_propField);
    if (!prop) return SG::Verdict::Run;
    // A client authors its own throw from the moment its sequence is minted, before the host has granted the election.
    const bool runs = IsHost() ? ClientDriverOf(prop) == 0 : coop::props::prop_damage_gate::AuthoredHere(prop);
    if (g_watchHit == 0 && g_watched.Is(prop)) g_watchHit = runs ? 1 : -1;
    if (!runs) return SG::Verdict::Cancel;
    g_hitRan[c.object].Set(c.object);
    return SG::Verdict::Run;
}

// The ubergraph's post: the stick commits three latent frames after the Hit, and `dd` frees it, both in this body.
// A stuck prop not yet known is a stick made here; a known one no longer frozen was freed here.
void OnUberPost(const SG::Call& c) {
    if (!g_session || g_applying) return;
    void* const prop = ObjectField(c.object, g_propField);
    if (!prop) return;
    const bool frozen = ue_wrap::prop::IsFrozen(prop);
    const bool known = KnownStuck(prop);
    if (frozen == known) return;
    if (frozen && !TakeHitRan(c.object)) return;     // frozen, but by no Hit of this peer's: loaded stuck
    void* const struck = frozen ? ObjectField(c.object, g_struckField) : nullptr;
    const N::VelocityStickPayload p = Build(prop, frozen ? N::kVelocityStuck : N::kVelocityFreed, struck);
    if (frozen) NoteStuck(prop, p.struckKey);
    else g_stuck.erase(prop);
    if (IsHost()) {
        g_session->SendReliable(N::ReliableKind::VelocityStick, &p, sizeof(p));
        UE_LOGI("[VSTICK] host: eid=%u %s at (%.0f,%.0f,%.0f)%s", p.eid, frozen ? "stuck" : "freed", p.x, p.y, p.z,
                p.struckKey.len ? " on a prop" : "");
    } else if (frozen) {
        // [dev] velocity_stick_ask_off, the drill's client red: the client's stick stays on its own copy.
        static const bool askOff = coop::config::ResolveFlag(coop::config_registry::rows::velocity_stick_ask_off);
        if (askOff) return;
        g_session->SendReliable(N::ReliableKind::VelocityStickAsk, &p, sizeof(p));
        UE_LOGI("[VSTICK] client: eid=%u stuck here, asked of the host", p.eid);
    }
}

// awakeUnfreeze's post on the host: a grab freed a stuck prop; every copy is told.
void OnAwakePost(const SG::Call& c) {
    if (!IsHost() || g_applying || !c.object || !KnownStuck(c.object)) return;
    g_stuck.erase(c.object);
    const N::VelocityStickPayload p = Build(c.object, N::kVelocityFreed, nullptr);
    g_session->SendReliable(N::ReliableKind::VelocityStick, &p, sizeof(p));
    UE_LOGI("[VSTICK] host: eid=%u freed (awakeUnfreeze)", p.eid);
}

// HOST: one queued ask. Refused, the asker is answered with the host's own state of the prop.
void Judge(N::Session& s, const N::VelocityStickPayload& p, uint8_t slot) {
    void* const prop = Resolve(p.key, p.eid);
    Why why = Why::NoProp;
    bool ok = false;
    if (prop) {
        static const bool judgeOff = coop::config::ResolveFlag(coop::config_registry::rows::velocity_stick_judge_off);
        ue_wrap::FVector at{};
        E::TryGetActorLocation(prop, at);
        const float dx = p.x - at.X, dy = p.y - at.Y, dz = p.z - at.Z;
        if (p.stuck != N::kVelocityStuck) why = Why::Unstick;
        // Only what the game can stick: an ask naming any other prop would hang it in mid-air for everyone and in the save.
        else if (CT::Has(prop, L"velocityStuck_C") != CT::Presence::Present) why = Why::NoBlade;
        else if (coop::players::Registry::Get().LifeOf(slot) == coop::players::PuppetLife::Dead) why = Why::Dead;
        else if (!judgeOff && !coop::prop_syncer_host::AuthorsOrJustDid(EidOf(prop), slot)) why = Why::NotDriver;
        else if (!judgeOff && dx * dx + dy * dy + dz * dz > kAskNearCm * kAskNearCm) why = Why::Far;
        else if (ue_wrap::prop::IsFrozen(prop)) why = Why::Frozen;
        else ok = true;
    }
    if (ok) {
        // What the client says its blade struck is taken only when it lies near the stick: the host's copy of a far prop
        // is no blade's to hang from.
        N::VelocityStickPayload take = p;
        take.eid = EidOf(prop);   // an ask made before the grant carries the asker's own id, or none
        const std::wstring sk = N::StringFromWireKey(p.struckKey);
        ue_wrap::FVector sat{};
        void* const struck = sk.empty() ? nullptr : coop::prop_key_index::Find(sk);
        if (sk.size() && (!struck || !E::TryGetActorLocation(struck, sat) ||
                          (sat.X - p.x) * (sat.X - p.x) + (sat.Y - p.y) * (sat.Y - p.y) + (sat.Z - p.z) * (sat.Z - p.z) >
                              kAskNearCm * kAskNearCm))
            take.struckKey = N::WireKey{};
        Apply(prop, take);
        if (take.struckKey.len)
            if (const uint32_t on = EidOf(struck)) {
                Hung h{on, {}};
                h.blade.Set(prop);
                g_hung.push_back(std::move(h));
            }
        ++g_counts.granted;
        s.SendReliable(N::ReliableKind::VelocityStick, &take, sizeof(take), slot);   // every client but the asker, whose copy stuck
        UE_LOGI("[VSTICK] host: eid=%u stuck as slot %u asked", p.eid, static_cast<unsigned>(slot));
        return;
    }
    ++g_counts.refused;
    g_refusals.Note(slot, WhyName(why), N::RefusalTally::Clock::now());
    if (!prop) return;
    const N::VelocityStickPayload mine =
        Build(prop, ue_wrap::prop::IsFrozen(prop) ? N::kVelocityStuckQuiet : N::kVelocityFreed, nullptr);
    s.SendReliableToSlot(slot, N::ReliableKind::VelocityStick, &mine, sizeof(mine));
}

// HOST: the prop a blade was hung from ended: the blade comes loose here and on every copy.
void FreeHungOn(uint32_t on) {
    // [dev] velocity_stick_hung_off, the drill's end red: what hung from the ended prop stays frozen.
    static const bool hungOff = coop::config::ResolveFlag(coop::config_registry::rows::velocity_stick_hung_off);
    if (hungOff) return;
    for (auto it = g_hung.begin(); it != g_hung.end();) {
        if (it->on != on) {
            ++it;
            continue;
        }
        void* const blade = it->blade.Get();
        it = g_hung.erase(it);
        if (!blade || !KnownStuck(blade) || !ue_wrap::prop::IsFrozen(blade)) continue;
        const N::VelocityStickPayload p = Build(blade, N::kVelocityFreed, nullptr);
        Apply(blade, p);
        g_session->SendReliable(N::ReliableKind::VelocityStick, &p, sizeof(p));
        UE_LOGI("[VSTICK] host: eid=%u freed, what it stuck in is gone", p.eid);
    }
}

// The death seam hears the host's own destroy. One applied from the wire (a client's, a judged act) drops its element
// ahead of the actor, so that one comes through OnElementEnded.
void OnStruckEnd(const DS::Death& death) {
    if (!death.streamedOut && IsHost()) FreeHungOn(static_cast<uint32_t>(death.eid));
}

// The death seam, taken once; a refused subscription is retried on every 120th tick.
void SubscribeDeaths() {
    static bool s_done = false;
    static int s_wait = 0;
    if (s_done || (s_wait > 0 && --s_wait)) return;
    s_done = DS::Install() && DS::Subscribe(coop::element::ElementType::Prop, &OnStruckEnd);
    if (!s_done) s_wait = 120;
}

// A prop element's copy bound here, told by remote_prop: a row that waited for it, as its prop or as the struck one, is
// applied once both are here.
void OnBound(uint32_t eid, void* actor) {
    if (g_parked.empty() || !g_session || IsHost() || !actor) return;
    const std::wstring key = ue_wrap::prop::GetInteractableKeyString(actor);
    // The bound prop may be a waiting row's own or the one it struck: the row is applied once both are here.
    for (auto it = g_parked.begin(); it != g_parked.end();) {
        const N::VelocityStickPayload& row = it->second;
        const bool own = it->first == eid;
        const bool isStruck = row.struckKey.len && N::StringFromWireKey(row.struckKey) == key;
        if (!own && !isStruck) {
            ++it;
            continue;
        }
        void* const prop = own ? actor : Resolve(row.key, row.eid);
        void* const struck = isStruck ? actor : StruckOf(row);
        if (!prop || AwaitsStruck(row, struck)) {
            ++it;
            continue;
        }
        Apply(prop, row, struck);
        ++g_counts.applied;
        it = g_parked.erase(it);
    }
}

// The element ended: a row that waited for its bind goes with it.
void OnElementEnded(uint32_t eid) {
    g_parked.erase(eid);
    if (IsHost()) FreeHungOn(eid);
}

}  // namespace

void Install(N::Session* session) {
    g_session = session;
    if (g_installed) return;
    g_installed = true;
    ue_wrap::world_identity::AddWorldChangeListener(&ForgetParked);
    coop::remote_prop::SetElementListener(&OnBound, &OnElementEnded);
    // [dev] velocity_stick_off, the stick drill's first red: no watch, so each copy sticks on its own as before.
    if (coop::config::ResolveFlag(coop::config_registry::rows::velocity_stick_off)) {
        UE_LOGI("[VSTICK] off (velocity_stick_off): each copy sticks on its own");
        return;
    }
    if (!SG::WatchName(kRowHit, kTag, &OnHitPre, nullptr) || !SG::WatchName(kRowUber, kTag, nullptr, &OnUberPost) ||
        !SG::WatchName(kRowAwake, kTag, nullptr, &OnAwakePost))
        UE_LOGW("velocity_stick: a watch did not register; a blade's stick stays each copy's own");
}

void OnState(const N::VelocityStickPayload& p) {
    if (!g_session) return;
    void* const prop = Resolve(p.key, p.eid);
    // A row that must wait has an element id to wait under; one without it is applied as far as this peer can.
    if (prop && !(p.eid && AwaitsStruck(p, StruckOf(p)))) {
        g_parked.erase(p.eid);   // a row applied now is newer than one that waited
        Apply(prop, p);
        ++g_counts.applied;
    } else if (p.eid) {
        Park(p);
    }
}

void OnAsk(const N::VelocityStickPayload& p, uint8_t senderSlot) {
    if (senderSlot < 1 || senderSlot >= N::kMaxPeers) return;
    ++g_counts.asked;
    N::VelocityStickPayload copy = p;
    if (!g_slots[senderSlot].queue.Push(std::move(copy), kMaxPending)) {
        ++g_counts.refused;
        g_refusals.Note(senderSlot, WhyName(Why::QueueFull), N::RefusalTally::Clock::now());
    }
}

void Tick(N::Session& session) {
    if (session.role() != N::Role::Host) return;
    SubscribeDeaths();
    g_refusals.Flush(N::RefusalTally::Clock::now());
    for (uint8_t slot = 1; slot < N::kMaxPeers; ++slot)
        g_slots[slot].queue.Serve(kBudget, N::NowMs, [&](const N::VelocityStickPayload& p) {
            // A blade thrown from the hand is born on the host and elected at its birth: its ask waits for that row.
            if (coop::prop_throw::MarkPending(N::StringFromWireKey(p.key), slot)) return N::Served::Wait;
            Judge(session, p, slot);
            return N::Served::Done;
        });
}

void OnPeerWorldReady(int slot) {
    if (!IsHost() || slot < 1 || slot >= N::kMaxPeers || g_stuck.empty()) return;
    // [dev] velocity_stick_join_off, the drill's join red: the joiner is sent nothing and its copy hangs free.
    static const bool off = coop::config::ResolveFlag(coop::config_registry::rows::velocity_stick_join_off);
    if (off) return;
    for (const auto& [address, stuck] : g_stuck) {
        void* const prop = stuck.prop.Get();
        if (!prop || !ue_wrap::prop::IsFrozen(prop)) continue;
        N::VelocityStickPayload p = Build(prop, N::kVelocityStuckQuiet, nullptr);
        p.struckKey = stuck.struck;
        g_session->SendReliableToSlot(static_cast<uint8_t>(slot), N::ReliableKind::VelocityStick, &p, sizeof(p));
        ++g_counts.joinSent;
    }
}

Counts GetCounts() { return g_counts; }

namespace dev {
void WatchHit(void* prop) {
    g_watched.Set(prop);
    g_watchHit = 0;
}
int WatchedHit() { return g_watchHit; }
}  // namespace dev

void OnDisconnect(coop::subsystems::DisconnectEdge edge) {
    g_refusals.Clear();
    // What is stuck and what hangs from what are the world's: a host that plays on after its last guest keeps both.
    if (edge == coop::subsystems::DisconnectEdge::SessionEnd) {
        g_stuck.clear();
        g_hung.clear();
    }
    g_hitRan.clear();
    g_watched.Reset();
    g_watchHit = 0;
    g_parked.clear();
    g_stickCue.Reset();
    g_cueMissed = false;
    g_counts = Counts{};
}

}  // namespace coop::velocity_stick
