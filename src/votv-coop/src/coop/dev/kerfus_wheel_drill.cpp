// coop/dev/kerfus_wheel_drill.cpp -- see coop/dev/kerfus_wheel_drill.h.

#include "coop/dev/kerfus_wheel_drill.h"

#include "drill_creature_stage.h"  // the players stood ready (src-local)
#include "drill_turns.h"           // the turns and the verdict (src-local)

#include "harness/autotest.h"  // IsClientRole
#include "harness/session_runtime.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/director/director.h"
#include "coop/dev/director/routes.h"  // ReachableStandpoints
#include "coop/element/registry.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/props/prop_save_data.h"
#include "coop/props/remote_prop.h"  // IsDrivenBy

#include "ue_wrap/actors/item_spawn.h"
#include "ue_wrap/actors/kerfus.h"
#include "ue_wrap/actors/player_grab.h"
#include "ue_wrap/actors/prop.h"
#include "ue_wrap/actors/save_record.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/trace.h"
#include "ue_wrap/engine/engine.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <vector>

namespace coop::dev::kerfus_wheel_drill {
namespace {

namespace DR  = coop::director;
namespace DS  = coop::dev::drill_stage;
namespace E   = ue_wrap::engine;
namespace EL  = coop::element;
namespace PG  = ue_wrap::player_grab;
namespace PS  = harness::autotest::peer_signal;
namespace PSD = coop::prop_save_data;
namespace TU  = coop::dev::drill_turns;
namespace UK  = ue_wrap::kerfus;
using ue_wrap::FVector;

constexpr float   kWalkCm = 400.f;
constexpr int     kBearings = 16;        // the ways looked at for a walk with the wheel
constexpr float   kRoomBallCm = 45.f;    // a player's width, swept along a way
constexpr float   kRoomUpCm = 90.f;      // the sweep's height, and a player's centre, above the ground
constexpr float   kGroundCm = 600.f;     // how far down the ground at a way's end is looked for
constexpr float   kWalkReachCm = 50.f;
constexpr int     kWalkS = 60;
constexpr float   kStandCm = 150.f;      // the ring of stands a take is made from
constexpr int     kStandPoints = 8;
constexpr size_t  kStandTries = 3;
constexpr int     kStandS = 30;          // one walk to a stand
constexpr float   kCameCm = 200.f;   // a Kerfus dragged kWalkCm came at least this far
constexpr float   kSameCm = 120.f;   // the two games' bodies stand in one place
constexpr float   kWheelCm = 90.f;   // the wheel is by its body
constexpr float   kRestCm = 3.f;
constexpr int     kRestLooks = 15;   // looks, 100 ms apart, with no move: it stands still
constexpr int     kWaitS = 30;

void* Me() { return coop::players::Registry::Get().Local(); }
void* KerfusOf(uint32_t eid) { return EL::LiveActorOfType(static_cast<EL::ElementId>(eid), EL::ElementType::Prop); }
float Dist(const FVector& a, const FVector& b) { return std::hypot(a.X - b.X, a.Y - b.Y, a.Z - b.Z); }

struct Stand {
    FVector at{};
    float   gap = -1.f;
    bool    read = false;
};

Stand Look(void* k) {
    Stand s;
    TU::OnGT([&] { s.read = k && E::TryGetActorLocation(k, s.at) && UK::WheelGap(k, s.gap); });
    return s;
}

// Whether what is looked at has stayed within kRestCm of one place for kRestLooks looks, so a creep does not count as
// standing. Game thread, one per wait.
struct Still {
    FVector place{};
    int     looks = 0;
    bool operator()(void* actor) {
        FVector at{};
        if (!actor || !E::TryGetActorLocation(actor, at)) return false;
        if (Dist(at, place) <= kRestCm) {
            ++looks;
        } else {
            place = at;
            looks = 0;
        }
        return looks >= kRestLooks;
    }
};

bool Rests(const char* what, void* actor) {
    Still still;
    return TU::Poll(what, kWaitS, [&] { return still(actor); });
}

// Waits until the body at `k` stands where the other game has it, on two looks running, or has stopped somewhere
// else. Either way it is judged next; false when neither came.
bool Arrives(void* k, const FVector& want) {
    Still still;
    int close = 0;
    return TU::Poll("the Kerfus to arrive or stand still", kWaitS, [&] {
        FVector at{};
        close = k && E::TryGetActorLocation(k, at) && Dist(at, want) <= kSameCm ? close + 1 : 0;
        return still(k) || close >= 2;
    });
}

// One walk of the director, waited out: by a NavMesh route with an empty hand, or with `carry` straight, keeping what
// the hand holds. True when it arrived. `k` is what the walk is about, so it is no blocker to be deleted.
bool Walked(const FVector& to, int seconds, bool carry, void* k) {
    std::shared_ptr<DR::BackgroundWalk> walk;
    TU::OnGT([&] {
        walk = DR::StartBackgroundWalk(to, kWalkReachCm, seconds, carry, /*through=*/k, /*straight=*/carry);
    });
    if (!walk) return false;
    if (!TU::Poll("the walk", seconds + 5, [&] { return walk->state.load() != 0; })) {
        DR::CancelBackgroundWalk(*walk);
        return false;
    }
    return walk->state.load() == 1;
}

// The way a walk with the wheel takes: where nothing static or movable stands from the Kerfus to the walk's end (the
// border fence is a movable one), and the ground there is the nearest to its level.
struct Way {
    bool    found = false;
    float   x = 0.f, y = 0.f;
    float   rise = 0.f;
    FVector to{};
};
Way g_way;   // the drill's own thread, or the game thread while that one waits

// Game thread.
Way FindWay(void* k) {
    static constexpr uint8_t kWalls[] = {0, 1};   // WorldStatic, WorldDynamic
    namespace T = ue_wrap::trace;
    Way best;
    FVector at{};
    if (!k || !E::TryGetActorLocation(k, at)) return best;
    const FVector from{at.X, at.Y, at.Z + kRoomUpCm};
    UK::Wheel wheel;   // an actor of its own, where the sweep starts
    UK::ReadWheel(k, wheel);
    void* const own[] = {wheel.actor ? wheel.actor : k, Me()};
    for (int i = 0; i < kBearings; ++i) {
        const float a = 6.2831853f * static_cast<float>(i) / kBearings;
        Way w;
        w.x = std::cos(a);
        w.y = std::sin(a);
        const float cm = kStandCm + kWalkCm;
        const FVector end{from.X + w.x * cm, from.Y + w.y * cm, from.Z};
        T::Hit wall{}, ground{};
        if (!T::SphereHitForObjects(k, from, end, kRoomBallCm, kWalls, 2, own, 2, &wall) || wall.blocked) continue;
        if (!T::LineHitForObjects(k, end, FVector{end.X, end.Y, end.Z - kGroundCm}, kWalls, 1, nullptr, 0, &ground) ||
            !ground.blocked)
            continue;
        w.rise = std::fabs(ground.point.Z - at.Z);
        w.to = FVector{end.X, end.Y, ground.point.Z + kRoomUpCm};
        w.found = true;
        if (!best.found || w.rise < best.rise) best = w;
    }
    return best;
}

// This player walks to a stand beside `k` and takes it by its wheel. Empty when the hand has it, or why not.
std::string Take(void* k) {
    // The director's reachable points of a ring about the Kerfus; the farthest along the walk with the wheel goes
    // first, so that walk leads away from the Kerfus.
    // On a slope the ring stands at the Kerfus's height, not at the player's.
    std::vector<FVector> stands;
    std::string trace;
    TU::OnGT([&] {
        FVector at{};
        g_way = FindWay(k);
        if (k && E::TryGetActorLocation(k, at))
            stands = DR::ReachableStandpoints(Me(), at, kStandCm, kStandPoints, kWalkReachCm, &at.Z, &trace);
    });
    if (stands.empty()) {
        UE_LOGW("kerfus_wheel: no stand: %s", trace.c_str());
        return "no route reaches a stand beside the Kerfus";
    }
    if (g_way.found)
        UE_LOGI("kerfus_wheel: the way with the wheel leads to (%.0f, %.0f, %.0f), its ground %.0f cm off the Kerfus's "
                "level", g_way.to.X, g_way.to.Y, g_way.to.Z, g_way.rise);
    std::stable_sort(stands.begin(), stands.end(), [](const FVector& a, const FVector& b) {
        return a.X * g_way.x + a.Y * g_way.y > b.X * g_way.x + b.Y * g_way.y;
    });
    bool there = false;
    for (size_t i = 0; !there && i < stands.size() && i < kStandTries; ++i)
        there = Walked(stands[i], kStandS, false, k);
    if (!there) return "no walk to a stand beside the Kerfus arrived";
    bool held = false;
    TU::OnGT([&] {
        UK::Wheel w;
        if (!k || !UK::ReadWheel(k, w)) return;
        held = PG::PickUpIntoHand(Me(), w.actor);
    });
    return held ? "" : "the wheel was not taken";
}

// Walks the way Take found with the wheel in the hand, a straight walk of the director. Empty when it arrived, or why not.
std::string Walk(void* k) {
    if (!g_way.found) return "no way without a wall leads from the Kerfus";
    return Walked(g_way.to, kWalkS, true, k) ? "" : "the walk with the wheel did not arrive";
}

// This player takes `k` by its wheel and walks kWalkCm with it. Empty when the hand has it at the end, or why not.
std::string Drag(void* k) {
    std::string why = Take(k);
    if (why.empty()) why = Walk(k);
    if (!why.empty()) return why;
    if (!Rests("the dragged Kerfus to stand", k)) return "the dragged Kerfus never stood still in the hand";
    bool held = false;
    TU::OnGT([&] { held = E::IsMainPlayerGrabbing(Me(), k); });
    return held ? "" : "the wheel left the hand on the way";
}

void LetGo(void* k) {
    TU::OnGT([&] { E::ReleaseMainPlayerGrabIfHolding(Me(), k); });
}

// ---- the guest ----

// The record step's: the Kerfus's key here, and what its record did at the land. Game thread.
struct Land {
    bool seen = false;
    bool recordOn = false;   // the record that landed was of the Kerfus on
    bool read = false;
    bool on = false;         // the copy's own, right after it
};
std::wstring g_key;
Land g_land;

void OnLand(void* actor, const std::wstring& key) {
    if (key != g_key || g_land.seen) return;
    const ue_wrap::save_record::SaveRecord* const rec = PSD::dev::LandedRecord();
    g_land.seen = true;
    // bools[1][0] of a Kerfus's record is its `active`.
    g_land.recordOn = rec && rec->bools.size() > 1 && !rec->bools[1].empty() && rec->bools[1][0] != 0;
    g_land.read = UK::ReadActive(actor, g_land.on);
}

void* Copy(uint32_t eid) {
    void* k = nullptr;
    TU::OnGT([&] { k = KerfusOf(eid); });
    return k;
}

std::string Report(void* k) {
    const Stand s = Look(k);
    if (!s.read) return "INVALID the copy did not read";
    return TU::Text("ok %.1f %.1f %.1f %.1f", s.at.X, s.at.Y, s.at.Z, s.gap);
}

// The copy once it shows the host's on/off and has arrived where the host has its Kerfus.
std::string See(uint32_t eid, bool on, const FVector& want) {
    if (!TU::Poll("the Kerfus's copy", 20, [&] { return KerfusOf(eid) != nullptr; }))
        return "INVALID the Kerfus never came";
    void* const k = Copy(eid);
    if (!TU::Poll("the copy to show the host's on/off", kWaitS, [&] {
            bool now = false;
            return UK::ReadActive(k, now) && now == on;
        }))
        return "INVALID the copy never showed the host's on/off";
    if (!Arrives(k, want)) return "INVALID the copy never arrived nor stood still";
    return Report(k);
}

// The guest takes its copy of the Kerfus on, and watches for the land of the host's record of it.
std::string TakeOn(uint32_t eid) {
    void* const k = Copy(eid);
    TU::OnGT([&] {
        g_key = k ? ue_wrap::prop::GetInteractableKeyString(k) : std::wstring();
        g_land = Land{};
        PSD::dev::SetLandObserver(&OnLand);
    });
    if (g_key.empty()) return "INVALID the copy has no key";
    const std::string why = Take(k);
    return why.empty() ? "ok" : "INVALID " + why;
}

std::string Waits() {
    if (!TU::Poll("the record to wait", kWaitS, [] { return g_land.seen || PSD::dev::Unsettled(g_key); }))
        return "INVALID the record never waited in the park";
    return g_land.seen ? "INVALID the record landed while the copy was held" : "ok";
}

// The host has turned its Kerfus off: the guest sees that, lets go, and the waiting record lands. Judged at the land.
std::string LandIt(uint32_t eid) {
    void* const k = Copy(eid);
    if (!TU::Poll("the copy to be off", kWaitS, [&] {
            bool on = true;
            return UK::ReadActive(k, on) && !on;
        }))
        return "INVALID the copy never showed the host's off";
    bool early = false;
    TU::OnGT([&] { early = g_land.seen; });
    if (early) return "INVALID the record landed while the copy was held";
    LetGo(k);
    if (!TU::Poll("the waiting record to land", kWaitS, [] { return g_land.seen; }))
        return "INVALID the record never landed";
    Land land;
    TU::OnGT([&] {
        land = g_land;
        PSD::dev::SetLandObserver(nullptr);
    });
    if (!land.recordOn) return "INVALID the record that landed was not the one of the Kerfus on";
    if (!land.read) return "INVALID the copy's on/off did not read at the land";
    return land.on ? "FAIL the record landed and switched the guest's copy on, which the host has off" : "ok";
}

std::string RunCommand(int, const std::string& command) {
    const size_t gap = command.find(' ');
    const uint32_t eid = gap == std::string::npos ? 0u : static_cast<uint32_t>(std::strtoul(command.c_str() + gap, nullptr, 10));
    const std::string verb = command.substr(0, gap);
    if (verb == "see") {
        unsigned at = 0;
        int on = 0;
        FVector want{};
        if (::sscanf_s(command.c_str(), "see %u %d %f %f %f", &at, &on, &want.X, &want.Y, &want.Z) != 5)
            return "INVALID the see command does not read";
        return See(at, on != 0, want);
    }
    if (verb == "take") return TakeOn(eid);
    if (verb == "waits") return Waits();
    if (verb == "land") return LandIt(eid);
    if (verb == "drag") {
        void* const k = Copy(eid);
        const std::string why = Drag(k);
        return why.empty() ? Report(k) : "INVALID " + why;
    }
    if (verb == "drop") {
        LetGo(Copy(eid));
        return "ok";
    }
    const std::string said = DS::GuestCommand(command);
    return said.empty() ? "INVALID an unknown command" : said;
}

// ---- the host ----

bool Read(const std::string& text, Stand& s) {
    s.read = ::sscanf_s(text.c_str(), "%f %f %f %f", &s.at.X, &s.at.Y, &s.at.Z, &s.gap) == 4;
    if (!s.read) TU::Invalid("the guest's answer does not read: %s", text.c_str());
    return s.read;
}

// `mine` and the guest's copy stand together, each wheel by its body.
bool Together(const Stand& mine, const Stand& guest) {
    if (!mine.read) return TU::Invalid("the host's Kerfus did not read"), false;
    UE_LOGI("kerfus_wheel: the host's at (%.0f, %.0f, %.0f), its wheel %.0f cm off; the guest's %.0f cm from it, its wheel %.0f",
            mine.at.X, mine.at.Y, mine.at.Z, mine.gap, Dist(mine.at, guest.at), guest.gap);
    if (Dist(mine.at, guest.at) > kSameCm)
        return TU::Fail("the two games' Kerfuses stand %.0f cm apart", Dist(mine.at, guest.at)), false;
    if (guest.gap > kWheelCm) return TU::Fail("the guest's wheel is %.0f cm from its Kerfus", guest.gap), false;
    if (mine.gap > kWheelCm) return TU::Fail("the host's wheel is %.0f cm from its Kerfus", mine.gap), false;
    return true;
}

bool IsOn(void* k, bool& on) {
    bool read = false;
    TU::OnGT([&] { read = k && UK::ReadActive(k, on); });
    return read;
}

// The guest's copy shows the host's on/off and stands with the host's Kerfus.
bool SeenTogether(void* k, uint32_t eid) {
    const Stand mine = Look(k);
    bool on = false;
    if (!mine.read || !IsOn(k, on)) return TU::Invalid("the host's Kerfus did not read"), false;
    std::string text;
    Stand guest;
    return TU::Ask(TU::Text("see %u %d %.1f %.1f %.1f", eid, on ? 1 : 0, mine.at.X, mine.at.Y, mine.at.Z), 100, text) ==
               TU::Answer::Ok &&
           Read(text, guest) && Together(Look(k), guest);
}

void Set(void* k, bool on) {
    TU::OnGT([&] {
        UK::WriteEnergy(k, 90.f);
        UK::WriteActive(k, on);
        UK::RunUpd(k, false);
    });
}

// A Kerfus let go while off is judged once it stands; one that is on rolls off by itself.
bool Settles(void* k) {
    bool on = false;
    if (!IsOn(k, on)) return TU::Invalid("the host's Kerfus did not read"), false;
    if (!on && !Rests("the let-go Kerfus to stand", k))
        return TU::Invalid("the let-go Kerfus never stood still"), false;
    return true;
}

bool GuestDrags(void* k, uint32_t eid) {
    const Stand was = Look(k);
    std::string text;
    Stand guest;
    if (TU::Ask(TU::Text("drag %u", eid), 300, text) != TU::Answer::Ok || !Read(text, guest)) return false;
    // Looked at in the hand: one that is on rolls off by itself once it is let go.
    if (!Arrives(k, guest.at)) return TU::Invalid("the host's Kerfus never arrived nor stood still"), false;
    const Stand now = Look(k);
    // A Kerfus pushed along, or on and after the guest by itself, comes too: the hold is what the host knows of it.
    bool known = false;
    TU::OnGT([&] { known = coop::remote_prop::IsDrivenBy(k, 1); });
    if (!known) return TU::Fail("the host's game does not know the guest's hand has it"), false;
    if (Dist(was.at, guest.at) < kCameCm) return TU::Fail("the guest dragged it only %.0f cm", Dist(was.at, guest.at)), false;
    if (!Together(now, guest)) return false;
    return TU::Asked(TU::Text("drop %u", eid), 30) && Settles(k) && SeenTogether(k, eid);
}

// The guest's hand holds its copy while the host's record of the Kerfus on reaches it and waits; the host turns it
// off, and the record lands when the guest lets go.
bool LateRecord(void* k, uint32_t eid) {
    Set(k, true);
    if (!SeenTogether(k, eid) || !TU::Asked(TU::Text("take %u", eid), 150)) return false;
    bool sent = false;
    TU::OnGT([&] {
        sent = PSD::Publish(&harness::session_runtime::Session(), k, ue_wrap::prop::GetInteractableKeyString(k));
    });
    if (!sent) return TU::Invalid("the host's record of the Kerfus was not published"), false;
    if (!TU::Asked(TU::Text("waits %u", eid), 60)) return false;
    Set(k, false);
    return TU::Asked(TU::Text("land %u", eid), 90);
}

void Lead() {
    if (!PS::Begin(TU::Tag()) || !DS::HostUp()) return;
    TU::OnGT([] {
        // The game may take a drill's step for a clip through the world, and take the player off to another map.
        coop::config::SetValue(coop::config_registry::rows::world_backrooms, "0");
    });
    if (!DS::GuestAlive()) return;
    TU::Asked("guard", 30);
    if (TU::Over()) return;

    TU::StepIs("jump");
    ue_wrap::CachedObjRef body;
    TU::OnGT([&] {
        DS::GuardSelf(true);
        FVector at{};
        if (E::TryGetActorLocation(Me(), at))
            body.Set(ue_wrap::item_spawn::Spawn(L"p_kerfus_C", FVector{at.X + 250.f, at.Y, at.Z + 60.f}));
    });
    uint32_t eid = 0;
    if (!TU::Poll("the Kerfus's element", 20, [&] {
            const EL::ElementId e = body.Get() ? EL::Registry::Get().EidForActor(body.Get()) : EL::kInvalidId;
            eid = e == EL::kInvalidId ? 0u : static_cast<uint32_t>(e);
            return eid != 0;
        }))
        return TU::Invalid("the host's Kerfus has no element");
    void* const k = body.Get();
    if (!Rests("the new Kerfus to stand", k)) return TU::Invalid("the new Kerfus never stood still");
    if (!SeenTogether(k, eid)) return;
    Set(k, true);
    // There and back: the steps that follow drag it from the open ground the players stand on.
    FVector home{};
    TU::OnGT([&] { E::TryGetActorLocation(k, home); });
    for (const float aside : {1500.f, 0.f}) {
        TU::OnGT([&] {
            E::SetActorLocation(k, FVector{home.X, home.Y + aside, home.Z + 100.f});
            UK::SeatWheel(k, 0.f);  // the host's own goes with it: the step is the guest's
        });
        if (!SeenTogether(k, eid)) return;
    }
    TU::StepPassed();

    TU::StepIs("host");
    Set(k, false);
    if (!Rests("the Kerfus turned off to stand", k)) return TU::Invalid("the Kerfus turned off never stood still");
    const Stand was = Look(k);
    const std::string why = Drag(k);
    if (!why.empty()) return TU::Invalid("%s", why.c_str());
    LetGo(k);
    if (!Settles(k)) return;
    const float came = Dist(was.at, Look(k).at);
    if (came < kCameCm) return TU::Invalid("the host dragged it %.0f cm", came);
    if (!SeenTogether(k, eid)) return;
    TU::StepPassed();

    TU::StepIs("record");
    if (!LateRecord(k, eid)) return;
    TU::StepPassed();

    TU::StepIs("guest");
    if (!GuestDrags(k, eid)) return;
    TU::StepPassed();

    TU::StepIs("guest_on");
    Set(k, true);
    if (!SeenTogether(k, eid) || !GuestDrags(k, eid)) return;
    TU::StepPassed();
    TU::PassAll();
}

DWORD WINAPI Thread(LPVOID) {
    TU::Open("kerfus_wheel", "kerfuswheel");
    if (harness::autotest::IsClientRole()) TU::RunGuest(&DS::GuestReady, "", [] {}, &RunCommand);
    else Lead();
    return 0;
}

}  // namespace

void Start() {
    if (HANDLE t = ::CreateThread(nullptr, 0, &Thread, nullptr, 0, nullptr)) ::CloseHandle(t);
}

}  // namespace coop::dev::kerfus_wheel_drill
