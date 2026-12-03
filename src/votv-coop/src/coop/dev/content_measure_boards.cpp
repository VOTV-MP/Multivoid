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
    // A spawned prop simulates and falls; a board must stand where it is put for the camera to keep its plane.
    E::SetActorSimulatePhysics(prop, false);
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
    void* const prop = E::SpawnActor(cls, ue_wrap::FVector{g_centre.X + std::cos(yaw) * 110.f, g_centre.Y + std::sin(yaw) * 110.f,
                                                  g_centre.Z - 100.f});
    if (prop) E::SetActorSimulatePhysics(prop, false);
    pen.Set(prop);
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
    // The plane component's own normal (its local Z, the axis transformPoint measures along), turned about the vertical
    // until its horizontal part points at the camera. The actor's origin is not the plane's: the plane is read, not assumed.
    const ue_wrap::FVector n = UpOf(world);
    const ue_wrap::FVector cam = E::GetCameraLocation();
    const float flat = std::sqrt(n.X * n.X + n.Y * n.Y);
    Note("slot %d: plane at (%.0f %.0f %.0f) normal (%.2f %.2f %.2f) %.0f uu from the camera; actor yaw %.1f%s", b.slot, at.X,
         at.Y, at.Z, n.X, n.Y, n.Z,
         std::sqrt((cam.X - at.X) * (cam.X - at.X) + (cam.Y - at.Y) * (cam.Y - at.Y) + (cam.Z - at.Z) * (cam.Z - at.Z)), own.Yaw,
         flip ? " (the far side to the camera)" : "");
    if (flat < 0.3f) return false;   // a plane lying flat has no side to turn to the camera
    float delta = (std::atan2(cam.Y - at.Y, cam.X - at.X) - std::atan2(n.Y, n.X)) / kDegToRad + (flip ? 180.f : 0.f);
    while (delta > 180.f) delta -= 360.f;
    while (delta < -180.f) delta += 360.f;
    own.Yaw += delta;
    return E::SetActorRotation(prop, own);
}

int Sight(Board& b, const char* when, int k, Sights& s) {
    WB::TraceView v;
    if (!WB::Trace(Surface(b), v)) return -1;
    ue_wrap::FVector cam{};
    ue_wrap::FRotator view{};
    const bool haveCam = E::TryGetCameraActorPose(cam, view);
    const float cp = std::cos(view.Pitch * kDegToRad);
    const ue_wrap::FVector fwd{cp * std::cos(view.Yaw * kDegToRad), cp * std::sin(view.Yaw * kDegToRad),
                               std::sin(view.Pitch * kDegToRad)};
    WB::StrokeState st{};
    const bool haveSt = WB::ReadState(Surface(b), st);
    bool canvas = false, active = false;
    const bool haveFlags = WB::ReadFlags(Surface(b), canvas, active);
    const bool moved = haveSt && s.havePrev && (st.pointLoc[0] != s.prevPoint[0] || st.pointLoc[1] != s.prevPoint[1]);
    if (haveSt) {
        s.prevPoint[0] = st.pointLoc[0];
        s.prevPoint[1] = st.pointLoc[1];
        s.havePrev = true;
    }
    ++s.ticks;
    if (v.hit) ++s.met;
    if (moved) ++s.moved;
    Note("slot %d %s %d: camera mgr %s(%.0f %.0f %.0f) fwd (%.2f %.2f %.2f); ray %s%s(%.0f %.0f %.0f) px (%.0f %.0f); "
         "active=%d canvas=%d pointLoc (%.1f %.1f) lastPos (%.1f %.1f) tick reached pointLoc=%s",
         b.slot, when, k, haveCam ? "" : "UNREAD ", cam.X, cam.Y, cam.Z, fwd.X, fwd.Y, fwd.Z, v.hit ? "MET " : "missed ",
         v.hit ? "at " : "zero ", v.at[0], v.at[1], v.at[2], v.board[0], v.board[1], haveFlags ? active : -1, haveFlags ? canvas : -1,
         st.pointLoc[0], st.pointLoc[1], st.lastPos[0], st.lastPos[1], moved ? "moved" : "no");
    return v.hit ? 1 : 0;
}

bool CanvasOpen(Board& b) {
    bool canvas = false, active = false;
    if (!WB::ReadFlags(Surface(b), canvas, active)) return false;
    Note("slot %d: after initDraw(true) the board's canvas is %s and it is %s", b.slot, canvas ? "open" : "NOT open",
         active ? "active" : "NOT active");
    return canvas && active;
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
