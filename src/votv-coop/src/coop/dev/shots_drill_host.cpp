// coop/dev/shots_drill_host.cpp -- see coop/dev/shots_drill.h. The host's half: it holds the gamemode's gun rule (a client's
// gun runs on the host's world rule), checks that the two clients stand within the cue's range of each other, takes its
// counters, says it is ready in the lobby chat, and then judges at the event: the shot judged under the arm's row with no
// refusal, its cue sent (the rpg: and its blast accepted and its SPENT sent), said in one DONE line.
// The cue is the one thing the host may be told not to do (shots_cue_off): its DONE line then says cue=off, which the
// watcher's half takes as its own FAIL. The host's own check of that knob is that it took effect, no cue sent.
// A forged arm (not_holder, impact_over) is decided at the refusal instead: refused for the arm's reason is PASS, judged is FAIL.
// The join arm runs the stage and the judge twice: the second round begins on a ready line of a new watcher.

#include "shots_drill_detail.h"  // co-located private header (src tree, not include/)

#include "explosion_drill_source.h"  // Guard, Unguard (co-located private header)

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_chat.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/shots/shot_counters.h"
#include "coop/world/explosion_request.h"

#include "ue_wrap/core/types.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace coop::dev::shots_drill::detail {

namespace XD = coop::dev::explosion_drill::detail;
namespace SH = coop::shots;
namespace ER = coop::explosion_request;
namespace DC = coop::dev::drill_chat;

