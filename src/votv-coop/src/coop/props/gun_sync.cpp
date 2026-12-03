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
#include "coop/player/remote_player.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/engine_attach.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/trace.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/facts/function_row.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iterator>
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
// The kavotia and Igetis guns' own fire bodies: each fires a shot actor, which a client asks of the host.
UE_FACT_FN(kRowKavotiaFire, "gun_sync", L"prop_funGun_kavotia_C", L"fireBulletPrimary", Declared);
UE_FACT_FN(kRowIgetisFire, "gun_sync", L"prop_funGun_igetis_C", L"fireBulletPrimary", Declared);
// The doohickey gun's fire: a laser actor that shoots its beam and damage in its own begin play, so a client's is refused
// before it is made and asked of the host from the player's eyes.
UE_FACT_FN(kRowDoohickeyFire, "gun_sync", L"prop_funGun_doohickey_C", L"fireBulletPrimary", Declared);
// The sonic gun's blast: it pushes and damages the physics props around its holder's camera. A client's ran on copies the
// host's pose overwrote, so its eye and aim go to the host, which runs the same push and damage on its own.
UE_FACT_FN(kRowSonicBlast, "gun_sync", L"prop_sonicGun_C", L"playerHandUse_LMB", Declared);
// The star spawner's use: it sticks ceiling stars (ceilingstars_C, a save actor, not a prop) where its holder looks. A
// client's are its alone, so they go as a shot does: removed when the use returns and asked of the host.
UE_FACT_FN(kRowStarsUse, "gun_sync", L"prop_ceilingstarsspawn_C", L"playerHandUse_LMB", Declared);
constexpr int kTagShotGunFire = 0x47554E37, kTagDoohickeyFire = 0x47554E38, kTagSonic = 0x47554E39;   // 'GUN7'..'GUN9'
constexpr float kRangeCm = 10000.f;
constexpr int kMaxPellets = 16;
constexpr uint64_t kMinGapMs = 25;   // a client's shots past forty a second are not passed on

N::Session* g_session = nullptr;
bool g_watched = false, g_settled = false;
uint64_t g_lastAt[N::kMaxPeers] = {};
uint32_t g_sent = 0, g_shown = 0, g_holes = 0, g_dropped = 0, g_particles = 0;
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

// A kavotia's or Igetis gun's fire body running on this machine for its own player, the shot classes it fires and the
// shots there before it.
int g_inShotGunFire = 0;
constexpr const wchar_t* kShotClasses[] = {L"kavotiaShot_C", L"tentacleBallShot_C", L"doohickeyLazer_C", L"prop_sonicGun_C",
                                           L"ceilingstars_C"};
constexpr uint8_t kShotDoohickey = 2, kShotSonic = 3;   // the sonic gun's row is a blast, not a class the host spawns
uint64_t g_shotAskAt[N::kMaxPeers] = {};
uint32_t g_shotsAsked = 0, g_shotsFired = 0;
std::vector<void*> g_shotsBefore;
void ListShots(std::vector<void*>& out) {
    out.clear();
    for (const wchar_t* cls : kShotClasses)
        for (void* o : cls == kShotClasses[kShotSonic] ? std::vector<void*>{} : R::FindObjectsByClass(cls))
            if (o && R::IsLive(o) && !R::NameStartsWith(R::NameOf(o), L"Default__")) out.push_back(o);
}
// CLIENT: its own doohickey's fire is refused and its laser asked of the host, from where its player's eyes look.
sg::Verdict OnDoohickeyFirePre(const sg::Call& c) {
    if (c.tag != kTagDoohickeyFire || !IsClient() || !g_session->connected() || c.object != coop::hand_item::LocalHandActor())
        return sg::Verdict::Run;
    void* const me = coop::players::Registry::Get().Local();
    // The gun's own start: its character's eyes viewpoint.
    static void* s_eyesFn = nullptr;
    if (!s_eyesFn)
        if (void* const cls = R::FindClass(L"Actor")) s_eyesFn = R::FindFunction(cls, L"GetActorEyesViewPoint");
    ue_wrap::ParamFrame f(s_eyesFn);
    if (!me || !f.valid() || !ue_wrap::Call(me, f)) return sg::Verdict::Run;
    const ue_wrap::FVector eye = f.Get<ue_wrap::FVector>(L"OutLocation");
    const ue_wrap::FRotator aim = f.Get<ue_wrap::FRotator>(L"OutRotation");
    N::GunShotAskPayload p{};
    p.shot = kShotDoohickey;
    p.locX = eye.X;
    p.locY = eye.Y;
    p.locZ = eye.Z;
    p.pitch = aim.Pitch;
    p.yaw = aim.Yaw;
    p.roll = 0.f;
    if (g_session->SendReliable(N::ReliableKind::GunShotAsk, &p, sizeof(p)) && ++g_shotsAsked <= 6)
        UE_LOGI("gun_sync: CLIENT its doohickey's laser at (%.0f, %.0f, %.0f) -- asked of the host", p.locX, p.locY, p.locZ);
    return sg::Verdict::Cancel;
}

