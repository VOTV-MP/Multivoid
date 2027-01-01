// coop/dev/madness_drill_shots.cpp -- the madness drill's shots arm: the guest fires the event's guns at a grunt the host
// hangs frozen, and the host's count judges. See coop/dev/madness_drill.h.

#include "madness_drill_detail.h"

#include "drill_creature_stage.h"  // the players stood ready (src-local)
#include "drill_turns.h"           // the turns and the verdict (src-local)

#include "harness/session_runtime.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/director/director.h"  // LookAt
#include "coop/dev/drill_ground.h"       // Dist
#include "coop/dev/drill_hand.h"         // the fire key's press and release
#include "coop/dev/drill_marker.h"
#include "coop/dev/frame_gaps.h"
#include "coop/element/registry.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"  // LocalHandActor
#include "coop/player/players_registry.h"
#include "coop/shots/shot_counters.h"
#include "coop/shots/shot_outbox.h"  // Drained

#include "ue_wrap/actors/item_spawn.h"
#include "ue_wrap/actors/prop.h"        // GetStaticMesh
#include "ue_wrap/actors/prop_flags.h"  // CallSetPropProps, IsFrozen
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/trace.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_component.h"  // TryGetComponentBounds
#include "ue_wrap/engine/engine_pawn.h"
#include "ue_wrap/world/world_instances.h"