namespace {

enum class HP : uint8_t { Guard, Stage, Judge, Done };

struct Host {
    HP                       phase = HP::Guard;
    Clock::time_point        stageAt{}, judgeAt{};
    SH::LaneCounters         sh0{};
    ER::Counters             er0{};
    bool                     armed = false;  // the chat history is being recorded
    int                      life = 1;       // the join arm's second life is the second watcher's
    std::vector<std::string> sawTails;       // the watcher ready lines' tails the stage has taken (the join arm)
};
Host g_h;

unsigned long long U(uint64_t v) { return static_cast<unsigned long long>(v); }

void Edge(Clock::time_point& t) {
    if (t == Clock::time_point{}) t = Clock::now();
}

// A client's puppet place on this host, once the puppet stands.
bool PuppetAt(uint8_t slot, ue_wrap::FVector& at) {
    coop::RemotePlayer* rp = coop::players::Registry::Get().Puppet(slot);
    return rp && rp->valid() && rp->GetActor() && rp->TryGetLocation(at);
}

void Finish() {
    XD::Unguard();
    g_h.phase = HP::Done;
}

void HostFail(const Spec& sp, const char* fmt, ...) {
    char    why[240];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(why, sizeof(why), fmt, ap);
    va_end(ap);
    Fail("host", sp, "%s", why);
    Finish();
}

// The two clients' places: the watcher must be told of a shot of the shooter's, which is within kCueRangeCm of its origin.
// The default spawn puts both players at one spot, but this reads it. False until both puppets stand; Done with an INVALID
// when they do not stand within range.
bool Staged(const Spec& sp) {
    ue_wrap::FVector shooter{}, watcher{};
    if (!PuppetAt(kShooterSlot, shooter) || !PuppetAt(kWatcherSlot, watcher)) return false;
    const float dx = shooter.X - watcher.X, dy = shooter.Y - watcher.Y, dz = shooter.Z - watcher.Z;
    const float dist = std::sqrt(dx * dx + dy * dy + dz * dz);
    Info("host stage arm=%s shooter=(%.0f,%.0f,%.0f) watcher=(%.0f,%.0f,%.0f) dist=%.0f cm (range %.0f)", sp.name, shooter.X,
         shooter.Y, shooter.Z, watcher.X, watcher.Y, watcher.Z, dist, kCueRangeCm);
    if (dist > kCueRangeCm) {
        Invalid("host", sp, "the watcher stands %.0f cm from the shooter, past the cue's %.0f", dist, kCueRangeCm);
        Finish();
        return false;
    }
    return true;
}

// Whether the watcher said it is ready. The join arm's second life is a new process whose line has a tail the first one's did
// not: a ready line the stage has not taken yet.
bool WatcherSaid(const Spec& sp) {
    if (!sp.join) return DC::SeenHas(WatcherReadyLine(sp));
    for (const std::string& tail : WatcherReadyTails(sp))
        if (std::find(g_h.sawTails.begin(), g_h.sawTails.end(), tail) == g_h.sawTails.end()) return true;
    return false;
}

void Stage(coop::net::Session& s, const Spec& sp) {
    Host& h = g_h;
    Edge(h.stageAt);
    const auto bound = h.life == 1 ? kBound : kRejoinBound;
    if (!s.IsSlotWorldReady(kShooterSlot) || !s.IsSlotWorldReady(kWatcherSlot) || !WatcherSaid(sp)) {
        if (Past(h.stageAt, bound)) {
            Invalid("host", sp, "the two clients and the watcher's ready line never came (shooter ready %d, watcher ready %d)",
                    s.IsSlotWorldReady(kShooterSlot) ? 1 : 0, s.IsSlotWorldReady(kWatcherSlot) ? 1 : 0);
            Finish();
        }
        return;
    }
    if (!Staged(sp)) {
        if (g_h.phase != HP::Done && Past(h.stageAt, bound)) {
            Invalid("host", sp, "a client's puppet never stood");
            Finish();
        }
        return;
    }
    // The shooter fires on this line, so every baseline is taken before it is said.
    h.sh0 = SH::GetCounters();
    h.er0 = ER::GetCounters();
    if (sp.join) h.sawTails = WatcherReadyTails(sp);
    DC::Say(HostReadyLine(sp, h.life));
    h.phase = HP::Judge;
    Info("host ready arm=%s life=%d (gamemode guard held, baseline taken)", sp.name, h.life);
}

// A forged report's verdict, decided at the first counter that moves: refused for the arm's reason is PASS, judged or refused
// for another reason is FAIL. No cue is expected, and the DONE line says so.
void JudgeForged(const Spec& sp) {
    Host& h = g_h;
    Edge(h.judgeAt);
    char text[240] = "";
    switch (ForgedOutcome(sp, SH::GetCounters(), h.sh0, text, sizeof(text))) {
    case Forged::Waiting:
        if (Past(h.judgeAt, kBound)) {
            Invalid("host", sp, "the forged report was neither refused nor judged within the bound");
            Finish();
        }
        return;
    case Forged::Judged:
    case Forged::WrongReason: return HostFail(sp, "%s", text);
    case Forged::Refused: break;
    }
    Info("host DONE PASS arm=%s refused='%s' judged=0", sp.name, sp.refuses);
    DC::Say(HostDonePrefix(sp) + "refused judged=0");
    Finish();
}

// The event is a counter's rise: a refusal fails at once, and the verdict is said at the judged report.
void Judge(const Spec& sp) {
    Host& h = g_h;
    if (sp.refuses) return JudgeForged(sp);
    Edge(h.judgeAt);
    const SH::LaneCounters sh = SH::GetCounters();
    const ER::Counters     er = ER::GetCounters();
    if (sh.refused > h.sh0.refused)
        return HostFail(sp, "a shot message was refused (%s), %llu in all", RisenReason(sh, h.sh0), U(sh.refused - h.sh0.refused));
    for (int r = 0; r < static_cast<int>(ER::Refusal::Count); ++r)
        if (er.refused[r] > h.er0.refused[r])
            return HostFail(sp, "the explosion lane refused a request (%s)", ER::RefusalName(static_cast<ER::Refusal>(r)));
    const uint64_t judged = sh.judged - h.sh0.judged;
    if (judged > static_cast<uint64_t>(sp.shots))
        return HostFail(sp, "judged %llu shots for %llu fire bodies", U(judged), U(static_cast<uint64_t>(sp.shots)));
    if (judged == 0) {
        if (Past(h.judgeAt, kBound)) {
            Invalid("host", sp, "no shot was judged within the bound");
            Finish();
        }
        return;
    }
    // Decided at the judged report: its row, then its cue. A shot judged and cued is one call of the judge.
    if (sh.judgedBy[sp.rowId] <= h.sh0.judgedBy[sp.rowId])
        return HostFail(sp, "a shot was judged under another row than %s's", sp.name);
    static const bool knob = coop::config::ResolveFlag(::coop::config_registry::rows::shots_cue_off);
    const uint64_t cues = sh.cuesSent - h.sh0.cuesSent;
    if (knob && cues != 0) return HostFail(sp, "shots_cue_off is on and %llu cue(s) were sent", U(cues));
    if (!knob && cues == 0) return HostFail(sp, "the shot was judged and no cue was sent (no client within range took it)");
    uint64_t accepted = 0, spent = 0;
    if (sp.blast && !knob) {
        accepted = er.requestsAccepted[0] - h.er0.requestsAccepted[0];
        spent = sh.spentMsgs - h.sh0.spentMsgs;
        if (accepted == 0 || spent == 0) {
            if (Past(h.judgeAt, kBound)) {
                Invalid("host", sp, "the rocket's blast was not accepted and spent within the bound (accepted %llu, spent %llu)",
                        U(accepted), U(spent));
                Finish();
            }
            return;
        }
    }
    Info("host DONE PASS arm=%s judged=%llu cue=%s cues=%llu accepted=%llu spent=%llu life=%d", sp.name, U(judged),
         knob ? "off" : "on", U(cues), U(accepted), U(spent), h.life);
    DC::Say(HostDonePrefix(sp) + HostDoneHead(sp, h.life) + (knob ? "cue=off" : "cue=on") + " judged=" + std::to_string(judged));
    if (sp.join && h.life == 1) {
        // The first shot is done: the next watcher's ready line starts the second life's stage.
        h.life = 2;
        h.phase = HP::Stage;
        h.stageAt = {};
        h.judgeAt = {};
        return;
    }
    Finish();
}

}  // namespace

void HostTick(coop::net::Session& s, const Spec& sp) {
    Host& h = g_h;
    if (!h.armed) {
        h.armed = true;
        DC::SeenHas(WatcherReadyLine(sp));  // arms the chat history before the watcher speaks
    }
    switch (h.phase) {
    case HP::Guard: {
        // Every tick until the gamemode resolves: a member that does not is said once.
        if (XD::Guard(true) == nullptr) h.phase = HP::Stage;
        return;
    }
    case HP::Stage: return Stage(s, sp);
    case HP::Judge: return Judge(sp);
    case HP::Done: return;
    }
}

void HostReset() {
    if (g_h.phase != HP::Done) XD::Unguard();
    g_h = Host{};
}

}  // namespace coop::dev::shots_drill::detail
