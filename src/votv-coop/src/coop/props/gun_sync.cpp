// coop/props/gun_sync.cpp -- see coop/props/gun_sync.h.
//
// 0.9.0n prop_funGun_C::fireBulletPrimary: for each of `bulletAmount` pellets, a line trace of 100 m from getView's
// place along its rotation, spread by `bulletSpread`; on a hit, the struck actor's addDamage (`character` the damager,
// `damage`), a push on a simulating body, lib_C::physSound's impact sound and particles for the struck material, and a
// bullet hole (SpawnDecalAttached of inst_decalgunshot, size (2, 5, 5), 30 s, turned to the surface). Then the
// holder's recoil. firePrimary, around it, plays the next of `audioset_bulletPrimary` and spawns `muzzleFlash` at
// `muzzle`. The guns that override fireBulletPrimary (crossbow, flare gun, fireball gun, prop gun, nerf gun) fire their
// own projectiles and are not this lane's.

#include "coop/props/gun_sync.h"

#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"
#include "coop/player/players_registry.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/trace.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/facts/function_row.h"

#include <windows.h>

#include <cmath>
#include <cstdint>
#include <random>

namespace coop::gun_sync {
namespace {

namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace sg = ue_wrap::script_gate;
using ue_wrap::FVector;

UE_FACT_FN(kRowShot, "gun_sync", L"prop_funGun_C", L"fireBulletPrimary", Declared);
constexpr int kTagShot = 0x47554E31;   // 'GUN1'
UE_FACT_FN(kRowBoltFire, "gun_sync", L"prop_funGun_crossbow_C", L"fireBulletPrimary", Declared);
UE_FACT_FN(kRowBoltBegin, "gun_sync", L"crossbowBolt_C", L"ReceiveBeginPlay", Declared);
constexpr int kTagBoltFire = 0x47554E32, kTagBoltBegin = 0x47554E33;   // 'GUN2', 'GUN3'
constexpr float kRangeCm = 10000.f;
constexpr int kMaxPellets = 16;
constexpr uint64_t kMinGapMs = 25;   // a client's shots past forty a second are not passed on

N::Session* g_session = nullptr;
bool g_watched = false, g_settled = false;
uint64_t g_lastAt[N::kMaxPeers] = {};
uint32_t g_sent = 0, g_shown = 0, g_holes = 0, g_dropped = 0, g_particles = 0, g_bolts = 0, g_boltCopies = 0;
int g_inBoltFire = 0;        // this peer's own crossbow's fire body is running
bool g_flyingCopy = false;   // a bolt's copy is being made here
std::mt19937 g_rng{0x47554E31u};

bool IsHost() { return g_session && g_session->running() && g_session->role() == N::Role::Host; }
bool IsClient() { return g_session && g_session->running() && g_session->role() == N::Role::Client; }

template <typename T>
T* Field(void* o, const wchar_t* name) {
    const int32_t off = o ? R::FindPropertyOffset(R::ClassOf(o), name) : -1;
    return off >= 0 ? reinterpret_cast<T*>(static_cast<char*>(o) + off) : nullptr;
}

bool IsGun(void* o) {
    for (void* c = o && R::IsLive(o) ? R::ClassOf(o) : nullptr; c; c = R::SuperStructOf(c))
        if (R::NameEquals(R::NameOf(c), L"prop_funGun_C")) return true;
    return false;
}

void* Statics() {
    static void* s_cdo = nullptr;
    if (!s_cdo) s_cdo = R::FindClassDefaultObject(L"GameplayStatics");
    return s_cdo;
}

// The gun's fire sound and muzzle flash, on this peer's copy of it.
void FireLook(void* gun) {
    struct Arr { void** data; int32_t num, max; };
    Arr* const set = Field<Arr>(gun, L"audioset_bulletPrimary");
    int32_t* const counter = Field<int32_t>(gun, L"audiosetCounter_bulletPrimary");
    if (set && set->data && set->num > 0) {
        const int32_t i = counter ? ((*counter % set->num) + set->num) % set->num : 0;
        if (counter) *counter = i + 1;
        void* const audio = set->data[i];
        ue_wrap::ParamFrame f(audio && R::IsLive(audio) ? R::FindDispatchFunctionCached(R::ClassOf(audio), L"Play") : nullptr);
        if (f.valid()) ue_wrap::Call(audio, f);
    }
    void* const* const flash = Field<void*>(gun, L"muzzleFlash");
    void* const* const muzzle = Field<void*>(gun, L"muzzle");
    void* const gs = Statics();
    if (flash && *flash && muzzle && *muzzle && gs) {
        ue_wrap::ParamFrame f(R::FindFunction(R::ClassOf(gs), L"SpawnEmitterAttached"));
        if (f.valid()) {
            f.Set<void*>(L"EmitterTemplate", *flash);
            f.Set<void*>(L"AttachToComponent", *muzzle);
            f.Set<FVector>(L"Scale", FVector{1.f, 1.f, 1.f});
            f.Set<bool>(L"bAutoDestroy", true);
            f.Set<bool>(L"bAutoActivate", true);
            ue_wrap::Call(gs, f);
        }
    }
}

// A bullet hole and the struck material's impact sound where a pellet landed.
void Impact(void* ctx, const ue_wrap::trace::Hit& hit) {
    void* const gs = Statics();
    static void* s_decal = nullptr;
    if (!s_decal || !R::IsLive(s_decal)) s_decal = R::FindObject(L"inst_decalgunshot");
    if (gs && s_decal) {
        ue_wrap::ParamFrame f(R::FindFunction(R::ClassOf(gs), L"SpawnDecalAtLocation"));
        if (f.valid()) {
            const float yaw = std::atan2(-hit.normal.Y, -hit.normal.X) * 57.2957795f;
            const float pitch = std::asin(std::fmax(-1.f, std::fmin(1.f, -hit.normal.Z))) * 57.2957795f;
            f.Set<void*>(L"WorldContextObject", ctx);
            f.Set<void*>(L"DecalMaterial", s_decal);
            f.Set<FVector>(L"DecalSize", FVector{2.f, 5.f, 5.f});
            f.Set<FVector>(L"Location", hit.point);
            f.Set<ue_wrap::FRotator>(L"Rotation", ue_wrap::FRotator{pitch, yaw, 0.f});
            f.Set<float>(L"LifeSpan", 30.f);
            if (ue_wrap::Call(gs, f)) ++g_holes;
        }
    }
    // The material's impact sound, as the game's own physSound names it.
    static void* s_lib = nullptr;
    static void* s_physSound = nullptr;
    if (!s_lib || !s_physSound) {
        s_lib = R::FindClassDefaultObject(L"lib_C");
        if (void* cls = R::FindClass(L"lib_C")) s_physSound = R::FindFunction(cls, L"physSound");
    }
    if (!s_lib || !s_physSound || !hit.physMaterial || !R::IsLive(hit.physMaterial)) return;
    ue_wrap::ParamFrame f(s_physSound);
    f.Set<void*>(L"PhysMat", hit.physMaterial);
    f.Set<void*>(L"__WorldContext", ctx);
    if (!ue_wrap::Call(s_lib, f) || !f.Get<bool>(L"return")) return;
    struct Head { void* step; void* impact; void* soft; void* damaged; };
    void* const impact = f.Get<Head>(L"Data").impact;
    if (impact && R::IsLive(impact)) E::PlaySoundAtLocation(ctx, impact, hit.point, nullptr, 1.f, 1.f);
    // The material's impact particles (the struct's particles_damage), at the hit, as the shot spawns them.
    static int32_t s_partOff = -2;
    if (s_partOff == -2) {
        void* const st = R::FindObject(L"struct_physSound");
        s_partOff = st ? ue_wrap::reflection::FindPropertyOffsetByPrefix(st, L"particles_damage_") : -1;
        if (s_partOff < 0) UE_LOGW("gun_sync: struct_physSound's particles_damage not found -- impacts play no particles");
    }
    const int32_t dataOff = f.ParamOffset(L"Data");
    void* const part = s_partOff >= 0 && dataOff >= 0 ? *reinterpret_cast<void* const*>(static_cast<const uint8_t*>(f.data()) + dataOff + s_partOff) : nullptr;
    if (!part || !R::IsLive(part) || !gs) return;
    ue_wrap::ParamFrame e(R::FindFunction(R::ClassOf(gs), L"SpawnEmitterAtLocation"));
    if (!e.valid()) return;
    const float yaw = std::atan2(hit.normal.Y, hit.normal.X) * 57.2957795f;
    const float pitch = std::asin(std::fmax(-1.f, std::fmin(1.f, hit.normal.Z))) * 57.2957795f;
    e.Set<void*>(L"WorldContextObject", ctx);
    e.Set<void*>(L"EmitterTemplate", part);
    e.Set<FVector>(L"Location", hit.point);
    e.Set<ue_wrap::FRotator>(L"Rotation", ue_wrap::FRotator{pitch, yaw, 0.f});
    e.Set<FVector>(L"Scale", FVector{1.f, 1.f, 1.f});
    e.Set<bool>(L"bAutoDestroy", true);
    if (ue_wrap::Call(gs, e)) ++g_particles;
}

// The shot as this peer shows it: the sound and flash on its copy of the gun, and each pellet's landing.
void Show(uint8_t slot, const N::GunShotPayload& p) {
    void* const gun = coop::hand_item::MirrorActorForSlot(slot);
    if (!IsGun(gun)) return;
    FireLook(gun);
    const float yaw = p.yaw / 57.2957795f, pitch = p.pitch / 57.2957795f;
    const FVector fwd{std::cos(pitch) * std::cos(yaw), std::cos(pitch) * std::sin(yaw), std::sin(pitch)};
    const FVector eye{p.x, p.y, p.z};
    std::uniform_real_distribution<float> u(-1.f, 1.f);
    const float spread = std::fmin(std::fabs(p.spread), 45.f) / 57.2957795f;
    for (int i = 0; i < p.pellets && i < kMaxPellets; ++i) {
        FVector d{fwd.X + u(g_rng) * spread, fwd.Y + u(g_rng) * spread, fwd.Z + u(g_rng) * spread};
        const float len = std::sqrt(d.X * d.X + d.Y * d.Y + d.Z * d.Z);
        if (!(len > 0.f)) continue;
        const FVector end{eye.X + d.X / len * kRangeCm, eye.Y + d.Y / len * kRangeCm, eye.Z + d.Z / len * kRangeCm};
        ue_wrap::trace::Hit hit;
        if (ue_wrap::trace::LineHitStatDyn(gun, eye, end, &hit) && hit.blocked) Impact(gun, hit);
    }
    if (++g_shown <= 6) UE_LOGI("gun_sync: slot %u's shot (%u pellet(s)) shown here", slot, p.pellets);
}

// The shooter's own hitscan shot goes out.
void OnShotPost(const sg::Call& c) {
    if (c.tag != kTagShot || !(IsHost() || IsClient()) || !g_session->connected()) return;
    if (!IsGun(c.object) || c.object != coop::hand_item::LocalHandActor()) return;
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(c.object), L"getView"));
    if (!f.valid() || !ue_wrap::Call(c.object, f)) return;
    const FVector eye = f.Get<FVector>(L"outLocation");
    const ue_wrap::FRotator rot = f.Get<ue_wrap::FRotator>(L"outRotation");
    const int32_t* const pellets = Field<int32_t>(c.object, L"bulletAmount");
    const float* const spread = Field<float>(c.object, L"bulletSpread");
    N::GunShotPayload p{};
    p.slot = static_cast<uint8_t>(coop::players::Registry::Get().LocalPeerId());
    p.pellets = static_cast<uint8_t>(pellets ? (*pellets < 1 ? 1 : *pellets > kMaxPellets ? kMaxPellets : *pellets) : 1);
    p.x = eye.X;
    p.y = eye.Y;
    p.z = eye.Z;
    p.pitch = rot.Pitch;
    p.yaw = rot.Yaw;
    p.spread = spread ? *spread : 0.f;
    if (g_session->SendReliable(N::ReliableKind::GunShot, &p, sizeof(p)) && ++g_sent <= 4)
        UE_LOGI("gun_sync: %s its shot sent (%u pellet(s))", IsHost() ? "HOST" : "CLIENT", p.pellets);
}

