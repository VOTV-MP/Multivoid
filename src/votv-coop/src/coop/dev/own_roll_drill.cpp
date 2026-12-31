// coop/dev/own_roll_drill.cpp -- see coop/dev/own_roll_drill.h.

#include "coop/dev/own_roll_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_chat.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/session/host_world_settle.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"
#include "coop/world/spawn_authority.h"

#include "ue_wrap/actors/item_spawn.h"
#include "ue_wrap/actors/prop_fire.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"

#include <windows.h>

#include <cstdint>
#include <cstdio>
#include <string>

namespace coop::dev::own_roll_drill {
namespace {

namespace E  = ue_wrap::engine;
namespace R  = ue_wrap::reflection;
namespace DC = coop::dev::drill_chat;
namespace RV = coop::rig_verdict;

constexpr const char* kVerdict = "ownroll";
constexpr const char* kHead    = "[OWNROLL-DRILL] ";
constexpr uint64_t kSettleMs   = 15000;    // past the ending's twenty blasts
constexpr uint64_t kBoundMs    = 240000;   // any wait; past it the run says INVALID
constexpr int kTouches = 240;
constexpr int kPerTick = 4;

bool On() {
    static const bool on = coop::config::ResolveEnum(::coop::config_registry::rows::own_roll_drill) == "run";
    return on;
}

enum class Step : uint8_t { Arm, Douse, Settle, Await, Done };
Step g_step = Step::Arm;
uint64_t g_stepMs = 0;
int g_touched = 0;
ue_wrap::CachedObjRef g_fire;
int g_stonesBefore = 0;

void Next(Step s) { g_step = s; g_stepMs = ::GetTickCount64(); }
bool Expired() { return g_stepMs && ::GetTickCount64() - g_stepMs > kBoundMs; }

int LiveCount(const wchar_t* cls) {
    int n = 0;
    for (void* o : R::FindObjectsByClass(cls))
        if (o && R::IsLive(o) && !R::IsDefaultObject(o)) ++n;
    return n;
}

bool BearFire() {
    ue_wrap::FVector h{};
    if (!E::TryGetActorLocation(coop::players::Registry::Get().Local(), h)) return false;
    void* const f = ue_wrap::item_spawn::Spawn(L"greenfire_C", ue_wrap::FVector{h.X, h.Y, h.Z + 60000.f});   // its blasts reach nothing here
    g_fire.Set(f);
    g_stonesBefore = LiveCount(L"prop_greenfireStone_C");
    return f != nullptr;
}

void HostEnds(RV::Outcome o, const std::string& why) {
    UE_LOGI("%shost: %s", kHead, why.c_str());
    RV::Say(kVerdict, o, "%s", why.c_str());
    Next(Step::Done);
}

void HostTick(coop::net::Session* s) {
    switch (g_step) {
    case Step::Arm: {
        if (!coop::host_world_settle::Settled() || !s->IsSlotWorldReady(1) || !DC::SeenHas(std::string(kHead) + "c1 ready")) {
            if (Expired()) HostEnds(RV::Outcome::Invalid, "slot 1 never got ready");
            return;
        }
        if (!BearFire()) return HostEnds(RV::Outcome::Invalid, "the fire was not born");
        ue_wrap::FVector h{};
        E::TryGetActorLocation(coop::players::Registry::Get().Local(), h);
        if (!ue_wrap::item_spawn::Spawn(L"tomtenisse_C", ue_wrap::FVector{h.X, h.Y + 500.f, h.Z + 50.f}))
            return HostEnds(RV::Outcome::Invalid, "the creature was not born");
        UE_LOGI("%shost: the fire and the creature are born", kHead);
        g_touched = 0;
        Next(Step::Douse);
        return;
    }
    case Step::Douse:
        for (int i = 0; i < kPerTick; ++i) {
            void* const f = g_fire.Get();
            if (!f || ++g_touched > kTouches + 8) {
                UE_LOGI("%shost: the fire took %d touches", kHead, g_touched);
                Next(Step::Settle);
                return;
            }
            ue_wrap::prop::CallExtinguishFire(f);
        }
        return;
    case Step::Settle:
        if (::GetTickCount64() - g_stepMs < kSettleMs) return;
        DC::Say(std::string(kHead) + "host end stones=" + std::to_string(LiveCount(L"prop_greenfireStone_C") - g_stonesBefore));
        Next(Step::Await);
        return;
    case Step::Await: {
        std::string rest;
        if (DC::SeenRestOf(std::string(kHead) + "c1 read ", &rest)) {
            int fire = -1, stones = -1, creature = -1, refused = -1;
            std::sscanf(rest.c_str(), "fire=%d stones=%d creature=%d refused=%d", &fire, &stones, &creature, &refused);
            const bool ok = fire == 0 && stones == 1 && creature == 1 && refused > 0;
            return HostEnds(ok ? RV::Outcome::Pass : RV::Outcome::Fail, "slot 1 read " + rest);
        }
        if (Expired()) HostEnds(RV::Outcome::Invalid, "the client never reported");
        return;
    }
    default:
        return;
    }
}

void AskOwnRoll() {
    ue_wrap::FVector h{};
    if (!E::TryGetActorLocation(coop::players::Registry::Get().Local(), h)) return;
    void* const m = ue_wrap::item_spawn::Spawn(L"shrimpEaterMaster_C", ue_wrap::FVector{h.X, h.Y - 3000.f, h.Z});
    void* const fn = m ? R::FindDispatchFunctionCached(R::ClassOf(m), L"eat") : nullptr;
    if (!fn) return;
    ue_wrap::ParamFrame f(fn);
    ue_wrap::Call(m, f);
}

void ClientTick(uint8_t me) {
    if (me != 1) return;
    if (g_step == Step::Arm) {
        if (!coop::net_pump::HasAnnouncedWorldReady()) return;
        if (!BearFire()) return;
        AskOwnRoll();
        DC::Say(std::string(kHead) + "c1 ready");
        Next(Step::Await);
        return;
    }
    static int s_creature = 0;   // the creature leaves by itself within ten seconds: seen at all is what counts
    if (g_step == Step::Await && !s_creature) s_creature = LiveCount(L"tomtenisse_C");
    if (g_step != Step::Await || !DC::SeenHas(std::string(kHead) + "host end")) return;
    char line[128];
    std::snprintf(line, sizeof line, "fire=%d stones=%d creature=%d refused=%d", g_fire.Get() ? 1 : 0,
                  LiveCount(L"prop_greenfireStone_C") - g_stonesBefore, s_creature,
                  static_cast<int>(coop::spawn_authority::RefusalCount("shrimpEater.eat")));
    UE_LOGI("%sclient: %s", kHead, line);
    DC::Say(std::string(kHead) + "c1 read " + line);
    Next(Step::Done);
}

}  // namespace

void Tick(coop::net::Session* s) {
    if (!On() || !s || !s->running() || !s->connected() || g_step == Step::Done) return;
    if (!g_stepMs) g_stepMs = ::GetTickCount64();   // the first step's bound starts at the first connected tick
    if (s->role() == coop::net::Role::Host) HostTick(s);
    else ClientTick(coop::players::Registry::Get().LocalPeerId());
}

void OnDisconnect() {
    g_fire.Reset();
    if (g_step == Step::Done) return;
    g_step = Step::Arm;
    g_stepMs = 0;
}

}  // namespace coop::dev::own_roll_drill
