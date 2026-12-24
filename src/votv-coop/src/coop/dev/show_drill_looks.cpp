// coop/dev/show_drill_looks.cpp -- show_drill=looks: whether a guest's copies look like the host's creatures, judged on
// the actors of both. Twelve zombies dropped from above (born hidden, out of the ground together, the host's skin and
// gait), one removed while it climbs, one whose climb is slowed so that a rejoin falls inside it, the twelve after the
// rejoin, and a fossilhound dug out and struck. The host stages each step and says the verdict; the guest keeps what
// its copies were at their bind, at each look written and at the curtain's lift, and answers from that. Every wait ends
// on an event; a bound only says INVALID. Both machines log what they read, by the creature's number.

#include "show_drill_internal.h"

#include "../creatures/npc_mirror_families.h"  // Look
#include "drill_creature_stage.h"              // the stage of the creature drills (src-local)
#include "drill_turns.h"                       // the two-peer turns (src-local)

#include "coop/creatures/creature_show_copy.h"  // the look observer, Received
#include "coop/creatures/npc_mirror_brain.h"    // IsMarkedMirror
#include "coop/element/mirror_defer.h"          // OnReveal
#include "coop/element/mirror_managers.h"
#include "coop/element/npc.h"
#include "coop/player/players_registry.h"

#include "harness/autotest.h"

#include "ue_wrap/actors/puppet.h"  // GetComponentSkeletalMeshAsset
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/field_io.h"
#include "ue_wrap/core/kismet_timer.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_path.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_anim.h"
#include "ue_wrap/engine/engine_component.h"
#include "ue_wrap/engine/engine_nav.h"
#include "ue_wrap/engine/engine_timeline.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <vector>