// CLIENT: its own sonic blast ran here (its own knockback, sound and wave); its eye and aim go to the host.
void OnSonicPost(const sg::Call& c) {
    if (c.tag != kTagSonic || !IsClient() || !g_session->connected() || c.object != coop::hand_item::LocalHandActor()) return;
    void* const me = coop::players::Registry::Get().Local();
    static void* s_eyesFn = nullptr;
    if (!s_eyesFn)
        if (void* const cls = R::FindClass(L"Actor")) s_eyesFn = R::FindFunction(cls, L"GetActorEyesViewPoint");
    ue_wrap::ParamFrame f(s_eyesFn);
    if (!me || !f.valid() || !ue_wrap::Call(me, f)) return;
    const ue_wrap::FVector eye = f.Get<ue_wrap::FVector>(L"OutLocation");
    const ue_wrap::FRotator aim = f.Get<ue_wrap::FRotator>(L"OutRotation");
    N::GunShotAskPayload p{};
    p.shot = kShotSonic;
    p.locX = eye.X;
    p.locY = eye.Y;
    p.locZ = eye.Z;
    p.pitch = aim.Pitch;
    p.yaw = aim.Yaw;
    if (g_session->SendReliable(N::ReliableKind::GunShotAsk, &p, sizeof(p)) && ++g_shotsAsked <= 6)
        UE_LOGI("gun_sync: CLIENT its sonic blast at (%.0f, %.0f, %.0f) -- asked of the host", p.locX, p.locY, p.locZ);
}

