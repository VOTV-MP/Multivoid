// coop/dev/wisp_drill_guest.cpp -- the wisp drill's guest: it runs the host's commands in order and answers each with
// what it read on its own machine. See coop/dev/wisp_drill.h.

#include "wisp_drill_internal.h"  // what the halves share (src-local)

#include "harness/autotest/meet.h"
#include "harness/session_runtime.h"

#include "coop/creatures/npc_mirror_brain.h"
#include "coop/dev/drill_marker.h"
#include "coop/element/registry.h"
#include "coop/net/end_reason.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"
#include "coop/world/explosion_request.h"
#include "coop/world/explosion_sync.h"
#include "ue_wrap/actors/vitals.h"
#include "ue_wrap/actors/wisp.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_component.h"
#include "ue_wrap/engine/engine_nav.h"
#include "ue_wrap/engine/world_identity.h"
#include "ue_wrap/world/profile.h"

#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

namespace coop::dev::wisp_drill::detail {
namespace {

namespace R = ue_wrap::reflection;
namespace E = ue_wrap::engine;
namespace PS = harness::autotest::peer_signal;
namespace WT = coop::wisp_touch;
namespace NB = coop::npc_mirror_brain;
namespace DM = coop::dev::drill_marker;
namespace W = ue_wrap::wisp;
namespace V = ue_wrap::vitals;

Base g_base;
int g_cmd = 0;  // the command being run

std::string Say(const char* fmt, ...) {
    char text[384];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(text, sizeof text, fmt, args);
    va_end(args);
    return text;
}

bool Aborted() {
    std::string ignored;
    return PS::Peek(AbortName(g_cmd).c_str(), ignored);
}

void* Me() { return coop::players::Registry::Get().Local(); }

// The copy of the host's wisp of class `cls` that carries the element `eid`, or null. Game thread.
void* CopyOf(const std::wstring& cls, uint32_t eid) {
    struct Ctx {
        uint32_t eid;
        void* found;
    } ctx{eid, nullptr};
    if (void* const c = ue_wrap::object_index::ClassByName(cls.c_str()))
        ue_wrap::object_index::ForEachInstance(c, [](void* p, void* obj, int32_t) {
            auto& x = *static_cast<Ctx*>(p);
            if (x.found || !obj || !R::IsLive(obj) || R::NameStartsWith(R::NameOf(obj), L"Default__")) return;
            if (static_cast<uint32_t>(coop::element::Registry::Get().EidForActor(obj)) == x.eid) x.found = obj;
        }, &ctx);
    return ctx.found;
}

uint32_t Applied() {
    const coop::explosion_sync::Counters c = coop::explosion_sync::GetCounters();
    return c.applied[0] + c.applied[1] + c.applied[2];
}
uint64_t Asked() {
    const coop::explosion_request::Counters c = coop::explosion_request::GetCounters();
    return c.requestsSent[0] + c.requestsSent[1] + c.requestsSent[2] + c.requestsSent[3];
}

float Flat(const ue_wrap::FVector& a, const ue_wrap::FVector& b) {
    return std::sqrt((a.X - b.X) * (a.X - b.X) + (a.Y - b.Y) * (a.Y - b.Y));
}

// The host names its place; this player walks 60 m from it by the director.
std::string Stage(const char* args) {
    ue_wrap::FVector host{};
    if (sscanf_s(args, "%f %f %f", &host.X, &host.Y, &host.Z) != 3) return "INVALID the host's place does not parse";
    constexpr float kAwayCm = 6000.f;
    ue_wrap::FVector goal{};
    bool found = false;
    OnGT([&] {
        const float dir[4][2] = {{1.f, 0.f}, {-1.f, 0.f}, {0.f, 1.f}, {0.f, -1.f}};
        for (const auto& d : dir)
            if (!found && E::ProjectToNav(Me(), {host.X + d[0] * kAwayCm, host.Y + d[1] * kAwayCm, host.Z},
                                          {1000.f, 1000.f, 20000.f}, &goal))
                found = true;
    });
    if (!found) return "INVALID no navmesh point 60 m from the host";
    if (!harness::autotest::meet::WalkToPoint(kTag, goal, 300.f, "60 m from the host"))
        return "INVALID the walk 60 m from the host did not finish";
    ue_wrap::FVector at{};
    bool read = false;
    OnGT([&] { read = E::TryGetActorLocation(Me(), at); });
    return read ? Say("ok %.0f %.0f %.0f", at.X, at.Y, at.Z) : std::string("INVALID this player's place did not read");
}

std::string Recover() {
    ue_wrap::FVector at{};
    bool read = false;
    OnGT([&] {
        Heal();
        read = E::TryGetActorLocation(Me(), at);
    });
    return read ? Say("ok %.0f %.0f %.0f", at.X, at.Y, at.Z) : std::string("INVALID this player's place did not read");
}

std::string Find(const char* args) {
    wchar_t cls[64] = {};
    uint32_t eid = 0;
    if (swscanf_s(std::wstring(args, args + std::strlen(args)).c_str(), L"%63ls %u", cls, 64u, &eid) != 2)
        return "INVALID the find command does not parse";
    W::Glow glow{};
    bool gone = false;
    const bool found = Poll("the host's wisp as a copy here", 60, [&] {
        if (Aborted()) return gone = true;
        void* const copy = CopyOf(cls, eid);
        return copy && NB::IsMarkedMirror(copy) && W::ReadGlow(copy, glow);
    });
    if (gone) return "GONE";
    if (!found) return Say("INVALID no marked copy of eid %u appeared here", eid);
    return Say("ok landed=%d opac=%.2f light=%.0f", glow.landed ? 1 : 0, glow.opacity, glow.light);
}

// The host's wisp stands at full glow, so its copy has had its grounded poses: a copy not landed now never will be.
std::string Glow(const char* args) {
    wchar_t cls[64] = {};
    uint32_t eid = 0;
    float opac = 0.f, light = -1.f;
    if (swscanf_s(std::wstring(args, args + std::strlen(args)).c_str(), L"%63ls %u %f %f", cls, 64u, &eid, &opac,
                  &light) != 4)
        return "INVALID the glow command does not parse";
    W::Glow glow{};
    bool read = false, gone = false;
    OnGT([&] {
        void* const copy = CopyOf(cls, eid);
        read = copy && W::ReadGlow(copy, glow);
    });
    if (!read) return "GONE";
    if (!glow.landed)
        return Say("FAIL the host's wisp stands at full glow (opac %.2f light %.0f) and this copy never landed "
                   "(opac %.2f light %.0f)", opac, light, glow.opacity, glow.light);
    const bool rose = Poll("the copy's glow to reach the host's", 30, [&] {
        if (Aborted()) return gone = true;
        void* const copy = CopyOf(cls, eid);
        if (!copy || !W::ReadGlow(copy, glow)) return gone = true;
        return glow.opacity >= opac * 0.95f && (light < 0.f || glow.light >= light * 0.95f);
    });
    if (gone) return "GONE";
    if (!rose)
        return Say("INVALID the copy's glow stayed at opac %.2f light %.0f (the host's %.2f %.0f)", glow.opacity,
                   glow.light, opac, light);
    return Say("ok opac=%.2f light=%.0f", glow.opacity, glow.light);
}

std::string Snapshot() {
    Base b;
    bool ok = false, setting = false;
    OnGT([&] {
        void* const me = Me();
        b.touch = WT::Read();
        b.applied = Applied();
        b.asked = Asked();
        b.punches = Watches().punches.load();
        b.rewinds = Watches().rewinds.load();
        b.saves = Watches().saves.load();
        ok = me && V::Read(V::Field::Health, &b.health) && E::TryGetActorLocation(me, b.pos) &&
             E::ReadCharacterGravityScale(me, b.gravity);
        setting = ue_wrap::profile::ReadSettingsMirrorMode(b.mirrorSetting) &&
                  ue_wrap::profile::ReadPlayerIsMirror(me, b.mirrored);
    });
    if (!ok || !setting) return "INVALID this player's health, place, gravity or mirror setting did not read";
    if (!DataSavHash(b.dataSav)) return "INVALID data.sav did not read";
    g_base = b;
    return Say("ok health=%.0f gravity=%.2f mirror=%d", b.health, b.gravity, b.mirrorSetting ? 1 : 0);
}

// The host's marker stands behind everything it sent before it, so what its earlier words run has run by the next
// game-thread task.
bool MarkerHere(uint32_t token) {
    return Poll("the host's marker", 30, [token] { return DM::Last(DM::Tag::kWisps) == token; });
}

std::string Touched(uint32_t token, bool scene) {
    // A scene may end this guest's session before the marker is read, and a scene begun is a touch that ran.
    if (!Poll("the host's marker", 30, [&] {
            return DM::Last(DM::Tag::kWisps) == token ||
                   (scene && WT::Read().scenesBegun > g_base.touch.scenesBegun);
        }))
        return "INVALID the host's marker never came";
    WT::Counters c{};
    OnGT([&] { c = WT::Read(); });
    if (c.ran == g_base.touch.ran) {
        std::string why;
        for (size_t i = 0; i < static_cast<size_t>(WT::Why::Count); ++i)
            if (c.refused[i] != g_base.touch.refused[i]) why += Say(" refusal#%zu", i);
        return "FAIL the host served the touch and this guest never ran it" + why;
    }
    if (scene && !Poll("the wisp's scene to begin", 30, [] { return WT::Read().scenesBegun > g_base.touch.scenesBegun; }))
        return "INVALID the touch ran and no scene began";
    return Say("ok ran=+%u", c.ran - g_base.touch.ran);
}

std::string Boom() {
    if (!Poll("the host's explosion applied here", 60, [] { return Applied() > g_base.applied; }))
        return "INVALID the host's explosion was never applied here";
    return "ok";
}

std::string BoomCount(uint32_t made) {
    uint32_t applied = 0;
    uint64_t asked = 0;
    OnGT([&] {
        applied = Applied() - g_base.applied;
        asked = Asked() - g_base.asked;
    });
    if (applied != made || asked != 0)
        return Say("FAIL %u explosion(s) on the host were applied %u times here and the copy asked for %llu", made,
                   applied, static_cast<unsigned long long>(asked));
    return Say("ok applied=%u asked=0", applied);
}

std::string Gravity(const char* want) {
    const bool zero = std::strcmp(want, "zero") == 0;
    const float target = zero ? 0.f : g_base.gravity;
    float now = -1.f;
    if (std::fabs(g_base.gravity) < 0.001f) return "INVALID this player's gravity was already off before the touch";
    if (!Poll(zero ? "this player's gravity off" : "this player's gravity back", 30, [&] {
            return E::ReadCharacterGravityScale(Me(), now) && std::fabs(now - target) < 0.001f;
        }))
        return Say("INVALID this player's gravity scale stayed %.2f, waiting for %.2f", now, target);
    return Say("ok gravity=%.2f", now);
}

std::string Burn(uint32_t token) {
    if (!MarkerHere(token)) return "INVALID the host's marker never came";
    float seconds = 0.f;
    bool read = false;
    OnGT([&] { read = V::Read(V::Field::BurningTime, &seconds); });
    if (!read) return "INVALID this player's burning time did not read";
    if (seconds <= 0.f) return "FAIL the host's wisp lit the puppet and this player is not burning";
    return Say("ok burning=%.1fs", seconds);
}

// The purple, green and orange touches, judged by what each does to this player: one hit, which throws and takes no
// health. The touch has run by now.
std::string Hit(const char* kind) {
    const bool purple = std::strcmp(kind, "p") == 0, orange = std::strcmp(kind, "o") == 0;
    ue_wrap::FVector at{};
    uint32_t punches = 0, rewinds = 0;
    bool mirrored = false, mirrorSetting = false, read = false;
    OnGT([&] {
        void* const me = Me();
        punches = Watches().punches.load() - g_base.punches;
        rewinds = Watches().rewinds.load() - g_base.rewinds;
        read = me && E::TryGetActorLocation(me, at) && ue_wrap::profile::ReadPlayerIsMirror(me, mirrored) &&
               ue_wrap::profile::ReadSettingsMirrorMode(mirrorSetting);
    });
    if (!read) return "INVALID this player did not read";
    if (punches != 1) return Say("FAIL this player was hit %u times by one touch", punches);
    if (purple && rewinds != 0) return "FAIL this guest's own clock ran the rewind";
    if (!purple && Flat(at, g_base.pos) <= 2000.f)
        return Say("FAIL the touch moved this player %.0f cm, not more than 2000", Flat(at, g_base.pos));
    if (orange) {
        if (g_base.mirrored) return "INVALID this player's controls were mirrored before the touch";
        uint64_t sav = 0;
        if (!mirrored) return "FAIL this player's controls are not mirrored after the orange touch";
        if (mirrorSetting != g_base.mirrorSetting) return "FAIL the mirror setting was left changed";
        if (!DataSavHash(sav)) return "INVALID data.sav did not read";
        if (sav != g_base.dataSav) return "FAIL the orange touch changed data.sav";
    }
    return Say("ok punches=1 moved=%.0fcm", Flat(at, g_base.pos));
}

std::string Gone(const char* args) {
    wchar_t cls[64] = {};
    uint32_t eid = 0;
    if (swscanf_s(std::wstring(args, args + std::strlen(args)).c_str(), L"%63ls %u", cls, 64u, &eid) != 2)
        return "INVALID the gone command does not parse";
    if (!Poll("the copy to be gone", 30, [&] { return CopyOf(cls, eid) == nullptr; }))
        return "INVALID the host's wisp is gone and this copy stayed";
    return "ok";
}

// The session ended for this guest and it stands at the menu with the reason `want` in its notice.
std::string EndedWith(coop::net::EndReason want, int seconds) {
    coop::join_progress::Notice notice{};
    if (!Poll("the session to end with a notice", seconds, [&] {
            return coop::join_progress::PeekNotice(notice) && !harness::session_runtime::Session().connected() &&
                   ue_wrap::world_identity::CurrentWorldName() != L"untitled_1";
        }))
        return "INVALID this guest never stood at the menu with a notice";
    if (notice.code != want)
        return Say("FAIL the session ended with %s, not %s", coop::net::Describe(notice.code).id,
                   coop::net::Describe(want).id);
    return "ok";
}

std::string Menu() {
    const std::string ended = EndedWith(coop::net::EndReason::WispThrewYouOut, 240);
    if (ended.compare(0, 2, "ok") != 0) return ended;
    uint64_t sav = 0;
    if (!DataSavHash(sav)) return "INVALID data.sav did not read";
    if (sav != g_base.dataSav) return "FAIL the wisp's scene changed data.sav";
    const uint32_t saves = Watches().saves.load() - g_base.saves;
    if (saves != 0) return Say("FAIL the wisp's scene saved the world %u times", saves);
    return Say("ok at the menu with %s, data.sav unchanged, no world saved",
               coop::net::Describe(coop::net::EndReason::WispThrewYouOut).id);
}

std::string Rejoined() {
    WT::Counters c{};
    ue_wrap::FVector at{};
    OnGT([&] {
        c = WT::Read();
        E::TryGetActorLocation(Me(), at);
    });
    if (c.ran != 0 || c.scenesBegun != 0)
        return Say("FAIL the rejoined guest was touched again (ran %u, scenes %u)", c.ran, c.scenesBegun);
    return Say("ok at %.0f %.0f %.0f, no touch", at.X, at.Y, at.Z);
}

std::string Run(const std::string& text) {
    const size_t space = text.find(' ');
    const std::string verb = text.substr(0, space);
    if (!InstrumentsIn()) return "INVALID a watch or the quit hook did not go in on this guest";
    const char* const args = space == std::string::npos ? "" : text.c_str() + space + 1;
    const uint32_t number = static_cast<uint32_t>(std::strtoul(args, nullptr, 10));
    if (verb == "stage") return Stage(args);
    if (verb == "recover") return Recover();
    if (verb == "find") return Find(args);
    if (verb == "glow") return Glow(args);
    if (verb == "base") return Snapshot();
    if (verb == "touched") return Touched(number, /*scene=*/false);
    if (verb == "scene") return Touched(number, /*scene=*/true);
    if (verb == "boom") return Boom();
    if (verb == "boomcount") return BoomCount(number);
    if (verb == "gravity") return Gravity(args);
    if (verb == "burn") return Burn(number);
    if (verb == "hit") return Hit(args);
    if (verb == "gone") return Gone(args);
    if (verb == "menu") return Menu();
    if (verb == "rejoined") return Rejoined();
    if (verb == "hostquit") return EndedWith(coop::net::EndReason::HostWispQuit, 120);
    return "INVALID unknown command " + verb;
}

}  // namespace

void RunGuest() {
    if (!PS::Begin(kTag)) return;
    if (!PS::WaitFor("this guest's join complete", 600, [] {
            bool done = false;
            OnGT([&] {
                done = harness::session_runtime::Session().connected() && coop::net_pump::HasAnnouncedWorldReady() &&
                       coop::join_progress::CurrentPhase() == coop::join_progress::Phase::Idle;
            });
            return done;
        }))
        return;
    std::string done;
    g_cmd = 1;
    while (PS::Peek(AckName(g_cmd).c_str(), done)) ++g_cmd;  // a relaunched guest takes up where its first life stopped
    PS::Mark("wisp_hello");
    UE_LOGI("wisps: the guest takes commands from %d", g_cmd);
    for (;; ++g_cmd) {
        std::string command;
        if (!PS::WaitFor("the host's next command", 1800, [&] { return PS::Peek(CmdName(g_cmd).c_str(), command); },
                         /*abortOnTimeout=*/false))
            return;
        const std::string answer = Run(command);
        UE_LOGI("wisps: guest %d '%hs' -> %hs", g_cmd, command.c_str(), answer.c_str());
        PS::Mark(AckName(g_cmd).c_str(), answer);
        // The rig kills this guest and relaunches it at this line (--rejoin-marker).
        if (command == "menu rejoin" && answer.compare(0, 2, "ok") == 0)
            UE_LOGI("wisps: the guest is at the menu, ready to rejoin");
    }
}

}  // namespace coop::dev::wisp_drill::detail
