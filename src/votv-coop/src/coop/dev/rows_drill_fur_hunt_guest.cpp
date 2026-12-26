// coop/dev/rows_drill_fur_hunt_guest.cpp -- the murder kerfur's hunt steps of the creature rows' drill, the guest's
// half: a recorder that reads this player's health and its own copy of the kerfur every 50 ms, the swings of its axe at
// that copy, and what it answers about it. See coop/dev/rows_drill.h.

#include "rows_drill_fur_internal.h"  // what the murder kerfur's steps share (src-local)

#include "drill_creature_stage.h"  // the stage of the creature drills (src-local)

#include "coop/dev/director/director.h"
#include "coop/player/player_damage.h"  // MirrorHitCount
#include "coop/player/player_hit.h"
#include "coop/player/players_registry.h"

#include "ue_wrap/actors/int_objects.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_component.h"
#include "ue_wrap/engine/engine_pawn.h"
#include "ue_wrap/world/weapon_catalog.h"

#include <windows.h>

#include <atomic>
#include <cstdio>
#include <string>
#include <vector>

namespace coop::dev::rows_drill::detail {
namespace {

namespace ST = coop::dev::drill_stage;
namespace PH = coop::player_hit;
namespace PD = coop::player_damage;
namespace PL = coop::players;
namespace E  = ue_wrap::engine;
namespace R  = ue_wrap::reflection;
using ue_wrap::FVector;

constexpr float kStruckAboveCm = 40.f;  // the swing strikes above the copy's origin

struct Reading {
    uint64_t at = 0;
    uint32_t applied = 0;  // the host's hits applied since the recorder began
    fur::Spike spike;      // this reading's alone
};

// The recorder's state, game thread only, but for the flag the thread runs on.
std::vector<Reading> g_readings;
std::atomic<bool> g_recording{false};
bool g_heal = false;
uint32_t g_appliedBase = 0;

// One reading. Game thread.
void Take() {
    Reading r;
    r.at = ::GetTickCount64();
    r.applied = PH::AppliedCount() - g_appliedBase;
    if (void* const k = fur::One()) r.spike.Take(k);
    g_readings.push_back(r);
    if (g_heal) TU::Heal();
}

DWORD WINAPI Record(void*) {
    while (g_recording.load()) {
        TU::OnGT(Take);
        ::Sleep(50);
    }
    return 0;
}

std::string StartRecording() {
    TU::OnGT([] {
        g_readings.clear();
        g_appliedBase = PH::AppliedCount();
    });
    g_recording.store(true);
    const HANDLE thread = ::CreateThread(nullptr, 0, &Record, nullptr, 0, nullptr);
    if (!thread) return "INVALID the recorder's thread did not start";
    ::CloseHandle(thread);
    return "ok";
}

// Turns this player's view to the copy and strikes it once, as mainPlayer_C::attack calls it.
std::string Swing() {
    ue_wrap::CachedObjRef copy;
    if (!TU::Poll("the kerfur's copy", 30, [&] {
            if (void* const k = fur::One()) copy.Set(k);
            return copy.Get() != nullptr;
        }))
        return "INVALID no copy of the kerfur";
    const auto struckAt = [&](FVector& at) {
        void* const k = copy.Get();
        if (!k || !E::TryGetActorLocation(k, at)) return false;
        at.Z += kStruckAboveCm;
        return true;
    };
    const auto face = [&] {
        void* const me = PL::Registry::Get().Local();
        void* const ctrl = me ? E::GetController(me) : nullptr;
        FVector at{};
        if (ctrl && struckAt(at)) E::SetControlRotation(ctrl, coop::director::LookAt(E::GetCameraLocation(), at));
    };
    TU::OnGT(face);
    if (!ST::Frames(30)) return "INVALID no frames were counted";
    bool struck = false;
    TU::OnGT([&] {
        face();
        ue_wrap::weapon_catalog::Swing sw;
        FVector at{};
        if (ue_wrap::weapon_catalog::Lookup(ST::kAxeItem, sw) && sw.canSwing && struckAt(at))
            struck = ue_wrap::int_objects::InvokeAddDamage(copy.Get(), PL::Registry::Get().Local(), sw.maxDamage, at,
                                                           FVector{});
    });
    return struck ? "ok" : "INVALID the swing did not run";
}

// The host's applied hits by `to`, this machine's kerfurs, events and copy now, and the copy's spike over the window.
std::string At(uint64_t from, uint64_t to) {
    std::string out;
    TU::OnGT([&] {
        const Reading* last = nullptr;
        fur::Spike spike;
        for (const Reading& r : g_readings) {
            if (r.at > to) break;
            last = &r;
            if (r.at >= from && r.spike.top >= spike.top) spike = r.spike;
        }
        if (!last) return;
        const fur::Kerfur k = fur::Read();
        std::string mesh = "none";
        bool light = false;
        if (void* const kerfur = fur::One()) {
            void* stored = nullptr;
            if (E::ReadStaticMesh(Property(kerfur, L"murderfur_st1"), stored) && stored) {
                const std::wstring name = R::ToString(R::NameOf(stored));
                mesh.assign(name.begin(), name.end());
            }
            if (void* const lamp = Property(kerfur, L"PointLight")) E::ReadComponentVisible(lamp, light);
        }
        char text[256];
        std::snprintf(text, sizeof text, "ok %u %d %d %d %s %d %.3f %.3f %.3f", last->applied, k.count, Events(),
                      k.stage, mesh.c_str(), light ? 1 : 0, spike.top, spike.yaw, spike.pitch);
        out = text;
    });
    return out.empty() ? "INVALID no reading of the guest's by then" : out;
}

// The copy gone, and the count message that follows it in: the events this machine counts then.
std::string Down() {
    if (!TU::Poll("the copy to go", 60, [] { return InstancesOf(fur::kFurCls).empty(); }))
        return "INVALID the copy never went";
    if (!ST::Frames(120)) return "INVALID no frames were counted";
    int events = -1;
    TU::OnGT([&] { events = Events(); });
    return TU::Text("ok %d", events);
}

}  // namespace

std::string FurHuntGuest(int, const std::string& verb, std::istringstream& args) {
    if (verb != "fur") return {};
    std::string what;
    args >> what;
    if (const uint32_t own = PD::MirrorHitCount())
        return TU::Text("FAIL r1: this machine's own copy hit its player %u times", own);
    if (what == "ready" || what == "again") {
        bool held = false;
        TU::OnGT([&] {
            TU::Heal();
            held = fur::HoldAchievements();
        });
        if (!held) return "INVALID the guest's achievement watch is not live";
        if (what == "ready") return "ok";
        TU::OnGT([] { g_heal = true; });
        return StartRecording();
    }
    if (what == "watch") return StartRecording();
    if (what == "own") return "ok";
    if (what == "heal") {
        TU::OnGT([] { g_heal = true; });
        return "ok";
    }
    if (what == "at") {
        unsigned long long from = 0, to = 0;
        if (!(args >> from >> to)) return "INVALID the window did not parse";
        return At(from, to);
    }
    if (what == "swing") return Swing();
    if (what == "down") return Down();
    if (what == "stop") {
        g_recording.store(false);
        TU::OnGT([] { fur::ReleaseAchievements(); });
        UE_LOGI("rows: r1 ok -- this machine's own copy hit nobody");
        return "ok";
    }
    return "INVALID no such fur command: " + what;
}

}  // namespace coop::dev::rows_drill::detail