// HOST: the sonic gun's push and damage, as its own blast does them, on the physics props within its radius of `eye`. Each
// takes the aim times 7500 and the gun's force, scaled by how squarely it lies ahead and by (1 - distance / 10 m) cubed,
// over (mass / 100 + 1); an object takes that falloff of the gun's damage. Level geometry between the eye and the prop
// shields it, as the blast's own trace does (to the prop's place, where the blast traces to its nearest point).
int SonicBlast(const ue_wrap::FVector& eye, const ue_wrap::FRotator& aim) {
    void* const cdo = R::FindClassDefaultObject(L"prop_sonicGun_C");
    const auto fieldOr = [cdo](const wchar_t* n, float d) {
        const int32_t off = cdo ? R::FindPropertyOffset(R::ClassOf(cdo), n) : -1;
        return off >= 0 ? *reinterpret_cast<const float*>(static_cast<const char*>(cdo) + off) : d;
    };
    const float radius = std::fmin(fieldOr(L"radius", 500.f), 2000.f), force = fieldOr(L"forceMultiply", 1.f),
                damage = fieldOr(L"damage", 0.f);
    constexpr float kDeg = 0.017453292f;
    const ue_wrap::FVector fwd{std::cos(aim.Pitch * kDeg) * std::cos(aim.Yaw * kDeg), std::cos(aim.Pitch * kDeg) * std::sin(aim.Yaw * kDeg),
                               std::sin(aim.Pitch * kDeg)};
    // Every prop, its subclasses included: each listed class whose chain reaches prop_C, then its instances.
    std::vector<void*> props;
    if (void* const base = R::FindClass(L"prop_C")) {
        struct Walk { void* base; std::vector<void*> classes; } w{base, {}};
        ue_wrap::object_index::ForEachClass(
            [](void* ctx, void* cls, void*) {
                auto* w = static_cast<Walk*>(ctx);
                if (R::IsDescendantOfAny(cls, &w->base, 1, 16)) w->classes.push_back(cls);
            },
            &w);
        for (void* cls : w.classes)
            ue_wrap::object_index::ForEachInstance(
                cls, [](void* ctx, void* o, int32_t) { static_cast<std::vector<void*>*>(ctx)->push_back(o); }, &props);
    }
    static void* s_massFn = nullptr;
    if (!s_massFn)
        if (void* const pc = R::FindClass(L"PrimitiveComponent")) s_massFn = R::FindFunction(pc, L"GetMass");
    int pushed = 0;
    for (void* o : props) {
        ue_wrap::FVector at{};
        if (!o || !R::IsLive(o) || R::NameStartsWith(R::NameOf(o), L"Default__") || !E::TryGetActorLocation(o, at)) continue;
        const ue_wrap::FVector d{at.X - eye.X, at.Y - eye.Y, at.Z - eye.Z};
        const float dist = std::sqrt(d.X * d.X + d.Y * d.Y + d.Z * d.Z);
        if (dist > radius || dist < 1.f || !E::IsActorRootSimulatingPhysics(o)) continue;
        // The blast's own sight test: level geometry between the eye and the prop shields it.
        static constexpr uint8_t kStatic[] = {0};
        ue_wrap::trace::Hit wall{};
        // A prop's origin may sit at its base on the floor: the test aims 20 cm above it and stops 10 cm short.
        const ue_wrap::FVector up{at.X, at.Y, at.Z + 20.f};
        const ue_wrap::FVector to{up.X - (up.X - eye.X) * 10.f / dist, up.Y - (up.Y - eye.Y) * 10.f / dist, up.Z - (up.Z - eye.Z) * 10.f / dist};
        if (!ue_wrap::trace::LineHitForObjects(o, eye, to, kStatic, 1, nullptr, 0, &wall) || wall.blocked) continue;
        const float fall = std::pow(1.f - std::fmin(dist, 1000.f) / 1000.f, 3.f);
        const float ahead = std::fmax(0.f, (d.X * fwd.X + d.Y * fwd.Y + d.Z * fwd.Z) / dist);
        ue_wrap::ParamFrame mf(s_massFn);
        void* const root = E::RootComponentOf(o);
        const float mass = root && mf.valid() && ue_wrap::Call(root, mf) ? mf.Get<float>(L"ReturnValue") : 100.f;
        const float k = 7500.f * ahead * fall / (mass / 100.f + 1.f) * force;
        ue_wrap::FVector lin{}, ang{};
        if (k > 0.f && E::GetActorRootPhysicsVelocity(o, lin, ang)) {
            E::SetActorRootPhysicsVelocity(o, ue_wrap::FVector{lin.X + fwd.X * k, lin.Y + fwd.Y * k, lin.Z + fwd.Z * k}, ang);
            ++pushed;
        }
        if (damage > 0.f && fall > 0.f) {
            ue_wrap::ParamFrame df(R::FindDispatchFunctionCached(R::ClassOf(o), L"addDamage"));
            if (df.valid() && df.Set<float>(L"damage", damage * fall)) ue_wrap::Call(o, df);
        }
    }
    return pushed;
}

sg::Verdict OnShotGunFirePre(const sg::Call& c) {
    if (c.tag == kTagShotGunFire && IsClient() && c.object == coop::hand_item::LocalHandActor()) {
        ++g_inShotGunFire;
        ListShots(g_shotsBefore);
    }
    return sg::Verdict::Run;
}
// CLIENT: the shot its own fire made is removed here and asked of the host, which fires it for every peer.
void OnShotGunFirePost(const sg::Call& c) {
    if (c.tag != kTagShotGunFire || g_inShotGunFire <= 0) return;
    --g_inShotGunFire;
    if (!IsClient() || !g_session->connected()) return;
    std::vector<void*> now;
    ListShots(now);
    for (void* a : now) {
        if (std::find(g_shotsBefore.begin(), g_shotsBefore.end(), a) != g_shotsBefore.end()) continue;
        int shot = -1;
        for (int i = 0; i < static_cast<int>(std::size(kShotClasses)); ++i)
            if (R::NameEquals(R::NameOf(R::ClassOf(a)), kShotClasses[i])) shot = i;
        ue_wrap::FVector at{};
        ue_wrap::FRotator rot{};
        if (shot < 0 || !E::TryGetActorLocation(a, at) || !E::TryGetActorRotation(a, rot)) continue;
        N::GunShotAskPayload p{};
        p.shot = static_cast<uint8_t>(shot);
        p.locX = at.X;
        p.locY = at.Y;
        p.locZ = at.Z;
        p.pitch = rot.Pitch;
        p.yaw = rot.Yaw;
        p.roll = rot.Roll;
        E::DestroyActor(a);
        if (g_session->SendReliable(N::ReliableKind::GunShotAsk, &p, sizeof(p)) && ++g_shotsAsked <= 6)
            UE_LOGI("gun_sync: CLIENT its %ls at (%.0f, %.0f, %.0f) -- asked of the host", kShotClasses[shot], p.locX, p.locY, p.locZ);
    }
    g_shotsBefore.clear();
}

}  // namespace

