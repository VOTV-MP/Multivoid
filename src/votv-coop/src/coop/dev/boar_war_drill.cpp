// coop/dev/boar_war_drill.cpp -- see coop/dev/boar_war_drill.h.

#include "coop/dev/boar_war_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_chat.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/session/host_world_settle.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"
#include "coop/world/boar_war_sync.h"

#include "ue_wrap/actors/item_spawn.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/engine.h"

#include <windows.h>

#include <cstdint>
#include <cstdlib>
#include <string>

namespace coop::dev::boar_war_drill {
namespace {

namespace E  = ue_wrap::engine;
namespace DC = coop::dev::drill_chat;
namespace RV = coop::rig_verdict;

constexpr const char* kVerdict = "boarwar";
constexpr const char* kHead    = "[BOARWAR-DRILL] ";
constexpr uint64_t kRumbleMs   = 8000;     // past the event's one-second delay
constexpr uint32_t kSettle     = 120;      // ticks from the host's end word to the client's read
constexpr uint64_t kBoundMs    = 240000;   // any wait; past it the run says INVALID

bool On() {
    static const bool on = coop::config::ResolveEnum(::coop::config_registry::rows::boar_war_drill) == "run";
    return on;
}

enum class Step : uint8_t { Arm, Rumble, Await, Done };
Step g_step = Step::Arm;
uint64_t g_stepMs = 0;
uint32_t g_ticks = 0;
ue_wrap::CachedObjRef g_event;   // HOST

void Next(Step s) { g_step = s; g_stepMs = ::GetTickCount64(); g_ticks = 0; }
bool Expired() { return g_stepMs && ::GetTickCount64() - g_stepMs > kBoundMs; }

void EndEvent() {
    if (void* e = g_event.Get()) E::DestroyActor(e);
    g_event.Reset();
}

void HostEnds(RV::Outcome o, const std::string& why) {
    UE_LOGI("%shost: %s", kHead, why.c_str());
    RV::Say(kVerdict, o, "%s", why.c_str());
    EndEvent();
    Next(Step::Done);
}

void HostTick(coop::net::Session* s) {
    switch (g_step) {
    case Step::Arm: {
        if (!coop::host_world_settle::Settled() || !s->IsSlotWorldReady(1) || !DC::SeenHas(std::string(kHead) + "c1 ready")) {
            if (Expired()) HostEnds(RV::Outcome::Invalid, "slot 1 never got ready");
            return;
        }
        ue_wrap::FVector h{};
        if (!E::TryGetActorLocation(coop::players::Registry::Get().Local(), h)) return;
        void* const ev = ue_wrap::item_spawn::Spawn(L"event_fossilBoarWar_C", ue_wrap::FVector{h.X - 2000.f, h.Y, h.Z});
        if (!ev) return HostEnds(RV::Outcome::Invalid, "the boar war did not spawn");
        g_event.Set(ev);
        UE_LOGI("%shost: the boar war 20 m from the host's player", kHead);
        Next(Step::Rumble);
        return;
    }
    case Step::Rumble:
        if (::GetTickCount64() - g_stepMs < kRumbleMs) return;
        UE_LOGI("%shost: %u rumbles sent", kHead, coop::boar_war_sync::Rumbles());
        DC::Say(std::string(kHead) + "host end");
        Next(Step::Await);
        return;
    case Step::Await: {
        std::string rest;
        if (DC::SeenRestOf(std::string(kHead) + "c1 rumbles=", &rest)) {
            const unsigned long got = std::strtoul(rest.c_str(), nullptr, 10);
            return HostEnds(got > 0 ? RV::Outcome::Pass : RV::Outcome::Fail,
                            "slot 1 played " + std::to_string(got) + " of the host's boar war rumbles");
        }
        if (Expired()) HostEnds(RV::Outcome::Invalid, "the client never reported");
        return;
    }
    default:
        return;
    }
}

void ClientTick(uint8_t me) {
    if (me != 1) return;
    if (g_step == Step::Arm) {
        if (!coop::net_pump::HasAnnouncedWorldReady()) return;
        DC::Say(std::string(kHead) + "c1 ready");
        Next(Step::Await);
        return;
    }
    if (g_step != Step::Await || !DC::SeenHas(std::string(kHead) + "host end") || ++g_ticks < kSettle) return;
    const uint32_t got = coop::boar_war_sync::Rumbles();
    UE_LOGI("%sclient: %u rumbles played", kHead, got);
    DC::Say(std::string(kHead) + "c1 rumbles=" + std::to_string(got));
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
    EndEvent();
    if (g_step == Step::Done) return;
    g_step = Step::Arm;
    g_stepMs = 0;
    g_ticks = 0;
}

}  // namespace coop::dev::boar_war_drill
