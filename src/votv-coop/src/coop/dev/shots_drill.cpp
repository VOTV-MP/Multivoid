// coop/dev/shots_drill.cpp -- see coop/dev/shots_drill.h. The arm table, the verdict lines, the chat lines and the tick that
// hands each peer its half by its role.

#include "coop/dev/shots_drill.h"

#include "shots_drill_detail.h"  // co-located private header (src tree, not include/)

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/session.h"
#include "coop/dev/drill_chat.h"
#include "coop/player/players_registry.h"
#include "coop/shots/shot_counters.h"

#include "ue_wrap/core/log.h"

#include <cstdarg>
#include <cstdio>
#include <string>
#include <vector>

namespace coop::dev::shots_drill {
namespace detail {
namespace {

// The forged arms' reasons are the lane's own texts, written here as the drill's literals: the boundary's for an entry whose
// impulse is past its bound (coop/dispatch/event_dispatch_shots.cpp), the judge's for a report with no gun in the hand.
constexpr Spec kSpecs[] = {
    {"pistol", Arm::Pistol, 1, L"fungun_pistol", L"prop_funGun_pistol_C",
     L"/Game/objects/prop_funGun_pistol.prop_funGun_pistol_C", 3, Show::Trace, nullptr, false, false, nullptr, false},
    {"crossbow", Arm::Crossbow, 4, L"fungun_crossbow", L"prop_funGun_crossbow_C",
     L"/Game/objects/prop_funGun_crossbow.prop_funGun_crossbow_C", 1, Show::Copy, L"crossbowBolt_C", false, false, nullptr,
     false},
    {"rpg", Arm::Rpg, 5, L"fungun_rpg", L"prop_funGun_rpg_C", L"/Game/objects/prop_funGun_rpg.prop_funGun_rpg_C", 1,
     Show::Copy, L"prop_rocket_C", true, true, nullptr, false},
    {"shotgun", Arm::Shotgun, 2, L"fungun_shotgun", L"prop_funGun_shotgun_C",
     L"/Game/objects/prop_funGun_shotgun.prop_funGun_shotgun_C", 1, Show::Trace, nullptr, false, false, nullptr, false},
    {"sticky", Arm::Sticky, 6, L"fungun_sticky", L"prop_funGun_stickyLauncher_C",
     L"/Game/objects/prop_funGun_stickyLauncher.prop_funGun_stickyLauncher_C", 1, Show::Planted, nullptr, false, false, nullptr,
     false},
    // The shooter holds nothing and reports a sticky launcher's shot.
    {"not_holder", Arm::NotHolder, 6, nullptr, nullptr, nullptr, 0, Show::Planted, nullptr, false, false, "gun not held", false},
    // The shooter holds the pistol and reports a shot of it whose one entry carries an impulse of 1e9.
    {"impact_over", Arm::ImpactOver, 1, L"fungun_pistol", L"prop_funGun_pistol_C",
     L"/Game/objects/prop_funGun_pistol.prop_funGun_pistol_C", 0, Show::Trace, nullptr, false, false,
     "hit entry impact out of range", false},
    // The crossbow, shot once with the first watcher and once after a new one has joined.
    {"join", Arm::Join, 4, L"fungun_crossbow", L"prop_funGun_crossbow_C",
     L"/Game/objects/prop_funGun_crossbow.prop_funGun_crossbow_C", 1, Show::Copy, L"crossbowBolt_C", false, false, nullptr, true},
    // The shooter holds nothing, reports a pistol shot at the host's creature (refused: no gun held) and names that shot in
    // a ShotHit with one real entry: the entry is refused as the refused shot's.
    {"forged_key", Arm::ForgedKey, 1, nullptr, nullptr, nullptr, 0, Show::Trace, nullptr, false, false, "gun not held", false,
     "shot refused"},
    // The shooter holds the pistol and reports one shot with two real entries against the creature: the pistol counts one hit
    // a shot, so the second is refused as over the shot. The shot is judged and cued like the pistol arm's.
    {"extra_hits", Arm::ExtraHits, 1, L"fungun_pistol", L"prop_funGun_pistol_C",
     L"/Game/objects/prop_funGun_pistol.prop_funGun_pistol_C", 1, Show::Trace, nullptr, false, false, nullptr, false,
     "hits over the shot"},
    // The flare gun, which no row of the shot table names: its flare is a prop, born by the gun's own bullet function, so it
    // crosses as a player's birth. No judged shot, no cue; the host counts the birth it accepts and the watcher the prop.
    {"flare", Arm::Flare, 0, L"fungun_flaregun", L"prop_funGun_flaregun_C",
     L"/Game/objects/prop_funGun_flaregun.prop_funGun_flaregun_C", 1, Show::Prop, nullptr, false, false, nullptr, false},
    // The fireball gun level 15 m ahead: the host makes the fireball, a world actor the watcher sees as a mirror in flight, and
    // its own blast, captured on the host and applied on the watcher; the shooter's own is dissolved at the host's confirm.
    {"fireball", Arm::Fireball, 8, L"fungun_fireballgun", L"prop_funGun_fireballgun_C",
     L"/Game/objects/prop_funGun_fireballgun.prop_funGun_fireballgun_C", 1, Show::Made, L"fireball_C", false, false, nullptr,
     false, nullptr, Use::Gun, true, false, true},
    // The hosted arms (coop/shots/shot_hosted.h). Each item's hand row is its class default's own name.
    {"kavotia", Arm::Kavotia, 9, nullptr, L"prop_funGun_kavotia_C", L"/Game/objects/prop_funGun_kavotia.prop_funGun_kavotia_C",
     1, Show::Cue, nullptr, false, false, nullptr, false, nullptr, Use::Gun, true},
    {"igetis", Arm::Igetis, 10, nullptr, L"prop_funGun_igetis_C", L"/Game/objects/prop_funGun_igetis.prop_funGun_igetis_C", 1,
     Show::Cue, nullptr, false, false, nullptr, false, nullptr, Use::Gun, true},
    {"doohickey", Arm::Doohickey, 11, nullptr, L"prop_funGun_doohickey_C",
     L"/Game/objects/prop_funGun_doohickey.prop_funGun_doohickey_C", 1, Show::Cue, nullptr, false, false, nullptr, false,
     nullptr, Use::Gun, true},
    {"sonic", Arm::Sonic, 12, nullptr, L"prop_sonicGun_C", L"/Game/objects/prop_sonicGun.prop_sonicGun_C", 1, Show::Cue,
     nullptr, false, false, nullptr, false, nullptr, Use::Hand, true},
    {"erie", Arm::Erie, 13, nullptr, L"prop_erieHold_evil_C", L"/Game/objects/prop_erieHold_evil.prop_erieHold_evil_C", 1,
     Show::Made, L"erieDrag_C", false, false, nullptr, false, nullptr, Use::Hit, true},
    // A plunger thrown level 15 m ahead: the host flies it and the plunger it leaves where it lands stands here.
    {"plunger", Arm::Plunger, 15, nullptr, L"prop_plunger_C", L"/Game/objects/prop_plunger.prop_plunger_C", 1, Show::Made,
     L"prop_plunger_C", false, false, nullptr, false, nullptr, Use::Throw, true},
    // The shooter holds nothing and reports the Erie hold's drag-off: refused as no item held, and the host makes nothing.
    {"hosted_forged", Arm::HostedForged, 13, nullptr, nullptr, nullptr, 0, Show::Made, L"erieDrag_C", false, false, "gun not held",
     false, nullptr, Use::Hit, true},
    // The shooter reports the Erie hold's row three times from an empty hand, one more than its bucket holds: the first two
    // are refused as no item held and the third as 'rate', the bucket's check coming before the holder's.
    {"hosted_rate", Arm::HostedRate, 13, nullptr, nullptr, nullptr, 0, Show::Made, L"erieDrag_C", false, false, "rate",
     false, nullptr, Use::Hit, true},
    // Forged reports of the kavotia row from a shooter that holds the gun: its aim reversed (refused 'not facing'), its origin
    // behind the floor (refused 'no sight'). Each is the single fault its reason names; the host judges and makes nothing.
    {"hosted_dir", Arm::HostedDir, 9, nullptr, L"prop_funGun_kavotia_C",
     L"/Game/objects/prop_funGun_kavotia.prop_funGun_kavotia_C", 0, Show::Cue, nullptr, false, false, "not facing", false,
     nullptr, Use::Gun, true},
    {"hosted_wall", Arm::HostedWall, 9, nullptr, L"prop_funGun_kavotia_C",
     L"/Game/objects/prop_funGun_kavotia.prop_funGun_kavotia_C", 0, Show::Cue, nullptr, false, false, "no sight", false,
     nullptr, Use::Gun, true},
    // The kavotia gun fired while the shooter's READY is off (shots_hosted_ready_off): its body is not cancelled, the shot plays
    // here, nothing is reported and the host judges and makes nothing.
    {"hosted_noready", Arm::HostedNoReady, 9, nullptr, L"prop_funGun_kavotia_C",
     L"/Game/objects/prop_funGun_kavotia.prop_funGun_kavotia_C", 1, Show::Cue, nullptr, false, false, nullptr, false, nullptr,
     Use::Gun, true, false, false, true},
    // The kavotia gun fired at the watcher's own player, which must take the host-made shot's hit once.
    {"hosted_hit", Arm::HostedHit, 9, nullptr, L"prop_funGun_kavotia_C",
     L"/Game/objects/prop_funGun_kavotia.prop_funGun_kavotia_C", 1, Show::Cue, nullptr, false, false, nullptr, false, nullptr,
     Use::Gun, true, true},
    // The effect rows (coop/shots/shot_effect.h): the shooter uses the item once at a target the host staged ahead of its puppet
    // (a raw patty, a box). Its own effect is refused (counted per row) and the host's is made on the host's target. The zero-g
    // arm's watcher takes the look (the emitter) and its mirror holds no component; the disintegrator's box ends by its component.
    {"hosted_cook", Arm::HostedCook, 16, nullptr, L"prop_cookinator_C", L"/Game/objects/prop_cookinator.prop_cookinator_C", 1,
     Show::Cue, nullptr, false, false, nullptr, false, nullptr, Use::Hand, true, false, false, false,
     L"/Game/objects/prop_cookingFood_rawPatty.prop_cookingFood_rawPatty_C", L"prop_cookingFood_rawPatty_C"},
    {"hosted_zerog", Arm::HostedZerog, 17, nullptr, L"prop_zerogun_C", L"/Game/objects/prop_zerogun.prop_zerogun_C", 1, Show::Cue,
     nullptr, false, false, nullptr, false, nullptr, Use::Hand, true, false, false, false, L"/Game/objects/prop_box.prop_box_C",
     L"prop_box_C"},
    {"hosted_disint", Arm::HostedDisint, 18, nullptr, L"prop_arirDisint_C", L"/Game/objects/prop_arirDisint.prop_arirDisint_C", 1,
     Show::Cue, nullptr, false, false, nullptr, false, nullptr, Use::Hand, true, false, false, false,
     L"/Game/objects/prop_box.prop_box_C", L"prop_box_C"},
    // The zero-g gun's row reported with its aim reversed: refused 'not facing', so the host makes no effect.
    {"hosted_effect_dir", Arm::HostedEffectDir, 17, nullptr, L"prop_zerogun_C", L"/Game/objects/prop_zerogun.prop_zerogun_C", 0,
     Show::Cue, nullptr, false, false, "not facing", false, nullptr, Use::Hand, true},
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

std::vector<std::string> WatcherReadyTails(const Spec& sp) {
    std::vector<std::string> tails;
    coop::dev::drill_chat::SeenRestsOf(WatcherReadyLine(sp) + " ", &tails);
    return tails;
}

std::string HostReadyPrefix(const Spec& sp) { return std::string("shots-drill host-ready ") + sp.name; }

std::string HostReadyLine(const Spec& sp, int life) {
    return sp.join ? HostReadyPrefix(sp) + " life=" + std::to_string(life) : HostReadyPrefix(sp);
}

std::string HostDonePrefix(const Spec& sp) { return std::string("shots-drill host-done ") + sp.name + " "; }

std::string HostDoneLife(const Spec& sp, int life) {
    return sp.join ? HostDonePrefix(sp) + "life=" + std::to_string(life) : HostDonePrefix(sp);
}

std::string HostDoneHead(const Spec& sp, int life) { return sp.join ? "life=" + std::to_string(life) + " " : std::string(); }

std::string HostTargetPrefix(const Spec& sp) { return std::string("shots-drill host-target ") + sp.name + " "; }

std::string HostPosePrefix(const Spec& sp, int k) {
    return std::string("shots-drill host-pose ") + sp.name + " " + std::to_string(k) + " ";
}

std::string ShooterDonePrefix(const Spec& sp, int life) {
    return std::string("shots-drill shooter-done ") + sp.name + " " + (sp.join ? "life=" + std::to_string(life) + " " : "");
}

std::string ShooterDoneLine(const Spec& sp, int life, uint64_t sent) {
    return ShooterDonePrefix(sp, life) + "shots=" + std::to_string(sp.shots) + " sent=" + std::to_string(sent);
}

const char* RisenReason(const coop::shots::LaneCounters& now, const coop::shots::LaneCounters& base) {
    for (size_t i = 0; i < now.nReasons; ++i)
        if (now.reasons[i].why && now.reasons[i].n > coop::shots::RefusedFor(base, now.reasons[i].why)) return now.reasons[i].why;
    return "?";
}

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
    if (slot == detail::kShooterSlot) detail::ShooterTick(*s, *sp);
    else if (slot == detail::kWatcherSlot) detail::WatcherTick(*sp);
}

void OnDisconnect() {
    detail::HostReset();
    detail::ShooterReset();
    detail::WatcherReset();
}

}  // namespace coop::dev::shots_drill
