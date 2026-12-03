// coop/dev/atv_riders_drill_seat_offset.cpp -- the ATV riders drill's measurement of where each peer puts the driver: one line
// per seating, every point in the ATV root's own axes (the offset from the root, rotated by the root's rotation undone), so the
// lines of different peers compare. The local driver's line is a measurement only; a remote driver's body is also judged against
// the ATV's driver seat (GetSeatTransform; JudgeRemoteSeat).
//
// The MEASURE line (`atv-seat MEASURE role=<driver|puppet>`) is the measurement the placement of a remote driver's body waits
// on: where the body's actor stands against `playerHit` and `sitarrow`, with its capsule half-height, its visible mesh's relative
// location, its world location and its head and pelvis bones, so the body's feet, its render and the seat can be told apart.
// What the game's own sit does with its player (bp_cpp atv_C, line numbers are the pseudo-C++'s): the sit event attaches the player to the ATV (735, K2_AttachToActor), sets its
// actor location and rotation to `playerHit`'s world transform (737-743, K2_SetActorLocationAndRotation), hides it
// (749, SetActorHiddenInGame), and the controller possesses the ATV (751), so the camera is the ATV's own; the same event's
// continuation teleports the player to `playerHit`'s location with a zero rotator and punches it up (4153-4165). The player is hidden, so
// `playerHit` is where its capsule is parked and nothing in the BP says a visible body stands there.

#include "atv_riders_drill_detail.h"

#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/actors/puppet.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/devices/atv.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_bones.h"

#include <cmath>
#include <cstdio>
#include <string>

