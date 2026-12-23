// coop/dev/detector_drill.cpp -- see coop/dev/detector_drill.h.

#include "coop/dev/detector_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_marker.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/props/detector_sync.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/devices/metal_detector.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/facts/function_row.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <string>

namespace coop::dev::detector_drill {
namespace {

namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace sg = ue_wrap::script_gate;
namespace MD = ue_wrap::metal_detector;
namespace DM = coop::dev::drill_marker;
namespace RV = coop::rig_verdict;

UE_FACT_FN(kRowCheck, "dev.detector_drill", L"comp_metalDetector_C", L"checkRadius", Declared);
constexpr int kTag = 0x4D444452;   // 'MDDR'
constexpr const char* kHead = "[DETECTOR-DRILL] ";
constexpr uint32_t kChecks = 12;                   // the client's own checks that end its run
constexpr auto kBound = std::chrono::seconds(240); // INVALID bound of a phase: an event that did not come
constexpr float kNearCm = 200.f;                   // the forged check's hit from the client's body: within the host's reach
constexpr float kFarCm = 5000.f;                   // ... and beyond it
constexpr uint32_t kCannotRun = 0x80000000u;       // the marker's token when the client's detector could not be run
constexpr uint32_t kGo = 1;                        // the host's marker to the client: its body of the client is up

enum class Arm : uint8_t { Off, Pulse, Forged };

Arm CurrentArm() {
    static const Arm arm = [] {
        const std::string v = coop::config::ResolveEnum(coop::config_registry::rows::detector_drill);
        return v == "pulse" ? Arm::Pulse : v == "forged" ? Arm::Forged : Arm::Off;
    }();
    return arm;
}

const char* ArmName() { return CurrentArm() == Arm::Forged ? "forged" : "pulse"; }

using Clock = std::chrono::steady_clock;
bool g_ended = false;
bool g_started = false;
Clock::time_point g_since{};

bool Over() { return Clock::now() - g_since > kBound; }

// ---- the client ---------------------------------------------------------------------------------

uint32_t g_checks = 0;       // this player's own detector's checks: asked of the host (coop/props/detector_sync), or seen at
                             // their POST by this drill's own watch under detector_ask_off
bool g_watched = false;
bool g_running = false;

void OnCheckPost(const sg::Call& c) {
    if (c.tag == kTag && c.object && R::OuterOf(c.object) == coop::players::Registry::Get().Local()) ++g_checks;
}

bool WorldUp() {
    return coop::players::Registry::Get().Local() && coop::net_pump::HasAnnouncedWorldReady() &&
           coop::join_progress::CurrentPhase() == coop::join_progress::Phase::Idle;
}

// The client cannot run its half: said to the host, which ends INVALID at once.
void CannotRun(N::Session& s, const char* why) {
    g_ended = true;
    UE_LOGW("%sthe client cannot run the drill: %s", kHead, why);
    DM::Send(s, DM::Tag::kDetector, kCannotRun);
}

// One found check, at `distCm` from this player's body along X: the lane's own sender sends only what the game wrote, and no
// item is buried in front of the player, so the drill makes the check the game would have written and sends it through the
// lane's own encoder.
bool SendForged(N::Session& s, float distCm) {
    ue_wrap::FVector me{};
    void* const pawn = coop::players::Registry::Get().Local();
    if (!pawn || !ue_wrap::engine::TryGetActorLocation(pawn, me)) return false;
    MD::Check check;
    check.found = true;
    check.hit = ue_wrap::FVector{me.X + distCm, me.Y, me.Z};
    check.normal = ue_wrap::FVector{0.f, 0.f, 1.f};
    check.powr = 200.f / 255.f;
    N::DetectorPulsePayload p{};
    coop::detector_sync::EncodeCheck(check, p);
    return s.SendReliable(N::ReliableKind::DetectorPulse, &p, sizeof(p));
}

void ClientTick(N::Session& s) {
    if (g_ended || !WorldUp()) return;
    if (!g_started) {
        // The host's go: its body of this player is up (the host's own bound ends the run when it never comes).
        if (DM::Count(DM::Tag::kDetector) == 0) return;
        g_started = true;
        g_since = Clock::now();
        UE_LOGI("%sarmed on the client, arm %s: the host has this player's body", kHead, ArmName());
    }
    if (!g_watched) {
        g_watched = sg::WatchName(kRowCheck, kTag, nullptr, &OnCheckPost);
        if (!g_watched) CannotRun(s, "the drill's watch on the detector's check was refused");
        return;
    }
    void* const comp = MD::PlayerComponent(coop::players::Registry::Get().Local());
    if (!g_running) {
        if (!comp) {
            if (Over()) CannotRun(s, "this player has no live metal detector component");
            return;
        }
        if (!MD::SetActive(comp, true)) return CannotRun(s, "activateDetector did not run");
        g_running = true;
        g_since = Clock::now();
        UE_LOGI("%sthe client's own detector is on", kHead);
        return;
    }
    g_checks = (std::max)(g_checks, coop::detector_sync::Stats().asked);
    if (g_checks < kChecks) {
        if (Over()) {
            if (comp) MD::SetActive(comp, false);
            CannotRun(s, "no twelve checks ran: the detector does not tick or the watch is not live");
        }
        return;
    }
    if (comp) MD::SetActive(comp, false);
    if (!SendForged(s, CurrentArm() == Arm::Pulse ? kNearCm : kFarCm)) return CannotRun(s, "the forged check was not sent");
    const uint32_t sent = coop::detector_sync::Stats().sent + coop::detector_sync::Stats().asked;
    g_ended = true;
    UE_LOGI("%sthe client's detector checked %u times, its lane sent %u; one forged check %s sent; the marker follows", kHead,
            g_checks, sent, CurrentArm() == Arm::Pulse ? "near" : "far");
    DM::Send(s, DM::Tag::kDetector, ((g_checks & 0x7FFFu) << 16) | (sent & 0xFFFFu));
}

// ---- the host -----------------------------------------------------------------------------------

// Slot 1's body on this host: the puppet the host spawns for the client some seconds after the slot's world is ready. Its
// checks' beeps need it, and a found check is refused by reach without it.
bool ClientBodyUp() {
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(1);
    void* const body = rp && rp->valid() ? rp->GetActor() : nullptr;
    return body && R::IsLive(body);
}

void HostTick(N::Session& s) {
    if (g_ended) return;
    if (!g_started) {
        if (g_since == Clock::time_point{}) g_since = Clock::now();
        if (!ClientBodyUp()) {
            if (Over()) {
                g_ended = true;
                RV::Say("detector", RV::Outcome::Invalid, "arm %s: the client's body did not appear on the host within %lld s",
                        ArmName(), static_cast<long long>(kBound.count()));
            }
            return;
        }
        // The client runs its detector from this marker on, so every check it makes lands on a host that has its body.
        if (!DM::SendToSlot(s, 1, DM::Tag::kDetector, kGo)) {
            if (Over()) {
                g_ended = true;
                RV::Say("detector", RV::Outcome::Invalid, "arm %s: the go marker could not be sent to the client within %lld s",
                        ArmName(), static_cast<long long>(kBound.count()));
            }
            return;
        }
        g_started = true;
        g_since = Clock::now();
        UE_LOGI("%sarmed on the host, arm %s: the client's body is up", kHead, ArmName());
    }
    if (DM::Count(DM::Tag::kDetector) == 0) {
        if (Over()) {
            g_ended = true;
            RV::Say("detector", RV::Outcome::Invalid, "arm %s: no marker from the client within %lld s", ArmName(),
                    static_cast<long long>(kBound.count()));
        }
        return;
    }
    g_ended = true;
    const uint32_t token = DM::Last(DM::Tag::kDetector);
    if (token & kCannotRun) {
        RV::Say("detector", RV::Outcome::Invalid, "arm %s: the client could not run its detector (see its log)", ArmName());
        return;
    }
    const uint32_t checks = (token >> 16) & 0x7FFFu, sent = token & 0xFFFFu;
    const coop::detector_sync::Counts c = coop::detector_sync::Stats();
    const uint32_t expected = checks + (CurrentArm() == Arm::Pulse ? 1u : 0u);
    // A client's check is an ask the host answers by its own check; the forged pulse is applied as a pulse.
    if (c.applied + c.answered < expected) {
        RV::Say("detector", RV::Outcome::Fail, "arm %s: the client's detector checked %u times (its lane sent %u) and the host answered %u and applied %u of the %u expected",
                ArmName(), checks, sent, c.answered, c.applied, expected);
        return;
    }
    if (CurrentArm() == Arm::Pulse) {
        if (c.shown < 1 || c.refusedReach + c.refusedRate != 0 || c.beeps < 1) {
            RV::Say("detector", RV::Outcome::Fail, "arm pulse: %u applied, but pulse effects %u (want 1), beeps %u (want 1 or more), refused %u (want 0)",
                    c.applied, c.shown, c.beeps, c.refusedReach + c.refusedRate);
            return;
        }
    } else if (c.refusedReach < 1 || c.shown != 0) {
        RV::Say("detector", RV::Outcome::Fail, "arm forged: the host refused %u forged checks (want 1) and showed %u pulse effects (want 0)",
                c.refusedReach, c.shown);
        return;
    }
    // Every one of the client's own checks is the host's: asked, run here and answered (red detector_ask_off: played).
    if (c.answered < checks) {
        RV::Say("detector", RV::Outcome::Fail, "arm %s: the host answered %u of the client's %u checks (want all: the check is the host's)",
                ArmName(), c.answered, checks);
        return;
    }
    RV::Say("detector", RV::Outcome::Pass, "arm %s: %u client checks applied (its lane sent %u, the host answered %u), pulse effects %u, beeps %u, refused %u by reach and %u by rate",
            ArmName(), checks, sent, c.answered, c.shown, c.beeps, c.refusedReach, c.refusedRate);
}

}  // namespace

void Tick(N::Session* session) {
    if (CurrentArm() == Arm::Off || g_ended || !session || !session->running() || !session->connected()) return;
    static const bool s_enabled = (DM::Enable(), true);
    (void)s_enabled;
    if (session->role() == N::Role::Host) HostTick(*session);
    else ClientTick(*session);
}

}  // namespace coop::dev::detector_drill
