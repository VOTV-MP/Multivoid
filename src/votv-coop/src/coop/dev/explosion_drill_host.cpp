// coop/dev/explosion_drill_host.cpp -- see coop/dev/explosion_drill_internal.h.

#include "coop/dev/explosion_drill_internal.h"

#include "explosion_drill_source.h"  // Unguard (co-located private header)

#include "coop/element/element.h"
#include "coop/element/registry.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/props/prop_drive_host.h"
#include "coop/world/explosion_sync.h"

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/world/explosion.h"

#include <cstdint>
#include <cstdio>
#include <limits>
#include <string>

namespace coop::dev::explosion_drill::detail {

namespace E  = ue_wrap::engine;
namespace ES = coop::explosion_sync;
namespace X  = ue_wrap::explosion;

namespace {

// The papers lie on the line from B to the puppet, at these fractions of the way from B, lifted by kPaperLift.
constexpr float kPaperAt[] = {0.25f, 0.4f, 0.55f, 0.7f};
constexpr float kPaperLift = 50.f;

enum class HPhase : uint8_t { WaitSlot, Rest, Fixture, Apply, Malformed, Source, Request, PapersSpawn, PapersEnrol,
                              PapersRest, PapersFly, Done };

struct Host {
    HPhase            phase = HPhase::WaitSlot;
    Clock::time_point at{};
    Rest              body, puppet;
    Vec               B{}, P{};  // the blast point, the puppet at the fixture
    int               blast = 0;  // apply: the class due next
    bool              awaitCapture = false;
    uint32_t          capturedBefore = 0;
    uint32_t          eid[kPapers] = {};
    Rest              rest[kPapers];
    Vec               pre[kPapers];
    bool              flew[kPapers] = {};
};
Host g_hostRun;

// The papers are the drill's own props. They outlive Done, because the host's papers rest before the client's copies
// do and a destroy then reaches a client still judging; they leave the world when the drill is abandoned or its
// state is reset (the session ended), so a rejoin's run starts with none of them left.
ue_wrap::CachedObjRef g_papers[kPapers];

// A paper the world already removed is skipped: Get() is null for a dead actor.
void DestroyPapers() {
    for (ue_wrap::CachedObjRef& p : g_papers) {
        if (void* a = p.Get()) E::DestroyActor(a);
        p.Reset();
    }
}

void HostEnter(HPhase p) {
    g_hostRun.phase = p;
    g_hostRun.at = Clock::now();
}
bool HostLate() { return Past(g_hostRun.at, kBound); }
void HostAbandon(const char* what) {
    Warn("ABANDONED %s", what);
    Unguard();  // a request arm's host holds the fungun rule from its first judging tick
    DestroyPapers();
    HostEnter(HPhase::Done);
}

// The blast's force: 10000 reaches the client 600 cm away for apply; the coast's is a tenth of it, which moves its
// papers metres (the moved= line measures it).
constexpr float kApplyForce = 10000.f;
constexpr float kCoastForce = 1000.f;

// A native-shaped host birth: no lane scope, so the capture sees it as the game's own. False (said) on failure.
bool HostBlast(X::Cls c, const Vec& b, float damage, float force) {
    std::string why;
    if (!SpawnNativeBlast(c, b, damage, force, &why)) {
        HostAbandon(why.c_str());
        return false;
    }
    Info("host blast class=%d", static_cast<int>(c));
    return true;
}

bool SendOne(coop::net::Session& s, const coop::net::ExplosionSpawnPayload& p) {
    return s.SendReliable(coop::net::ReliableKind::ExplosionSpawn, &p, static_cast<int>(sizeof(p)));
}

// The one valid payload, built by hand (the capture builds its own inline), then four copies with one field each
// broken.
void HostMalformed(coop::net::Session& s) {
    coop::net::ExplosionSpawnPayload good{};
    good.classId = 0;
    good.flags = 1;
    good.loc[0] = g_hostRun.B.X;
    good.loc[1] = g_hostRun.B.Y;
    good.loc[2] = g_hostRun.B.Z;
    good.scale[0] = good.scale[1] = good.scale[2] = 1.f;
    good.radius = 1000.f;
    good.force = kApplyForce;
    bool ok = SendOne(s, good);
    coop::net::ExplosionSpawnPayload bad = good;
    bad.loc[0] = std::numeric_limits<float>::quiet_NaN();
    ok = SendOne(s, bad) && ok;
    bad = good;
    bad.classId = 9;
    ok = SendOne(s, bad) && ok;
    bad = good;
    bad.radius = -1.f;
    ok = SendOne(s, bad) && ok;
    bad = good;
    bad.flags = 4;
    ok = SendOne(s, bad) && ok;
    if (!ok) return HostAbandon("a malformed payload was not sent");
    Info("host sent malformed n=5");
    HostEnter(HPhase::Done);
}

void HostApply() {
    Host& h = g_hostRun;
    if (!h.awaitCapture) {
        h.capturedBefore = ES::GetCounters().captured;
        if (!HostBlast(static_cast<X::Cls>(h.blast), h.B, 10.f, kApplyForce)) return;
        h.awaitCapture = true;
        h.at = Clock::now();
        return;
    }
    if (ES::GetCounters().captured > h.capturedBefore) {
        h.awaitCapture = false;
        if (++h.blast == static_cast<int>(X::Cls::Count)) {
            Info("host DONE arm=apply");
            HostEnter(HPhase::Done);
        }
        return;
    }
    if (HostLate()) {
        Warn("FAIL host capture class=%d", h.blast);
        HostEnter(HPhase::Done);
    }
}

// Whether any of the four papers still has an open row in the host's drive stream; the drill never claims them, so an
// open row is a coast.
bool AnyPaperCoasting() {
    for (int i = 0; i < kPapers; ++i)
        if (coop::prop_drive_host::ContextOf(g_papers[i].Get(), g_hostRun.eid[i]).open) return true;
    return false;
}

void HostPapersSpawn() {
    Host& h = g_hostRun;
    void* cls = ResolveClass(L"prop_paper_C", L"/Game/objects/prop_paper.prop_paper_C");
    if (!cls) return HostAbandon("prop_paper_C is neither loaded nor loadable by path");
    static_assert(sizeof(kPaperAt) / sizeof(kPaperAt[0]) == kPapers, "one fraction per paper");
    for (int i = 0; i < kPapers; ++i) {
        const float t = kPaperAt[i];
        void* a = E::SpawnActor(cls, {h.B.X + (h.P.X - h.B.X) * t, h.B.Y + (h.P.Y - h.B.Y) * t, h.B.Z + kPaperLift});
        if (!a) return HostAbandon("a paper did not spawn");
        g_papers[i].Set(a);
        h.rest[i] = Rest{};
    }
    HostEnter(HPhase::PapersEnrol);
}

void HostPapersEnrol() {
    Host& h = g_hostRun;
    int enrolled = 0;
    for (int i = 0; i < kPapers; ++i) {
        void* a = g_papers[i].Get();
        if (!a) return HostAbandon("a paper is gone before it was enrolled");
        h.eid[i] = coop::element::Registry::Get().EidForActor(a);
        if (h.eid[i] != coop::element::kInvalidId) ++enrolled;
    }
    if (enrolled == kPapers) return HostEnter(HPhase::PapersRest);
    if (HostLate()) HostAbandon("the papers were not enrolled");
}

// The papers rest and their own birth streams have ended: the blast with no damage.
void HostPapersRest() {
    Host& h = g_hostRun;
    bool all = true;
    for (int i = 0; i < kPapers; ++i) {
        void* a = g_papers[i].Get();
        if (!a) return HostAbandon("a paper is gone before it rested");
        NotePhysics(h.rest[i], a);
        all = all && AtRest(h.rest[i]);
    }
    if (!all || AnyPaperCoasting()) {
        if (HostLate()) HostAbandon("the papers never rested or their streams never ended");
        return;
    }
    for (int i = 0; i < kPapers; ++i)
        if (!E::TryGetActorLocation(g_papers[i].Get(), h.pre[i])) return HostAbandon("a paper's location is unreadable");
    Info("host papers eids=%u,%u,%u,%u at=(%.0f,%.0f,%.0f);(%.0f,%.0f,%.0f);(%.0f,%.0f,%.0f);(%.0f,%.0f,%.0f)",
         static_cast<unsigned>(h.eid[0]), static_cast<unsigned>(h.eid[1]), static_cast<unsigned>(h.eid[2]),
         static_cast<unsigned>(h.eid[3]), h.pre[0].X, h.pre[0].Y, h.pre[0].Z, h.pre[1].X, h.pre[1].Y, h.pre[1].Z,
         h.pre[2].X, h.pre[2].Y, h.pre[2].Z, h.pre[3].X, h.pre[3].Y, h.pre[3].Z);
    if (!HostBlast(X::Cls::Explosion, h.B, 0.f, kCoastForce)) return;
    for (int i = 0; i < kPapers; ++i) h.rest[i] = Rest{};
    HostEnter(HPhase::PapersFly);
}

// At least kMinFlown papers flew, all four came to rest again and none of the four still has a row in the coast stream; each final rest
// is logged for the lead's comparison with the client's.
void HostPapersFly() {
    Host& h = g_hostRun;
    int flown = 0;
    bool rested = true;
    for (int i = 0; i < kPapers; ++i) {
        void* a = g_papers[i].Get();
        Vec at{};
        if (!a || !E::TryGetActorLocation(a, at)) return HostAbandon("a paper is gone after the blast");
        NotePhysics(h.rest[i], a);
        if (!h.flew[i] && Dist(at, h.pre[i]) > kFlyDistance) {
            h.flew[i] = true;
            h.rest[i].ticks = 0;
        }
        flown += h.flew[i] ? 1 : 0;
        rested = rested && AtRest(h.rest[i]);
    }
    const bool streamed = AnyPaperCoasting();
    if (flown >= kMinFlown && rested && !streamed) {
        Vec rest[kPapers] = {};
        for (int i = 0; i < kPapers; ++i) {
            if (E::TryGetActorLocation(g_papers[i].Get(), rest[i])) continue;
            char what[64];
            std::snprintf(what, sizeof(what), "rest location unreadable eid=%u", static_cast<unsigned>(h.eid[i]));
            return HostAbandon(what);
        }
        for (int i = 0; i < kPapers; ++i) RestLine(h.eid[i], rest[i]);
        Info("host DONE arm=coast");
        return HostEnter(HPhase::Done);
    }
    if (!HostLate()) return;
    char what[64];
    if (flown < kMinFlown) {
        std::snprintf(what, sizeof(what), "host papers did not fly n=%d", flown);
        return HostAbandon(what);
    }
    for (int i = 0; i < kPapers; ++i)
        if (!AtRest(h.rest[i])) {
            std::snprintf(what, sizeof(what), "host paper did not rest eid=%u", static_cast<unsigned>(h.eid[i]));
            return HostAbandon(what);
        }
    HostAbandon("host papers still coasting");
}

}  // namespace

void HostTick(coop::net::Session& s, Arm arm) {
    Host& h = g_hostRun;
    switch (h.phase) {
    case HPhase::WaitSlot:
        if (h.at == Clock::time_point{}) h.at = Clock::now();
        // A request arm's host does not walk: it holds the fungun rule from here and judges what the client sends.
        if (IsRequest(arm) && !RequestHostBegin(arm)) {
            if (HostLate()) HostAbandon("the gamemode's fungun rule could not be held, or the arm's item class never listed");
            return;
        }
        if (s.IsSlotWorldReady(1)) return HostEnter(IsRequest(arm) ? HPhase::Request : HPhase::Rest);
        if (HostLate()) HostAbandon("the client never became world-ready");
        return;
    case HPhase::Rest: {
        void* me = coop::players::Registry::Get().Local();
        coop::RemotePlayer* rp = coop::players::Registry::Get().Puppet(1);
        void* pup = rp && rp->valid() ? rp->GetActor() : nullptr;
        Vec at{};
        if (!me || !pup || !E::TryGetActorLocation(pup, at)) {
            h.body = Rest{};
            h.puppet = Rest{};
        } else {
            NoteSpeed(h.body, Len(E::GetActorVelocity(me)));
            NoteMoved(h.puppet, at);
        }
        if (AtRest(h.body) && AtRest(h.puppet)) return HostEnter(IsSource(arm) ? HPhase::Source : HPhase::Fixture);
        if (HostLate()) HostAbandon("bodies never rested");
        return;
    }
    case HPhase::Fixture: {
        coop::RemotePlayer* rp = coop::players::Registry::Get().Puppet(1);
        void* puppet = rp && rp->valid() ? rp->GetActor() : nullptr;
        const Fix f = ComputeB(puppet, coop::players::Registry::Get().Local(), h.B);
        if (f == Fix::Wait) {
            if (HostLate()) HostAbandon("fixture unreadable");
            return;
        }
        if (f == Fix::Blocked) return HostAbandon("fixture blocked");
        if (f == Fix::NoTrace) return HostAbandon("fixture trace unresolvable");
        if (!E::TryGetActorLocation(puppet, h.P)) return HostAbandon("fixture puppet unreadable");
        Info("host fixture B=(%.0f,%.0f,%.0f) P=(%.0f,%.0f,%.0f)", h.B.X, h.B.Y, h.B.Z, h.P.X, h.P.Y, h.P.Z);
        HostEnter(arm == Arm::Apply ? HPhase::Apply : arm == Arm::Coast ? HPhase::PapersSpawn : HPhase::Malformed);
        return;
    }
    case HPhase::Apply: return HostApply();
    case HPhase::Malformed: return HostMalformed(s);
    case HPhase::Source: return SourceTick(arm, true);
    case HPhase::Request:
        if (RequestHostTick(arm)) HostEnter(HPhase::Done);
        return;
    case HPhase::PapersSpawn: return HostPapersSpawn();
    case HPhase::PapersEnrol: return HostPapersEnrol();
    case HPhase::PapersRest: return HostPapersRest();
    case HPhase::PapersFly: return HostPapersFly();
    case HPhase::Done: return;
    }
}

void HostReset() {
    RequestHostReset();
    DestroyPapers();
    g_hostRun = Host{};
}

}  // namespace coop::dev::explosion_drill::detail
