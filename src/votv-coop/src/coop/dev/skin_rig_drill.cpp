// coop/dev/skin_rig_drill.cpp -- see coop/dev/skin_rig_drill.h.

#include "coop/dev/skin_rig_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/net_clock.h"
#include "coop/net/session.h"
#include "coop/player/client_model.h"
#include "coop/player/local_body.h"
#include "coop/player/players_registry.h"
#include "coop/player/skin_effects.h"
#include "coop/session/rig_verdict.h"

#include "harness/autotest.h"
#include "ue_wrap/actors/puppet.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/scs_rig.h"

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <string>

namespace coop::dev::skin_rig_drill {
namespace {

namespace RV = coop::rig_verdict;
namespace SR = ue_wrap::scs_rig;
namespace Pup = ue_wrap::puppet;

constexpr const char* kVerdict = "skin-rig";
constexpr uint64_t kBoundMs = 300000;   // from the session's start to a rig built after the waits
constexpr uint32_t kForcedWaits = 6;

std::atomic<coop::net::Session*> g_session{nullptr};
bool g_done = false;
uint64_t g_startMs = 0;
uint32_t g_builtBefore = 0;   // the rigs built while a forced wait was still to come
bool g_waited = false;        // the waits are spent and a rig stands after them: judged a tick later

bool On() {
    static const bool on = coop::config::ResolveFlag(::coop::config_registry::rows::skin_rig_drill);
    return on;
}

void Ends(RV::Outcome o, const char* why) {
    if (o == RV::Outcome::Pass) UE_LOGI("[SKIN-RIG-DRILL] PASS: %s", why);
    else UE_LOGW("[SKIN-RIG-DRILL] %s: %s", o == RV::Outcome::Fail ? "FAIL" : "INVALID", why);
    RV::Say(kVerdict, o, "%s", why);
    g_done = true;
}

// Whether this player's own body wears its skin's mesh: 1 yes, 0 no, -1 while it cannot be read.
int BodyWears() {
    void* const local = coop::players::Registry::Get().Local();
    void* const native = coop::local_body::NativeBodyMesh();
    if (!local || !native) return -1;
    const std::string& skin = coop::local_body::BodySkin();
    void* const want = coop::client_model::IsNativeSkin(skin) ? native : coop::client_model::GetSkinMesh(skin);
    void* const comp = Pup::GetMeshPlayerVisibleComponent(local);
    void* const worn = comp ? Pup::GetComponentSkeletalMeshAsset(comp) : nullptr;
    if (!want || !worn) return -1;
    return worn == want ? 1 : 0;
}

}  // namespace

void StageAtBoot() {
    if (!On()) return;
    if (coop::config::ReadEnv("VOTVCOOP_CAN_EPOCH").empty()) {
        UE_LOGW("skin_rig_drill: no skin is picked outside a process the test rig started");
        return;
    }
    const char* const skin = harness::autotest::IsClientRole() ? "kerfur_omega" : "kerfur_ariral_suit";
    const bool kept = coop::config::WriteIniValue(::coop::config_registry::rows::player_skin, skin);
    UE_LOGI("skin_rig_drill: this player wears %s (written %d)", skin, kept ? 1 : 0);
}

void TickLoad() {
    static bool s_forced = false;
    if (!On() || s_forced) return;
    s_forced = true;
    SR::dev::SetForcedWaits(static_cast<int>(kForcedWaits));
}

void Install(coop::net::Session* session) {
    g_session.store(session, std::memory_order_release);
    static bool s_set = false;
    if (On() && !s_set) {
        s_set = true;
        SR::dev::SetSceneCheckOff(coop::config::ResolveFlag(::coop::config_registry::rows::scs_rig_scene_check_off));
        SR::dev::SetWaitOff(coop::config::ResolveFlag(::coop::config_registry::rows::skin_wait_off));
    }
}

void Tick() {
    if (!On() || g_done) return;
    coop::net::Session* const s = g_session.load(std::memory_order_acquire);
    if (!s || !s->running()) return;
    if (g_startMs == 0) g_startMs = coop::net::NowMs();
    const uint32_t built = coop::skin_effects::RigsBuilt();
    const SR::WalkCounts c = SR::ReadWalkCounts();
    char why[200];
    if (c.nonSceneRead > 0) {
        std::snprintf(why, sizeof(why), "the rig read %u non-scene template(s) at SceneComponent's offsets", c.nonSceneRead);
        return Ends(RV::Outcome::Fail, why);
    }
    if (c.loadingWalked > 0) return Ends(RV::Outcome::Fail, "a rig was built from a class still loading");
    if (c.loadingWaits < kForcedWaits) g_builtBefore = built;
    const bool late = coop::net::NowMs() - g_startMs > kBoundMs;
    if (c.loadingWaits < kForcedWaits || built <= g_builtBefore) {
        if (late) Ends(RV::Outcome::Invalid, "no kerfur skin's rig was built here after the forced waits");
        return;
    }
    // The host judges; a client only says a FAIL it saw.
    if (s->role() != coop::net::Role::Host) return;
    // A tick later: this player's body has been asked again since the last forced wait.
    if (!g_waited) {
        g_waited = true;
        return;
    }
    const int wears = BodyWears();
    if (wears < 0) {
        if (late) Ends(RV::Outcome::Invalid, "this player's body and its skin's mesh did not read");
        return;
    }
    if (wears == 0) return Ends(RV::Outcome::Fail, "this player's body waited for its skin and does not wear it");
    if (c.nonSceneSkipped == 0) return Ends(RV::Outcome::Invalid, "the rig's class held no template that is no scene component");
    std::snprintf(why, sizeof(why), "%u rig(s) built after %u wait(s) on a load, the skin worn; %u non-scene "
                  "template(s) skipped, none read", built, c.loadingWaits, c.nonSceneSkipped);
    Ends(RV::Outcome::Pass, why);
}

void OnDisconnect() {
    g_session.store(nullptr, std::memory_order_release);
    g_startMs = 0;
    g_waited = false;
}

}  // namespace coop::dev::skin_rig_drill
