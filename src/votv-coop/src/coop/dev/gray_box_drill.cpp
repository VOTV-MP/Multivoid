// coop/dev/gray_box_drill.cpp -- see coop/dev/gray_box_drill.h. Each step ends on a state this peer reads or a line the
// other said; a bound only says INVALID.
//
// The box is a trigger_box_N_C that runs its targets when a mainPlayer_C walks in, the host's puppet of a guest too.
// Its one target is trigger_fakeLmaos, which breaks its dish's server and zeroes the dish.

#include "coop/dev/gray_box_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/director/aimed_grab.h"  // CallOnPlayer: a reflected call with no parameter
#include "coop/dev/director/director.h"
#include "coop/dev/drill_chat.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/session/host_world_settle.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/desk/dish.h"
#include "ue_wrap/devices/serverbox.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_component.h"
#include "ue_wrap/world/world_instances.h"

#include <windows.h>

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>

namespace coop::dev::gray_box_drill {
namespace {

namespace DC = coop::dev::drill_chat;
namespace DR = coop::director;
namespace E  = ue_wrap::engine;
namespace R  = ue_wrap::reflection;
namespace RV = coop::rig_verdict;
namespace SB = ue_wrap::serverbox;

constexpr const char* kTag = "graybox";
constexpr const wchar_t* kBoxName = L"TB_event_fakeGraysInit";
constexpr const char* kReady = "[GRAYBOX] slot 1 ready;";
constexpr const char* kArmed = "[GRAYBOX] host armed;";
constexpr const char* kCannot = "[GRAYBOX] slot 1 cannot: ";
constexpr const char* kInside = "[GRAYBOX] slot 1 inside ";   // then "<x> <y>;", whole centimetres
constexpr const char* kSees = "[GRAYBOX] slot 1 sees ";       // then "broken;"
constexpr uint64_t kStepMs = 240000, kWalkStepMs = 360000;    // INVALID bounds
constexpr int kWalkS = 300;
constexpr float kReachCm = 30.f, kThereCm = 30.f, kStillCm = 0.5f;

enum class Step : uint8_t {
    HostArm, HostWalk, HostArrive, HostJudge, HostCopy,
    GuestReady, GuestRead, GuestWalk, GuestSettle, GuestCopy,
    Over
};

struct Run {
    Step step = Step::HostArm;
    bool started = false;
    uint64_t deadline = 0;
    const char* waits = "";
    int32_t dish = -1;                 // the box's server's dish index
    int x = 0, y = 0;                  // HOST: where slot 1 says it stands
    ue_wrap::FVector last{};           // GUEST: where it stood a tick ago
    ue_wrap::CachedObjRef box, trigger;
    std::shared_ptr<DR::BackgroundWalk> walk;
};
Run g;

bool On() {
    static const bool s_on = coop::config::ResolveFlag(coop::config_registry::rows::gray_box_drill);
    return s_on;
}

void Enter(Step step, const char* waits, uint64_t boundMs = kStepMs) {
    g.step = step;
    g.waits = waits;
    g.deadline = ::GetTickCount64() + boundMs;
}

void End(RV::Outcome how, const std::string& why) {
    RV::Say(kTag, how, "%s", why.c_str());
    g.step = Step::Over;
}

void* Object(void* obj, const wchar_t* name) {
    const int32_t off = obj ? R::FindPropertyOffset(R::ClassOf(obj), name) : -1;
    void* v = nullptr;
    if (off >= 0) std::memcpy(&v, static_cast<const uint8_t*>(obj) + off, sizeof(v));
    return v && R::IsLive(v) ? v : nullptr;
}

int32_t Int(void* obj, const wchar_t* name) {
    const int32_t off = obj ? R::FindPropertyOffset(R::ClassOf(obj), name) : -1;
    int32_t v = -1;
    if (off >= 0) std::memcpy(&v, static_cast<const uint8_t*>(obj) + off, sizeof(v));
    return v;
}

// The level-placed box, asked of the class once, and the trigger actor that carries a dish.
bool FindStage() {
    if (!g.box.Get()) {
        for (void* obj : R::FindObjectsByClass(L"trigger_box_N_C"))
            if (obj && R::IsLive(obj) && R::NameStartsWith(R::NameOf(obj), kBoxName)) {
                g.box.Set(obj);
                break;
            }
    }
    if (!g.trigger.Get()) {
        void* found[8];
        const int32_t n = ue_wrap::world_instances::Find(L"trigger_fakeLmaos_C", found, 8);
        for (int32_t i = 0; i < n; ++i)
            if (found[i] && Object(found[i], L"dish")) {
                g.trigger.Set(found[i]);
                break;
            }
    }
    return g.box.Get() && g.trigger.Get();
}

void* Volume() { return Object(g.box.Get(), L"Box"); }
void* Server() { return Object(Object(g.trigger.Get(), L"dish"), L"server"); }

float Calibration(int32_t index) {
    ue_wrap::dish::DishCalibration rows[64];
    const int32_t n = ue_wrap::dish::ReadCalibrations(rows, 64);
    for (int32_t i = 0; i < n; ++i)
        if (rows[i].index == index) return rows[i].value;
    return -1.f;
}

// Arm this machine's box as trigger_TBoxActivator does: isActive true, then setColls.
bool Arm() {
    int32_t off = -1;
    uint8_t mask = 0;
    void* const box = g.box.Get();
    if (!box || !R::FindBoolProperty(R::ClassOf(box), L"IsActive", off, mask) || off < 0) return false;
    static_cast<uint8_t*>(box)[off] |= mask;
    return DR::CallOnPlayer(box, L"setColls") && Int(box, L"N") > 0;
}

void HostTick(coop::net::Session& s) {
    switch (g.step) {
    case Step::HostArm: {
        if (!coop::host_world_settle::Settled() || !s.IsSlotWorldReady(1)) return;
        if (!g.deadline) Enter(Step::HostArm, "slot 1's ready line");
        if (!DC::SeenHas(kReady)) return;
        if (!FindStage()) return End(RV::Outcome::Invalid, "this world has no gray box or no trigger with a dish");
        void* const server = Server();
        g.dish = Int(Object(g.trigger.Get(), L"dish"), L"index");
        void* const me = coop::players::Registry::Get().Local();
        if (!server || g.dish < 0 || !Volume() || !me) return;
        if (SB::ReadIsBroken(server)) SB::CallFix(server);
        // The game rolls a break against the box's upgrades: with none it is certain, but for a `$srv` floppy.
        int32_t had = -1, has = -1;
        if (!SB::ReadUpgrades(server, had) || (had != 0 && !SB::WriteUpgrades(server, 0)) ||
            !SB::ReadUpgrades(server, has) || has != 0)
            return End(RV::Outcome::Invalid, "the server's upgrades did not come off");
        if (Calibration(g.dish) == 0.f) ue_wrap::dish::WriteCalibration(g.dish, 0.5f);
        if (SB::ReadIsBroken(server) || Calibration(g.dish) <= 0.f)
            return End(RV::Outcome::Invalid, "the server did not stand whole with its dish off 0 before the walk");
        if (E::IsOverlappingActor(Volume(), me)) return End(RV::Outcome::Invalid, "the host stands in the box");
        if (!Arm()) return End(RV::Outcome::Invalid, "the host's box did not arm");
        UE_LOGI("[GRAYBOX] host: dish %d's server whole (%d upgrade(s) taken off), calibration %.2f, box armed n=%d",
                g.dish, had, Calibration(g.dish), Int(g.box.Get(), L"N"));
        DC::Say(kArmed);
        Enter(Step::HostWalk, "slot 1's word that it stands in the box", kWalkStepMs);
        return;
    }
    case Step::HostWalk: {
        std::string rest;
        if (DC::SeenRestOf(kCannot, &rest)) return End(RV::Outcome::Invalid, "slot 1: " + rest);
        if (!DC::SeenRestOf(kInside, &rest) || sscanf_s(rest.c_str(), "%d %d;", &g.x, &g.y) != 2) return;
        Enter(Step::HostArrive, "the host's body of slot 1 where slot 1 stands");
        return;
    }
    case Step::HostArrive: {
        if (Int(g.box.Get(), L"N") == 0) {
            Enter(Step::HostJudge, "the host's server and dish");
            return;
        }
        coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(1);
        ue_wrap::FVector at{};
        if (!rp || !rp->valid() || !E::TryGetActorLocation(rp->actor(), at)) return;
        if (std::hypot(at.X - static_cast<float>(g.x), at.Y - static_cast<float>(g.y)) > kThereCm) return;
        return End(RV::Outcome::Fail, "slot 1 stands in the box, the host's body of it too, and the box's n is still " +
                                          std::to_string(Int(g.box.Get(), L"N")));
    }
    case Step::HostJudge: {
        void* const server = Server();
        if (!server || !SB::ReadIsBroken(server))
            return End(RV::Outcome::Invalid, "the box ran and the server stayed whole: a $srv floppy spares one");
        const float cal = Calibration(g.dish);
        if (cal != 0.f)
            return End(RV::Outcome::Fail, "the box ran and the server broke, but the host's dish reads " + std::to_string(cal));
        Enter(Step::HostCopy, "slot 1's copy of the broken server and the dish at 0");
        return;
    }
    case Step::HostCopy: {
        std::string rest;
        if (!DC::SeenRestOf(kSees, &rest)) return;
        return End(RV::Outcome::Pass, "slot 1 walked into the box: the host's n went to 0, dish " + std::to_string(g.dish) +
                                          "'s server is broken and the dish reads 0 on both");
    }
    default:
        return;
    }
}

void Cannot(const char* why) {
    if (g.walk) DR::CancelBackgroundWalk(*g.walk);
    DC::Say(std::string(kCannot) + why + ";");
    g.step = Step::Over;
}

// Whether the pawn's middle is over the box's floor plan: a walk goes on until it is well inside.
bool Over(void* volume, const ue_wrap::FVector& at) {
    ue_wrap::FVector origin{}, extent{};
    return E::TryGetComponentBounds(volume, origin, extent) && std::fabs(at.X - origin.X) <= extent.X &&
           std::fabs(at.Y - origin.Y) <= extent.Y;
}

void GuestTick() {
    void* const me = coop::players::Registry::Get().Local();
    if (!me || !coop::net_pump::HasAnnouncedWorldReady() ||
        coop::join_progress::CurrentPhase() != coop::join_progress::Phase::Idle)
        return;
    ue_wrap::FVector at{};
    if (!E::TryGetActorLocation(me, at)) return;
    switch (g.step) {
    case Step::GuestReady:
        DC::Say(kReady);
        g.step = Step::GuestRead;
        return;
    case Step::GuestRead: {
        // Its own copy before the walk: the server whole and the dish off 0.
        if (!DC::SeenHas(kArmed)) return;
        if (!FindStage()) return Cannot("it has no gray box or no trigger with a dish");
        void* const server = Server();
        g.dish = Int(Object(g.trigger.Get(), L"dish"), L"index");
        ue_wrap::FVector origin{}, extent{};
        if (!server || g.dish < 0 || SB::ReadIsBroken(server) || Calibration(g.dish) <= 0.f ||
            !E::TryGetComponentBounds(Volume(), origin, extent))
            return;
        g.walk = DR::StartBackgroundWalk(origin, kReachCm, kWalkS);
        UE_LOGI("[GRAYBOX] slot 1: dish %d's server whole, calibration %.2f; walking into the box at (%.0f, %.0f, %.0f)",
                g.dish, Calibration(g.dish), origin.X, origin.Y, origin.Z);
        g.step = Step::GuestWalk;
        return;
    }
    case Step::GuestWalk: {
        const bool in = E::IsOverlappingActor(Volume(), me);
        const bool walking = g.walk->state.load() == 0;
        if (in && (!walking || Over(Volume(), at))) {
            DR::CancelBackgroundWalk(*g.walk);
            g.last = at;
            g.step = Step::GuestSettle;
        } else if (!walking) {
            Cannot("no path leads into the box");
        }
        return;
    }
    case Step::GuestSettle: {
        // Told once the walker has let go of the keys and the body stands still.
        const bool still = g.walk->state.load() != 0 &&
                           std::hypot(at.X - g.last.X, at.Y - g.last.Y) < kStillCm;
        g.last = at;
        if (!still) return;
        if (!E::IsOverlappingActor(Volume(), me)) return Cannot("the walk carried it through the box and out");
        char line[64] = {};
        std::snprintf(line, sizeof(line), "%s%d %d;", kInside, static_cast<int>(std::lround(at.X)),
                      static_cast<int>(std::lround(at.Y)));
        DC::Say(line);
        g.step = Step::GuestCopy;
        return;
    }
    case Step::GuestCopy: {
        void* const server = Server();
        if (!server || !SB::ReadIsBroken(server) || Calibration(g.dish) != 0.f) return;
        DC::Say(std::string(kSees) + "broken;");
        g.step = Step::Over;
        return;
    }
    default:
        return;
    }
}

}  // namespace

void Tick(coop::net::Session* session) {
    if (!On() || !session || !session->connected() || g.step == Step::Over) return;
    const bool host = session->role() == coop::net::Role::Host;
    if (!host && coop::players::Registry::Get().LocalPeerId() != 1) return;
    DC::SeenHas(kReady);   // starts the record of what is said
    if (!g.started) {
        g.started = true;
        g.step = host ? Step::HostArm : Step::GuestReady;
    }
    if (!host) return GuestTick();
    if (g.deadline && ::GetTickCount64() > g.deadline)
        return End(RV::Outcome::Invalid,
                   g.step == Step::HostCopy ? std::string("the box ran on the host; the guest's copy did not show it in time")
                                            : std::string("no event in time: ") + g.waits);
    HostTick(*session);
}

void OnDisconnect() {
    if (g.walk) DR::CancelBackgroundWalk(*g.walk);
    g = Run{};
}

}  // namespace coop::dev::gray_box_drill