// This peer's own crossbow fires: the bolt it begins inside is the shooter's, and goes out.
sg::Verdict OnBoltFirePre(const sg::Call& c) {
    if (c.tag == kTagBoltFire && c.object == coop::hand_item::LocalHandActor()) ++g_inBoltFire;
    return sg::Verdict::Run;
}
void OnBoltFirePost(const sg::Call& c) {
    if (c.tag == kTagBoltFire && c.object == coop::hand_item::LocalHandActor() && g_inBoltFire > 0) --g_inBoltFire;
}
sg::Verdict OnBoltBeginPre(const sg::Call& c) {
    if (c.tag != kTagBoltBegin || g_flyingCopy || g_inBoltFire <= 0 || !c.object) return sg::Verdict::Run;
    if (!(IsHost() || IsClient()) || !g_session->connected()) return sg::Verdict::Run;
    const FVector* const vel = Field<FVector>(c.object, L"velocity");
    FVector at{};
    if (!vel || !E::TryGetActorLocation(c.object, at)) return sg::Verdict::Run;
    N::BoltShotPayload p{};
    p.slot = static_cast<uint8_t>(coop::players::Registry::Get().LocalPeerId());
    p.zeus = R::NameEquals(R::NameOf(R::ClassOf(c.object)), L"crossbowBolt_zeus_C") ? 1 : 0;
    p.loc[0] = at.X;
    p.loc[1] = at.Y;
    p.loc[2] = at.Z;
    p.vel[0] = vel->X;
    p.vel[1] = vel->Y;
    p.vel[2] = vel->Z;
    if (g_session->SendReliable(N::ReliableKind::BoltShot, &p, sizeof(p)) && ++g_bolts <= 4)
        UE_LOGI("gun_sync: %s its crossbow bolt sent", IsHost() ? "HOST" : "CLIENT");
    return sg::Verdict::Run;
}