void OnGunShotAsk(int senderSlot, const N::GunShotAskPayload& p) {
    if (!IsHost() || senderSlot < 1 || senderSlot >= static_cast<int>(N::kMaxPeers) || p.shot >= std::size(kShotClasses)) return;
    const float v[] = {p.locX, p.locY, p.locZ, p.pitch, p.yaw, p.roll};
    for (float x : v)
        if (!std::isfinite(x) || std::fabs(x) > N::kMaxCoord) return;
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(static_cast<uint8_t>(senderSlot));
    ue_wrap::FVector body{};
    const bool atBody = rp && rp->valid() && E::TryGetActorLocation(rp->GetActor(), body) &&
                      (p.locX - body.X) * (p.locX - body.X) + (p.locY - body.Y) * (p.locY - body.Y) +
                              (p.locZ - body.Z) * (p.locZ - body.Z) <= 600.f * 600.f;
    const uint64_t now = ::GetTickCount64();
    if (!atBody || (g_shotAskAt[senderSlot] && now < g_shotAskAt[senderSlot] + 200)) {
        UE_LOGI("gun_sync: HOST refused slot %d's %ls (%s)", senderSlot, kShotClasses[p.shot], atBody ? "too soon" : "not at its body");
        return;
    }
    g_shotAskAt[senderSlot] = now;
    if (p.shot == kShotSonic) {
        const int pushed = SonicBlast(ue_wrap::FVector{p.locX, p.locY, p.locZ}, ue_wrap::FRotator{p.pitch, p.yaw, 0.f});
        if (++g_shotsFired <= 6) UE_LOGI("gun_sync: HOST ran slot %d's sonic blast (%d props pushed)", senderSlot, pushed);
        return;
    }
    void* const cls = R::FindClass(kShotClasses[p.shot]);
    const ue_wrap::FVector at{p.locX, p.locY, p.locZ};
    const ue_wrap::FRotator rot{p.pitch, p.yaw, p.roll};
    void* const a = cls ? E::BeginDeferredSpawn(cls, at, rot) : nullptr;
    const bool ok = a && E::FinishDeferredSpawn(a, at, rot);
    if (ok && ++g_shotsFired <= 6) UE_LOGI("gun_sync: HOST fired slot %d's %ls", senderSlot, kShotClasses[p.shot]);
}

void Install(N::Session* session) {
    g_session = session;
    if (g_watched) return;
    g_watched = true;
    if (!sg::WatchName(kRowShot, kTagShot, nullptr, &OnShotPost) ||
        !sg::WatchName(kRowKavotiaFire, kTagShotGunFire, &OnShotGunFirePre, &OnShotGunFirePost) ||
        !sg::WatchName(kRowIgetisFire, kTagShotGunFire, &OnShotGunFirePre, &OnShotGunFirePost) ||
        !sg::WatchName(kRowDoohickeyFire, kTagDoohickeyFire, &OnDoohickeyFirePre, nullptr) ||
        !sg::WatchName(kRowSonicBlast, kTagSonic, nullptr, &OnSonicPost) ||
        !sg::WatchName(kRowStarsUse, kTagShotGunFire, &OnShotGunFirePre, &OnShotGunFirePost))
        UE_LOGE("gun_sync: a watch on the fun gun's shot or a shot gun's fire was refused");
}

void Tick() {
    if (!g_watched || g_settled) return;
    sg::ResolvePendingNames();
    if (!sg::NameWatchSettled(kRowShot, kTagShot)) return;
    g_settled = true;
    if (sg::NameWatchLive(kRowShot, kTagShot)) UE_LOGI("gun_sync: the watch on the fun gun's shot is live");
    else UE_LOGE("gun_sync: the fun gun's shot watch is not live -- a shot stays the shooter's to see and hear");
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

void OnDisconnect() {
    if (g_sent || g_shown || g_dropped)
        UE_LOGI("gun_sync: session end -- shots sent %u, shown %u, bullet holes %u, a client's past the pace %u", g_sent,
                g_shown, g_holes, g_dropped);
    g_sent = g_shown = g_holes = g_dropped = g_particles = 0;
    for (uint64_t& t : g_lastAt) t = 0;
}

}  // namespace coop::gun_sync
