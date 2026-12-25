// coop/dev/pile_take_drill_stand.cpp -- where the taker stands and looks, and where a held piece is against the point it is
// held at. See coop/dev/pile_take_drill.h.

#include "pile_take_drill_detail.h"

#include "coop/dev/director/stand_check.h"
#include "coop/session/teleport_client.h"

#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/trace.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_attach.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/engine/engine_pawn.h"

#include <cmath>
#include <string>

namespace coop::dev::pile_take_drill::detail {
namespace {

namespace E = ue_wrap::engine;

constexpr float kRingCm = 150.f;
constexpr float kLandedCm = 200.f;

// A line that ends this near the thing met what it lies on.
constexpr float kAtThingCm = 20.f;

ue_wrap::FVector g_stand{};

// Whether a player whose feet are at `floor` sees `thing` at `at`: with a wall or a shelf between, no press could reach it
// and a piece in the hand hangs behind it. A side refused is said when `say`.
bool Sees(void* me, const ue_wrap::FVector& floor, float eyeAboveFeet, const ue_wrap::FVector& at, void* thing, int side,
          bool say) {
    const ue_wrap::FVector eye{floor.X, floor.Y, floor.Z + eyeAboveFeet}, aim{at.X, at.Y, at.Z + 10.f};
    ue_wrap::trace::Hit hit;
    if (!ue_wrap::trace::LineHitStatDyn(me, eye, aim, &hit)) {
        if (say) Say("side %d: the line to the thing could not be traced", side);
        return false;
    }
    if (!hit.blocked || (thing && hit.actor == thing) || Dist(hit.point, aim) <= kAtThingCm) return true;
    if (!say) return false;
    const std::wstring cls = hit.actor ? ue_wrap::reflection::ClassNameOf(hit.actor) : std::wstring(L"no actor");
    Say("side %d: '%ls' stands between, %.0f cm from the thing", side, cls.c_str(), Dist(hit.point, aim));
    return false;
}

// The capsule's centre at a stand beside `at` (Stage's rule), each side by the director's own check: with something solid
// between a body's middle and its eye the game takes the player for a clipping one and sends them out of the world. An odd
// side is followed by the ones below it and an even one by those above, so two takers whose own sides fail do not meet.
bool FindStand(void* me, const ue_wrap::FVector& at, void* thing, int side, bool only, bool say, ue_wrap::FVector& stand) {
    const float half = E::GetActorCharacterHalfHeight(me);
    const ue_wrap::FVector ring[] = {{at.X + kRingCm, at.Y, at.Z}, {at.X, at.Y + kRingCm, at.Z},
                                     {at.X - kRingCm, at.Y, at.Z}, {at.X, at.Y - kRingCm, at.Z}};
    ue_wrap::FVector mine{}, eye{};
    if (!(half > 0.f) || !E::TryGetActorLocation(me, mine) || !E::ReadMainPlayerCameraLocation(me, eye)) return false;
    const float eyeAboveFeet = eye.Z - mine.Z + half;
    for (int i = 0; i < (only ? 1 : 4); ++i) {
        const int k = (side + (side % 2 ? 4 - i : i)) % 4;
        const char* why = "";
        if (!coop::director::CheckedStand(me, ring[k], at.Z, nullptr, &stand, &why)) {
            if (say) Say("side %d: %s", k, why);
            continue;
        }
        if (only || Sees(me, {stand.X, stand.Y, stand.Z - half}, eyeAboveFeet, at, thing, k, say)) return true;
    }
    return false;
}

}  // namespace

bool HasStand(void* me, const ue_wrap::FVector& at, void* thing) {
    ue_wrap::FVector stand{};
    return me && FindStand(me, at, thing, 0, false, false, stand);
}

// Beside `at` by the game's own teleport onto a checked stand, never a raw move.
bool Stage(void* me, const ue_wrap::FVector& at, void* thing, int side, bool only) {
    if (!FindStand(me, at, thing, side, only, true, g_stand)) return false;
    ue_wrap::FRotator view{};
    if (void* const ctrl = E::GetController(me)) view = E::GetControlRotation(ctrl);
    coop::teleport_client::ApplyArgs args{g_stand.X, g_stand.Y, g_stand.Z, view.Pitch, view.Yaw, view.Roll};
    Say("the stand is (%.0f,%.0f,%.0f), beside (%.0f,%.0f,%.0f)", g_stand.X, g_stand.Y, g_stand.Z, at.X, at.Y, at.Z);
    return coop::teleport_client::ApplyLocally(args);
}

// The view on `at`, from the eye: the grip holds a piece along the view, so a view past the thing taken pulls it into what is
// behind or above it.
void Face(void* me, const ue_wrap::FVector& at) {
    ue_wrap::FVector mine{};
    void* const ctrl = E::GetController(me);
    if (!ctrl || !E::ReadMainPlayerCameraLocation(me, mine)) return;
    const float dx = at.X - mine.X, dy = at.Y - mine.Y, dz = at.Z - mine.Z;
    ue_wrap::FRotator face{};
    face.Yaw = std::atan2(dy, dx) * 57.2957795f;
    face.Pitch = std::atan2(dz, std::sqrt(dx * dx + dy * dy)) * 57.2957795f;
    E::SetControlRotation(ctrl, face);
}

bool Landed(void* me) {
    ue_wrap::FVector now{};
    return E::TryGetActorLocation(me, now) && Dist(now, g_stand) <= kLandedCm;
}

float SayHold(void* me, void* piece, int frame) {
    float ofOrigin = 0.f;
    const float gap = HoldGap(me, piece, ofOrigin);
    ue_wrap::FVector at{}, eye{};
    if (gap < 0.f || !E::TryGetActorLocation(piece, at) || !E::ReadMainPlayerCameraLocation(me, eye)) return -1.f;
    Say("frame %d: the piece at (%.0f,%.0f,%.0f), %.0f cm from the eye; its centre of mass %.0f cm from the hold point, its "
        "origin %.0f cm", frame, at.X, at.Y, at.Z, Dist(at, eye), gap, ofOrigin);
    return gap;
}

void SayLetGo(void* me, void* piece, int frame) {
    if (!piece) return Say("frame %d: the hand is empty and the piece is gone", frame);
    SayHold(me, piece, frame);
    int32_t off = -1;
    uint8_t mask = 0;
    const bool read = me && ue_wrap::reflection::FindBoolProperty(ue_wrap::reflection::ClassOf(me), L"input_use", off, mask);
    const int use = read ? ((*(static_cast<const uint8_t*>(me) + off) & mask) ? 1 : 0) : -1;
    Say("frame %d: the hand let it go unasked: its body simulates=%d, the use key down=%d", frame,
        E::IsActorRootSimulatingPhysics(piece) ? 1 : 0, use);
}

}  // namespace coop::dev::pile_take_drill::detail
