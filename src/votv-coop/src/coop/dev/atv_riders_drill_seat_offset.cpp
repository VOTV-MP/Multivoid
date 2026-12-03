// coop/dev/atv_riders_drill_seat_offset.cpp -- the ATV riders drill's measurement of where each peer puts the driver: one line
// per seating, every point in the ATV root's own axes (the offset from the root, rotated by the root's rotation undone), so the
// lines of different peers compare. The local driver's line is a measurement only; each of a remote driver's two bodies (its pelvis
// bone against the pelvis of the game's own seated kerfur, and both thighs against the horizontal) is also judged once the
// sit pose has applied (JudgeRemoteSeat), and the judge takes a picture of the seat.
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

#include "coop/dev/atv_riders_join_hold.h"
#include "coop/dev/director/director.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/actors/puppet.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/devices/atv.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_bones.h"
#include "ue_wrap/engine/engine_pawn.h"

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
bool BoneWorld(void* mesh, const wchar_t* bone, const FVector& meshWorld, FVector& w) {
    if (!E::GetBoneWorldLocationByName(mesh, bone, w)) return false;
    constexpr float kSameCm = 0.01f;
    return !(std::fabs(w.X - meshWorld.X) < kSameCm && std::fabs(w.Y - meshWorld.Y) < kSameCm &&
             std::fabs(w.Z - meshWorld.Z) < kSameCm);
}

