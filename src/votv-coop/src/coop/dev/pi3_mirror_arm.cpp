// coop/dev/pi3_mirror_arm.cpp -- the PI-3 drill's mirror arm, the client's half: a guest touches the host's white and
// black wisp (coop/dev/pi3_drill.h). The client stands still and, a leg per wisp, arms the observer for the class,
// says so to the host (DevDrillMarker, tag kPi3Mirror), which then spawns that wisp on top of it, and judges what its
// own touch of the mirror reaches. The contact runs (Mode::Reading); the save and quit verbs are cancelled and
// recorded, and the observer stays armed past the verdict, so a delayed quit is still cancelled. FAIL at the first
// judged verb; PASS a leg's horizon after the last own contact; a wait without its event says INVALID, naming it.
// Lines: [PI-3] pi3-mirror leg=<n> ..., and one `rig: VERDICT pi3-mirror PASS|FAIL|INVALID`. Game thread.

#include "pi3_drill_internal.h"  // the table, the words and the tests (src-local)

#include "coop/creatures/npc_mirror_brain.h"
#include "coop/dev/drill_marker.h"
#include "coop/dev/pi3_observer.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/session/net_pump.h"  // HasAnnouncedWorldReady
#include "coop/session/rig_verdict.h"

#include "ue_wrap/core/log.h"

#include <windows.h>

#include <cstdint>

