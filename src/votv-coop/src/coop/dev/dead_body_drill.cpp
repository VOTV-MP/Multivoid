// coop/dev/dead_body_drill.cpp -- see coop/dev/dead_body_drill.h.

#include "coop/dev/dead_body_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/session.h"
#include "coop/player/death_revive.h"
#include "coop/player/players_registry.h"
#include "coop/player/puppet_drive.h"
#include "coop/player/remote_player.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"

#include "ue_wrap/actors/puppet.h"
#include "ue_wrap/actors/vitals.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_bones.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/engine/engine_player_verbs.h"

#include <chrono>
#include <cstdint>

namespace coop::dev::dead_body_drill {
namespace {

namespace E = ue_wrap::engine;
namespace RV = coop::rig_verdict;
using coop::players::PuppetLife;

constexpr const char* kTag = "deadbody";
constexpr uint8_t kVictim = 1;
constexpr uint64_t kSeenMs = 8000;     // every viewer asked for has stood here this long before the hit
constexpr uint64_t kLieMs = 4000;      // into the death; the game's own chain keeps the player down about ten
constexpr uint64_t kStandMs = 3000;    // after the revive
constexpr uint64_t kBoundMs = 240000;  // for the death, and again for the revive
constexpr float kStandHeadCm = 30.f;   // a standing head over the body's middle, at the least

enum class Step : uint8_t { Await, Lying, Revive, Standing, Over };

Step     g_step = Step::Await;
uint64_t g_since = 0;      // the step's start
uint64_t g_settled = 0;    // the victim: when the death could first be answered
float    g_stoodZ = 0.f;   // the viewer: the height the body's middle last stood at
bool     g_fell = false;

uint64_t NowMs() {
    return static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
}

void Go(Step step) {
    g_step = step;
    g_since = NowMs();
}

// The other players whose bodies stand here: each has been in the world to send a pose.
int Watching() {
    int n = 0;
    for (int slot = 0; slot < coop::players::kMaxPeers; ++slot)
        if (slot != kVictim && coop::players::Registry::Get().LifeOf(static_cast<uint8_t>(slot)) != PuppetLife::None) ++n;
    return n;
}

void VictimTick(void* local) {
    if (g_step != Step::Await || !local) return;
    bool invinc = true;
    if (!coop::net_pump::IsWorldSettled() || coop::death_revive::ArmReadyAfterPawnMs() < 0 ||
        !E::ReadMainPlayerStartInvinc(local, invinc) || invinc)
        return;
    static const int viewers = static_cast<int>(coop::config::ResolveInt(::coop::config_registry::rows::dead_body_viewers));
    if (Watching() < viewers) return;
    if (!g_settled) g_settled = NowMs();
    if (NowMs() - g_settled < kSeenMs) return;
    Go(Step::Over);
    float maxHealth = 0.f;
    bool ragdoll = false, dead = false;
    const bool hit = ue_wrap::vitals::Read(ue_wrap::vitals::Field::MaxHealth, &maxHealth) && maxHealth > 0.f &&
                     E::InvokeAddPlayerDamage(local, 2.f * maxHealth, /*blood=*/true);
    if (!hit || !E::ReadMainPlayerRagdollState(local, ragdoll, dead) || !dead) {
        RV::Say(kTag, RV::Outcome::Invalid, "the lethal hit killed nobody");
        return;
    }
    UE_LOGI("[DEAD-BODY] slot 1 is dead, fallen=%d", ragdoll ? 1 : 0);
}

// The head of the body the victim's puppet shows here: the falling one while it lies, else its skin's.
bool HeadOf(const coop::RemotePlayer& puppet, ue_wrap::FVector& out) {
    void* mesh = puppet.FlopComponent();
    if (!mesh) mesh = ue_wrap::puppet::GetSkeletalMeshComponent(puppet.GetActor());
    return mesh && ue_wrap::reflection::IsLive(mesh) && E::GetBoneWorldLocationByName(mesh, L"head", out);
}

void ViewerTick(bool host) {
    const uint64_t now = NowMs();
    const PuppetLife life = coop::players::Registry::Get().LifeOf(kVictim);
    const coop::RemotePlayer& puppet = coop::puppet_drive::Puppet(kVictim);
    ue_wrap::FVector body{}, head{};
    const bool read = life != PuppetLife::None && puppet.HasPose() && E::TryGetActorLocation(puppet.GetActor(), body);
    if (g_since == 0) g_since = now;
    switch (g_step) {
    case Step::Await:
        if (read && life == PuppetLife::Alive) g_stoodZ = body.Z;
        if (read && life == PuppetLife::Dead) Go(Step::Lying);
        break;
    case Step::Lying: {
        if (now - g_since < kLieMs) return;
        const bool gotHead = read && life == PuppetLife::Dead && HeadOf(puppet, head);
        if (!gotHead) {
            RV::Say(kTag, RV::Outcome::Invalid, "slot 1's body did not read 4 s into the death");
            Go(Step::Over);
            return;
        }
        const bool shown = puppet.IsRagdollDisplayed();
        g_fell = shown && head.Z < g_stoodZ;
        UE_LOGI("[DEAD-BODY] 4 s dead: the head is %.0f cm over where the middle stood, fall shown=%d",
                static_cast<double>(head.Z - g_stoodZ), shown ? 1 : 0);
        Go(Step::Revive);
        return;
    }
    case Step::Revive:
        if (life == PuppetLife::Alive) Go(Step::Standing);
        break;
    case Step::Standing: {
        if (now - g_since < kStandMs) return;
        const bool gotHead = read && HeadOf(puppet, head);
        const bool shown = puppet.IsRagdollDisplayed();
        const bool stands = gotHead && !shown && head.Z > body.Z + kStandHeadCm;
        UE_LOGI("[DEAD-BODY] 3 s awake: the head is %.0f cm over the middle, fall shown=%d",
                static_cast<double>(head.Z - body.Z), shown ? 1 : 0);
        const bool ok = g_fell && stands;
        if (host || !ok)
            RV::Say(kTag, ok ? RV::Outcome::Pass : RV::Outcome::Fail, "slot 1's body %s while dead and %s once awake",
                    g_fell ? "lay" : "STOOD", stands ? "stood" : "did NOT stand");
        Go(Step::Over);
        return;
    }
    case Step::Over: return;
    }
    if (g_step != Step::Over && now - g_since > kBoundMs) {
        RV::Say(kTag, RV::Outcome::Invalid, g_step == Step::Await ? "slot 1 never died" : "slot 1 never woke");
        Go(Step::Over);
    }
}

}  // namespace

void Tick(coop::net::Session* session) {
    static const bool on = coop::config::ResolveFlag(::coop::config_registry::rows::dead_body_drill);
    if (!on || !session || g_step == Step::Over || !session->connected()) return;
    auto& reg = coop::players::Registry::Get();
    if (reg.LocalPeerId() == kVictim) VictimTick(reg.Local());
    else ViewerTick(session->role() == coop::net::Role::Host);
}

void OnDisconnect() {
    g_step = Step::Await;
    g_since = g_settled = 0;
    g_stoodZ = 0.f;
    g_fell = false;
}

}  // namespace coop::dev::dead_body_drill
