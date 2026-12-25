// coop/dev/ragdoll_body_drill_rounds.cpp -- the arms that fall in rounds (see coop/dev/ragdoll_body_drill.h): body, plush, follow
// and skin. One peer drives a round (it ragdolls through the game's ragdollMode, and gets up on the viewer's "enough", or when the
// game's auto get-up came first; the body arm turns that off), the other judges it (ragdoll_body_drill_view.cpp).
// The words: viewer to driver Go (armed, the skin worn), Risen (the rise judged), Enough (the fall settled and was judged);
// Done (the recover judged) closes the round on both. The host says PASS after the last round closes.

#include "ragdoll_body_drill_detail.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"

#include "coop/player/local_body.h"
#include "coop/player/puppet_drive.h"
#include "coop/player/remote_player.h"

#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_mainplayer.h"

#include <cmath>
#include <string>

namespace coop::dev::ragdoll_body_drill::detail {
namespace {

namespace E = ue_wrap::engine;

constexpr int kBoothRounds = 2;
constexpr uint64_t kReadyBoundMs = 300000, kSkinBoundMs = 60000, kTakeBoundMs = 5000, kMoveAfterRiseMs = 1000;
constexpr float kLandedCm = 100.f;
constexpr const char* kSkins[] = {"kerfur_maid", "walter_v1sc"};  // a builtin skin, then a pak scientist (scientists.pak)
constexpr int kSkinMidRound = 3;  // the skin arm's round in which the sender changes skin after the viewer's rise: to the builtin skin

int g_round = 0;                      // 0: waiting for both peers; 1..Rounds(): the round; past it: done
uint64_t g_startMs = 0, g_roundMs = 0, g_downMs = 0, g_riseHeardMs = 0;
bool g_assetOk = false, g_armed = false, g_prepared = false, g_down = false, g_ragSeen = false, g_upIssued = false, g_moved = false;
bool g_landed = false, g_landTried = false, g_skinAsked = false, g_skinMidAsked = false, g_skinSaved = false;
ue_wrap::FVector g_landAt{};
std::string g_origSkin, g_origBackup;

int Rounds() {
    switch (ArmOf()) {
    case Arm::Body: return 6;
    case Arm::Skin: return 3;  // a builtin skin worn before the fall, a pak skin, then a change during the fall
    default: return 2;         // plush, follow
    }
}

bool DriverIsHost(int round) { return ArmOf() == Arm::Skin ? false : round % 2 == 0; }
bool AmDriver(int round) { return DriverIsHost(round) == IsHost(); }
int DriverSlot(int round) { return DriverIsHost(round) ? 0 : 1; }
int ViewerSlot(int round) { return DriverIsHost(round) ? 1 : 0; }
// The skin worn before the round's fall (the mid-fall round keeps the pak skin of the round before it).
const char* SkinFor(int round) { return kSkins[round == 1 ? 0 : 1]; }

void StartRound(int round) {
    g_round = round;
    g_roundMs = NowMs();
    g_armed = g_prepared = g_down = g_ragSeen = g_upIssued = g_moved = g_skinAsked = g_skinMidAsked = false;
    g_riseHeardMs = 0;
    Fact("round %d of %d: the %s falls, the %s judges", round, Rounds(), DriverIsHost(round) ? "host" : "client",
         DriverIsHost(round) ? "client" : "host");
}

void RestoreSkin() {
    if (g_skinSaved) {
        coop::local_body::RequestSkin(g_origSkin);
        coop::local_body::RequestBackupSkin(g_origBackup);   // a shipped pick writes over it
    }
    g_skinSaved = false;
}

void Advance() {
    if (!CheckHonest()) return;  // a round's own verdict: a clamp in it fails the arm now, not after the later rounds
    if (g_round < Rounds()) {
        StartRound(g_round + 1);
        return;
    }
    g_round = Rounds() + 1;
    RestoreSkin();
    // A rest window no rise reached was never judged: the arm proved nothing about the follow's rest.
    if (ViewRestNeverJudged()) Invalid("rest never reached: no rise of the %s arm had 3 s with the sender at rest", ArmName());
    else if (IsHost()) Pass("%d of %d rises clean (%s)", Rounds(), Rounds(), ArmName());
}

// ---- the viewer ------------------------------------------------------------------------------------------------------------

ViewSpec SpecFor(int round) {
    ViewSpec s;
    s.slot = DriverSlot(round);
    s.plush = ArmOf() == Arm::Plush;
    // The follow arm judges what it exists for, the pull: the body's place at the end. Its body is pulled across 3 m, and that
    // pull is a long write run by design, so the follow's rest is not judged on it; that is the body arm's job.
    s.judgeMotion = !s.plush && ArmOf() != Arm::Follow;
    s.settle = true;
    s.skinMidFall = ArmOf() == Arm::Skin && round == kSkinMidRound;
    s.riseMaxCm = s.plush ? 30.f : -1.f;
    // A live rise: the puppet stood and the body starts where the plush falls from, not a metre above it. The read is the body's
    // pelvis against the streamed pelvis, a plush that is still falling, so it moves with the timing of the rise: green runs read
    // -17 to 71 cm (body 16, 59, 21; skin 16, 19, 32). The feet rule lifts the body by the standing pelvis height above the lying
    // plush, about 95 cm or more (its red read 156). 90 sits above the live spread and under the rule's lift.
    s.riseAboveMaxCm = s.plush ? -1.f : 90.f;
    // Every body arm ends within the follow's own wake distance: under it the follow stops correcting by design.
    s.endMaxCm = static_cast<float>(::coop::config::ResolveInt(::coop::config_registry::rows::ragdoll_follow_wake_cm));
    return s;
}

void ViewerTick() {
    const int r = g_round, driver = DriverSlot(r);
    if (!g_armed) {
        // The skin arm: the puppet wears the skin the sender asked for before the sender falls (a pak skin loads late).
        if (ArmOf() == Arm::Skin && coop::puppet_drive::Puppet(driver).AppliedSkin() != SkinFor(r)) {
            if (NowMs() - g_roundMs > kSkinBoundMs) Invalid("the puppet never wore the skin %s", SkinFor(r));
            return;
        }
        if (!coop::puppet_drive::Puppet(driver).valid() || coop::puppet_drive::Puppet(driver).IsRagdollDisplayed()) return;
        ViewArm(SpecFor(r));
        g_armed = true;
        Tell(Word::Go, driver, r);
        return;
    }
    ViewTick();
    if (Finished()) return;
    if (ViewTake(ViewEvent::Risen)) Tell(Word::Risen, driver, r);
    if (ViewTake(ViewEvent::Enough)) Tell(Word::Enough, driver, r);
    ViewTake(ViewEvent::Ended);
    if (ViewTake(ViewEvent::Recovered)) {
        Tell(Word::Done, driver, r);
        Advance();
    }
}

// ---- the driver ------------------------------------------------------------------------------------------------------------

// What the sender does before it falls: the skin arm wears the round's skin, the body arm's landscape rounds stand on the Landscape
// (once, by the game's own teleport) before the first of them.
bool Prepare(int r) {
    void* const local = Local();
    if (ArmOf() == Arm::Skin) {
        if (!g_skinAsked) {
            g_skinAsked = true;
            if (!g_skinSaved) {
                g_origSkin = coop::local_body::LocalSkinNameCopy();
                g_origBackup = coop::local_body::LocalBackupSkinCopy();
                g_skinSaved = true;
            }
            coop::local_body::RequestSkin(SkinFor(r));
        }
        return true;
    }
    if (ArmOf() != Arm::Body || r <= kBoothRounds || g_landed) return true;
    if (!g_landTried) {
        g_landTried = true;
        if (!local || !LandOnLandscape(local, &g_landAt)) {
            Invalid("no stand on the landscape was found 15 to 20 m from the booth");
            return false;
        }
        Fact("placed on the landscape at (%.0f,%.0f,%.0f)", static_cast<double>(g_landAt.X), static_cast<double>(g_landAt.Y),
             static_cast<double>(g_landAt.Z));
    }
    ue_wrap::FVector at{};
    if (local && E::TryGetActorLocation(local, at) && std::hypot(at.X - g_landAt.X, at.Y - g_landAt.Y) < kLandedCm) g_landed = true;
    return g_landed;
}

void DriverTick() {
    const int r = g_round;
    void* const local = Local();
    if (!g_prepared) {
        g_prepared = Prepare(r);
        if (!g_prepared) return;
    }
    if (!g_down) {
        if (!Heard(Word::Go, r)) return;
        if (!local || !E::SetMainPlayerRagdollMode(local, true, false, false)) {
            Invalid("the game's ragdoll verb did not run on the driving peer");
            return;
        }
        g_down = true;
        g_downMs = NowMs();
        ue_wrap::FVector at{};
        E::TryGetActorLocation(local, at);
        Fact("round %d: ragdolled at (%.0f,%.0f,%.0f)", r, static_cast<double>(at.X), static_cast<double>(at.Y), static_cast<double>(at.Z));
        return;
    }
    const bool rag = LocalRagdolling();
    if (rag) g_ragSeen = true;
    if (!g_ragSeen) {
        if (NowMs() - g_downMs > kTakeBoundMs) Invalid("the game's ragdoll verb ran and the local player never fell");
        return;
    }
    // The follow arm: 1 s after the viewer judged the rise (the arm's own definition), the sender's plush is moved 3 m, once.
    if (g_riseHeardMs == 0 && Heard(Word::Risen, r)) g_riseHeardMs = NowMs();
    // The skin arm's mid-fall leg: the sender changes skin once the viewer has judged the rise, to the builtin skin (it applies at
    // once, where the pak skin loads late), so the swap finds the body still falling.
    if (ArmOf() == Arm::Skin && r == kSkinMidRound && !g_skinMidAsked && rag && g_riseHeardMs != 0) {
        g_skinMidAsked = true;
        coop::local_body::RequestSkin(kSkins[0]);
        Fact("round %d: asked for the skin %s after the viewer's rise", r, kSkins[0]);
    }
    if (ArmOf() == Arm::Follow && !g_moved && rag && g_riseHeardMs != 0 && NowMs() - g_riseHeardMs >= kMoveAfterRiseMs) {
        g_moved = true;
        if (!MovePlushAway()) {
            Invalid("no floor was found 3 m from the sender's plush");
            return;
        }
    }
    // The fall ends on the viewer's word: the viewer says INVALID itself when the fall does not settle in time.
    if (rag && !g_upIssued && Heard(Word::Enough, r)) {
        g_upIssued = true;
        if (!JudgeOutfit(local, coop::local_body::LocalSkinNameCopy(), "own body down")) return;
        const bool ok = E::ForceMainPlayerGetUp(local);
        Fact("round %d: got up (forceGetUp ok=%d) after the viewer's enough", r, ok ? 1 : 0);
    }
    if (!rag && Heard(Word::Done, r)) {
        if (JudgeOutfit(local, coop::local_body::LocalSkinNameCopy(), "own body up")) Advance();
    }
}

}  // namespace

void RoundsTick() {
    if (g_round > Rounds()) return;
    if (g_startMs == 0) g_startMs = NowMs();
    if (g_round == 0) {
        if (!Ready()) {
            if (NowMs() - g_startMs > kReadyBoundMs) Invalid("the two peers were never both ready");
            return;
        }
        if (!g_assetOk) {
            if (!CheckAsset()) return;
            g_assetOk = true;
            // The body and skin arms judge the follow's rest, which needs the sender down until the viewer's word: the game's own
            // auto get-up ends a fall ~4 s after its rise, which can come before the 3 s of rest the window needs.
            // The other arms keep the game's policy.
            const bool autoGetup = ArmOf() != Arm::Body && ArmOf() != Arm::Skin;
            if (!SetAutoGetup(autoGetup)) return;
            Tell(Word::Ready, IsHost() ? 1 : 0, 0);
            Fact("ready: the world is up, the asset is prepared, the auto get-up is %s", autoGetup ? "on" : "off");
        }
        if (Heard(Word::Ready, 0)) StartRound(1);
        return;
    }
    if (AmDriver(g_round)) DriverTick();
    else ViewerTick();
}

void RoundsReset() {
    RestoreSkin();
    g_round = 0;
    g_startMs = 0;
    g_assetOk = g_armed = g_prepared = g_down = g_ragSeen = g_upIssued = g_moved = false;
    g_landed = g_landTried = g_skinAsked = g_skinMidAsked = false;
}

}  // namespace coop::dev::ragdoll_body_drill::detail