namespace coop::dev::show_drill {
namespace {

namespace TU = coop::dev::drill_turns;
namespace ST = coop::dev::drill_stage;
namespace PS = harness::autotest::peer_signal;
namespace CC = coop::creature_show_copy;
namespace B  = coop::npc_mirror_brain;
namespace E  = ue_wrap::engine;
namespace R  = ue_wrap::reflection;
namespace TL = ue_wrap::engine_timeline;
namespace sg = ue_wrap::script_gate;
using ue_wrap::FVector;

constexpr int kTwelve = 12;
constexpr float kDropCm = 500.f;        // above the ground, as the game's own horde drops its zombies
constexpr float kFarCm = 3500.f;        // of a dropped body from both players
constexpr float kApartCm = 1100.f;      // two creatures closer than 10 m fight
constexpr float kBelowCm = -200.f;      // the mesh of a zombie that shows is deeper than this under its actor
constexpr int kClimbSteps = 10;         // of the copy's own climb, at least, before the host's is over
constexpr float kSlowAt = 1.5f;         // seconds into the climb at which one is slowed
constexpr float kSlowRate = 0.02f;
constexpr int kClimbStepEntry = 24548;  // riseTL's update in the zombie's graph
constexpr int kTagClimb = 0x53444C43;   // 'SDLC'
constexpr wchar_t kHitSound[] = L"impact_rock";

// ---- what a creature looks like, read the same way on both machines ----

struct Shape {
    std::wstring skin = L"none", gait = L"none";
    bool hidden = false, solid = false, risen = false, climbing = false;
    float z = 0.f;      // the mesh's height under its actor
    float place = 0.f;  // the climb's place, seconds
};

void* ObjectIn(void* holder, const wchar_t* member) {
    const int32_t off = holder ? R::FindPropertyOffset(R::ClassOf(holder), member) : -1;
    return off < 0 ? nullptr : *reinterpret_cast<void**>(static_cast<uint8_t*>(holder) + off);
}

bool Flag(void* object, const wchar_t* name) {
    int32_t byte = -1;
    uint8_t mask = 0;
    return object && R::FindBoolProperty(R::ClassOf(object), name, byte, mask) && byte >= 0 &&
           (static_cast<const uint8_t*>(object)[byte] & mask) != 0;
}

std::wstring PathOf(void* object) { return object ? ue_wrap::object_path::Of(object) : L"none"; }

// Game thread; `actor` is a live creature or null.
Shape ShapeOf(void* actor) {
    Shape s;
    if (!actor) return s;
    if (void* const mesh = ue_wrap::anim::CharacterMesh(actor)) {
        s.skin = PathOf(ue_wrap::puppet::GetComponentSkeletalMeshAsset(mesh));
        s.gait = PathOf(ObjectIn(ue_wrap::anim::RunningAnimInstance(mesh), L"walk_blend"));
        s.z = E::GetComponentRelativeLocation(mesh).Z;
    }
    ReadHidden(actor, s.hidden);
    s.solid = Flag(actor, L"bActorEnableCollision");
    s.risen = Flag(actor, L"risen");
    TL::State climb;
    if (TL::Read(ObjectIn(actor, L"riseTL"), climb)) {
        s.climbing = climb.playing;
        s.place = climb.position;
    }
    return s;
}

void Log(const char* when, uint32_t eid, const Shape& s) {
    UE_LOGI("show: looks eid=%u %hs: skin %ls, gait %ls, hidden %d, solid %d, risen %d, mesh z %.1f, climbing %d at "
            "%.2f s", eid, when, s.skin.c_str(), s.gait.c_str(), s.hidden ? 1 : 0, s.solid ? 1 : 0, s.risen ? 1 : 0,
            s.z, s.climbing ? 1 : 0, s.place);
}

// ---- the guest: what each copy was, when it was so ----

struct Copy {
    void* actor = nullptr;  // compared by address only
    bool bound = false, hiddenAtBind = false;
    bool showed = false;    // a copy born hidden was told to show
    float zShown = 0.f;
    int steps = 0;          // runs of its own climb step
    int stepsAtRest = -1;   // those when the host's at rest came, after a running one
    bool climbWritten = false;
    int32_t climbSent = -1;  // of the first running climb written
    Shape atWrite;
    bool revealed = false;
    Shape atReveal;
};
std::map<uint32_t, Copy> g_copies;  // game thread
uint32_t g_missedAtRemoval = 0;     // game thread

void* Mirror(uint32_t eid) {
    coop::element::Npc* const el = coop::element::NpcMirrors().Get(static_cast<coop::element::ElementId>(eid));
    return el && el->IsMirror() ? el->LiveActor() : nullptr;
}

void OnLook(CC::LookPoint point, uint32_t eid, void* mirror, const B::Look* look, int32_t value) {
    Copy& copy = g_copies[eid];
    if (point == CC::LookPoint::Bind) {
        copy = Copy{};
        copy.actor = mirror;
        copy.bound = true;
        const Shape s = ShapeOf(mirror);
        copy.hiddenAtBind = s.hidden;
        Log("at its bind", eid, s);
        return;
    }
    const bool climb = look->kind == B::Look::Kind::Timeline;
    if (climb && value < 0 && point == CC::LookPoint::Writing && copy.climbWritten && copy.stepsAtRest < 0)
        copy.stepsAtRest = copy.steps;
    const bool show = look->kind == B::Look::Kind::ActorHidden && value == 0;
    if (point != CC::LookPoint::Written || (!climb && !show)) return;
    const Shape s = ShapeOf(mirror);
    Log(climb ? "after its climb was written" : "after its show was written", eid, s);
    if (climb && value >= 0 && !copy.climbWritten) {
        copy.climbWritten = true;
        copy.climbSent = value;
        copy.atWrite = s;
    }
    if (show && copy.hiddenAtBind && !copy.showed) {
        copy.showed = true;
        copy.zShown = s.z;
    }
}

void OnRevealed(uint32_t eid) {
    const auto it = g_copies.find(eid);
    void* const mirror = it == g_copies.end() ? nullptr : Mirror(eid);
    if (!mirror) return;
    it->second.revealed = true;
    it->second.atReveal = ShapeOf(mirror);
    Log("at the curtain's lift", eid, it->second.atReveal);
}

// A run of the zombie's graph: a copy's own climb step is counted to it.
sg::Verdict OnClimbStep(const sg::Call& call) {
    static int32_t s_entryAt = -2;
    if (s_entryAt == -2) s_entryAt = R::FindParamOffset(call.function, L"EntryPoint");
    int32_t entry = -1;
    if (s_entryAt >= 0 && call.locals) std::memcpy(&entry, call.locals + s_entryAt, sizeof(entry));
    if (entry == kClimbStepEntry && B::IsMarkedMirror(call.object))
        for (auto& [eid, copy] : g_copies)
            if (copy.actor == call.object) ++copy.steps;
    return sg::Verdict::Run;
}

// ---- the guest's answers ----

std::string Born(uint32_t eid) {
    if (!TU::Poll("the copy's bind", 60, [&] { return g_copies.count(eid) && g_copies[eid].bound; }))
        return "INVALID no copy was bound";
    bool hidden = false;
    TU::OnGT([&] { hidden = g_copies[eid].hiddenAtBind; });
    return hidden ? "ok" : TU::Text("FAIL the copy of eid=%u is not hidden at its bind", eid);
}

// A copy that stands: seen, solid, its mesh in place, wearing the host's skin and gait.
std::string Standing(uint32_t eid, const Shape& s, const std::wstring& skin, const std::wstring& gait) {
    if (s.skin != skin) return TU::Text("FAIL eid=%u wears %ls, the host's %ls", eid, s.skin.c_str(), skin.c_str());
    if (s.gait != gait) return TU::Text("FAIL eid=%u walks %ls, the host's %ls", eid, s.gait.c_str(), gait.c_str());
    if (s.hidden) return TU::Text("FAIL the copy of eid=%u is hidden, the host's stands", eid);
    if (!s.solid) return TU::Text("FAIL the copy of eid=%u is not solid, the host's is", eid);
    if (std::fabs(s.z) > 1.f) return TU::Text("FAIL the copy of eid=%u stands with its mesh at z %.1f", eid, s.z);
    return "ok";
}

std::string Rose(uint32_t eid, uint32_t sent, const std::wstring& skin, const std::wstring& gait) {
    if (!TU::Poll("the copy's states and the end of its climb", 90, [&] {
            return CC::Received(eid) >= sent && Mirror(eid) && !ShapeOf(Mirror(eid)).climbing;
        }))
        return "INVALID the copy's states never came, or its climb never ended";
    Shape s;
    Copy copy;
    TU::OnGT([&] {
        s = ShapeOf(Mirror(eid));
        copy = g_copies[eid];
    });
    Log("once out", eid, s);
    if (!copy.showed) return TU::Text("FAIL the copy of eid=%u was never told to show", eid);
    if (copy.zShown >= kBelowCm)
        return TU::Text("FAIL the copy of eid=%u showed with its mesh at z %.1f, not below %.0f", eid, copy.zShown,
                        kBelowCm);
    if (copy.stepsAtRest < kClimbSteps)
        return TU::Text("FAIL the copy of eid=%u ran its climb step %d times before the host's was over (%d in all)",
                        eid, copy.stepsAtRest, copy.steps);
    UE_LOGI("show: looks eid=%u showed at z %.1f, %d climb steps before the host's end", eid, copy.zShown,
            copy.stepsAtRest);
    return Standing(eid, s, skin, gait);
}

std::string Climbing(uint32_t eid) {
    if (!TU::Poll("the copy's climb", 90, [&] { return Mirror(eid) && ShapeOf(Mirror(eid)).climbing; }))
        return "INVALID the copy never climbed";
    TU::OnGT([&] { g_missedAtRemoval = CC::Missed(eid); });
    return "ok";
}

std::string Gone(uint32_t eid) {
    // The destroy rides the lane of the shows, so with the mirror gone every show has come.
    if (!TU::Poll("the removed creature's copy to leave", 60, [&] { return !Mirror(eid); }))
        return "INVALID the copy never left";
    uint32_t missed = 0;
    bool held = false;
    TU::OnGT([&] {
        missed = CC::Missed(eid) - g_missedAtRemoval;
        held = CC::Holds(eid);
    });
    if (missed || held)
        return TU::Text("FAIL the removed copy of eid=%u left %u show(s) refused, held %d", eid, missed, held ? 1 : 0);
    return "ok";
}

std::string Joined(uint32_t eid, uint32_t sent, int hostMs) {
    if (!TU::Poll("the joiner's states and the climb written on the copy", 120,
                  [&] { return CC::Received(eid) >= sent && g_copies.count(eid) && g_copies[eid].climbWritten; }))
        return "INVALID no climb was written on the joiner's copy";
    Copy copy;
    TU::OnGT([&] { copy = g_copies[eid]; });
    const Shape& w = copy.atWrite;
    UE_LOGI("show: looks eid=%u the climb row said %d ms (the host read %d ms), the copy stands at %.2f s, z %.1f", eid,
            copy.climbSent, hostMs, w.place, w.z);
    if (!w.climbing || w.place * 1000.f < static_cast<float>(copy.climbSent) - 50.f || w.z < -295.f || w.z > -5.f)
        return TU::Text("FAIL the joiner's copy of eid=%u is at %.2f s, z %.1f, when its climb of %d ms is "
                        "written", eid, w.place, w.z, copy.climbSent);
    if (!TU::Poll("the curtain's lift over the copy", 120, [&] { return g_copies[eid].revealed; }))
        return "INVALID the curtain never showed the copy";
    bool solid = false;
    TU::OnGT([&] { solid = g_copies[eid].atReveal.solid; });
    return solid ? TU::Text("FAIL the copy of eid=%u is solid at the curtain's lift, the host's climbs", eid) : "ok";
}

std::string Stands(uint32_t eid, uint32_t sent, const std::wstring& skin, const std::wstring& gait) {
    if (!TU::Poll("the joiner's states and the curtain's lift", 120, [&] {
            return CC::Received(eid) >= sent && Mirror(eid) && g_copies.count(eid) && g_copies[eid].revealed;
        }))
        return "INVALID the copy's states never came, or it was never shown";
    Shape s;
    TU::OnGT([&] { s = ShapeOf(Mirror(eid)); });
    Log("after the rejoin", eid, s);
    return Standing(eid, s, skin, gait);
}

std::string Shown(uint32_t eid, uint32_t sent) {
    if (!TU::Poll("the hound's states", 60, [&] { return Mirror(eid) && CC::Received(eid) >= sent; }))
        return "INVALID the hound's states never came";
    Shape s;
    TU::OnGT([&] { s = ShapeOf(Mirror(eid)); });
    Log("after its dig-out", eid, s);
    return s.hidden ? TU::Text("FAIL the hound's copy (eid=%u) stays hidden after the host's dug out", eid) : "ok";
}

std::string HitSound(uint32_t eid, uint32_t sent) {
    if (!TU::Poll("the hound's hit sound to come", 60, [&] { return Mirror(eid) && CC::Received(eid) >= sent; }))
        return "INVALID the hit's shows never came";
    bool played = false;
    TU::OnGT([&] { played = NamedSound(eid, R::ClassOf(Mirror(eid)), kHitSound, /*played=*/true); });
    return played ? "ok" : TU::Text("FAIL the hound's copy (eid=%u) played no hit sound", eid);
}

std::wstring Wide(const char* s) { return std::wstring(s, s + std::strlen(s)); }

std::string Run(int, const std::string& command) {
    std::string answer = ST::GuestCommand(command);
    if (!answer.empty()) return answer;
    unsigned a = 0, b = 0;
    int i = 0;
    char skin[512] = {}, gait[512] = {};
    if (command == "load") {
        answer = GuestLoad();
        if (answer == "ok" && !sg::WatchName(ZombieGraph(), kTagClimb, &OnClimbStep, nullptr))
            return "INVALID the climb step could not be watched";
        return answer;
    }
    if (command == "rejoin") return "ok";
    if (std::sscanf(command.c_str(), "seen %u", &a) == 1) return GuestSeen(a);
    if (std::sscanf(command.c_str(), "born %u", &a) == 1) return Born(a);
    if (std::sscanf(command.c_str(), "rose %u %u %511s %511s", &a, &b, skin, gait) == 4)
        return Rose(a, b, Wide(skin), Wide(gait));
    if (std::sscanf(command.c_str(), "climbing %u", &a) == 1) return Climbing(a);
    if (std::sscanf(command.c_str(), "gone %u", &a) == 1) return Gone(a);
    if (std::sscanf(command.c_str(), "joined %u %u %d", &a, &b, &i) == 3) return Joined(a, b, i);
    if (std::sscanf(command.c_str(), "stands %u %u %511s %511s", &a, &b, skin, gait) == 4)
        return Stands(a, b, Wide(skin), Wide(gait));
    if (std::sscanf(command.c_str(), "shown %u %u", &a, &b) == 2) return Shown(a, b);
    if (std::sscanf(command.c_str(), "hitsound %u %u", &a, &b) == 2) return HitSound(a, b);
    return "INVALID unknown command " + command;
}

// ---- the host ----

float Apart(const FVector& a, const FVector& b) { return std::hypot(a.X - b.X, a.Y - b.Y); }

// A place to drop a body: over the NavMesh, far from both players and from every place given before.
bool Above(FVector& out) {
    static std::vector<FVector> s_given;
    bool found = false;
    TU::OnGT([&] {
        void* const me = coop::players::Registry::Get().Local();
        void* const puppet = ST::Puppet();
        FVector host{}, guest{};
        if (!me || !puppet || !E::TryGetActorLocation(me, host) || !E::TryGetActorLocation(puppet, guest)) return;
        const float x = (host.X + guest.X) * 0.5f, y = (host.Y + guest.Y) * 0.5f;
        for (float ring = kFarCm + 500.f; ring <= kFarCm + 7500.f && !found; ring += 1000.f) {
            for (int turn = 0; turn < 360 && !found; turn += 15) {
                const float yaw = static_cast<float>(turn) * 0.0174533f;
                const FVector at{x + ring * std::cos(yaw), y + ring * std::sin(yaw), guest.Z};
                FVector ground{};
                if (!E::ProjectToNav(me, at, {300.f, 300.f, 3000.f}, &ground)) continue;
                bool clear = Apart(ground, host) >= kFarCm && Apart(ground, guest) >= kFarCm;
                for (const FVector& given : s_given) clear = clear && Apart(ground, given) >= kApartCm;
                if (!clear) continue;
                s_given.push_back(ground);
                out = {ground.X, ground.Y, ground.Z + kDropCm};
                found = true;
            }
        }
    });
    if (!found) TU::Invalid("no place to drop a creature, %.0f cm from both players, was found", kFarCm);
    return found;
}

// The host's read of a body, its stuck timer held off. Game thread.
Shape Read(const Body& b) {
    void* const actor = b.ref.Get();
    if (actor && b.kind == kZombie) ue_wrap::kismet_timer::Clear(actor, ST::kStuckTimer);
    return ShapeOf(actor);
}

bool Out(const Shape& s) { return s.risen && !s.climbing && !s.hidden && s.solid && std::fabs(s.z) < 1.f; }

// Health past any harm. A zombie that stands still hurts itself (its stuck check, 10 of its 40), and nobody reads it, so
// nothing clears that check, while the guest is away; a hound could die of the one blow whose sound is judged.
bool Lasts(void* actor) {
    return actor && ue_wrap::field_io::WriteFloatProperty(actor, L"health", 1.0e9f);
}

bool Drop(Cls kind, Body& out) {
    FVector at{};
    if (!Above(at) || !Raise(kind, at, out)) return false;
    bool lasts = kind != kZombie;
    TU::OnGT([&] {
        void* const actor = out.ref.Get();
        if (!lasts) lasts = Lasts(actor);
        Log("on the host at its spawn", out.eid, ShapeOf(actor));
    });
    if (!lasts) TU::Invalid("the health of eid=%u was not written", out.eid);
    return lasts;
}

std::string Looks(const Shape& s) { return Narrow(s.skin) + " " + Narrow(s.gait); }

bool StepTwelve(std::vector<Body>& twelve) {
    TU::StepIs("1");
    for (Body& z : twelve)
        if (!Drop(kZombie, z) || !TU::Asked("born " + std::to_string(z.eid), 90)) return false;
    int out = 0;
    if (!TU::Poll("the twelve to climb out on the host", 180, [&] {
            out = 0;
            for (const Body& z : twelve)
                if (Out(Read(z))) ++out;
            return out == kTwelve;
        })) {
        TU::Invalid("on the host %d of the twelve climbed out", out);
        return false;
    }
    for (const Body& z : twelve) {
        Shape s;
        uint32_t sent = 0;
        TU::OnGT([&] {
            s = Read(z);
            sent = StatOf(z.eid).messages;
            Log("once out on the host", z.eid, s);
        });
        const std::string rose = "rose " + std::to_string(z.eid) + " " + std::to_string(sent) + " " + Looks(s);
        if (!TU::Asked(rose, 180)) return false;
    }
    TU::StepPassed();
    return true;
}

bool StepRemoved() {
    TU::StepIs("2");
    Body z;
    if (!Drop(kZombie, z) || !Seen(z)) return false;
    if (!TU::Poll("its climb on the host", 120, [&] { return Read(z).climbing; })) {
        TU::Invalid("the dropped zombie never climbed on the host");
        return false;
    }
    if (!TU::Asked("climbing " + std::to_string(z.eid), 120)) return false;
    Shape s;
    TU::OnGT([&] { s = Read(z); });
    if (!s.climbing) {
        TU::Invalid("its climb was over before it could be removed");
        return false;
    }
    Destroy(z);
    if (!TU::Asked("gone " + std::to_string(z.eid), 90)) return false;
    TU::StepPassed();
    return true;
}

bool PlayRate(void* timeline, float rate) {
    void* const fn = timeline ? R::FindDispatchFunctionCached(R::ClassOf(timeline), L"SetPlayRate") : nullptr;
    ue_wrap::ParamFrame frame(fn);
    return fn && frame.valid() && frame.Set<float>(L"NewRate", rate) && ue_wrap::Call(timeline, frame);
}

bool StepJoinInClimb(std::vector<Body>& twelve) {
    TU::StepIs("3");
    Body slow;
    if (!Drop(kZombie, slow) || !Seen(slow)) return false;
    bool slowed = false;
    if (!TU::Poll("its climb to be well under way", 120, [&] {
            const Shape s = Read(slow);
            if (!s.climbing || s.place < kSlowAt) return false;
            slowed = PlayRate(ObjectIn(slow.ref.Get(), L"riseTL"), kSlowRate);
            return true;
        }) ||
        !slowed) {
        TU::Invalid("the dropped zombie's climb could not be slowed %.1f s into it", kSlowAt);
        return false;
    }
    if (!Rejoined() || !TU::Asked("load", 180)) return false;
    bool numbered = false;
    Shape s;
    uint32_t sent = 0;
    TU::OnGT([&] {
        numbered = Renumber(slow);
        for (Body& z : twelve) numbered = Renumber(z) && numbered;
        if (!numbered) return;
        s = Read(slow);
        sent = StatOf(slow.eid).toJoiner;
        Log("slowed, on the host after the rejoin", slow.eid, s);
    });
    if (!numbered || !s.climbing || s.solid) {
        TU::Invalid("after the rejoin on the host: numbered %d, the slowed climb runs %d, solid %d", numbered ? 1 : 0,
                    s.climbing ? 1 : 0, s.solid ? 1 : 0);
        return false;
    }
    if (!TU::Asked("joined " + std::to_string(slow.eid) + " " + std::to_string(sent) + " " +
                       std::to_string(static_cast<int>(s.place * 1000.f)), 300))
        return false;
    TU::OnGT([&] {
        s = Read(slow);
        PlayRate(ObjectIn(slow.ref.Get(), L"riseTL"), 1.f);
    });
    if (!s.climbing) {
        TU::Invalid("the host's slowed climb was over before the guest had judged it");
        return false;
    }
    Destroy(slow);
    TU::StepPassed();
    return true;
}

bool StepAfterRejoin(const std::vector<Body>& twelve) {
    TU::StepIs("4");
    for (const Body& z : twelve) {
        Shape s;
        uint32_t sent = 0;
        TU::OnGT([&] {
            s = Read(z);
            sent = StatOf(z.eid).toJoiner;
            Log("on the host after the rejoin", z.eid, s);
        });
        if (!Out(s)) {
            TU::Invalid("eid=%u no longer stands on the host after the rejoin", z.eid);
            return false;
        }
        if (!TU::Asked("stands " + std::to_string(z.eid) + " " + std::to_string(sent) + " " + Looks(s), 180))
            return false;
    }
    for (const Body& z : twelve) Destroy(z);
    TU::StepPassed();
    return true;
}

bool StepDugOut() {
    TU::StepIs("5");
    FVector at{};
    bool placed = false;
    // Near the guest, whose own hand is to reach it.
    TU::OnGT([&] { placed = ST::Puppet() && ST::PlaceAhead(ST::Puppet(), ST::kRangedCm, at); });
    if (!placed) TU::Invalid("no place %.0f cm ahead of the guest was found", ST::kRangedCm);
    Body h;
    at.Z += kDropCm;
    if (!placed || !Raise(kHound, at, h) || !TU::Asked("born " + std::to_string(h.eid), 90)) return false;
    if (!TU::Poll("the hound to dig itself out", 120, [&] { return !Read(h).hidden; })) {
        TU::Invalid("the dropped hound never showed on the host");
        return false;
    }
    uint32_t sent = 0;
    bool lasts = false;
    TU::OnGT([&] {
        sent = StatOf(h.eid).messages;
        lasts = Lasts(h.ref.Get());  // its own health is set as it digs out
        Log("dug out on the host", h.eid, Read(h));
    });
    if (!lasts) {
        TU::Invalid("the health of eid=%u was not written", h.eid);
        return false;
    }
    if (!TU::Asked("shown " + std::to_string(h.eid) + " " + std::to_string(sent), 90)) return false;
    if (!ST::Strike(kClass[kHound].cls, "hound")) return false;
    if (!TU::Poll("the hound's hit sound to be sent", 30,
                  [&] { return NamedSound(h.eid, h.cls, kHitSound, /*played=*/false); })) {
        std::string said;
        TU::OnGT([&] { said = SaySent(h.eid, h.cls); });
        TU::Invalid("the struck hound sent no hit sound; it sent %hs", said.c_str());
        return false;
    }
    TU::OnGT([&] { sent = StatOf(h.eid).messages; });
    if (!TU::Asked("hitsound " + std::to_string(h.eid) + " " + std::to_string(sent), 90)) return false;
    Destroy(h);
    TU::StepPassed();
    return true;
}

}  // namespace

void RunLooksHost() {
    if (!PS::Begin(TU::Tag()) || !ST::HostUp()) return;
    TU::OnGT([] { ListenSent(); });  // before any creature
    if (!ST::GuestAlive() || !TU::Asked("load", 180)) return;
    bool held = false;
    TU::OnGT([&] { held = ST::GuardSelf(true); });
    if (!held) TU::Invalid("startInvinc would not hold on the host");
    if (!held || !TU::Asked("guard", 60)) return;
    std::vector<Body> twelve(kTwelve);
    if (StepTwelve(twelve) && StepRemoved() && StepJoinInClimb(twelve) && StepAfterRejoin(twelve) && StepDugOut())
        TU::PassAll();
}

void RunLooksGuest() {
    if (!PS::Begin(TU::Tag())) return;
    // Before this life joins, so that no copy binds unseen.
    TU::OnGT([] {
        CC::SetLookObserver(&OnLook);
        coop::mirror_defer::OnReveal(&OnRevealed);
    });
    TU::RunGuest(&ST::GuestReady, "rejoin", &GuestSayReady, &Run);
}

}  // namespace coop::dev::show_drill
