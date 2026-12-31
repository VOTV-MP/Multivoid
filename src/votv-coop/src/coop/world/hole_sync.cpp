// coop/world/hole_sync.cpp -- see coop/world/hole_sync.h.
//
// 0.9.0n. event_bottomHoleController_C's box, while its `room` is unset, bears the room, the device and the patrol
// (kavotiaPatrolController_C), whose begin play bears the guards and the Igetis. kavotia_C's Sense runs sensePawns each
// second; its chargeSound traces from the head to the target, itself left out, and on a clear line charges and fires
// kavotiaShot_C, which traces 500 m a tick after its begin play and calls addDamage on what it strikes. igetis_C's
// tryDelete destroys the controller once no guard has a target and none of it was drawn on this machine lately.

#include "coop/world/hole_sync.h"

#include "coop/dev/hole_red.h"
#include "coop/net/net_clock.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/hit_judge.h"
#include "coop/player/player_hit.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/props/prop_echo_suppress.h"
#include "coop/session/host_world_settle.h"
#include "coop/world/world_actor_sync.h"

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/field_io.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/trace.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/core/ufunction_hook.h"
#include "ue_wrap/engine/creature_presenter.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_anim.h"
#include "ue_wrap/engine/engine_component.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/world/world_instances.h"

#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <optional>
#include <string>
#include <vector>

