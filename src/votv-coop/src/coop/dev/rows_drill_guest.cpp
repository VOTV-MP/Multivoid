// coop/dev/rows_drill_guest.cpp -- the creature rows' drill's guest, which reads its own copies and answers the host's
// commands, and the third peer of the joiner's arm, which judges its copies after it joins again. See
// coop/dev/rows_drill.h. Every answer first says whether a copy hit this player.

#include "rows_drill_internal.h"  // what the halves share (src-local)

#include "drill_creature_stage.h"  // the stage of the creature drills (src-local)

#include "coop/creatures/npc_adoption.h"  // GhostSweepDone
#include "coop/creatures/npc_mirror_brain.h"
#include "coop/dev/director/director.h"  // LookAt
#include "coop/dev/director/routes.h"
#include "coop/net/protocol.h"  // the cues
#include "coop/player/player_damage.h"
#include "coop/player/player_hit.h"
#include "coop/player/players_registry.h"
#include "harness/autotest/meet.h"

#include "ue_wrap/actors/puppet.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_anim.h"
#include "ue_wrap/engine/engine_component.h"
#include "ue_wrap/engine/engine_nav.h"
#include "ue_wrap/engine/engine_pawn.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <sstream>
#include <string>
#include <utility>

namespace coop::dev::rows_drill::detail {
namespace {

namespace ST = coop::dev::drill_stage;
namespace PS = harness::autotest::peer_signal;
namespace PD = coop::player_damage;
namespace PH = coop::player_hit;
namespace NB = coop::npc_mirror_brain;
namespace E  = ue_wrap::engine;
namespace R  = ue_wrap::reflection;
using TU::OnGT;
using ue_wrap::FVector;

// What the step began with, and its copy.
int g_cls = 0;
uint32_t g_hits = 0, g_refused = 0, g_setUps = 0;
int g_events = -1;
ue_wrap::CachedObjRef g_copy;
int g_command = 0;  // the number of the command running

void Watching() { PS::Mark(WatchingName(g_command).c_str()); }

// `read` on the game thread every 100 ms until it answers: empty keeps waiting. A copy that hit this player answers
// at once; the bound only says INVALID.
template <class Read>
std::string Watched(const char* missing, int seconds, Read read) {
    for (int i = 0; i < seconds * 10; ++i) {
        std::string out;
        if (!OnGT([&] {
                if (PD::MirrorHitCount() != g_hits)
                    out = "FAIL the copy hit this player";
                else
                    out = read();
            }))
            return "INVALID a read task faulted";
        if (!out.empty()) return out;
        ::Sleep(100);
    }
    return std::string("INVALID ") + missing;
}

// How high the host has this player's eye over their body's centre, against their own camera.
std::string Eye(std::istringstream& args) {
    constexpr float kEyeSlackCm = 15.f;
    float theirs = 0.f;
    args >> theirs;
    FVector at{};
    float mine = 0.f;
    bool read = false;
    OnGT([&] {
        read = E::TryGetActorLocation(coop::players::Registry::Get().Local(), at);
        mine = E::GetCameraLocation().Z - at.Z;
    });
    if (!read || args.fail()) return "INVALID the eye did not read";
    UE_LOGI("rows: this player's eye is %.1f cm over the centre, the host has %.1f", mine, theirs);
    if (std::fabs(mine - theirs) <= kEyeSlackCm) return "ok";
    return TU::Text("FAIL the host has the guest's eye %.0f cm off", theirs - mine);
}

std::string Begin(std::istringstream& args) {
    if (!OnFeet()) return "INVALID this player never stood up";
    args >> g_cls;
    const bool ok = OnGT([&] {
        TU::Heal();
        WatchKrampusHint();
        ForgetKrampusHint();
        g_copy = ue_wrap::CachedObjRef{};
        g_hits = PD::MirrorHitCount();
        g_refused = NB::RefusedRuns(kClass[g_cls].row);
        g_setUps = NB::SetUps(kClass[g_cls].row);
        g_events = Events();
    });
    return ok ? "ok" : "INVALID the baseline task faulted";
}

// A copy that stands has had its BeginPlay refused and its set-up run, both inside its birth: neither can come later.
std::string Parked() {
    if (NB::RefusedRuns(kClass[g_cls].row) == g_refused) return "FAIL the copy ran its own graph";
    if (NB::SetUps(kClass[g_cls].row) == g_setUps) return "FAIL the copy was not set up";
    return {};
}

std::string See() {
    return Watched("no copy of the creature came", 60, [] {
        void* const copy = ST::MirrorOf(kClass[g_cls].cls);
        if (!copy) return std::string();
        const std::string bad = Parked();
        if (!bad.empty()) return bad;
        g_copy.Set(copy);
        return std::string("ok");
    });
}

// One read of whether `mesh` was drawn of late, this player then turned to `at` for the next. False when it did not
// run.
bool ReadDrawnAndFace(void* control, void* mesh, const FVector& at, bool& drawn) {
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(mesh), L"WasRecentlyRendered"));
    if (!f.valid() || !f.Set<float>(L"Tolerance", 0.2f) || !ue_wrap::Call(mesh, f)) return false;
    drawn = f.Get<bool>(L"ReturnValue");
    E::SetControlRotation(control, coop::director::LookAt(E::GetCameraLocation(), at));
    return true;
}

