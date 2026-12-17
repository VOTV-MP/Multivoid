// coop/dev/skin_rig_drill.cpp -- see coop/dev/skin_rig_drill.h.

#include "coop/dev/skin_rig_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/net_clock.h"
#include "coop/net/session.h"
#include "coop/player/skin_effects.h"
#include "coop/session/rig_verdict.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/scs_rig.h"

#include <atomic>
#include <cstdint>
#include <cstdio>

namespace coop::dev::skin_rig_drill {
namespace {

namespace RV = coop::rig_verdict;
namespace SR = ue_wrap::scs_rig;

constexpr const char* kVerdict = "skin-rig";
constexpr uint64_t kBoundMs = 300000;   // from the session's start to a built rig

std::atomic<coop::net::Session*> g_session{nullptr};
bool g_done = false;
uint64_t g_startMs = 0;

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

}  // namespace

void Install(coop::net::Session* session) {
    g_session.store(session, std::memory_order_release);
    static bool s_set = false;
    if (On() && !s_set) {
        s_set = true;
        SR::dev::SetSceneCheckOff(coop::config::ResolveFlag(::coop::config_registry::rows::scs_rig_scene_check_off));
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
    if (built == 0) {
        if (coop::net::NowMs() - g_startMs > kBoundMs) Ends(RV::Outcome::Invalid, "no kerfur skin's rig was built here");
        return;
    }
    // The host judges; a client only says a FAIL it saw.
    if (s->role() != coop::net::Role::Host) return;
    if (c.nonSceneSkipped == 0) return Ends(RV::Outcome::Invalid, "the rig's class held no template that is no scene component");
    std::snprintf(why, sizeof(why), "%u rig(s) built; %u non-scene template(s) skipped, none read; %u walk(s) waited on a load",
                  built, c.nonSceneSkipped, c.loadingWaits);
    Ends(RV::Outcome::Pass, why);
}

void OnDisconnect() {
    g_session.store(nullptr, std::memory_order_release);
    g_startMs = 0;
}

}  // namespace coop::dev::skin_rig_drill
