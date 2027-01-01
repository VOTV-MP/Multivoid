// coop/dev/madness_drill_shots.cpp -- the madness drill's shots arm: the guest fires the event's guns at a grunt the host
// stands, and the host's count judges. See coop/dev/madness_drill.h.

#include "madness_drill_detail.h"

#include "drill_creature_stage.h"  // the players stood ready (src-local)
#include "drill_turns.h"           // the turns and the verdict (src-local)

#include "harness/session_runtime.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/director/director.h"  // LookAt
#include "coop/dev/drill_hand.h"         // the fire key's press and release
#include "coop/dev/drill_marker.h"
#include "coop/dev/frame_gaps.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"  // LocalHandActor
#include "coop/player/players_registry.h"
#include "coop/shots/shot_counters.h"
#include "coop/shots/shot_outbox.h"  // Drained

#include "ue_wrap/actors/item_spawn.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_pawn.h"
#include "ue_wrap/world/world_instances.h"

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
namespace PL = coop::players;
namespace PS = harness::autotest::peer_signal;
namespace R  = ue_wrap::reflection;
namespace TU = coop::dev::drill_turns;
namespace WI = ue_wrap::world_instances;
using ue_wrap::FVector;

// ---- the guest's own shots ----

constexpr int kShots = 16;      // past what any measured gun needs to end a grunt: 1, 4 and 10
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

// The camera turned at the copy; false once the copy has ended. Game thread.
bool Aim() {
    void* const me = PL::Registry::Get().Local();
    FVector at{};
    if (!me || TargetHealth() <= 0.f || !E::TryGetActorLocation(g_target.Get(), at)) return false;
    E::SetControlRotation(E::GetController(me), coop::director::LookAt(E::GetCameraLocation(), at));
    return true;
}

// One press and release of the fire key, when the gun's own reload lets it. False to stop: the copy has ended, or the
// hand holds nothing. Game thread.
bool FireOnce(int& shots, int& hits) {
    void* const me = PL::Registry::Get().Local();
    void* const gun = coop::hand_item::LocalHandActor();
    const float health = TargetHealth();
    if (!me || !gun || health <= 0.f) return false;
    const int ammo = FieldOf<int>(gun, L"ammo_primary");
    if (FieldOf<float>(gun, L"reload_primary") > 0.f || ammo <= 0) return true;
    if (!coop::dev::drill_hand::PressFire(me) || !coop::dev::drill_hand::ReleaseFire(me)) return false;
    if (FieldOf<int>(gun, L"ammo_primary") >= ammo) return true;  // the press did not reach the gun
    ++shots;
    if (TargetHealth() < health) ++hits;
    return true;
}

}  // namespace