// A copy of `slot`'s bolt, flown here: owned by this peer's copy of that player's crossbow, its view camera off.
void FlyBolt(uint8_t slot, const N::BoltShotPayload& p) {
    void* const gun = coop::hand_item::MirrorActorForSlot(slot);
    if (!IsGun(gun)) return;
    void* const cls = R::FindClass(p.zeus ? L"crossbowBolt_zeus_C" : L"crossbowBolt_C");
    if (!cls) return;
    const FVector at{p.loc[0], p.loc[1], p.loc[2]};
    const float speed = std::sqrt(p.vel[0] * p.vel[0] + p.vel[1] * p.vel[1] + p.vel[2] * p.vel[2]);
    const ue_wrap::FRotator rot{speed > 0.f ? std::asin(p.vel[2] / speed) * 57.2957795f : 0.f,
                                std::atan2(p.vel[1], p.vel[0]) * 57.2957795f, 0.f};
    void* const bolt = E::BeginDeferredSpawn(cls, at, rot);
    if (!bolt) return;
    if (FVector* const v = Field<FVector>(bolt, L"velocity")) *v = FVector{p.vel[0], p.vel[1], p.vel[2]};
    if (bool* const cam = Field<bool>(bolt, L"viewcam")) *cam = false;
    ue_wrap::ParamFrame o(R::FindDispatchFunctionCached(R::ClassOf(bolt), L"SetOwner"));
    if (o.valid() && o.Set<void*>(L"NewOwner", gun)) ue_wrap::Call(bolt, o);
    g_flyingCopy = true;
    const bool ok = E::FinishDeferredSpawn(bolt, at, rot);
    g_flyingCopy = false;
    if (ok && ++g_boltCopies <= 6) UE_LOGI("gun_sync: slot %u's crossbow bolt flown here", slot);
}

}  // namespace