// This player looks at the Krampus's copy until its mesh is drawn on this screen. The mesh shows to its owner alone, so one
// faced for 50 reads and never drawn is a FAIL while this player is not its owner, and else was only out of sight.
std::string Drawn() {
    constexpr int kReads = 50;
    int faced = 0;
    return Watched("the krampus was never in this player's sight", 60, [&] {
        void* const copy = g_copy.Get();
        void* const me = coop::players::Registry::Get().Local();
        void* const mesh = Property(copy, L"Mesh");
        void* const control = me ? E::GetController(me) : nullptr;
        FVector at{};
        if (!mesh || !control || !E::TryGetActorLocation(copy, at)) return std::string();
        bool drawn = false;
        if (!ReadDrawnAndFace(control, mesh, at, drawn))
            return std::string("INVALID the mesh's WasRecentlyRendered did not run");
        if (faced > 0 && drawn) return std::string("ok");
        if (++faced > kReads && Property(copy, L"Owner") != me)
            return TU::Text("FAIL the guest faced the krampus for %d reads and it was never drawn: it is not its owner", kReads);
        return std::string();
    });
}

// The copy's end: it is gone and hit nobody; an antibreather gave its event count back.
std::string End() {
    return Watched("the copy never ended", 60, [] {
        if (g_copy.Get()) return std::string();
        if (g_cls == kAntibreather && Events() != g_events)
            return TU::Text("FAIL the guest's event count did not come back (%d, was %d)", Events(), g_events);
        return std::string("ok");
    });
}

// One hit on this player by `name`, `hit` its past participle: applied once, health down, its `cue` played once.
std::string Hit(uint8_t cue, const char* name, const char* hit) {
    uint32_t applied = 0, played = 0;
    float health = 0.f;
    OnGT([&] {
        applied = PH::AppliedCount();
        played = cue == coop::net::kPlayerHitCueNone ? 0 : PH::CuePlayedCount(cue);
        health = Health();
    });
    Watching();
    return Watched("no hit reached the guest", 30, [&] {
        const uint32_t now = PH::AppliedCount();
        if (now == applied) return std::string();
        if (now != applied + 1) return TU::Text("FAIL the guest was %hs %u times", hit, now - applied);
        if (!(Health() < health))
            return TU::Text("FAIL the guest was not %hs: health %.1f, was %.1f", hit, Health(), health);
        if (cue != coop::net::kPlayerHitCueNone && PH::CuePlayedCount(cue) != played + 1)
            return TU::Text("FAIL the %hs did not sound on the guest", name);
        UE_LOGI("rows: the %hs took %.1f health", name, health - Health());
        return std::string("ok");
    });
}

// The copy at its first sight: hidden or shown.
std::string Air() {
    return Watched("no copy of the duende", 60, [] {
        void* const copy = ST::MirrorOf(kClass[kFunguy].cls);
        bool hidden = false;
        if (!copy || !ReadHidden(copy, hidden)) return std::string();
        const std::string bad = Parked();
        if (!bad.empty()) return bad;
        return std::string(hidden ? "ok hidden" : "ok shown");
    });
}

// From the instance the mesh runs, as the look is written: the copy's own `anim` member stays empty.
bool InGround(void* copy, bool& out) {
    return ReadBool(ue_wrap::anim::RunningAnimInstance(ue_wrap::anim::CharacterMesh(copy)), L"inGround", out);
}

