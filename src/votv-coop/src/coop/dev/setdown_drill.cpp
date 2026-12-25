// coop/dev/setdown_drill.cpp -- see coop/dev/setdown_drill.h. The entry and what both halves share.

#include "coop/dev/setdown_drill.h"

#include "setdown_drill_detail.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/session.h"
#include "coop/player/roster.h"
#include "coop/session/rig_verdict.h"

#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_physics.h"

#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <cstring>

namespace coop::dev::setdown_drill {
namespace detail {
namespace {
bool g_over = false;
char g_lastWait[2][160] = {};   // the last wait said, per peer role (host, client)
}  // namespace

bool HeldCase() {
    static const bool on = coop::config::ResolveFlag(::coop::config_registry::rows::setdown_held);
    return on;
}

bool Over() { return g_over; }
void Rearm() {
    g_over = false;
    g_lastWait[0][0] = g_lastWait[1][0] = '\0';
}

float DistanceAtPropHeight(void* character, void* prop, float propMidZ) {
    namespace E = ue_wrap::engine;
    ue_wrap::FVector at{};
    if (!E::TryGetActorLocation(character, at)) return -1.f;
    const float half = E::GetActorCharacterHalfHeight(character);
    const ue_wrap::FVector from{at.X, at.Y, std::clamp(propMidZ, at.Z - half, at.Z + half)};
    return E::GetComponentDistanceToCollision(ue_wrap::prop::GetStaticMesh(prop), from);
}

void Wait(char who, const char* fmt, ...) {
    char what[160];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(what, sizeof(what), fmt, ap);
    va_end(ap);
    char* last = g_lastWait[who == 'H' ? 0 : 1];
    if (std::strcmp(last, what) == 0) return;
    std::snprintf(last, sizeof(g_lastWait[0]), "%s", what);
    UE_LOGI("[SETDOWN-DRILL] [%c] waiting for %s", who, what);
}

void Invalid(char who, const char* fmt, ...) {
    if (g_over) return;
    g_over = true;
    char why[300];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(why, sizeof(why), fmt, ap);
    va_end(ap);
    UE_LOGW("[SETDOWN-DRILL] [%c] INVALID %s", who, why);
    coop::rig_verdict::Say(kTag, coop::rig_verdict::Outcome::Invalid, "%s", why);
}

}  // namespace detail

bool IsEnabled() {
    static const bool on = coop::config::ResolveFlag(::coop::config_registry::rows::setdown_drill);
    return on;
}

void Tick(coop::net::Session* session) {
    if (!IsEnabled() || !session || !session->connected() || detail::Over()) return;
    if (coop::roster::LocalIsHost()) detail::host::Tick(*session);
    else detail::client::Tick(*session);
}

void OnDisconnect() {
    detail::host::Reset();
    detail::client::Reset();
    detail::Rearm();
}

}  // namespace coop::dev::setdown_drill