// The gun in the hand fired at the copy of the grunt at `spot`, until the copy ends or kShots have left it.
std::string Shoot(const FVector& spot) {
    coop::dev::frame_gaps::Start();
    if (!TU::Poll("a copy of the host's grunt", 15, [&] {
            g_target.Set(Nearest(kGrunt, spot, 500.f));
            return g_target.Get() != nullptr;
        }))
        return "INVALID no copy of the host's grunt came";
    uint64_t sent = 0;
    TU::OnGT([&] { sent = coop::shots::GetCounters().hitMsgsSent; });
    int  shots = 0, hits = 0;
    bool on = true;
    for (int i = 0; i < kAimTries && shots < kShots && on; ++i) {
        TU::OnGT([&] { on = Aim(); });
        if (!on) break;
        const uint64_t from = coop::dev::frame_gaps::Serial();  // the camera follows the aim at the next frame
        for (int w = 0; w < 100 && coop::dev::frame_gaps::Serial() < from + 2; ++w) ::Sleep(5);
        TU::OnGT([&] { on = FireOnce(shots, hits); });
    }
    bool ended = false;
    TU::OnGT([&] {
        ended = TargetHealth() <= 0.f;
        sent = coop::shots::GetCounters().hitMsgsSent - sent;
    });
    return TU::Text("ok %d %d %llu %d", shots, hits, static_cast<unsigned long long>(sent), ended ? 1 : 0);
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

constexpr float kShotCm = 800.f;  // past the hand's reach, so the fire key shoots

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

// One gun's measure: a grunt of the event's count stands ahead of the guest, which shoots it with `cls` by the fire key,
// and the host's count says whether the shots reached the host. False on an answer that ends the run; `passed` is the gun's.
bool Measure(const wchar_t* cls, const char* name, bool& passed) {
    TU::StepIs(name);
    TU::OnGT([] { ClearGrunts(); });
    ::Sleep(kSettleMs);
    const std::wstring wide(cls);
    if (!TU::Asked("take " + std::string(wide.begin(), wide.end()), 60)) return false;
    const bool uncounted = CF::ResolveEnum(coop::config_registry::rows::madness_red) == "count";
    ue_wrap::CachedObjRef grunt;
    FVector spot{};
    int     count0 = -1;
    TU::OnGT([&] {
        void* const puppet = DS::Puppet();
        if (!puppet || !DS::PlaceAhead(puppet, kShotCm, spot)) return;
        void* const stood = ue_wrap::item_spawn::Spawn(kGrunt, spot);
        if (!stood) return;
        E::SetActorTickEnabled(stood, false);  // its run is its tick's: it stands where the line is
        if (!uncounted) CountedBy(stood, Master());
        count0 = Kills();
        grunt.Set(stood);
    });
    if (!grunt.Raw()) return TU::Invalid("the host could stand no grunt ahead of the guest"), false;
    std::string answer;
    if (TU::Ask(TU::Text("shoot %.0f %.0f %.0f", spot.X, spot.Y, spot.Z), 120, answer) != TU::Answer::Ok) return false;
    int                shots = 0, hits = 0, endedAtShots = 0;
    unsigned long long msgs = 0;
    if (sscanf_s(answer.c_str(), "%d %d %llu %d", &shots, &hits, &msgs, &endedAtShots) != 4)
        return TU::Invalid("the guest's answer did not read: %s", answer.c_str()), false;
    if (shots == 0) return TU::Invalid("no shot left the %hs: the line to the grunt was not clear", name), false;
    const uint32_t token = TU::Mark(DM::Tag::kMadness);
    std::string    ended;
    if (!token || TU::Ask(TU::Text("fence %u", token), 90, ended) != TU::Answer::Ok) return false;
    if (!TU::Poll("the guest's mark back", 60, [&] { return DM::Last(DM::Tag::kMadness) >= token; }))
        return TU::Invalid("the guest's mark never came back"), false;
    ::Sleep(kSettleMs);  // the hits ahead of the mark are judged, and a grunt they ended is gone
    int  count = -1;
    bool gone = false;
    TU::OnGT([&] {
        count = Kills();
        gone = !grunt.Alive();
    });
    passed = gone && count == count0 + 1;
    UE_LOGI("madness: %hs: %d shot(s) fired by the guest, %d hit(s) seen on its copy, %llu hit message(s) sent, its copy "
            "ended=%hs; the host's grunt ended=%d, its count %d -> %d -- %hs",
            name, shots, hits, msgs, ended.c_str(), gone ? 1 : 0, count0, count, passed ? "PASS" : "FAIL");
    return true;
}

}  // namespace

// The guest's shots with the guns the event gives, by the fire key: each counts only when the host's count rose by one.
void Shots() {
    if (!PS::Begin(TU::Tag()) || !DS::HostUp() || !DS::GuestAlive()) return;
    TU::StepIs("stage");
    TU::OnGT([] { DS::GuardSelf(true); });
    if (!TU::Asked("guard", 30) || !SendGuestAway()) return;

    TU::StepIs("guns");
    if (!Begin() || !GuestBegan() || !HostCounts() || !GunsMatch()) return;
    TU::StepPassed();

    // Every gun is measured and said at once, so one launch tells all three; the run's verdict follows the last.
    struct Measured { const wchar_t* cls; const char* name; };
    constexpr Measured kMeasured[] = {{L"prop_funGun_pistol_mc_C", "pistol_mc"},
                                      {L"prop_funGun_mc_C", "funGun_mc"},
                                      {L"prop_funGun_auto_mc_C", "auto_mc"}};
    std::string failed;
    for (const Measured& gun : kMeasured) {
        bool passed = false;
        if (!Measure(gun.cls, gun.name, passed)) return;
        if (passed) TU::StepPassed();
        else failed += std::string(" ") + gun.name;
    }
    if (!failed.empty()) return TU::Fail("the guest's shots did not count on the host with%s", failed.c_str());
    TU::PassAll();
}

}  // namespace coop::dev::madness_drill