std::string BoneRooted(void* mesh, const wchar_t* bone, const FVector& meshWorld, const FVector& root, const FRotator& rot) {
    FVector w{};
    return BoneWorld(mesh, bone, meshWorld, w) ? Triple(InRootFrame(w, root, rot)) : "none";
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

namespace R = ue_wrap::reflection;

// The bones a seated body is read by, in the order SeatBody holds them: the pelvis, both thighs (`thigh_<side>`), both knees
// (`lowerLeg_<side>`, the joint the thigh ends at) and the head. The names are the rig's own (KelSkin and the kerfur's skeleton
// share it).
constexpr int kBones = 6;
constexpr const wchar_t* kBoneName[kBones] = {L"pelvis", L"thigh_L", L"thigh_R", L"lowerLeg_L", L"lowerLeg_R", L"head"};
constexpr int kPelvis = 0, kThighL = 1, kKneeL = 3;   // a right leg is the left's index + 1

// One rendered body as a seated peer shows it: where its pelvis stands, and how far each thigh (the thigh bone to the knee bone)
// lies from horizontal, all in the ATV root's axes. `pelvisRead` / `legsRead` are false when those bones did not read.
struct SeatBody {
    bool pelvisRead = false, legsRead = false;
    FVector pelvisRoot{};     // the pelvis in the root's axes
    FVector pelvisWorld{};    // the same, in the world (where the picture's camera aims)
    std::string pelvis;       // the same, for the verdict's text
    float thighDeg[2] = {};   // the left and the right thigh, degrees from horizontal
};

const char* Flag(bool read, bool v) { return read ? (v ? "1" : "0") : "(unread)"; }

// The angle of `v` from the horizontal plane of the root's axes, in degrees (0 flat, 90 straight up or down).
float ElevationDeg(const FVector& v) {
    constexpr float kDeg = 180.f / 3.14159265358979f;
    return std::atan2(std::fabs(v.Z), std::sqrt(v.X * v.X + v.Y * v.Y)) * kDeg;
}

// One body of a seated peer, said as one `atv-seat BODY` line and measured: the owner's MovementMode, the AnimBP's seat variables
// and where its state machine stands, the component's relative place and rotation, then its pelvis, thighs, knees and head in the
// root's axes. `actor` is the body's owner (the puppet, or the kerfur), `mesh` the body's skeletal component; `sit` is the
// sitarrow's world place when `sitRead`. The same line serves a remote driver's two bodies and the seated kerfur, so the three
// compare.
SeatBody SayBody(const char* role, const char* body, void* actor, void* mesh, bool sitRead, const FVector& sit,
                 const FVector& root, const FRotator& rot) {
    SeatBody b;
    uint8_t mode = 0;
    FVector vel{};
    const bool modeRead = ue_wrap::puppet::ReadCharacterMovement(actor, mode, vel);
    ue_wrap::puppet::BodyAnimVars vars;
    const bool varsRead = ue_wrap::puppet::ReadBodyAnimVars(mesh, vars);
    ue_wrap::puppet::SeatPoseState pose;
    const bool poseRead = ue_wrap::puppet::ReadSeatPoseState(mesh, pose);
    FVector rel{}, at{}, meshWorld{};
    FRotator relRot{};
    bool absRot = false;
    const bool relRead = mesh && E::TryGetComponentRelativeRotation(mesh, relRot);
    if (mesh) rel = E::GetComponentRelativeLocation(mesh);
    const bool absRead = mesh && E::TryGetComponentRotationAbsolute(mesh, absRot);
    const bool atRead = E::TryGetActorLocation(actor, at);
    const bool meshRead = mesh && E::TryGetComponentLocation(mesh, meshWorld);
    FVector bone[kBones] = {};
    bool boneRead[kBones] = {};
    for (int i = 0; i < kBones; ++i) {
        FVector w{};
        boneRead[i] = meshRead && BoneWorld(mesh, kBoneName[i], meshWorld, w);
        if (boneRead[i]) bone[i] = InRootFrame(w, root, rot);
        if (boneRead[i] && i == kPelvis) b.pelvisWorld = w;
    }
    if (boneRead[kPelvis]) {
        b.pelvisRoot = bone[kPelvis];
        b.pelvis = Triple(bone[kPelvis]);
        b.pelvisRead = true;
    }
    b.legsRead = true;
    std::string deg[2];
    for (int side = 0; side < 2; ++side) {
        const int t = kThighL + side, k = kKneeL + side;
        if (boneRead[t] && boneRead[k]) {
            b.thighDeg[side] = ElevationDeg({bone[k].X - bone[t].X, bone[k].Y - bone[t].Y, bone[k].Z - bone[t].Z});
            deg[side] = Num("%.0f", b.thighDeg[side]);
        } else {
            b.legsRead = false;
            deg[side] = "(unread)";
        }
    }
    auto at3 = [&](int i) { return boneRead[i] ? Triple(bone[i]) : std::string("none"); };
    UE_LOGI("atv-seat BODY role=%s body=%s mode=%s isOnAtv=%s useLegIK=%s offsetCenter=%s machine=%s inState=%s crossfade=%s "
            "meshRel=%s meshRelRot=%s absRot=%s actor=%s meshWorld=%s sitarrow=%s pelvis=%s thighL=%s thighR=%s kneeL=%s "
            "kneeR=%s head=%s thighDeg=(%s,%s)",
            role, body, modeRead ? std::to_string(static_cast<unsigned>(mode)).c_str() : "(unread)",
            Flag(varsRead, vars.isOnAtv), Flag(varsRead, vars.useLegIK), varsRead ? Triple(vars.offsetCenter).c_str() : "(unread)",
            poseRead ? (pose.inAtvState ? "atvState" : "normalState") : "(unread)",
            poseRead ? Num("%.2f", pose.inStateSec).c_str() : "(unread)",
            poseRead ? Num("%.2f", pose.crossfadeSec).c_str() : "(unread)", mesh ? Triple(rel).c_str() : "(unread)",
            relRead ? ("(" + Num("%.0f", relRot.Pitch) + "," + Num("%.0f", relRot.Yaw) + "," + Num("%.0f", relRot.Roll) + ")").c_str()
                    : "(unread)",
            Flag(absRead, absRot), Rooted(atRead, at, root, rot).c_str(), Rooted(meshRead, meshWorld, root, rot).c_str(),
            sitRead ? Triple(InRootFrame(sit, root, rot)).c_str() : "(unread)", at3(kPelvis).c_str(), at3(kThighL).c_str(),
            at3(kThighL + 1).c_str(), at3(kKneeL).c_str(), at3(kKneeL + 1).c_str(), at3(5).c_str(), deg[0].c_str(), deg[1].c_str());
    return b;
}

// One remote driver's seating, said as lines and measured. `bodies` holds the puppet's two rendered bodies, [0] its
// ACharacter::Mesh (the full body with the head) and [1] mesh_playerVisible (the de-headed underlay); `sit` is the sitarrow in the
// root's axes. `read` is false when the puppet, the ATV's root, the sitarrow or the visible body's pelvis does not read.
struct RemoteSeat {
    bool read = false;
    SeatBody bodies[2];
    std::string sit;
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
    bool onAtv = false;
    const bool onRead = ue_wrap::puppet::GetOnAtv(body, onAtv);
    SayMeasure("puppet", body, Rooted(b, at, root, rot), Rooted(t, seat, root, rot), Rooted(h, hit, root, rot),
               Rooted(s, sit, root, rot),
               " camera=" + Rooted(c, camera, root, rot) + " slot=" + std::to_string(static_cast<unsigned>(slot)) +
                   " onAtv=" + (onRead ? (onAtv ? "1" : "0") : "(unread)"),
               root, rot);
    void* const comps[2] = {ue_wrap::puppet::GetNativeBodyMeshComponent(body), ue_wrap::puppet::GetMeshPlayerVisibleComponent(body)};
    constexpr const char* kBodyName[2] = {"Mesh", "mesh_playerVisible"};
    for (int i = 0; i < 2; ++i) {
        void* const mesh = comps[i] && R::IsLive(comps[i]) ? comps[i] : nullptr;
        if (mesh) m.bodies[i] = SayBody("puppet", kBodyName[i], body, mesh, s, sit, root, rot);
    }
    m.read = s;
    for (const SeatBody& sb : m.bodies) m.read = m.read && sb.pelvisRead && sb.legsRead;
    if (s) m.sit = Triple(InRootFrame(sit, root, rot));
    return m;
}

// The two bodies' seat poses, read on the game thread ([0] ACharacter::Mesh, [1] mesh_playerVisible): false for a body whose
// puppet or AnimBP state machine does not read.
void ReadPoses(uint8_t slot, ue_wrap::puppet::SeatPoseState (&pose)[2], bool (&read)[2]) {
    coop::RemotePlayer* puppet = coop::players::Registry::Get().Puppet(slot);
    void* const body = puppet && puppet->valid() ? puppet->GetActor() : nullptr;
    void* const comps[2] = {body ? ue_wrap::puppet::GetNativeBodyMeshComponent(body) : nullptr,
                            body ? ue_wrap::puppet::GetMeshPlayerVisibleComponent(body) : nullptr};
    for (int i = 0; i < 2; ++i) read[i] = comps[i] && ue_wrap::puppet::ReadSeatPoseState(comps[i], pose[i]);
}

// The sit pose has applied once the AnimBP's state machine is in atvState and has stayed there for the crossfade of its
// transitions (a seat point `isOnAtv` asks for is not the pose: the machine takes it at its next update and blends into it).
bool PoseApplied(const ue_wrap::puppet::SeatPoseState& p) { return p.inAtvState && p.inStateSec > 0.f && p.inStateSec >= p.crossfadeSec; }

// The game's own seated kerfur is the reference: its pelvis in the ATV root's axes, read in run c1 p6 (the `atv-seat BODY
// role=kerfur` row, seated by occupyCar, machine in atvState 0.60 s) at (-99, 0, 80), thighs 19 degrees from horizontal. A driver
// sits at the kerfur's height within 15 cm and at the driver's place, 40..120 cm ahead of the kerfur's pelvis: the same run's
// puppet bodies read (-20, 0, 79), 79 ahead, and its red, a body at `playerHit`, read pelvis (-119, 0, 194).
constexpr float kKerfurPelvisX = -99.f, kKerfurPelvisZ = 80.f;
constexpr float kHeightTolCm = 15.f, kAheadMinCm = 40.f, kAheadMaxCm = 120.f, kSideCm = 25.f;

// A seated body's thigh (thigh bone to knee bone) lies within this many degrees of horizontal in the ATV's axes, both legs: a
// standing body's thigh is near vertical.
constexpr float kThighMaxDeg = 35.f;

// A body is seated when its pelvis stands at the seated kerfur's height at the driver's place and both its thighs are near
// horizontal.
bool Seated(const SeatBody& b) {
    const FVector& p = b.pelvisRoot;
    const float ahead = p.X - kKerfurPelvisX;
    return std::fabs(p.Z - kKerfurPelvisZ) <= kHeightTolCm && ahead >= kAheadMinCm && ahead <= kAheadMaxCm &&
           std::fabs(p.Y) <= kSideCm && b.thighDeg[0] <= kThighMaxDeg && b.thighDeg[1] <= kThighMaxDeg;
}

// One body's numbers for the verdict's text.
std::string Describe(const char* name, const SeatBody& b) {
    return std::string(name) + ": pelvis " + b.pelvis + " in the ATV's axes; thighs " + Num("%.0f", b.thighDeg[0]) + " and " +
           Num("%.0f", b.thighDeg[1]) + " degrees from horizontal";
}

// A dev aid, never a part of the verdict and never waited on: this peer's camera turned at the judged pelvis, then one line
// `rig: SHOT <label>` that the rig's watcher answers with a picture of this peer's window (the game's own in-process capture
// is black for 3D gameplay). The label is `atv-seat-<role|rejoined>-step<N>-<pass|fail>`, one per call site. A player with no
// controller (a seated one), no camera or no ATV keeps its camera, and says so once.
void PictureOfSeat(int step, bool seated, const FVector& aim) {
    const char* skipped = nullptr;
    OnGt([&] {
        void* const me = AD::Me();
        void* const ctrl = me ? E::GetController(me) : nullptr;
        const FVector eye = E::GetCameraLocation();
        if (!ctrl)
            skipped = "this player has no controller";
        else if (eye.X == 0.f && eye.Y == 0.f && eye.Z == 0.f)
            skipped = "the camera's place does not read";
        else
            E::SetControlRotation(ctrl, coop::director::LookAt(eye, aim));
    });
    const std::string who = coop::dev::atv_riders_join_hold::RejoinedLife() ? "rejoined" : RoleName(MyRole());
    if (skipped) UE_LOGI("atv-seat: the camera was not turned at the pelvis (%s)", skipped);
    UE_LOGI("rig: SHOT atv-seat-%s-step%d-%s", who.c_str(), step, seated ? "pass" : "fail");
}

}  // namespace