namespace coop::hole_sync {
namespace {

namespace CP = ue_wrap::creature_presenter;
namespace N  = coop::net;
namespace E  = ue_wrap::engine;
namespace R  = ue_wrap::reflection;
namespace RED = coop::dev::hole_red;
namespace UH = ue_wrap::ufunction_hook;
namespace sg = ue_wrap::script_gate;
using ue_wrap::FRotator;
using ue_wrap::FVector;

UE_FACT_FN(kRowSense, "hole_sync", L"kavotia_C", L"sensePawns", Declared);
UE_FACT_FN(kRowTryDelete, "hole_sync", L"igetis_C", L"tryDelete", Declared);
UE_FACT_FN(kRowAddDamage, "hole_sync", L"mainPlayer_C", L"addDamage", Declared);
UE_FACT_FN(kRowBeginDeferred, "hole_sync", L"GameplayStatics", L"BeginDeferredActorSpawnFromClass", Declared);
UE_FACT_FN(kRowPlayMontage, "hole_sync", L"PlayMontageCallbackProxy", L"CreateProxyObjectForPlayMontage", Declared);
constexpr int kTagSense = 0x484F4C53;      // 'HOLS'
constexpr int kTagTryDelete = 0x484F4C45;  // 'HOLE'
constexpr int kTagDamage = 0x484F4C44;     // 'HOLD'

constexpr const wchar_t* kGuard = L"kavotia_C";
constexpr const wchar_t* kShot = L"kavotiaShot_C";
constexpr const wchar_t* kIgetis = L"igetis_C";
constexpr const wchar_t* kBody = L"igetis1_animHole7";  // the Igetis's mesh, which plays its one montage
constexpr const wchar_t* kWalkMontage = L"igetis1_animHole7_Skeleton_Montage";
constexpr const wchar_t* kStanding[] = {L"holeBottom_C", kIgetis};
constexpr float kSenseCm = 5000.f, kCalmCm = 500.f;  // sensePawns' own numbers
constexpr float kStayCm = 10000.f;                   // checkVisible's
constexpr float kShotCm = 50000.f;                   // the shot's own trace
constexpr float kBodyCm = 70.f, kHostCm = 35.f;      // how wide a guest is to a shot, and the host, whom the game itself hits
constexpr float kHeadCm = 60.f, kBehind = -0.25f;    // a body's head over its middle; sensePawns' own angle
constexpr float kWireCm = 1e6f;
constexpr float kWalkMaxS = 600.f;  // the longest a walk's cue may say it stands into

// CLIENT: a walk heard of and not yet played here.
struct Walk {
    float from;     // where the host's montage stood, s
    uint64_t atMs;  // when that was heard
};

std::atomic<N::Session*> g_session{nullptr};
bool g_watched = false, g_hooked = false, g_standingEnrolled = false;
Counts g_seen;
std::vector<ue_wrap::CachedObjRef> g_shots;          // HOST: born since the last tick, placed by their finish
std::array<ue_wrap::CachedObjRef, 16> g_copies;      // CLIENT: the last copies fired
size_t g_nextCopy = 0;
std::optional<FRotator> g_turn;                      // CLIENT: the next copy's turn, taken by its place
std::optional<Walk> g_walk;                          // CLIENT: held until a copy of the Igetis can play it

N::Session* As(N::Role role) {
    N::Session* const s = g_session.load(std::memory_order_acquire);
    return s && s->running() && s->role() == role ? s : nullptr;
}

bool IsA(void* obj, const wchar_t* cls) { return obj && R::NameEquals(R::NameOf(R::ClassOf(obj)), cls); }

// The live object at `off` of `obj`; null when there is none.
void* ObjectAt(void* obj, int32_t off) {
    if (!obj || off < 0) return nullptr;
    void* v = nullptr;
    std::memcpy(&v, static_cast<const uint8_t*>(obj) + off, sizeof(v));
    return v && R::IsLive(v) ? v : nullptr;
}

void* Field(void* obj, const wchar_t* name) {
    return ObjectAt(obj, obj ? R::FindPropertyOffset(R::ClassOf(obj), name) : -1);
}

float* FloatOf(void* obj, const wchar_t* name) {
    const int32_t off = obj ? R::FindPropertyOffset(R::ClassOf(obj), name) : -1;
    return off >= 0 ? reinterpret_cast<float*>(static_cast<uint8_t*>(obj) + off) : nullptr;
}

float Dist(const FVector& a, const FVector& b) { return std::hypot(a.X - b.X, a.Y - b.Y, a.Z - b.Z); }

bool Says(uint32_t n) { return (n & (n - 1)) == 0; }  // the 1st, 2nd, 4th, 8th...

// HOST: every living guest's body.
template <class F>
void ForEachGuest(F&& fn) {
    auto& reg = coop::players::Registry::Get();
    for (uint8_t slot = 1; slot < coop::players::kMaxPeers; ++slot) {
        coop::RemotePlayer* const body = reg.Puppet(slot);
        const char* why = nullptr;
        FVector at{};
        if (body && body->valid() && body->HasPose() && body->GetActor() && coop::hit_judge::SlotAlive(slot, why) &&
            body->TryGetLocation(at))
            fn(slot, body->GetActor(), at);
    }
}

bool SendTo(N::Session& s, int slot, uint32_t cue, float x, float y, float z) {
    N::EventCuePayload p{};
    p.cueId = cue;
    p.x = x;
    p.y = y;
    p.z = z;
    return s.SendReliableToSlot(slot, N::ReliableKind::EventCue, &p, sizeof(p));
}

// HOST: `fn` with each world-ready guest, asked once: one that comes in meanwhile gets all of what `fn` sends or none.
template <class F>
void ForEachReady(F&& fn) {
    N::Session* const s = As(N::Role::Host);
    if (!s) return;
    for (int slot = 1; slot < coop::players::kMaxPeers; ++slot)
        if (s->IsSlotWorldReady(slot)) fn(*s, slot);
}

// HOST: does the guard see a guest standing at `at`, as the game's sense has it: not behind its back, and with no wall to
// the body's middle or to its head. The turn is the actor's, for the game's own arrow hangs on a skeleton that stands
// still while this machine does not draw it.
bool Sees(void* guard, const FVector& guardAt, const FVector& at) {
    static R::InstanceOffset s_head{L"head"};
    FRotator turn{};
    FVector eye{};
    void* const head = ObjectAt(guard, s_head.Of(guard));
    if (!head || !E::TryGetComponentLocation(head, eye) || !E::TryGetActorRotation(guard, turn)) return false;
    const float yaw = turn.Yaw * 0.0174532925f, dist = Dist(at, guardAt);
    const float ahead = (at.X - guardAt.X) * std::cos(yaw) + (at.Y - guardAt.Y) * std::sin(yaw);
    if (ahead <= kBehind * dist) return false;
    return ue_wrap::trace::LineBlockedStatDyn(guard, eye, at) == 0 ||
           ue_wrap::trace::LineBlockedStatDyn(guard, eye, {at.X, at.Y, at.Z + kHeadCm}) == 0;
}

// HOST: a guard's sense, which knows this machine's player alone. As that player does, a guest within 5 m of the Igetis
// calms it and its guards; else the guard is handed the nearest guest it sees, when nearer than the host it found. Any
// answer renews the guard's hold on the target it has, so one that hunts a guest is answered by that guest alone: out of
// its sight, the hold runs out and the next sense takes another. The answer is left as it is with no guest here.
void OnSensePost(const sg::Call& c) {
    N::Session* const s = As(N::Role::Host);
    if (c.tag != kTagSense || !s || !s->connected()) return;
    static R::ParamOffset s_out{L"OutputPin"};
    static R::InstanceOffset s_controller{L"patrolController"}, s_igetis{L"igetis"}, s_target{L"lookingAt"};
    static R::BoolOffset s_visited{L"visited"};
    const int32_t outOff = s_out.Of(c.function);
    uint8_t* const out = outOff >= 0 ? sg::OutParamPtr(c, outOff) : nullptr;
    void* const controller = ObjectAt(c.object, s_controller.Of(c.object));
    void* const igetis = controller ? ObjectAt(controller, s_igetis.Of(controller)) : nullptr;
    int32_t off = -1;
    uint8_t mask = 0;
    FVector guardAt{}, igetisAt{};
    if (!out || !igetis || !s_visited.Of(igetis, off, mask) || (static_cast<uint8_t*>(igetis)[off] & mask) ||
        !E::TryGetActorLocation(c.object, guardAt) || !E::TryGetActorLocation(igetis, igetisAt))
        return;
    void* found = nullptr;
    std::memcpy(&found, out, sizeof(found));
    void* const target = ObjectAt(c.object, s_target.Of(c.object));
    const bool huntsGuest = target && coop::players::Registry::Get().IsPuppetBody(target);
    FVector foundAt{};
    float best = !huntsGuest && found && E::TryGetActorLocation(found, foundAt) ? Dist(foundAt, guardAt) : kSenseCm;
    void* seen = nullptr;
    bool calms = false;
    ForEachGuest([&](uint8_t, void* body, const FVector& at) {
        calms = calms || Dist(at, igetisAt) <= kCalmCm;
        const float d = Dist(at, guardAt);
        if (d >= best || (target && body != target)) return;
        ++g_seen.inReach;
        if (!Sees(c.object, guardAt, at)) return;
        best = d;
        seen = body;
    });
    if (calms) {
        ue_wrap::field_io::WriteBoolProperty(igetis, L"visited", true);
        UE_LOGI("hole_sync: HOST a guest stands by the Igetis -- it and its guards are calm");
        return;
    }
    if (seen) ++g_seen.sighted;
    if (RED::Is("sense") || (!seen && !huntsGuest)) return;
    std::memcpy(out, &seen, sizeof(seen));
    if (!seen) return;
    // Its gun hangs on its animated skeleton, which stands still while this machine does not draw it: it would aim where
    // it last pointed. From here on it is posed always, one guard's cost.
    if (!RED::Is("pose")) E::SetAnimTickAlways(ue_wrap::anim::CharacterMesh(c.object));
    if (Says(++g_seen.handed)) UE_LOGI("hole_sync: HOST a guard is handed a guest as its target (%u so far)", g_seen.handed);
}

// HOST: the Igetis would end the event, seen by none on this machine: not while a living guest is there.
sg::Verdict OnTryDeletePre(const sg::Call& c) {
    FVector at{};
    if (c.tag != kTagTryDelete || !As(N::Role::Host) || !E::TryGetActorLocation(c.object, at)) return sg::Verdict::Run;
    bool there = false;
    ForEachGuest([&](uint8_t, void*, const FVector& g) { there = there || std::hypot(g.X - at.X, g.Y - at.Y) <= kStayCm; });
    if (!there) return sg::Verdict::Run;
    if (Says(++g_seen.held)) UE_LOGI("hole_sync: HOST a guest is still by the Igetis -- the event stays (%u so far)", g_seen.held);
    return RED::Is("hold") ? sg::Verdict::Run : sg::Verdict::Cancel;
}

// HOST: a guard's shot is born; its place is written by its finish.
void OnBirth(void* /*context*/, void* source, void* spawned) {
    if (spawned && IsA(source, kGuard) && IsA(spawned, kShot) && As(N::Role::Host)) g_shots.emplace_back().Set(spawned);
}

// HOST: the Igetis starts its montage, the only one it has.
void OnMontage(void* /*context*/, void* source, void* /*result*/) {
    if (!IsA(source, kIgetis) || !As(N::Role::Host)) return;
    UE_LOGI("hole_sync: HOST the Igetis goes to the device");
    if (!RED::Is("igetis")) ForEachReady([](N::Session& s, int slot) { SendTo(s, slot, kCueIgetisPlay, 0.f, 0.f, 0.f); });
}

void* StandingIgetis() {
    void* one[1];
    return ue_wrap::world_instances::Find(kIgetis, one, 1) > 0 ? one[0] : nullptr;
}

// HOST: the shot strikes what stops its trace. The host's own body stops it, and the game hurts its player itself; a
// guest's body does not, so the nearest body on the line, when it is a guest's with no wall before it, takes its damage.
void Strike(void* shot, const FVector& from, const FRotator& turn) {
    const float pitch = turn.Pitch * 0.0174532925f, yaw = turn.Yaw * 0.0174532925f;
    const FVector dir{std::cos(pitch) * std::cos(yaw), std::cos(pitch) * std::sin(yaw), std::sin(pitch)};
    Body bodies[coop::players::kMaxPeers];
    int count = 0;
    FVector host{};
    void* const me = coop::players::Registry::Get().Local();
    bool fallen = false, dead = false;
    E::ReadMainPlayerRagdollState(me, fallen, dead);
    if (me && !fallen && !dead && E::TryGetActorLocation(me, host)) bodies[count++] = {0, host};
    ForEachGuest([&](uint8_t slot, void*, const FVector& at) { bodies[count++] = {slot, at}; });
    float along = 0.f;
    const int struck = Struck(from, dir, bodies, count, along);
    if (struck <= 0) return;
    const float reach = along - kBodyCm;  // a wall is looked for short of the body
    const FVector before{from.X + dir.X * reach, from.Y + dir.Y * reach, from.Z + dir.Z * reach};
    if (ue_wrap::trace::LineBlockedStatDyn(shot, from, before) == 1) return;
    const uint8_t victim = static_cast<uint8_t>(struck);
    const float* const damage = FloatOf(shot, L"pointDamage");
    if (!damage || !(*damage > 0.f)) return;
    ++g_seen.delivered;
    N::PlayerHitPayload hit{};
    hit.verb = N::kPlayerHitVerbAddDamage;
    hit.damage = *damage;
    hit.v0[0] = dir.X;
    hit.v0[1] = dir.Y;
    hit.v0[2] = dir.Z;
    if (RED::Is("strike")) return;
    if (coop::player_hit::Deliver(victim, hit) && Says(g_seen.delivered))
        UE_LOGI("hole_sync: HOST a guard's shot strikes slot %u for %.0f (%u so far)", static_cast<unsigned>(victim), hit.damage,
                g_seen.delivered);
}

void SendShots() {
    std::vector<ue_wrap::CachedObjRef> shots;
    shots.swap(g_shots);
    for (const ue_wrap::CachedObjRef& ref : shots) {
        void* const shot = ref.Get();
        FVector at{};
        FRotator turn{};
        if (!shot || !E::TryGetActorLocation(shot, at) || !E::TryGetActorRotation(shot, turn)) continue;
        ++g_seen.shots;
        if (!RED::Is("shot")) {
            ForEachReady([&](N::Session& s, int slot) {
                SendTo(s, slot, kCueShotTurn, turn.Pitch, turn.Yaw, turn.Roll);
                SendTo(s, slot, kCueShotAt, at.X, at.Y, at.Z);
            });
        }
        Strike(shot, at, turn);
    }
}

// CLIENT: the copy is fired for its beam. The damage is the host's shot's: a thousandth of a point keeps the copy on its
// own branch, a point hit and no blast.
void FireCopy(const FVector& at, const FRotator& turn) {
    void* const cls = R::FindClass(kShot);  // named by the guard's own graph, so loaded with it
    if (!cls) return;
    const coop::prop_echo_suppress::ScopedMirrorSpawn mirror;
    void* const shot = E::BeginDeferredSpawn(cls, at, turn);
    if (!shot) return;
    if (float* const damage = FloatOf(shot, L"pointDamage")) *damage = 0.001f;
    g_copies[g_nextCopy++ % g_copies.size()].Set(shot);
    E::FinishDeferredSpawn(shot, at, turn);
    if (Says(++g_seen.copies)) UE_LOGI("hole_sync: CLIENT a guard's shot is fired here (%u so far)", g_seen.copies);
}

// CLIENT: such a copy strikes this player: the host's own shot says who is hurt.
sg::Verdict OnDamagePre(const sg::Call& c) {
    if (c.tag != kTagDamage || !c.callerObject || !As(N::Role::Client)) return sg::Verdict::Run;
    for (const ue_wrap::CachedObjRef& copy : g_copies) {
        if (copy.Get() != c.callerObject) continue;
        if (RED::Is("copyhit")) {
            ++g_seen.copyHurts;
            return sg::Verdict::Run;
        }
        ++g_seen.copyHits;
        return sg::Verdict::Cancel;
    }
    return sg::Verdict::Run;
}

// CLIENT: the held walk is played on the Igetis's copy from where it stands by now. Once played, or once it is over,
// it is dropped; with no copy yet it stays held. The montage is named by the Igetis's own graph, so loaded with it.
void PlayWalk(void* igetis) {
    if (!g_walk || !igetis) return;
    void* const montage = R::FindObject(kWalkMontage, L"AnimMontage");
    const float elapsed = static_cast<float>(N::NowMs() - g_walk->atMs) * 0.001f;
    CP::MontageWalk walk{false, g_walk->from + elapsed};
    if (CP::WalkMontage(montage, -1, g_walk->from, elapsed, walk) && walk.ended) {
        UE_LOGI("hole_sync: CLIENT the Igetis's walk is over before its copy could play it");
        g_walk.reset();
        return;
    }
    const bool ran = CP::PlayMontage(Field(igetis, kBody), montage, 1.f, walk.position, R::FName{});
    UE_LOGI("hole_sync: CLIENT the Igetis goes to the device (montage %d, from %.1f s, played %d)", montage ? 1 : 0,
            walk.position, ran ? 1 : 0);
    if (!ran) return;
    ++g_seen.plays;
    g_walk.reset();
}

// The save's room, or a Hole opened before hosting: the birth catch never saw them.
void EnrollStanding() {
    if (g_standingEnrolled || !coop::world_actor_sync::IsInstalled() || !coop::host_world_settle::Settled()) return;
    g_standingEnrolled = true;
    int enrolled = 0;
    for (const wchar_t* cls : kStanding) {
        void* found[4];
        const int32_t n = ue_wrap::world_instances::Find(cls, found, 4);
        for (int32_t i = 0; i < n; ++i) enrolled += coop::world_actor_sync::HostEnroll(found[i]) ? 1 : 0;
    }
    if (enrolled) UE_LOGI("hole_sync: HOST %d standing part(s) of the Hole on the world-actor lane", enrolled);
}

}  // namespace

void Install(N::Session* session) {
    g_session.store(session, std::memory_order_release);
    if (g_watched) return;
    g_watched = true;
    const bool ok = sg::WatchName(kRowSense, kTagSense, nullptr, &OnSensePost) &
                    sg::WatchName(kRowTryDelete, kTagTryDelete, &OnTryDeletePre, nullptr) &
                    sg::WatchName(kRowAddDamage, kTagDamage, &OnDamagePre, nullptr);
    if (!ok) UE_LOGE("hole_sync: a watch was refused -- the Hole's guards or its Igetis are not whole on a guest");
}

void Tick() {
    if (!As(N::Role::Host)) return;
    if (!g_hooked) {
        // Each refuses only while its row is unresolved, and is asked again.
        g_hooked = UH::InstallPostHook(ue_wrap::facts::Resolve(kRowBeginDeferred), &OnBirth) &&
                   UH::InstallPostHook(ue_wrap::facts::Resolve(kRowPlayMontage), &OnMontage);
    }
    EnrollStanding();
    if (!g_shots.empty()) SendShots();
}

void SendJoin(int slot) {
    N::Session* const s = As(N::Role::Host);
    if (!s) return;
    CP::PlayingMontage walk{};
    if (!CP::ActiveMontage(Field(StandingIgetis(), kBody), walk) || RED::Is("walkjoin")) return;
    if (!SendTo(*s, slot, kCueIgetisPlay, walk.position, 0.f, 0.f)) return;
    g_seen.joinFrom = walk.position;
    UE_LOGI("hole_sync: HOST slot %u joins into the Igetis's walk, %.1f s into it", static_cast<unsigned>(slot),
            walk.position);
}

bool OnCue(const N::EventCuePayload& p) {
    if (p.cueId != kCueShotTurn && p.cueId != kCueShotAt && p.cueId != kCueIgetisPlay) return false;
    if (!As(N::Role::Client)) return true;
    const float bound = p.cueId == kCueShotTurn ? 360.f : p.cueId == kCueShotAt ? kWireCm : kWalkMaxS;
    if (!(std::fabs(p.x) <= bound && std::fabs(p.y) <= bound && std::fabs(p.z) <= bound)) return true;  // a NaN too
    if (p.cueId == kCueShotTurn) {
        g_turn = FRotator{p.x, p.y, p.z};
    } else if (p.cueId == kCueShotAt) {
        if (g_turn) FireCopy(FVector{p.x, p.y, p.z}, *g_turn);
        g_turn.reset();
    } else if (p.x >= 0.f) {
        g_walk = Walk{p.x, N::NowMs()};
        PlayWalk(StandingIgetis());
    }
    return true;
}

void OnMirrorMaterialized(void* actor) {
    if (!IsA(actor, kIgetis)) return;
    E::SetActorTickEnabled(actor, true);
    PlayWalk(actor);
}

void OnDisconnect() {
    g_shots.clear();
    g_turn.reset();
    g_walk.reset();
    for (ue_wrap::CachedObjRef& copy : g_copies) copy.Reset();
    g_standingEnrolled = false;
    g_session.store(nullptr, std::memory_order_release);
}

int Struck(const FVector& from, const FVector& dir, const Body* bodies, int count, float& along) {
    int slot = -1;
    along = kShotCm;
    for (int i = 0; i < count; ++i) {
        const FVector& at = bodies[i].at;
        const float t = (at.X - from.X) * dir.X + (at.Y - from.Y) * dir.Y + (at.Z - from.Z) * dir.Z;
        if (t <= 0.f || t >= along) continue;
        if (Dist({from.X + dir.X * t, from.Y + dir.Y * t, from.Z + dir.Z * t}, at) >
            (bodies[i].slot == 0 ? kHostCm : kBodyCm)) continue;
        along = t;
        slot = bodies[i].slot;
    }
    return slot;
}

const Counts& Seen() { return g_seen; }

}  // namespace coop::hole_sync
