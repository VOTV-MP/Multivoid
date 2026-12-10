// coop/dev/ragdoll_body_drill_push.cpp -- the ragdoll drill's push arm (see coop/dev/ragdoll_body_drill.h): a fallen body against a
// player standing in its way. The host falls, the client stands within kBesideCm of it (the game's own teleport onto a checked
// stand, never a raw one) and records ITS OWN player's place and speed from the rise to the settled event (3 s of the sender at
// rest). Two rounds: the body display, judged on the push (the player must be moved at least kPushMinCm; its peak speed is
// reported, as the capsule's push is the release's own mechanism and no bound on it was ever derived), then the plush, the
// reference the product keeps: measured and logged, never judged. The host pins world.ragdoll_plush for each round for this session
// only and gives it back at the arm's end. Words: the viewer's Go (beside the sender, armed), Risen, Enough (the settled event; its
// arg the player's largest XY move in cm), Done (the recover judged; its arg the player's peak speed in cm/s); the host says PASS.

#include "ragdoll_body_drill_detail.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/director/stand_check.h"
#include "coop/player/puppet_drive.h"
#include "coop/player/remote_player.h"
#include "coop/session/teleport_client.h"

#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_mainplayer.h"

#include <algorithm>
#include <cmath>

namespace coop::dev::ragdoll_body_drill::detail {
namespace {

namespace E = ue_wrap::engine;
using ue_wrap::FVector;

constexpr int kRounds = 2;  // round 1 the body display (judged), round 2 the plush (the reference)
constexpr float kBesideCm = 40.f;        // the stand's distance from the sender
constexpr float kPushMinCm = 10.f;       // the body round's player must have moved this far in XY
constexpr float kLandedCm = 100.f;       // the staging's teleport has landed when the player is this near its stand
constexpr uint64_t kReadyBoundMs = 300000, kRowBoundMs = 10000, kStageBoundMs = 10000, kTakeBoundMs = 5000;

int g_round = 0;  // 0: waiting for both peers; 1..kRounds: the round; past it: done
uint64_t g_startMs = 0, g_roundMs = 0, g_downMs = 0;
bool g_assetOk = false, g_armed = false, g_down = false, g_ragSeen = false, g_upIssued = false;
bool g_plushSaved = false, g_plushOrig = false, g_stageTried = false, g_haveBase = false;
float g_bodyShortCm = -1.f;  // the viewer's: the body round's move when it was under kPushMinCm (the FAIL waits for round 2), else -1
FVector g_stageAt{}, g_base{}, g_prev{};
uint64_t g_stageMs = 0, g_prevMs = 0;
float g_maxMoveCm = 0.f, g_peakCms = 0.f;

bool WantPlush(int round) { return round == kRounds; }
bool IsDriver() { return IsHost(); }
bool IsViewer() { return !IsHost() && MySlot() == 1; }

float Xy(const FVector& a, const FVector& b) { return std::hypot(a.X - b.X, a.Y - b.Y); }
float Len3(const FVector& v) { return std::sqrt(v.X * v.X + v.Y * v.Y + v.Z * v.Z); }
int Cm(float v) { return static_cast<int>(std::lround(std::min(v, 65535.f))); }

void StartRound(int round) {
    g_round = round;
    g_roundMs = NowMs();
    g_armed = g_down = g_ragSeen = g_upIssued = g_stageTried = g_haveBase = false;
    g_maxMoveCm = g_peakCms = 0.f;
    g_stageMs = 0;
    if (IsDriver()) {
        // The row is the host's, replicated; the viewer reads it at the rise's edge and waits here for it to arrive.
        const auto& row = ::coop::config_registry::rows::world_ragdoll_plush;
        if (!g_plushSaved) {
            g_plushOrig = ::coop::config::ResolveFlag(row);
            g_plushSaved = true;
        }
        if (::coop::config::SetForSession(row, WantPlush(round) ? "1" : "0") == ::coop::config::SetResult::Refused) {
            Invalid("world.ragdoll_plush could not be pinned for round %d", round);
            return;
        }
    }
    Fact("round %d of %d: the host falls (%s display), the client stands %.0f cm from it and is measured", round, kRounds,
         WantPlush(round) ? "plush" : "body", static_cast<double>(kBesideCm));
}

void Advance() {
    if (!CheckHonest()) return;  // a clamp in the round fails the arm now
    if (g_round < kRounds) {
        StartRound(g_round + 1);
        return;
    }
    g_round = kRounds + 1;
    // A body round that pushed too little is said now, after the plush reference has been measured.
    if (!IsHost()) {
        if (g_bodyShortCm >= 0.f)
            Fail("push: the standing player moved only %.0f cm (needs %.0f): the body did not push it", static_cast<double>(g_bodyShortCm),
                 static_cast<double>(kPushMinCm));
        return;
    }
    int cmBody = 0, cmsBody = 0, cmPlush = 0, cmsPlush = 0;
    Heard(Word::Enough, 1, &cmBody);
    Heard(Word::Done, 1, &cmsBody);
    Heard(Word::Enough, 2, &cmPlush);
    Heard(Word::Done, 2, &cmsPlush);
    if (cmBody < static_cast<int>(kPushMinCm)) {
        Fail("push: the standing player moved only %d cm (needs %.0f): the body did not push it; the plush reference moved it %d cm", cmBody,
             static_cast<double>(kPushMinCm), cmPlush);
        return;
    }
    Pass("the body pushed the standing player %d cm (peak %d cm/s); the plush reference moved it %d cm (peak %d cm/s)", cmBody, cmsBody,
         cmPlush, cmsPlush);
}

// ---- the viewer ------------------------------------------------------------------------------------------------------------

ViewSpec SpecFor(int round) {
    ViewSpec s;
    s.slot = 0;
    s.plush = WantPlush(round);
    s.judgeMotion = false;  // the fall's mechanism is the body arm's; this arm judges the push
    s.settle = true;
    s.riseMaxCm = s.plush ? 30.f : -1.f;       // as the rounds arms: the plush lies where it was spawned, a live body rise is not placed
    s.riseAboveMaxCm = s.plush ? -1.f : 90.f;  // ... and a live body rise does not start in the air
    s.endMaxCm = static_cast<float>(::coop::config::ResolveInt(::coop::config_registry::rows::ragdoll_follow_wake_cm));
    return s;
}

// The player's own checked stand kBesideCm from the sender's puppet, on the side the sender faces, by the game's own teleport. False
// after an INVALID. `landed` is set once the player stands there.
bool Stage(bool& landed) {
    void* const local = Local();
    coop::RemotePlayer& puppet = coop::puppet_drive::Puppet(0);
    FVector peer{}, at{};
    if (!local || !puppet.valid() || !puppet.TryGetLocation(peer)) return true;
    if (!g_stageTried) {
        g_stageTried = true;
        const float halfH = E::GetActorCharacterHalfHeight(local);
        const float peerHalfH = puppet.GetActor() ? E::GetActorCharacterHalfHeight(puppet.GetActor()) : 0.f;
        const float yawRad = puppet.GetSyncedAimRotation().Yaw * 0.01745329f;
        const float dx = std::cos(yawRad), dy = std::sin(yawRad);
        const char* why = "";
        if (!(halfH > 0.f) || !coop::director::RingStand(local, peer, kBesideCm, dx, dy, peer.Z - (peerHalfH > 0.f ? peerHalfH : halfH),
                                                         nullptr, &at, &why)) {
            Invalid("no checked stand %.0f cm from the sender: %s", static_cast<double>(kBesideCm), why);
            return false;
        }
        coop::teleport_client::ApplyArgs args{};
        args.locX = at.X;
        args.locY = at.Y;
        args.locZ = at.Z;
        args.rotYaw = std::atan2(peer.Y - at.Y, peer.X - at.X) / 0.01745329f;
        if (!coop::teleport_client::ApplyLocally(args)) {
            Invalid("the game's teleport to the stand beside the sender reported failure");
            return false;
        }
        g_stageAt = at;
        g_stageMs = NowMs();
        Fact("staged: the game's teleport to (%.0f,%.0f,%.0f), %.0f cm from the sender's puppet", static_cast<double>(at.X),
             static_cast<double>(at.Y), static_cast<double>(at.Z), static_cast<double>(Xy(at, peer)));
        return true;
    }
    FVector now{};
    if (E::TryGetActorLocation(local, now) && Xy(now, g_stageAt) < kLandedCm) landed = true;
    else if (NowMs() - g_stageMs > kStageBoundMs) Invalid("the player never stood at the stand beside the sender after the teleport");
    return !Finished();
}

// One tick of the fall: the player's largest XY move from the rise, and its peak speed (the larger of the engine's velocity and the
// move since the last tick). Measured in both rounds and never judged: the push is the capsule's, as under the plush.
void Sample() {
    void* const local = Local();
    FVector p{};
    if (!local || !E::TryGetActorLocation(local, p)) return;
    const uint64_t now = NowMs();
    float cms = Len3(E::GetActorVelocity(local));
    if (now > g_prevMs) cms = std::max(cms, Len3(FVector{p.X - g_prev.X, p.Y - g_prev.Y, p.Z - g_prev.Z}) * 1000.f / static_cast<float>(now - g_prevMs));
    g_prev = p;
    g_prevMs = now;
    g_maxMoveCm = std::max(g_maxMoveCm, Xy(p, g_base));
    g_peakCms = std::max(g_peakCms, cms);
}

void ViewerTick() {
    const int r = g_round;
    if (!g_armed) {
        coop::RemotePlayer& puppet = coop::puppet_drive::Puppet(0);
        // The viewer reads the row at the rise's edge: it is told Go only once the host's pin for this round has arrived.
        if (::coop::config::ResolveFlag(::coop::config_registry::rows::world_ragdoll_plush) != WantPlush(r)) {
            if (NowMs() - g_roundMs > kRowBoundMs) Invalid("the host's world.ragdoll_plush for round %d never arrived", r);
            return;
        }
        if (!puppet.valid() || puppet.IsRagdollDisplayed()) return;
        bool landed = false;
        if (!Stage(landed) || !landed) return;
        ViewArm(SpecFor(r));
        g_armed = true;
        Tell(Word::Go, 0, r);
        return;
    }
    ViewTick();
    if (Finished()) return;
    if (ViewTake(ViewEvent::Risen)) {
        void* const local = Local();
        if (!local || !E::TryGetActorLocation(local, g_base)) {
            Invalid("the player's own place did not read at the rise");
            return;
        }
        g_prev = g_base;
        g_prevMs = NowMs();
        g_haveBase = true;
        FVector peer{};
        coop::puppet_drive::Puppet(0).TryGetLocation(peer);
        Fact("round %d risen (%s): the player stands %.0f cm from the sender's puppet", r, WantPlush(r) ? "plush" : "body",
             static_cast<double>(Xy(g_base, peer)));
        Tell(Word::Risen, 0, r);
    }
    if (g_haveBase && ViewFalling()) Sample();
    if (Finished()) return;
    if (ViewTake(ViewEvent::Enough)) {
        Fact("round %d settled (%s): the player moved %.1f cm in XY from the rise, peak speed %.0f cm/s%s", r,
             WantPlush(r) ? "plush, reference" : "body", static_cast<double>(g_maxMoveCm), static_cast<double>(g_peakCms),
             WantPlush(r) ? " (measured, not judged)" : " (peak reported)");
        // The push is the fallen puppet's capsule's, as under the plush (the Mesh ignores Pawn, peer_ragdoll's rise): a move under
        // the bar means the capsule did not push, which the red ragdoll_drill_capsule_aside makes happen.
        // The verdict waits for round 2: the plush reference is always measured, then Advance says the FAIL.
        if (!WantPlush(r) && g_maxMoveCm < kPushMinCm) g_bodyShortCm = g_maxMoveCm;
        Tell(Word::Enough, 0, r, Cm(g_maxMoveCm));
    }
    ViewTake(ViewEvent::Ended);
    if (ViewTake(ViewEvent::Recovered)) {
        Tell(Word::Done, 0, r, Cm(g_peakCms));
        Advance();
    }
}

// ---- the driver ------------------------------------------------------------------------------------------------------------

void DriverTick() {
    const int r = g_round;
    void* const local = Local();
    if (!g_down) {
        if (!Heard(Word::Go, r)) return;
        if (!local || !E::SetMainPlayerRagdollMode(local, true, false, false)) {
            Invalid("the game's ragdoll verb did not run on the driving peer");
            return;
        }
        g_down = true;
        g_downMs = NowMs();
        return;
    }
    const bool rag = LocalRagdolling();
    if (rag) g_ragSeen = true;
    if (!g_ragSeen) {
        if (NowMs() - g_downMs > kTakeBoundMs) Invalid("the game's ragdoll verb ran and the local player never fell");
        return;
    }
    // The fall ends on the viewer's word (the settled event).
    if (rag && !g_upIssued && Heard(Word::Enough, r)) {
        g_upIssued = true;
        const bool ok = E::ForceMainPlayerGetUp(local);
        Fact("round %d: got up (forceGetUp ok=%d) after the viewer's enough", r, ok ? 1 : 0);
    }
    if (!rag && Heard(Word::Done, r)) Advance();
}

}  // namespace

void PushTick() {
    if (g_round > kRounds || (!IsDriver() && !IsViewer())) return;
    if (g_startMs == 0) g_startMs = NowMs();
    if (g_round == 0) {
        if (!Ready()) {
            if (NowMs() - g_startMs > kReadyBoundMs) Invalid("the two peers were never both ready");
            return;
        }
        if (!g_assetOk) {
            if (!CheckAsset()) return;
            g_assetOk = true;
            // The sender stays down until the viewer's word, so the game's own auto get-up is off on the driver.
            if (IsDriver() && !SetAutoGetup(false)) return;
            Tell(Word::Ready, IsHost() ? 1 : 0, 0);
            Fact("ready: the world is up, the asset is prepared");
        }
        if (Heard(Word::Ready, 0)) StartRound(1);
        return;
    }
    if (IsDriver()) DriverTick();
    else ViewerTick();
}

void PushReset() {
    // The pin is this session's; it is given back so a later arm or run reads the host's own value.
    if (g_plushSaved && IsHost()) ::coop::config::SetForSession(::coop::config_registry::rows::world_ragdoll_plush, g_plushOrig ? "1" : "0");
    g_plushSaved = false;
    g_round = 0;
    g_startMs = g_roundMs = g_downMs = g_stageMs = g_prevMs = 0;
    g_assetOk = g_armed = g_down = g_ragSeen = g_upIssued = g_stageTried = g_haveBase = false;
    g_maxMoveCm = g_peakCms = 0.f;
    g_bodyShortCm = -1.f;
}

}  // namespace coop::dev::ragdoll_body_drill::detail
