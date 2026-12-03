// coop/dev/content_measure_boards.cpp -- the measure drill's boards: where they stand, when they are ready, how the camera
// is turned to one.
//
// Seams: ue_wrap/engine (SpawnActor, SetActorRotation, TryGetComponentLocation and the camera and control-rotation
// calls), coop/dev/director's LookAt, ue_wrap/actors/whiteboard (the surface and its render target).

#include "content_measure_detail.h"

#include "ue_wrap/actors/whiteboard.h"

#include "coop/dev/director/director.h"
#include "coop/player/players_registry.h"

#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"

#include <cmath>

namespace coop::dev::content_measure::detail {
namespace {

namespace E = ue_wrap::engine;
namespace R = ue_wrap::reflection;

constexpr float kRingCm = 150.f;    // a board's centre this far from the camera: the sheet's distance
constexpr float kDegToRad = 3.14159265358979f / 180.f;

bool g_ring = false;
ue_wrap::FVector g_centre{};
float g_yaw0 = 0.f;

bool FixRing() {
    if (g_ring) return true;
    const ue_wrap::FRotator r = E::GetCameraRotation();
    g_centre = E::GetCameraLocation();
    g_yaw0 = r.Yaw;
    g_ring = true;
    Note("the ring: camera at (%.0f %.0f %.0f), heading %.1f", g_centre.X, g_centre.Y, g_centre.Z, g_yaw0);
    return true;
}

// The plane's world up vector (its normal), UE's rotation-matrix Z axis for a rotator.
ue_wrap::FVector UpOf(const ue_wrap::FRotator& r) {
    const float sp = std::sin(r.Pitch * kDegToRad), cp = std::cos(r.Pitch * kDegToRad);
    const float sy = std::sin(r.Yaw * kDegToRad), cy = std::cos(r.Yaw * kDegToRad);
    const float sr = std::sin(r.Roll * kDegToRad), cr = std::cos(r.Roll * kDegToRad);
    return {-(cr * sp * cy + sr * sy), cy * sr - cr * sp * sy, cr * cp};
}

}  // namespace

bool SpawnBoard(Board& b, int slot) {
    FixRing();
    void* const cls = R::FindClass(L"prop_whiteboard_C");
    if (!cls) return false;
    const float yaw = g_yaw0 + 90.f * static_cast<float>(slot);
    const ue_wrap::FVector at{g_centre.X + std::cos(yaw * kDegToRad) * kRingCm, g_centre.Y + std::sin(yaw * kDegToRad) * kRingCm,
                              g_centre.Z - 50.f};
    void* const prop = E::SpawnActor(cls, at);
    if (!prop) return false;
    E::SetActorRotation(prop, ue_wrap::FRotator{0.f, yaw + 180.f, 0.f});
    b.prop.Set(prop);
    b.surface.Reset();
    b.slot = slot;
    return true;
}

bool SpawnPen(ue_wrap::CachedObjRef& pen) {
    FixRing();
    void* const cls = R::FindClass(L"prop_wbPen_R_C");
    if (!cls) return false;
    const float yaw = (g_yaw0 + 45.f) * kDegToRad;
    pen.Set(E::SpawnActor(cls, ue_wrap::FVector{g_centre.X + std::cos(yaw) * 110.f, g_centre.Y + std::sin(yaw) * 110.f,
                                                g_centre.Z - 100.f}));
    return pen.Get() != nullptr;
}

void* Surface(Board& b) { return b.surface.Get(); }

bool Ready(Board& b) {
    if (b.surface.Get()) return true;
    void* const surface = WB::SurfaceOf(b.prop.Get());
    if (!surface || !WB::RtOf(surface)) return false;
    b.surface.Set(surface);
    return true;
}

bool Face(Board& b, bool flip) {
    void* const prop = b.prop.Get();
    void* const plane = WB::PlaneOf(Surface(b));
    ue_wrap::FVector at{};
    ue_wrap::FRotator world{}, own{};
    if (!prop || !plane || !E::TryGetComponentLocation(plane, at) || !E::TryGetComponentWorldRotation(plane, world) ||
        !E::TryGetActorRotation(prop, own))
        return false;
    const ue_wrap::FVector n = UpOf(world);
    const ue_wrap::FVector cam = E::GetCameraLocation();
    const bool facing = n.X * (cam.X - at.X) + n.Y * (cam.Y - at.Y) > 0.f;
    if (facing && !flip) return true;
    own.Yaw += 180.f;
    return E::SetActorRotation(prop, own);
}

bool LookAtBoard(Board& b, float yawOffset, float pitchOffset) {
    void* const plane = WB::PlaneOf(Surface(b));
    void* const player = coop::players::Registry::Get().Local();
    void* const ctrl = player ? E::GetController(player) : nullptr;
    ue_wrap::FVector at{};
    if (!plane || !ctrl || !E::TryGetComponentLocation(plane, at)) return false;
    ue_wrap::FRotator r = coop::director::LookAt(E::GetCameraLocation(), at);
    r.Yaw += yawOffset;
    r.Pitch += pitchOffset;
    E::SetControlRotation(ctrl, r);
    return true;
}

void Destroy(Board& b) {
    if (b.prop.Alive()) E::DestroyActor(b.prop.Get());
    b.prop.Reset();
    b.surface.Reset();
}

}  // namespace coop::dev::content_measure::detail
