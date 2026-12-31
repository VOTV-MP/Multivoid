// coop/dev/wisp_zap_drill.cpp -- see coop/dev/wisp_zap_drill.h.

#include "coop/dev/wisp_zap_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/creatures/wisp_zap_sync.h"
#include "coop/dev/drill_chat.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/session/host_world_settle.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"

#include "ue_wrap/actors/wisp_zap.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/engine.h"

#include <windows.h>

#include <cstdint>
#include <cstdlib>
#include <string>

namespace coop::dev::wisp_zap_drill {
namespace {

namespace E  = ue_wrap::engine;
namespace DC = coop::dev::drill_chat;
namespace RV = coop::rig_verdict;

constexpr const char* kVerdict = "wispzap";
constexpr const char* kHead    = "[WISPZAP-DRILL] ";
constexpr int kZaps            = 4;
constexpr uint64_t kGapMs      = 2000;     // between the zaps, and after the last
constexpr float kZapUp          = 6000.f;   // cm over slot 1: both ends clear the base's roof,
constexpr float kEndUp          = 3000.f;   // since a zap with anything solid before its target draws no beam
constexpr uint64_t kBoundMs    = 240000;   // any wait; past it the run says INVALID
constexpr uint64_t kBeamsMs    = 60000;    // the client's wait for its own beams, ended before the host's wait for it

bool On() {
    static const bool on = coop::config::ResolveEnum(::coop::config_registry::rows::wisp_zap_drill) == "run";
    return on;
}

enum class Step : uint8_t { Arm, Zap, Await, Beams, Done };
Step g_step = Step::Arm;
uint64_t g_stepMs = 0;
int g_spawned = 0;   // HOST
uint32_t g_hostBeams = 0;  // CLIENT: the number `host end` carried

void Next(Step s) { g_step = s; g_stepMs = ::GetTickCount64(); }
bool Expired() { return g_stepMs && ::GetTickCount64() - g_stepMs > kBoundMs; }

void HostEnds(RV::Outcome o, const std::string& why) {
    UE_LOGI("%shost: %s", kHead, why.c_str());
    RV::Say(kVerdict, o, "%s", why.c_str());
    Next(Step::Done);
}

// A zap 60 m over slot 1's puppet, struck at a marker 30 m over it: its BeginPlay draws the beam a Wisp's zap draws.
bool ZapOverSlot1() {
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(1);
    ue_wrap::FVector c{};
    if (!rp || !rp->valid() || !rp->HasPose() || !E::TryGetActorLocation(rp->GetActor(), c)) return false;
    return ue_wrap::wisp_zap::SpawnShow(ue_wrap::FVector{c.X, c.Y, c.Z + kZapUp},
                                        ue_wrap::FVector{c.X, c.Y, c.Z + kEndUp}) != nullptr;
}

// The client's two answers that end the run at once: a zap the host drew never reached it, or its own beams did not.
void HostJudges() {
    std::string rest;
    const std::string of = " of the host's " + std::to_string(coop::wisp_zap_sync::DevZapCount()) + " zaps";
    if (DC::SeenRestOf(std::string(kHead) + "c1 cues=", &rest))
        return HostEnds(RV::Outcome::Fail, "slot 1 was told of " + rest + of);
    if (DC::SeenRestOf(std::string(kHead) + "c1 late zaps=", &rest))
        return HostEnds(RV::Outcome::Invalid, "slot 1 was told of every zap and drew " + rest + " in time" + of);
    if (DC::SeenRestOf(std::string(kHead) + "c1 zaps=", &rest))
        return HostEnds(RV::Outcome::Pass, "slot 1 drew " + rest + of);
    if (Expired()) HostEnds(RV::Outcome::Invalid, "the client never reported");
}

void HostTick(coop::net::Session* s) {
    switch (g_step) {
    case Step::Arm:
        if (!coop::host_world_settle::Settled() || !s->IsSlotWorldReady(1) ||
            !DC::SeenHas(std::string(kHead) + "c1 ready")) {
            if (Expired()) HostEnds(RV::Outcome::Invalid, "slot 1 never got ready");
            return;
        }
        Next(Step::Zap);
        return;
    case Step::Zap: {
        if (::GetTickCount64() - g_stepMs < kGapMs) return;
        if (g_spawned < kZaps) {
            if (!ZapOverSlot1()) {
                if (Expired()) HostEnds(RV::Outcome::Invalid, "no zap spawned over slot 1");
                return;
            }
            UE_LOGI("%shost: zap %d over slot 1", kHead, ++g_spawned);
            Next(Step::Zap);
            return;
        }
        // A zap's beam is drawn a frame after its spawn, and its two cues leave there, ahead of this line.
        const uint32_t drawn = coop::wisp_zap_sync::DevZapCount();
        DC::Say(std::string(kHead) + "host end n=" + std::to_string(drawn));
        if (drawn < static_cast<uint32_t>(kZaps))
            return HostEnds(RV::Outcome::Invalid, "the host drew a beam for " + std::to_string(drawn) + " of " +
                                                      std::to_string(g_spawned) + " zaps spawned");
        Next(Step::Await);
        return;
    }
    case Step::Await:
        HostJudges();
        return;
    default:
        return;
    }
}

// The cues and `host end` go down one ordered lane, so with the line read every cue the host sent has been taken.
void ClientTick(uint8_t me) {
    if (me != 1) return;
    if (g_step == Step::Arm) {
        if (!coop::net_pump::HasAnnouncedWorldReady()) return;
        DC::Say(std::string(kHead) + "c1 ready");
        Next(Step::Await);
        return;
    }
    if (g_step == Step::Await) {
        std::string rest;
        if (!DC::SeenRestOf(std::string(kHead) + "host end n=", &rest)) return;
        g_hostBeams = static_cast<uint32_t>(std::strtoul(rest.c_str(), nullptr, 10));
        if (g_hostBeams < static_cast<uint32_t>(kZaps)) return Next(Step::Done);  // the host has said INVALID
        const uint32_t told = coop::wisp_zap_sync::DevCueCount();
        if (told < g_hostBeams) {
            UE_LOGI("%sclient: told of %u of %u zaps", kHead, told, g_hostBeams);
            DC::Say(std::string(kHead) + "c1 cues=" + std::to_string(told));
            return Next(Step::Done);
        }
        Next(Step::Beams);
    }
    if (g_step != Step::Beams) return;
    const uint32_t got = coop::wisp_zap_sync::DevZapCount();
    const bool all = got >= g_hostBeams;
    if (!all && ::GetTickCount64() - g_stepMs <= kBeamsMs) return;
    UE_LOGI("%sclient: %u beams drawn of %u", kHead, got, g_hostBeams);
    DC::Say(std::string(kHead) + (all ? "c1 zaps=" : "c1 late zaps=") + std::to_string(got));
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
    if (g_step == Step::Done) return;
    g_step = Step::Arm;
    g_stepMs = 0;
    g_spawned = 0;
    g_hostBeams = 0;
}

}  // namespace coop::dev::wisp_zap_drill