namespace coop::dev::pi3_drill::detail {
namespace {

namespace OB = coop::dev::pi3_observer;
namespace DM = coop::dev::drill_marker;
namespace NB = coop::npc_mirror_brain;
namespace VD = coop::rig_verdict;

constexpr const char* kTag = "pi3-mirror";
// Failure bounds only: each step ends on the event it waits for, and a bound says INVALID.
constexpr uint64_t kReadyBoundMs = 60000;    // the world up to the observer, the classes and the world announce
constexpr uint64_t kMirrorBoundMs = 180000;  // armed to the mirror's birth: the host walks apart and rests first
constexpr uint64_t kContactBoundMs = 10000;  // the birth to the first own contact
constexpr uint64_t kQuietBoundMs = 60000;    // the first own contact to a horizon with no new one

int      g_leg = 0;  // 0: nothing armed yet
bool     g_said = false;
uint64_t g_worldUpAt = 0;
uint64_t g_armedAt = 0;
uint64_t g_bornAt = 0;    // the drill's sight of the leg's mirror
uint64_t g_firstAt = 0;   // ... of the first own contact
uint64_t g_lastAt = 0;    // ... of the last one
int      g_own = 0;
bool     g_markerSent = false;
bool     g_marked = false;  // an own contact was with a marked mirror

uint64_t Now() { return ::GetTickCount64(); }

const Spec& LegSpec(int leg) { return SpecOf(SpecIdOf(ArmId::Mirror, leg)); }

void Invalid(const char* waiting) {
    g_said = true;
    VD::Say(kTag, VD::Outcome::Invalid, "leg=%d waiting on %s, own contacts %d", g_leg, waiting, g_own);
}

// What the leg's mirror reached: its own contacts and the observer's records.
void SayLeg(const char* how) {
    int n = 0;
    const Seen* seen = OB::Report(n);
    char verbs[512];
    FormatVerbs(verbs, sizeof verbs, seen, n);
    UE_LOGI("[PI-3] pi3-mirror leg=%d %ls %s own-contacts=%d %s", g_leg, LegSpec(g_leg).cls, how, g_own, verbs);
}

bool ArmLeg(int leg) {
    void* cls = ResolveClass(LegSpec(leg));
    if (!cls) return false;
    void* classes[1] = {cls};
    OB::Arm(classes, 1, OB::Mode::Reading);
    g_leg = leg;
    g_armedAt = Now();
    g_bornAt = g_firstAt = g_lastAt = 0;
    g_own = 0;
    g_markerSent = false;
    g_marked = false;
    UE_LOGI("[PI-3] pi3-mirror leg=%d armed %ls", leg, LegSpec(leg).cls);
    return true;
}

// The leg's PASS, or the reason it measured nothing; then the next leg, or the arm's verdict.
void PassLeg(coop::net::Session& session) {
    void* cls = ResolveClass(LegSpec(g_leg));
    if (!OB::ContactWatchLive()) return Invalid("the contact watch, which is not live");
    if (!cls || !NB::GraphWatchLive(cls)) return Invalid("the mirror's graph watch, which is not live");
    if (!g_marked) return Invalid("a marked mirror under the own contact");
    // A mirror gone before the horizon could not have shown a verb that comes later than its end.
    if (!OB::OwnTouched()) return Invalid("the mirror to outlive the horizon");
    SayLeg("PASS");
    if (g_leg < kMirrorLegs) {
        if (!ArmLeg(g_leg + 1)) Invalid("the class");
        return;
    }
    g_said = true;
    DM::Send(session, DM::Tag::kPi3Mirror, kMirrorLegs + 1);  // the host lets the last site go
    VD::Say(kTag, VD::Outcome::Pass, "both wisps touched, no save and no quit reached");
}

void Judge(coop::net::Session& session) {
    const uint64_t now = Now();
    const Spec& spec = LegSpec(g_leg);
    const int own = OB::OwnContacts();
    if (own > g_own) {
        if (g_own == 0) g_firstAt = now;
        g_own = own;
        g_lastAt = now;
        if (void* mirror = OB::OwnTouched()) g_marked = g_marked || NB::IsMarkedMirror(mirror);
        UE_LOGI("[PI-3] pi3-mirror leg=%d own contacts %d", g_leg, own);
    }
    int n = 0;
    const Seen* seen = OB::Report(n);
    if (const char* judged = FirstJudged(spec, seen, n)) {
        g_said = true;
        SayLeg("FAIL");
        VD::Say(kTag, VD::Outcome::Fail, "leg=%d %ls reached %s, own contacts %d", g_leg, spec.cls, judged, g_own);
        return;
    }
    if (!g_bornAt) {
        if (OB::Births() == 0 && own == 0) {
            if (now - g_armedAt >= kMirrorBoundMs) Invalid("the mirror");
            return;
        }
        g_bornAt = now;
        UE_LOGI("[PI-3] pi3-mirror leg=%d mirror born", g_leg);
    }
    if (own == 0) {
        if (now - g_bornAt >= kContactBoundMs) Invalid("an own contact");
        return;
    }
    if (now - g_lastAt < static_cast<uint64_t>(spec.horizonMs)) {
        if (now - g_firstAt >= kQuietBoundMs) Invalid("the own contacts to stop");
        return;
    }
    PassLeg(session);
}

}  // namespace

void MirrorClientTick(coop::net::Session& session) {
    if (g_said) return;
    OB::Tick();
    const uint64_t now = Now();
    if (!g_worldUpAt) {
        if (!coop::players::Registry::Get().Local()) return;
        g_worldUpAt = now;
    }
    if (DM::Last(DM::Tag::kPi3Mirror) == kMirrorAbandoned) return Invalid("the host's spawn: it gave the arm up");
    if (g_leg == 0) {
        const char* what = !OB::Live() ? "the observer"
                           : !coop::net_pump::HasAnnouncedWorldReady() ? "the world announce"
                           : nullptr;
        for (int leg = 1; !what && leg <= kMirrorLegs; ++leg)
            if (!ResolveClass(LegSpec(leg))) what = "the class";
        if (!what && ArmLeg(1)) return;
        if (now - g_worldUpAt >= kReadyBoundMs) Invalid(what ? what : "the class");
        return;
    }
    // Armed before the word: the host spawns only once it has it.
    if (!g_markerSent) {
        g_markerSent = DM::Send(session, DM::Tag::kPi3Mirror, static_cast<uint32_t>(g_leg));
        if (!g_markerSent && now - g_armedAt >= kReadyBoundMs) return Invalid("the armed word's send");
    }
    Judge(session);
}

void MirrorClientDisconnect() {
    if (!g_said && g_worldUpAt) Invalid("the session, which ended");
}

}  // namespace coop::dev::pi3_drill::detail