void SayRemoteSeatOffset(uint8_t slot) { MeasureRemoteSeat(slot); }

bool SayKerfurSeat(uint32_t eid) {
    ue_wrap::puppet::SeatPoseState pose;
    bool poseRead = false;
    // The kerfur's body is its ACharacter::Mesh; its pose has applied when its machine is in atvState for the crossfade.
    if (!PollFn("the kerfur takes the sit pose", kPoseS,
                [&]() -> int {
                    OnGt([&] {
                        void* const actor = KerfurActorGt(eid);
                        void* const mesh = actor ? ue_wrap::puppet::GetNativeBodyMeshComponent(actor) : nullptr;
                        poseRead = mesh && ue_wrap::puppet::ReadSeatPoseState(mesh, pose);
                    });
                    return poseRead && PoseApplied(pose) ? 1 : 0;
                },
                [&] {
                    return poseRead ? std::string("the kerfur's AnimBP machine: atvState ") + (pose.inAtvState ? "yes" : "no") +
                                          ", " + Num("%.2f", pose.inStateSec) + " s in it, crossfade " +
                                          Num("%.2f", pose.crossfadeSec) + " s"
                                    : std::string("the kerfur's AnimBP state machine did not read");
                }))
        return false;
    bool said = false;
    OnGt([&] {
        void* const actor = KerfurActorGt(eid);
        void* const mesh = actor ? ue_wrap::puppet::GetNativeBodyMeshComponent(actor) : nullptr;
        void* const atv = AD::Atv(g_key);
        FVector root{}, sit{};
        FRotator rot{};
        if (!mesh || !R::IsLive(mesh) || !atv || !ue_wrap::atv::GetRootTransform(atv, root, rot)) return;
        SayBody("kerfur", "Mesh", actor, mesh, ue_wrap::atv::GetSitArrowLocation(atv, sit), sit, root, rot);
        said = true;
    });
    if (!said) Invalid("the seated kerfur's body or the ATV's root did not read for the BODY line");
    return said;
}

