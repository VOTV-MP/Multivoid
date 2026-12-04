// coop/dev/shots_drill.cpp -- see coop/dev/shots_drill.h. The arm table, the verdict lines, the chat lines and the tick that
// hands each peer its half by its role.

#include "coop/dev/shots_drill.h"

#include "shots_drill_detail.h"  // co-located private header (src tree, not include/)

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"

#include "ue_wrap/core/log.h"

#include <cstdarg>
#include <cstdio>
#include <string>

namespace coop::dev::shots_drill {
namespace detail {
namespace {

constexpr Spec kSpecs[] = {
    {"pistol", Arm::Pistol, 1, L"fungun_pistol", L"prop_funGun_pistol_C", L"/Game/objects/prop_funGun_pistol.prop_funGun_pistol_C",
     3, Show::Trace, nullptr, false, false},
    {"crossbow", Arm::Crossbow, 4, L"fungun_crossbow", L"prop_funGun_crossbow_C",
     L"/Game/objects/prop_funGun_crossbow.prop_funGun_crossbow_C", 1, Show::Copy, L"crossbowBolt_C", false, false},
    {"rpg", Arm::Rpg, 5, L"fungun_rpg", L"prop_funGun_rpg_C", L"/Game/objects/prop_funGun_rpg.prop_funGun_rpg_C", 1,
     Show::Copy, L"prop_rocket_C", true, true},
    {"shotgun", Arm::Shotgun, 2, L"fungun_shotgun", L"prop_funGun_shotgun_C",
     L"/Game/objects/prop_funGun_shotgun.prop_funGun_shotgun_C", 1, Show::Trace, nullptr, false, false},
    {"sticky", Arm::Sticky, 6, L"fungun_sticky", L"prop_funGun_stickyLauncher_C",
     L"/Game/objects/prop_funGun_stickyLauncher.prop_funGun_stickyLauncher_C", 1, Show::Planted, nullptr, false, false},
};

void Say(bool warn, const char* fmt, va_list ap) {
    char buf[320];
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    if (warn) UE_LOGW("[SHOTS-DRILL] %s", buf);
    else UE_LOGI("[SHOTS-DRILL] %s", buf);
}

}  // namespace

const Spec* Active() {
    static const Spec* s = [] {
        const std::string v = coop::config::ResolveEnum(::coop::config_registry::rows::shots_drill);
        for (const Spec& sp : kSpecs)
            if (v == sp.name) return &sp;
        return static_cast<const Spec*>(nullptr);
    }();
    return s;
}

void Info(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    Say(false, fmt, ap);
    va_end(ap);
}

void Warn(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    Say(true, fmt, ap);
    va_end(ap);
}

void Fail(const char* role, const Spec& sp, const char* fmt, ...) {
    char why[240];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(why, sizeof(why), fmt, ap);
    va_end(ap);
    Warn("FAIL %s arm=%s %s", role, sp.name, why);
}

void Invalid(const char* role, const Spec& sp, const char* fmt, ...) {
    char why[240];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(why, sizeof(why), fmt, ap);
    va_end(ap);
    Warn("ABANDONED INVALID %s arm=%s %s", role, sp.name, why);
}

bool Past(Clock::time_point t, std::chrono::seconds bound) { return Clock::now() - t >= bound; }

std::string WatcherReadyLine(const Spec& sp) { return std::string("shots-drill watcher-ready ") + sp.name; }
std::string HostReadyLine(const Spec& sp) { return std::string("shots-drill host-ready ") + sp.name; }
std::string HostDonePrefix(const Spec& sp) { return std::string("shots-drill host-done ") + sp.name + " "; }

}  // namespace detail

void Tick(coop::net::Session* s) {
    const detail::Spec* sp = detail::Active();
    if (!sp || !s) return;
    if (s->role() == coop::net::Role::Host) {
        if (s->connected()) detail::HostTick(*s, *sp);
        return;
    }
    if (!s->running() || s->role() != coop::net::Role::Client) return;
    const uint8_t slot = coop::players::Registry::Get().LocalPeerId();
    if (slot == detail::kShooterSlot) detail::ShooterTick(*sp);
    else if (slot == detail::kWatcherSlot) detail::WatcherTick(*sp);
}

void OnDisconnect() {
    detail::HostReset();
    detail::ShooterReset();
    detail::WatcherReset();
}

}  // namespace coop::dev::shots_drill