namespace coop::dev::atv_riders_drill::detail {
namespace {

namespace E = ue_wrap::engine;
using ue_wrap::FRotator;
using ue_wrap::FVector;

// `p` from the root's place, in the root's axes (UE's rotation matrix of the root's FRotator, undone).
FVector InRootFrame(const FVector& p, const FVector& root, const FRotator& rot) {
    constexpr float kRad = 3.14159265358979f / 180.f;
    const float sp = std::sin(rot.Pitch * kRad), cp = std::cos(rot.Pitch * kRad);
    const float sy = std::sin(rot.Yaw * kRad), cy = std::cos(rot.Yaw * kRad);
    const float sr = std::sin(rot.Roll * kRad), cr = std::cos(rot.Roll * kRad);
    const float dx = p.X - root.X, dy = p.Y - root.Y, dz = p.Z - root.Z;
    const FVector ax{cp * cy, cp * sy, sp};
    const FVector ay{sr * sp * cy - cr * sy, sr * sp * sy + cr * cy, -sr * cp};
    const FVector az{-(cr * sp * cy + sr * sy), cy * sr - cr * sp * sy, cr * cp};
    return {dx * ax.X + dy * ax.Y + dz * ax.Z, dx * ay.X + dy * ay.Y + dz * ay.Z, dx * az.X + dy * az.Y + dz * az.Z};
}

std::string Triple(const FVector& v) {
    char buf[64];
    std::snprintf(buf, sizeof(buf), "(%.0f,%.0f,%.0f)", static_cast<double>(v.X), static_cast<double>(v.Y), static_cast<double>(v.Z));
    return buf;
}

// The point as a triple in the root's axes, or "(unread)".
std::string Rooted(bool read, const FVector& world, const FVector& root, const FRotator& rot) {
    return read ? Triple(InRootFrame(world, root, rot)) : "(unread)";
}

// One bone of the visible mesh in the root's axes. GetSocketLocation answers the component's own transform for a bone the
// mesh lacks (engine_bones.h), so an answer equal to `meshWorld` is printed `none`, as is a bone that did not read.
std::string BoneRooted(void* mesh, const wchar_t* bone, const FVector& meshWorld, const FVector& root, const FRotator& rot) {
    FVector w{};
    if (!E::GetBoneWorldLocationByName(mesh, bone, w)) return "none";
    constexpr float kSameCm = 0.01f;
    if (std::fabs(w.X - meshWorld.X) < kSameCm && std::fabs(w.Y - meshWorld.Y) < kSameCm &&
        std::fabs(w.Z - meshWorld.Z) < kSameCm)
        return "none";
    return Triple(InRootFrame(w, root, rot));
}

// The one line of a seating: `actor` is the player's pawn (the driver's own machine) or the driver's body (every other
// peer); its place, `seat` (GetSeatTransform), `playerHit` and `sitarrow` are in the ATV root's axes, its capsule half-height
// and its visible mesh's relative location (raw, to its attach parent) as the engine holds them. `extra` is what follows
// `sitarrow`: the ATV's camera on both roles, and for a remote body its slot and its seat pose. Last, where the visible
// mesh renders: its world location and its head and pelvis bones, in the root's axes.
void SayMeasure(const char* role, void* actor, const std::string& at, const std::string& seat, const std::string& hit,
                const std::string& sit, const std::string& extra, const FVector& root, const FRotator& rot) {
    const float half = E::GetActorCharacterHalfHeight(actor);
    void* const mesh = ue_wrap::puppet::GetMeshPlayerVisibleComponent(actor);
    const FVector rel = mesh ? E::GetComponentRelativeLocation(mesh) : FVector{};
    FVector meshWorld{};
    const bool meshRead = mesh && E::TryGetComponentLocation(mesh, meshWorld);
    UE_LOGI("atv-seat MEASURE role=%s actor=%s capsuleHalf=%.1f meshRel=%s seat=%s playerHit=%s sitarrow=%s%s meshWorld=%s "
            "head=%s pelvis=%s",
            role, at.c_str(), static_cast<double>(half), mesh ? Triple(rel).c_str() : "(unread)", seat.c_str(), hit.c_str(),
            sit.c_str(), extra.c_str(), Rooted(meshRead, meshWorld, root, rot).c_str(),
            meshRead ? BoneRooted(mesh, L"head", meshWorld, root, rot).c_str() : "none",
            meshRead ? BoneRooted(mesh, L"pelvis", meshWorld, root, rot).c_str() : "none");
}

}  // namespace

void SayLocalSeatOffset() {
    void* atv = AD::Atv(g_key);
    FVector root{}, player{}, camera{}, sit{};
    FRotator rot{};
    if (!atv || !ue_wrap::atv::GetRootTransform(atv, root, rot)) {
        UE_LOGI("atv-riders: seat offset (local driver) on the %s: the ATV's root does not read", RoleName(MyRole()));
        return;
    }
    const bool p = E::TryGetActorLocation(AD::Me(), player);
    const bool c = ue_wrap::atv::GetCameraLocation(atv, camera);
    const bool s = ue_wrap::atv::GetSitArrowLocation(atv, sit);
    FVector seat{}, hit{};
    FRotator seatRot{}, hitRot{};
    const bool t = ue_wrap::atv::GetSeatTransform(atv, seat, seatRot);
    const bool h = ue_wrap::atv::GetPlayerHitTransform(atv, hit, hitRot);
    SayMeasure("driver", AD::Me(), Rooted(p, player, root, rot), Rooted(t, seat, root, rot), Rooted(h, hit, root, rot),
               Rooted(s, sit, root, rot), " camera=" + Rooted(c, camera, root, rot), root, rot);
}

namespace {

// One remote driver's seating, said as a line and measured: the body's place against the ATV's driver seat (GetSeatTransform:
// ahead of its camera, on the seat), both in the ATV root's axes. `read` is false when the body, the ATV's root or the seat
// does not read.
struct RemoteSeat {
    bool read = false;
    float offCm = -1.f;
    std::string body, seat;
};

RemoteSeat MeasureRemoteSeat(uint8_t slot) {
    RemoteSeat m;
    coop::RemotePlayer* puppet = coop::players::Registry::Get().Puppet(slot);
    void* body = puppet && puppet->valid() ? puppet->GetActor() : nullptr;
    void* atv = AD::Atv(g_key);
    FVector root{}, at{}, seat{}, hit{}, sit{}, camera{};
    FRotator rot{}, seatRot{}, hitRot{};
    if (!body || !atv || !ue_wrap::atv::GetRootTransform(atv, root, rot)) {
        UE_LOGI("atv-riders: seat offset (remote driver slot %u) on the %s: the body or the ATV's root does not read",
                static_cast<unsigned>(slot), RoleName(MyRole()));
        return m;
    }
    const bool b = E::TryGetActorLocation(body, at);
    const bool t = ue_wrap::atv::GetSeatTransform(atv, seat, seatRot);
    const bool h = ue_wrap::atv::GetPlayerHitTransform(atv, hit, hitRot);
    const bool s = ue_wrap::atv::GetSitArrowLocation(atv, sit);
    const bool c = ue_wrap::atv::GetCameraLocation(atv, camera);
    m.body = Rooted(b, at, root, rot);
    m.seat = Rooted(t, seat, root, rot);
    bool onAtv = false;
    const bool onRead = ue_wrap::puppet::GetOnAtv(body, onAtv);
    SayMeasure("puppet", body, m.body, m.seat, Rooted(h, hit, root, rot), Rooted(s, sit, root, rot),
               " camera=" + Rooted(c, camera, root, rot) + " slot=" + std::to_string(static_cast<unsigned>(slot)) +
                   " onAtv=" + (onRead ? (onAtv ? "1" : "0") : "(unread)"),
               root, rot);
    if (b && t) {
        m.read = true;
        const float dx = at.X - seat.X, dy = at.Y - seat.Y, dz = at.Z - seat.Z;
        m.offCm = std::sqrt(dx * dx + dy * dy + dz * dz);
    }
    return m;
}

}  // namespace

void SayRemoteSeatOffset(uint8_t slot) { MeasureRemoteSeat(slot); }

bool JudgeRemoteSeat(uint8_t slot, int step) {
    RemoteSeat m;
    OnGt([&] { m = MeasureRemoteSeat(slot); });
    if (!m.read) {
        Invalid("the remote driver's body or the ATV's seat did not read (slot " + std::to_string(slot) + ")");
        return false;
    }
    if (m.offCm > kRigidCm) {
        Fail(step, "remote_seat_off",
             "the remote driver's body " + m.body + " is " + Num("%.0f", m.offCm) + " cm from the ATV's driver seat " + m.seat +
                 ", ahead of its camera on the seat (at most " + Num("%.0f", kRigidCm) + " cm)");
        return false;
    }
    return true;
}

}  // namespace coop::dev::atv_riders_drill::detail