std::string Landed() {
    return Watched("the landed duende's copy was not shown in the ground", 30, [] {
        bool hidden = true, inGround = false;
        void* const copy = g_copy.Get();
        return copy && ReadHidden(copy, hidden) && !hidden && InGround(copy, inGround) && inGround
                   ? std::string("ok")
                   : std::string();
    });
}

// His knock-down here once, and after the host's wake the copy out of the ground with its jump and a voice.
std::string Knock() {
    uint32_t applied = 0;
    OnGT([&] { applied = PH::AppliedCount(); });
    Watching();
    bool jumped = false, voiced = false, out = false, punched = false;
    const std::string said = Watched("", 45, [&] {
        const uint32_t now = PH::AppliedCount();
        if (now > applied + 1) return TU::Text("FAIL the duende punched the guest %u times", now - applied);
        punched = now == applied + 1;
        void* const copy = g_copy.Get();
        bool inGround = true;
        if (copy && InGround(copy, inGround)) out = out || !inGround;
        jumped = jumped || MontagePlaying(copy);
        voiced = voiced || VoicePlaying(copy, L"funguyVoice");
        return punched && out && jumped && voiced ? std::string("ok") : std::string();
    });
    if (said != "INVALID ") return said;
    return TU::Text("INVALID knock-down %d, out of the ground %d, jump montage %d, voice %d", punched ? 1 : 0,
                    out ? 1 : 0, jumped ? 1 : 0, voiced ? 1 : 0);
}

// Twelve of the copy's own footsteps: each counts `i` down, and none may bear a mushroom spawner here.
std::string Steps() {
    std::string said;
    if (!OnGT([&] {
            void* const copy = g_copy.Get();
            int32_t before = 0, after = 0;
            FVector at{};
            if (!copy || !ReadInt(copy, L"i", before) || !E::TryGetActorLocation(copy, at)) {
                said = "INVALID no copy to step";
                return;
            }
            const uint32_t spawners = Count(L"mushroomSpawner_C");
            for (int i = 0; i < 12; ++i) {
                ue_wrap::ParamFrame frame(R::FindDispatchFunctionCached(R::ClassOf(copy), L"step"));
                if (!frame.valid() || !frame.SetRaw(L"location", &at, sizeof(at)) || !ue_wrap::Call(copy, frame)) {
                    said = "INVALID the copy's step did not run";
                    return;
                }
            }
            ReadInt(copy, L"i", after);
            if (Count(L"mushroomSpawner_C") != spawners)
                said = "FAIL the copy bore a mushroom spawner";
            else if (before - after != 12)
                said = TU::Text("INVALID the twelve steps did not all run on the copy (`i` %d, was %d)", after, before);
            else
                said = "ok";
        }))
        return "INVALID the step task faulted";
    return said;
}

// The squirm of the copy the host walks: its spring arm moves as it goes.
std::string Squirm() {
    FVector from{};
    bool have = false;
    float low = 0.f, high = 0.f;
    Watching();
    return Watched("the copy never walked", 60, [&] {
        void* const copy = g_copy.Get();
        void* const arm = Property(copy, L"SpringArm");
        FVector at{};
        if (!arm || !E::TryGetActorLocation(copy, at)) return std::string();
        const float y = E::GetComponentRelativeLocation(arm).Y;
        if (!have) {
            from = at;
            low = high = y;
            have = true;
        }
        low = (std::min)(low, y);
        high = (std::max)(high, y);
        const float dx = at.X - from.X, dy = at.Y - from.Y;
        const float walked2 = dx * dx + dy * dy;
        if (walked2 >= 150.f * 150.f && high - low >= 1.f) return std::string("ok");
        if (walked2 >= 600.f * 600.f) return TU::Text("FAIL the copy glides (its spring arm moved %.2f)", high - low);
        return std::string();
    });
}

std::string Shroom() {
    return Watched("the copy never showed the host's mushroom", 30, [] {
        int32_t type = -2;
        return ReadInt(g_copy.Get(), L"mouthshroomType", type) && type == kMushroom ? std::string("ok") : std::string();
    });
}

std::string Rendered() {
    return Watched("the copy was never rendered with its event", 30, [] {
        bool rendered = false;
        return ReadBool(g_copy.Get(), L"rendered", rendered) && rendered && Events() > g_events ? std::string("ok")
                                                                                               : std::string();
    });
}