void Install(N::Session* session) {
    g_session = session;
    if (g_watched) return;
    g_watched = true;
    if (!sg::WatchName(kRowShot, kTagShot, nullptr, &OnShotPost) ||
        !sg::WatchName(kRowBoltFire, kTagBoltFire, &OnBoltFirePre, &OnBoltFirePost) ||
        !sg::WatchName(kRowBoltBegin, kTagBoltBegin, &OnBoltBeginPre, nullptr))
        UE_LOGE("gun_sync: a watch on the fun gun's shot or the crossbow's bolt was refused");
}

void Tick() {
    if (!g_watched || g_settled) return;
    sg::ResolvePendingNames();
    if (!sg::NameWatchSettled(kRowShot, kTagShot) || !sg::NameWatchSettled(kRowBoltFire, kTagBoltFire) ||
        !sg::NameWatchSettled(kRowBoltBegin, kTagBoltBegin))
        return;
    g_settled = true;
    if (sg::NameWatchLive(kRowShot, kTagShot) && sg::NameWatchLive(kRowBoltFire, kTagBoltFire) &&
        sg::NameWatchLive(kRowBoltBegin, kTagBoltBegin))
        UE_LOGI("gun_sync: the watches on the fun gun's shot and the crossbow's bolt are live");
    else
        UE_LOGE("gun_sync: a gun watch is not live -- a shot or bolt stays the shooter's to see and hear");
}