bool JudgeRemoteSeat(uint8_t slot, int step) {
    ue_wrap::puppet::SeatPoseState pose[2];
    bool poseRead[2] = {false, false};
    // The read waits for both bodies' pose, which each AnimBP's own state machine reports; the bound only ends the run INVALID.
    if (!PollFn("the remote driver's bodies take the sit pose", kPoseS,
                [&]() -> int {
                    OnGt([&] { ReadPoses(slot, pose, poseRead); });
                    return poseRead[0] && poseRead[1] && PoseApplied(pose[0]) && PoseApplied(pose[1]) ? 1 : 0;
                },
                [&] {
                    std::string s;
                    constexpr const char* kName[2] = {"Mesh", "mesh_playerVisible"};
                    for (int i = 0; i < 2; ++i)
                        s += std::string(i ? "; " : "") + kName[i] +
                             (poseRead[i] ? std::string(": the AnimBP's machine in atvState ") + (pose[i].inAtvState ? "yes" : "no") +
                                                ", " + Num("%.2f", pose[i].inStateSec) + " s in it, crossfade " +
                                                Num("%.2f", pose[i].crossfadeSec) + " s"
                                          : std::string(": the AnimBP state machine did not read"));
                    return s;
                }))
        return false;
    RemoteSeat m;
    OnGt([&] { m = MeasureRemoteSeat(slot); });
    if (!m.read) {
        Invalid("the remote driver's bodies, their pelvis or thighs or the ATV's sitarrow did not read (slot " +
                std::to_string(slot) + ")");
        return false;
    }
    const bool seated = Seated(m.bodies[0]) && Seated(m.bodies[1]);
    PictureOfSeat(step, seated, m.bodies[0].pelvisWorld);
    if (seated) return true;
    Fail(step, "remote_seat_off",
         "the remote driver is not at the driver's place of the ATV (sitarrow " + m.sit +
             "; the game's seated kerfur's pelvis is (" + Num("%.0f", kKerfurPelvisX) + ",0," + Num("%.0f", kKerfurPelvisZ) +
             "): the driver's within " + Num("%.0f", kHeightTolCm) + " cm of its height, " + Num("%.0f", kAheadMinCm) + ".." +
             Num("%.0f", kAheadMaxCm) + " cm ahead of it, at most " + Num("%.0f", kSideCm) + " aside; thighs at most " +
             Num("%.0f", kThighMaxDeg) + " degrees from horizontal): " + Describe("Mesh", m.bodies[0]) + "; " + Describe("mesh_playerVisible", m.bodies[1]));
    return false;
}

}  // namespace coop::dev::atv_riders_drill::detail