// The host names its place; this player walks 60 m from it by the director, to a point a route joins to the host's place:
// the NavMesh also lies where no player can walk from the map, and the nearest point alone may be on such a piece.
std::string Away(std::istringstream& args) {
    FVector host{}, goal{};
    if (!(args >> host.X >> host.Y >> host.Z)) return "INVALID the host's place does not parse";
    constexpr float kAwayCm = 6000.f;
    bool found = false;
    OnGT([&] {
        void* const me = coop::players::Registry::Get().Local();
        const float dir[8][2] = {{1.f, 0.f},   {-1.f, 0.f},   {0.f, 1.f},   {0.f, -1.f},
                                 {0.7f, 0.7f}, {-0.7f, 0.7f}, {0.7f, -0.7f}, {-0.7f, -0.7f}};
        // A lake's ice runs on under its shore, and the NavMesh with it: a point there is passed by.
        constexpr float kHeadCm = 180.f;
        for (const auto& d : dir)
            if (!found && me && E::ProjectToNav(me, {host.X + d[0] * kAwayCm, host.Y + d[1] * kAwayCm, host.Z},
                                                {1000.f, 1000.f, 2000.f}, &goal) &&
                SkyFault(me, {goal.X, goal.Y, goal.Z + kHeadCm}).empty())
                found = coop::director::RouteInLegs(me, host, goal, 300.f);
    });
    if (!found) return "INVALID no point 60 m from the host under the open sky with a route from it";
    if (!harness::autotest::meet::WalkToPoint(TU::Tag(), goal, 300.f, "60 m from the host"))
        return "INVALID the walk 60 m from the host did not finish";
    const std::string fault = GroundFault();
    return fault.empty() ? "ok" : "INVALID " + fault;
}

std::string Run(int n, const std::string& text) {
    g_command = n;
    const std::string staged = ST::GuestCommand(text);  // the guest's axe and swing
    if (!staged.empty()) return staged;
    std::istringstream args(text);
    std::string verb;
    args >> verb;
    if (verb == "away") return Away(args);
    if (verb == "done") {
        UE_LOGI("rows: rows_drill DONE");
        return "ok";
    }
    if (verb == "begin") return Begin(args);
    if (verb == "see") return See();
    if (verb == "end") return End();
    if (verb == "hint") {
        bool seen = false;
        OnGT([&] { seen = SawKrampusHint(); });
        return seen ? "ok" : "FAIL the guest saw no Krampus hint";  // its copy is set up: the hint was raised then
    }
    if (verb == "drawn") return Drawn();
    if (verb == "stab") return Hit(coop::net::kPlayerHitCueStab, "stab", "stabbed");
    if (verb == "bite") return Hit(coop::net::kPlayerHitCueNone, "bite", "bitten");
    if (verb == "punch") return Hit(coop::net::kPlayerHitCueSlap, "slap", "slapped");
    if (verb == "smack") return Hit(coop::net::kPlayerHitCueSlapPlain, "slap", "slapped");
    if (verb == "air") return Air();
    if (verb == "landed") return Landed();
    if (verb == "knock") return Knock();
    if (verb == "steps") return Steps();
    if (verb == "squirm") return Squirm();
    if (verb == "crouch" || verb == "stand") return SetCrouch(verb == "crouch");
    if (verb == "eye") return Eye(args);
    if (verb == "shroom") return Shroom();
    if (verb == "rendered") return Rendered();
    const std::string followed = FollowGuest(n, verb, args);
    if (!followed.empty()) return followed;
    const std::string thieving = ThiefGuest(n, verb, args);
    if (!thieving.empty()) return thieving;
    const std::string hunted = FurHuntGuest(n, verb, args);
    if (!hunted.empty()) return hunted;
    const std::string graved = FurGraveGuest(n, verb, args);
    if (!graved.empty()) return graved;
    return "INVALID no such command: " + text;
}

bool Joined() {
    FurGraveNoteLoad();
    return ST::GuestReady() && coop::npc_adoption::GhostSweepDone();
}