void OnShot(int senderSlot, const N::GunShotPayload& in) {
    N::GunShotPayload p = in;
    if (IsHost()) {
        if (senderSlot <= 0 || senderSlot >= static_cast<int>(N::kMaxPeers)) return;
        const uint64_t now = ::GetTickCount64();
        if (g_lastAt[senderSlot] && now < g_lastAt[senderSlot] + kMinGapMs) {
            ++g_dropped;
            return;
        }
        g_lastAt[senderSlot] = now;
        p.slot = static_cast<uint8_t>(senderSlot);
        Show(p.slot, p);
        g_session->SendReliable(N::ReliableKind::GunShot, &p, sizeof(p), senderSlot);
        return;
    }
    if (!IsClient() || senderSlot != 0 || p.slot >= N::kMaxPeers) return;
    if (p.slot == static_cast<uint8_t>(coop::players::Registry::Get().LocalPeerId())) return;
    Show(p.slot, p);
}

void OnBolt(int senderSlot, const N::BoltShotPayload& in) {
    N::BoltShotPayload p = in;
    if (IsHost()) {
        if (senderSlot <= 0 || senderSlot >= static_cast<int>(N::kMaxPeers)) return;
        if (!coop::hand_item::HeldClassIsA(static_cast<uint8_t>(senderSlot), L"prop_funGun_crossbow_C")) return;
        p.slot = static_cast<uint8_t>(senderSlot);
        FlyBolt(p.slot, p);
        g_session->SendReliable(N::ReliableKind::BoltShot, &p, sizeof(p), senderSlot);
        return;
    }
    if (!IsClient() || senderSlot != 0 || p.slot >= N::kMaxPeers) return;
    if (p.slot == static_cast<uint8_t>(coop::players::Registry::Get().LocalPeerId())) return;
    FlyBolt(p.slot, p);
}

bool IsCopyDamager(void* damager) { return IsGun(damager); }

void OnDisconnect() {
    if (g_sent || g_shown || g_dropped)
        UE_LOGI("gun_sync: session end -- shots sent %u, shown %u, bullet holes %u, a client's past the pace %u", g_sent,
                g_shown, g_holes, g_dropped);
    g_sent = g_shown = g_holes = g_dropped = g_particles = g_bolts = g_boltCopies = 0;
    g_inBoltFire = 0;
    for (uint64_t& t : g_lastAt) t = 0;
}

}  // namespace coop::gun_sync