#include <windows.h>

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace coop::dev::madness_drill {
namespace {

namespace CF = coop::config;
namespace DM = coop::dev::drill_marker;
namespace DS = coop::dev::drill_stage;
namespace E  = ue_wrap::engine;
namespace EL = coop::element;
namespace PL = coop::players;
namespace PS = harness::autotest::peer_signal;
namespace R  = ue_wrap::reflection;
namespace TU = coop::dev::drill_turns;
namespace WI = ue_wrap::world_instances;
using ue_wrap::FVector;

// ---- the guest's own shots ----

constexpr int kShots = 48;      // the automatic needs 10 hits to end a grunt, and about half of its clear shots pass it by
constexpr int kAimTries = 600;  // a bound on the aims tried; the count of shots that left says what came of them

ue_wrap::CachedObjRef g_target;  // the guest's copy of the grunt it shoots at

template <class T>
T FieldOf(void* obj, const wchar_t* name) {
    const int32_t off = obj ? R::FindPropertyOffset(R::ClassOf(obj), name) : -1;
    T v{};
    if (off >= 0) std::memcpy(&v, static_cast<const uint8_t*>(obj) + off, sizeof(v));
    return v;
}

float TargetHealth() { return FieldOf<float>(g_target.Get(), L"health"); }

// The grunt hangs where it is: frozen by the game's own setter, so no physics moves it while it is shot at. A frozen
// grunt takes damage and ends as any other. Game thread.
bool Freeze(void* grunt) {
    return grunt && ue_wrap::prop::CallSetPropProps(grunt, /*isStatic=*/false, /*frozen=*/true, /*active=*/false,
                                                    /*sleeping=*/false);
}

// The middle of the grunt's own mesh: its origin lies at the floor. Game thread.
bool Middle(void* grunt, FVector& out) {
    FVector extent{};
    return grunt && E::TryGetComponentBounds(ue_wrap::prop::GetStaticMesh(grunt), out, extent);
}

// The camera turned at the copy's middle; false once the copy has ended. Game thread.
bool Aim() {
    void* const me = PL::Registry::Get().Local();
    FVector at{};
    if (!me || TargetHealth() <= 0.f || !Middle(g_target.Get(), at)) return false;
    E::SetControlRotation(E::GetController(me), coop::director::LookAt(E::GetCameraLocation(), at));
    return true;
}

struct Types { const uint8_t* data; int32_t num; int32_t max; };  // an array of one-byte EObjectTypeQuery

// The object types the gun's own trace asks, prop_funGun_C's `d`.
Types TraceTypes(void* gun) { return FieldOf<Types>(gun, L"d"); }

// What the gun's `d` holds, into the log: its class's defaults are not in the Blueprint's dump.
void SayTraceTypes(void* gun) {
    const Types types = TraceTypes(gun);
    std::string held;
    for (int32_t i = 0; i < types.num && i < 32; ++i) held += TU::Text(" %d", types.data[i]);
    UE_LOGI("madness: %ls traces the object types%s", R::ClassNameOf(gun).c_str(), held.c_str());
}

constexpr float kShotCm = 800.f;           // the grunt's distance, past the hand's reach, so the fire key shoots
constexpr float kBornCm = 60.f;            // the grunt is born, and frozen, this far above its ground
constexpr float kGruntTopCm = 90.f;        // the line of fire is asked free from there to this far higher
constexpr float kGroundBandCm = 250.f;     // how far the grunt's ground may be from the guest's feet, in height
constexpr float kGroundTraceCm = 50000.f;  // the ground trace, above and below the feet

// The gun's own trace from the camera to `to`, over the object types its fireBulletPrimary asks, past what that trace
// ignores: the shooter, the gun and its `ignoreActor`. Empty when it ran; else the INVALID answer. Game thread.
std::string GunLine(void* me, void* gun, const FVector& to, ue_wrap::trace::Hit& hit) {
    const Types types = TraceTypes(gun);
    if (!types.data || types.num <= 0 || types.num > 32) return "INVALID the gun's trace types do not read";
    void* const ignore[] = {gun, FieldOf<void*>(gun, L"ignoreActor")};
    if (!ue_wrap::trace::LineHitForObjects(me, E::GetCameraLocation(), to, types.data, types.num, ignore, ignore[1] ? 2 : 1,
                                           &hit))
        return "INVALID the gun's line could not be traced";
    return {};
}

// The line to the grunt's middle. Empty when it ends on the grunt; else the INVALID answer. Game thread.
std::string LineToGrunt(void* me, void* gun) {
    FVector middle{};
    if (!Middle(g_target.Get(), middle)) return "INVALID the grunt's bounds do not read";
    ue_wrap::trace::Hit hit;
    const std::string bad = GunLine(me, gun, middle, hit);
    if (!bad.empty()) return bad;
    if (!hit.blocked) return "INVALID the line to the grunt's middle met nothing";
    if (hit.actor == g_target.Get()) return {};
    return TU::Text("INVALID %ls stands on the line to the grunt, %.0f cm from the camera",
                    hit.actor ? R::ClassNameOf(hit.actor).c_str() : L"something unread", hit.distance);
}

// One press and release of the fire key, when the gun's own reload lets it and the line to the grunt is clear. False to
// stop: the copy has ended, the hand holds nothing, or the line is not clear, which `bad` then answers. Game thread.
bool FireOnce(int& shots, int& hits, std::string& bad) {
    void* const me = PL::Registry::Get().Local();
    void* const gun = coop::hand_item::LocalHandActor();
    const float health = TargetHealth();
    if (!me || !gun || health <= 0.f) return false;
    const int ammo = FieldOf<int>(gun, L"ammo_primary");
    if (FieldOf<float>(gun, L"reload_primary") > 0.f || ammo <= 0) return true;
    bad = LineToGrunt(me, gun);
    if (!bad.empty()) return false;
    if (!coop::dev::drill_hand::PressFire(me) || !coop::dev::drill_hand::ReleaseFire(me)) return false;
    if (FieldOf<int>(gun, L"ammo_primary") >= ammo) return true;  // the press did not reach the gun
    if (++shots == 1) SayTraceTypes(gun);
    if (TargetHealth() < health) ++hits;
    return true;
}

}  // namespace

// Ground for the host's grunt, chosen by the one who shoots: kShotCm out in 16 directions, the first floor a trace down
// finds within kGroundBandCm of this player's feet, with the gun's own line free to where the grunt will hang; of those
// the nearest in height. The guest asks, since a fence stops its gun's line that no trace of the world's floor meets.
std::string Ground() {
    std::string answer;
    TU::OnGT([&] {
        void* const me = PL::Registry::Get().Local();
        void* const gun = coop::hand_item::LocalHandActor();
        FVector at{};
        if (!me || !gun || !E::TryGetActorLocation(me, at)) return void(answer = "INVALID the guest holds no gun to aim");
        const float   feet = at.Z - E::GetActorCharacterHalfHeight(me);
        const uint8_t world[] = {0};
        float nearest = kGroundBandCm;
        std::wstring stops;
        int floors = 0;
        answer.clear();
        for (int i = 0; i < 16; ++i) {
            const float a = static_cast<float>(i) * 0.3927f;
            const float x = at.X + kShotCm * std::cos(a), y = at.Y + kShotCm * std::sin(a);
            ue_wrap::trace::Hit down, low, high;
            if (!ue_wrap::trace::LineHitForObjects(me, {x, y, feet + kGroundTraceCm}, {x, y, feet - kGroundTraceCm}, world, 1,
                                                   nullptr, 0, &down) ||
                !down.blocked)
                continue;
            const float off = std::fabs(down.point.Z - feet);
            if (off > kGroundBandCm) continue;
            ++floors;
            const float born = down.point.Z + kBornCm;
            std::string bad = GunLine(me, gun, {x, y, born}, low);
            if (bad.empty()) bad = GunLine(me, gun, {x, y, born + kGruntTopCm}, high);
            if (!bad.empty()) return void(answer = bad);
            const ue_wrap::trace::Hit& stop = low.blocked ? low : high;
            if (stop.blocked) {
                if (stop.actor) stops = R::ClassNameOf(stop.actor);
                continue;
            }
            if (off > nearest) continue;
            nearest = off;
            answer = TU::Text("ok %.1f %.1f %.1f", down.point.X, down.point.Y, down.point.Z);
        }
        if (answer.empty())
            answer = TU::Text("INVALID no free line of fire round the guest: %d of 16 floors in reach, the last stopped by %ls",
                              floors, stops.empty() ? L"nothing" : stops.c_str());
    });
    return answer;
}

// The gun in the hand fired at the copy of the host's grunt, until the copy ends or kShots have left it. The copy is
// frozen here by this game's own setter: no lane sends a bare flag change of a prop at rest. It may have fallen before
// that, so it is then put on the host's spot and read back.
std::string Shoot(const std::string& args) {
    constexpr float kCopyCm = 50.f;  // how far the copy may stand from the host's grunt
    uint32_t eid = 0;
    FVector  host{};
    if (sscanf_s(args.c_str(), "%u %f %f %f", &eid, &host.X, &host.Y, &host.Z) != 4)
        return "INVALID the shoot command did not read";
    coop::dev::frame_gaps::Start();
    if (!TU::Poll("a copy of the host's grunt", 15, [&] {
            g_target.Set(EL::LiveActorOfType(static_cast<EL::ElementId>(eid), EL::ElementType::Prop));
            return g_target.Get() != nullptr;
        }))
        return "INVALID no copy of the host's grunt came";
    bool    frozen = false;
    FVector at{};
    TU::OnGT([&] {
        frozen = Freeze(g_target.Get());
        if (!frozen) return;
        E::SetActorLocation(g_target.Get(), host);
        E::TryGetActorLocation(g_target.Get(), at);
    });
    if (!frozen) return "INVALID the guest's copy could not be frozen";
    if (coop::dev::drill_ground::Dist(at, host) > kCopyCm)
        return TU::Text("INVALID the guest's copy stands at (%.0f, %.0f, %.0f), the host's grunt at (%.0f, %.0f, %.0f)",
                        at.X, at.Y, at.Z, host.X, host.Y, host.Z);
    int         shots = 0, hits = 0;
    bool        on = true;
    std::string bad;
    for (int i = 0; i < kAimTries && shots < kShots && on; ++i) {
        TU::OnGT([&] { on = Aim(); });
        if (!on) break;
        const uint64_t from = coop::dev::frame_gaps::Serial();  // the camera follows the aim at the next frame
        for (int w = 0; w < 100 && coop::dev::frame_gaps::Serial() < from + 2; ++w) ::Sleep(5);
        TU::OnGT([&] { on = FireOnce(shots, hits, bad); });
    }
    if (!bad.empty()) return bad;
    bool ended = false;
    TU::OnGT([&] { ended = TargetHealth() <= 0.f; });
    return TU::Text("ok %d %d %d", shots, hits, ended ? 1 : 0);
}

// The host's mark awaited, the guest's hit reports gone, then the mark sent back behind them: whether the copy has ended.
std::string Fence(uint32_t token) {
    if (!TU::AwaitMark(DM::Tag::kMadness, token)) return "INVALID the host's mark never came";
    if (!TU::Poll("the guest's hit reports to go", 30, [] { return coop::shots::outbox::Drained(); }))
        return "INVALID the guest's hit reports never left";
    bool sent = false, ended = false;
    TU::OnGT([&] {
        sent = DM::Send(harness::session_runtime::Session(), DM::Tag::kMadness, token);
        ended = TargetHealth() <= 0.f;
    });
    if (!sent) return "INVALID the guest's mark was not sent";
    return ended ? "ok 1" : "ok 0";
}

// ---- the guest's shots, judged by the host's count ----

namespace {

constexpr DWORD kSettleMs = 2000;
constexpr float kStrayCm = 200.f;  // how far the frozen grunt may be from where it hung, at the verdict

// The grunts standing on the host are ended, so the line holds the one grunt. Each is a kill, counted before the judged one.
void ClearGrunts() {
    std::vector<void*> all;
    WI::ForEach(
        kGrunt, [](void* ctx, void* obj) { static_cast<std::vector<void*>*>(ctx)->push_back(obj); }, &all);
    for (void* grunt : all) E::DestroyActor(grunt);
}

// The grunt counted by the event's count, as the master's own spawnGrunt hands it.
void CountedBy(void* grunt, void* master) {
    void* const widget = ObjectOf(master, L"killcount");
    const int32_t off = widget ? R::FindPropertyOffset(R::ClassOf(grunt), L"killcount") : -1;
    if (off >= 0) std::memcpy(static_cast<uint8_t*>(grunt) + off, &widget, sizeof(widget));
}

// The master's tick and points as they stood before the leg's first change, put back when the leg ends, however it
// ends. It dies on the drill's thread.
struct MasterWas {
    ue_wrap::CachedObjRef master;
    bool    tick = false;
    int32_t points = 0;
    ~MasterWas() {
        TU::OnGT([this] {
            void* const m = master.Get();
            const int32_t off = m ? R::FindPropertyOffset(R::ClassOf(m), L"points") : -1;
            if (off < 0) return;
            E::SetActorTickEnabled(m, tick);
            std::memcpy(static_cast<uint8_t*>(m) + off, &points, sizeof(points));
        });
    }
};

// The host's master rolls no grunt of its own in this leg: its tick off, and its fourth-kill count far from a bonus.
bool QuietMaster(MasterWas& was) {
    void* const master = Master();
    const int32_t off = master ? R::FindPropertyOffset(R::ClassOf(master), L"points") : -1;
    if (off < 0) return false;
    if (!was.master.Raw()) {
        was.master.Set(master);
        was.tick = E::IsActorTickEnabled(master);
        std::memcpy(&was.points, static_cast<const uint8_t*>(master) + off, sizeof(was.points));
    }
    E::SetActorTickEnabled(master, false);
    const int32_t low = -1000000;
    std::memcpy(static_cast<uint8_t*>(master) + off, &low, sizeof(low));
    return true;
}

// The grunts standing on the host besides `mine`.
int OtherGrunts(void* mine) {
    struct Others { void* mine; int n = 0; } o{mine};
    WI::ForEach(
        kGrunt,
        [](void* ctx, void* obj) {
            Others& others = *static_cast<Others*>(ctx);
            if (obj != others.mine) ++others.n;
        },
        &o);
    return o.n;
}

// One gun's measure: a grunt of the event's count hangs frozen ahead of the guest, which shoots it with `cls` by the fire
// key, and the host says whether the shots reached it: it accepted a shot report of the gun's row `row` and refused none,
// and its count went up. No other grunt may stand at its start or its verdict. False on an answer that ends the run;
// `passed` is the gun's.
bool Measure(const wchar_t* cls, const char* name, uint8_t row, MasterWas& was, bool& passed) {
    TU::StepIs(name);
    bool quiet = false;
    TU::OnGT([&] {
        quiet = QuietMaster(was);
        if (quiet) ClearGrunts();
    });
    if (!quiet) return TU::Invalid("the host's master could not be kept from rolling grunts"), false;
    ::Sleep(kSettleMs);
    const std::wstring wide(cls);
    if (!TU::Asked("take " + std::string(wide.begin(), wide.end()), 60)) return false;
    const bool uncounted = CF::ResolveEnum(coop::config_registry::rows::madness_red) == "count";
    ue_wrap::CachedObjRef grunt;
    FVector ground{}, spot{};
    int     count0 = -1, others = 0;
    uint64_t accepted = 0, refused = 0;  // the host's own counts of the reports, before the guest shoots
    std::string found;
    if (TU::Ask("ground", 30, found) != TU::Answer::Ok) return false;
    if (sscanf_s(found.c_str(), "%f %f %f", &ground.X, &ground.Y, &ground.Z) != 3)
        return TU::Invalid("the guest's ground did not read: %s", found.c_str()), false;
    TU::OnGT([&] {
        const coop::shots::LaneCounters c = coop::shots::GetCounters();
        accepted = c.judgedBy[row];
        refused = c.refused;
        others = OtherGrunts(nullptr);
        if (others) return;
        void* const stood = ue_wrap::item_spawn::Spawn(kGrunt, FVector{ground.X, ground.Y, ground.Z + kBornCm});
        // Frozen in the task that spawned it, before any physics step: it hangs over its ground, so a line to it clears
        // the floor, and the guest's copy and the verdict are measured from where it is read here.
        if (!stood || !Freeze(stood) || !E::TryGetActorLocation(stood, spot)) return;
        E::SetActorTickEnabled(stood, false);
        if (!uncounted) CountedBy(stood, Master());
        count0 = Kills();
        grunt.Set(stood);
    });
    if (others) return TU::Invalid("%d grunt(s) besides the shot one stood at the start", others), false;
    if (!grunt.Raw()) return TU::Invalid("the host could stand no grunt ahead of the guest"), false;
    uint32_t eid = 0;
    if (!TU::Poll("the stood grunt's element", 15, [&] {
            const EL::ElementId id = EL::Registry::Get().EidForActor(grunt.Get());
            if (id == EL::kInvalidId) return false;
            eid = static_cast<uint32_t>(id);
            return true;
        }))
        return TU::Invalid("the stood grunt got no element"), false;
    std::string answer;
    if (TU::Ask(TU::Text("shoot %u %.1f %.1f %.1f", eid, spot.X, spot.Y, spot.Z), 120, answer) != TU::Answer::Ok)
        return false;
    int shots = 0, hits = 0, endedAtShots = 0;
    if (sscanf_s(answer.c_str(), "%d %d %d", &shots, &hits, &endedAtShots) != 3)
        return TU::Invalid("the guest's answer did not read: %s", answer.c_str()), false;
    if (shots == 0) return TU::Invalid("no shot left the %hs", name), false;
    const uint32_t token = TU::Mark(DM::Tag::kMadness);
    std::string    ended;
    if (!token || TU::Ask(TU::Text("fence %u", token), 90, ended) != TU::Answer::Ok) return false;
    if (!TU::Poll("the guest's mark back", 60, [&] { return DM::Last(DM::Tag::kMadness) >= token; }))
        return TU::Invalid("the guest's mark never came back"), false;
    ::Sleep(kSettleMs);  // the hits ahead of the mark are judged, and a grunt they ended is gone
    int   count = -1;
    bool  gone = false, thawed = false;
    float strayed = 0.f;
    TU::OnGT([&] {
        const coop::shots::LaneCounters c = coop::shots::GetCounters();
        accepted = c.judgedBy[row] - accepted;
        refused = c.refused - refused;
        count = Kills();
        gone = !grunt.Alive();
        others = OtherGrunts(grunt.Get());
        thawed = !gone && !ue_wrap::prop::IsFrozen(grunt.Get());
        FVector at{};
        if (!gone && E::TryGetActorLocation(grunt.Get(), at)) strayed = coop::dev::drill_ground::Dist(at, spot);
    });
    // A refusal is its own verdict: the grunt's end does not depend on the judge.
    if (refused) return TU::Fail("the host refused the shots of %hs", name), false;
    // Every shot that left had a clear line to the grunt, so none met is the gun's own result.
    if (hits == 0) return TU::Fail("%d clear shots, none met the grunt", shots), false;
    if (accepted == 0) return TU::Fail("%d hits with the %hs, and the host took no report of them", hits, name), false;
    if (endedAtShots == 0 && !gone)
        return TU::Invalid("%d hits of %d shots left the guest's own copy alive: too few to judge", hits, shots), false;
    if (others) return TU::Invalid("%d grunt(s) besides the shot one stood at the verdict", others), false;
    if (strayed > kStrayCm) return TU::Invalid("the host's grunt left the line: %.0f cm from its spot", strayed), false;
    if (thawed) return TU::Invalid("the host's grunt was found unfrozen at the verdict"), false;
    passed = gone && count == count0 + 1 && hits > 0 && accepted > 0;
    UE_LOGI("madness: %hs: %d shot(s) fired by the guest, %d hit(s) seen on its copy, %llu report(s) the host accepted, "
            "its copy ended=%hs; the host's grunt ended=%d, its count %d -> %d -- %hs",
            name, shots, hits, static_cast<unsigned long long>(accepted), ended.c_str(), gone ? 1 : 0, count0, count,
            passed ? "PASS" : "FAIL");
    return true;
}

}  // namespace

// The guest's shots with the guns the event gives, by the fire key, judged by the host's grunt and count.
void Shots() {
    if (!PS::Begin(TU::Tag()) || !DS::HostUp() || !DS::GuestAlive()) return;
    TU::StepIs("stage");
    TU::OnGT([] { DS::GuardSelf(true); });
    if (!TU::Asked("guard", 30) || !SendGuestAway()) return;

    TU::StepIs("guns");
    if (!Begin() || !GuestBegan() || !HostCounts() || !GunsMatch()) return;
    TU::StepPassed();

    struct Measured { const wchar_t* cls; const char* name; uint8_t row; };  // `row`: its shot row (shot_rows.h)
    constexpr Measured kMeasured[] = {{L"prop_funGun_pistol_mc_C", "pistol_mc", 1},
                                      {L"prop_funGun_mc_C", "funGun_mc", 19},
                                      {L"prop_funGun_auto_mc_C", "auto_mc", 20}};
    MasterWas was;
    for (const Measured& gun : kMeasured) {
        bool passed = false;
        if (!Measure(gun.cls, gun.name, gun.row, was, passed)) return;
        if (!passed) return TU::Fail("the guest's shots did not count on the host with %s", gun.name);
        TU::StepPassed();
    }
    TU::PassAll();
}

}  // namespace coop::dev::madness_drill