// Whether `copy` is drawn on this screen by now, `me` turned to it since the first read (`faced`).
bool DrawnByNow(void* copy, void* me, bool& faced) {
    void* const mesh = Property(copy, L"Mesh");
    void* const control = me ? E::GetController(me) : nullptr;
    FVector at{};
    bool drawn = false;
    if (!mesh || !control || !E::TryGetActorLocation(copy, at) || !ReadDrawnAndFace(control, mesh, at, drawn))
        return false;
    return std::exchange(faced, true) && drawn;
}

// The joiner's Krampus stands, its set-up has run, and it is another player's: that cannot change any more.
bool KrampusIsAnothers() {
    void* const krampus = ST::MirrorOf(kClass[kKrampus].cls);
    return krampus && NB::SetUps(kClass[kKrampus].row) > 0 &&
           Property(krampus, L"Owner") != coop::players::Registry::Get().Local();
}

// What a joiner must have of the four creatures that stood before it joined: empty once all of it holds.
std::string Missing(bool& faced) {
    std::string out;
    bool hidden = true, inGround = false;
    void* const funguy = ST::MirrorOf(kClass[kFunguy].cls);
    if (!funguy || !ReadHidden(funguy, hidden) || hidden || !InGround(funguy, inGround) || !inGround)
        out += " the duende shown in the ground;";
    int32_t type = -2;
    if (!ReadInt(ST::MirrorOf(kClass[kAntibreather].cls), L"mouthshroomType", type) || type != kMushroom)
        out += " the antibreather's mushroom;";
    void* const krampus = ST::MirrorOf(kClass[kKrampus].cls);
    void* const me = coop::players::Registry::Get().Local();
    if (!krampus || !SawKrampusHint())
        out += " the Krampus and its hint;";
    else if (!DrawnByNow(krampus, me, faced))
        out += " the Krampus on this screen;";
    if (!ST::MirrorOf(kClass[kSlither].cls)) out += " the goreSlither;";
    for (const Cls c : {kKrampus, kFunguy, kSlither, kAntibreather})
        if (NB::SetUps(kClass[c].row) == 0) out += TU::Text(" %ls set up;", kClass[c].cls);
    return out;
}

}  // namespace

std::string SetCrouch(bool on) {
    if (!OnFeet()) return "INVALID this player never stood up";
    void* me = nullptr;
    bool called = false;
    OnGT([&] {
        me = coop::players::Registry::Get().Local();
        if (!me) return;
        ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(me), on ? L"Crouch" : L"UnCrouch"));
        called = f.valid() && f.Set<bool>(L"bClientSimulation", false) && ue_wrap::Call(me, f);
    });
    if (!called) return "INVALID the crouch call did not run";
    float last = 0.f;
    int still = 0;
    const auto rested = [&] {
        const float z = E::GetCameraLocation().Z;
        still = std::fabs(z - last) < 0.5f ? still + 1 : 0;
        last = z;
        return ue_wrap::puppet::ReadCharacterIsCrouched(me) == on && still >= 5;
    };
    return TU::Poll("the pose to settle", 30, rested) ? "ok" : "INVALID the pose never settled";
}

void RunGuest() {
    TU::RunGuest(&Joined, "rejoin", [] {}, &Run);
}

void RunThird() {
    // The hint comes while this peer joins, so it is watched for from the first.
    if (!PS::Begin(TU::Tag())) return;
    if (!TU::Poll("this peer's join", 600, [] {
            WatchKrampusHint();  // asked again until the watch is taken
            return Joined();
        }))
        return;
    std::string text;
    if (!PS::Peek(kThirdIn, text)) {
        PS::Mark(kThirdIn);
        UE_LOGI("rows: the third peer's first life stands by");
        return;
    }
    if (!PS::Peek(kJoinMark, text)) {
        PS::Mark(kThirdAnswer, "INVALID it joined again before the creatures stood");
        return;
    }
    std::string missing;
    bool faced = false;
    const std::string said = Watched("", 120, [&] {
        if (KrampusIsAnothers()) return std::string("FAIL the joiner's Krampus is another player's");
        missing = Missing(faced);
        return missing.empty() ? std::string("ok") : std::string();
    });
    const std::string answer = said == "INVALID " ? "INVALID the joiner never had:" + missing : said;
    UE_LOGI("rows: the third peer judged -> %hs", answer.c_str());
    PS::Mark(kThirdAnswer, answer);
    UE_LOGI("rows: rows_drill DONE");
}

}  // namespace coop::dev::rows_drill::detail
