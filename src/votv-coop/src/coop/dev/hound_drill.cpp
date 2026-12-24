// coop/dev/hound_drill.cpp -- see coop/dev/hound_drill.h.

#include "coop/dev/hound_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/creatures/hound_sync.h"
#include "coop/dev/drill_chat.h"
#include "coop/dev/restore_vitals.h"
#include "coop/dev/spawn_npc.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/session/host_world_settle.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"
#include "coop/world/event_cue_sync.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/world/world_instances.h"

#include <windows.h>

#include <cstdint>
#include <cstdio>
#include <string>

namespace coop::dev::hound_drill {
namespace {

namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace DC = coop::dev::drill_chat;
namespace RV = coop::rig_verdict;

constexpr const char* kVerdict = "hound";
constexpr const char* kHead    = "[HOUND-DRILL] ";
constexpr const wchar_t* kHound = L"fossilhound_C";
constexpr int kHits            = 3;
constexpr uint64_t kHitGapMs   = 500;
constexpr uint64_t kSettleMs   = 2000;     // from the dig-out to the first hit, and from the last word to the client's read
constexpr float kUp            = 2500.f;   // over two seconds of fall: the copy is born well before the landing
constexpr float kBesideRun     = 1000.f;   // cm from slot 1
constexpr float kBesideJoin    = 6000.f;   // cm from the host, which waits for a joiner beside it
constexpr uint64_t kBoundMs    = 240000;   // any wait; past it the run says INVALID

enum class Arm : uint8_t { Off, Run, Join };
Arm Mode() {
    static const std::string v = coop::config::ResolveEnum(::coop::config_registry::rows::hound_drill);
    static const Arm arm = v == "run" ? Arm::Run : v == "join" ? Arm::Join : Arm::Off;
    return arm;
}

enum class Step : uint8_t { Arm, DigOut, Hit, Await, Done };
Step g_step = Step::Arm;
uint64_t g_stepMs = 0, g_vitalsMs = 0;
int g_hitsMade = 0;     // HOST
int g_bornHidden = -1;  // CLIENT: its copy at first sight, before any word of the host's

void Next(Step s) { g_step = s; g_stepMs = ::GetTickCount64(); }
uint64_t InStep() { return ::GetTickCount64() - g_stepMs; }
bool Expired() { return InStep() > kBoundMs; }
std::string W(const std::string& s) { return kHead + s; }

void* Hound() {
    void* one[1];
    return ue_wrap::world_instances::Find(kHound, one, 1) > 0 && one[0] && R::IsLive(one[0]) ? one[0] : nullptr;
}

// A bool of the hound's class or an engine parent's; false when it does not resolve.
bool Bool(void* o, const wchar_t* name) {
    int32_t off = -1;
    uint8_t mask = 0;
    return R::FindBoolProperty(R::ClassOf(o), name, off, mask) && off >= 0 && (static_cast<const uint8_t*>(o)[off] & mask);
}

// A hound bites what is near it: both peers' vitals are kept full.
void KeepAlive() {
    if (::GetTickCount64() - g_vitalsMs < 2000) return;
    g_vitalsMs = ::GetTickCount64();
    coop::dev::restore_vitals::ApplyLocally();
}

void HostEnds(RV::Outcome o, const std::string& why) {
    UE_LOGI("%shost: %s", kHead, why.c_str());
    RV::Say(kVerdict, o, "%s", why.c_str());
    if (void* const h = Hound()) E::DestroyActor(h);
    Next(Step::Done);
}

bool SpawnBeside(void* body, float beside) {
    ue_wrap::FVector at{};
    if (!body || !E::TryGetActorLocation(body, at)) return false;
    return coop::dev::spawn_npc::SpawnAt(kHound, ue_wrap::FVector{at.X + beside, at.Y, at.Z + kUp}) != nullptr;
}

void* Slot1Body() {
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(1);
    return rp && rp->valid() && rp->HasPose() ? rp->GetActor() : nullptr;
}

// The hound's own addDamage with a null damager, as the host's judged hit runs it.
bool HitHound(void* hound) {
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(hound), L"addDamage"));
    return f.valid() && f.Set<float>(L"damage", 1.f) && ue_wrap::Call(hound, f);
}

void HostJudges(const std::string& said) {
    int hidden = -1, shown = -1, words = -1;
    unsigned sounds = 0;
    std::sscanf(said.c_str(), "%d %d %d %u", &hidden, &shown, &words, &sounds);
    char why[200];
    if (Mode() == Arm::Join) {
        std::snprintf(why, sizeof(why), "a hound out before slot 1 joined %s there (%d word(s) of it)",
                      shown == 1 ? "shows" : "stays hidden", words);
        return HostEnds(shown == 1 ? RV::Outcome::Pass : RV::Outcome::Fail, why);
    }
    std::snprintf(why, sizeof(why), "slot 1's copy was %s before the dig-out and %s after it; %u of %d hits sounded there",
                  hidden == 1 ? "hidden" : hidden == 0 ? "in view" : "not seen", shown == 1 ? "shows" : "is hidden", sounds,
                  kHits);
    HostEnds(hidden < 0                                                            ? RV::Outcome::Invalid
             : hidden == 1 && shown == 1 && sounds == static_cast<unsigned>(kHits) ? RV::Outcome::Pass
                                                                                   : RV::Outcome::Fail, why);
}

void HostTick(coop::net::Session* s) {
    const bool join = Mode() == Arm::Join;
    void* const hound = g_step == Step::Arm ? nullptr : Hound();
    if (g_step != Step::Arm && !hound) return HostEnds(RV::Outcome::Invalid, "the host's hound is gone");
    std::string rest;
    switch (g_step) {
    case Step::Arm: {
        const bool ready = coop::host_world_settle::Settled() && (join || (s->IsSlotWorldReady(1) && DC::SeenHas(W("c1 ready"))));
        void* const body = join ? coop::players::Registry::Get().Local() : Slot1Body();
        if (ready && SpawnBeside(body, join ? kBesideJoin : kBesideRun)) {
            UE_LOGI("%shost: a hound dropped", kHead);
            return Next(Step::DigOut);
        }
        if (Expired()) HostEnds(RV::Outcome::Invalid, "slot 1 never got ready, or no hound spawned");
        return;
    }
    case Step::DigOut:
        if (Bool(hound, L"digout")) {
            if (join && s->IsSlotWorldReady(1)) return HostEnds(RV::Outcome::Invalid, "slot 1 was in before the hound was out");
            UE_LOGI("%shost: the hound is out of the ground", kHead);
            return Next(join ? Step::Await : Step::Hit);
        }
        if (Expired()) HostEnds(RV::Outcome::Invalid, "the hound never dug out");
        return;
    case Step::Hit:
        if (InStep() < (g_hitsMade ? kHitGapMs : kSettleMs)) return;
        if (g_hitsMade < kHits) {
            if (!HitHound(hound)) return HostEnds(RV::Outcome::Invalid, "the hound's addDamage did not run");
            ++g_hitsMade;
            return Next(Step::Hit);
        }
        DC::Say(W("host end"));
        return Next(Step::Await);
    case Step::Await:
        if (DC::SeenRestOf(W("c1 saw="), &rest)) return HostJudges(rest);
        if (Expired()) HostEnds(RV::Outcome::Invalid, "the client never reported");
        return;
    default:
        return;
    }
}

void ClientTick(uint8_t me) {
    if (me != 1 || !coop::net_pump::HasAnnouncedWorldReady()) return;
    void* const hound = Hound();
    const uint32_t words = coop::event_cue_sync::SeenOf(coop::hound_sync::kCueHoundOut).count;
    if (hound && g_bornHidden < 0 && words == 0) g_bornHidden = Bool(hound, L"bHidden") ? 1 : 0;
    if (g_step == Step::Arm) {
        if (Mode() == Arm::Run) DC::Say(W("c1 ready"));
        return Next(Step::Await);
    }
    if (g_step == Step::Await) {
        if (Mode() == Arm::Join ? hound != nullptr : DC::SeenHas(W("host end"))) Next(Step::Hit);
        return;
    }
    if (g_step != Step::Hit || InStep() < kSettleMs) return;
    char line[96];
    std::snprintf(line, sizeof(line), "c1 saw=%d %d %u %u", g_bornHidden, hound && !Bool(hound, L"bHidden") ? 1 : 0,
                  static_cast<unsigned>(words), static_cast<unsigned>(coop::hound_sync::DevHitsPlayed()));
    UE_LOGI("%sclient: %s", kHead, line);
    DC::Say(W(line));
    Next(Step::Done);
}

}  // namespace

void Tick(coop::net::Session* s) {
    if (Mode() == Arm::Off || !s || !s->running() || g_step == Step::Done) return;
    if (!g_stepMs) g_stepMs = ::GetTickCount64();
    KeepAlive();
    if (s->role() == coop::net::Role::Host) HostTick(s);
    else if (s->connected()) ClientTick(coop::players::Registry::Get().LocalPeerId());
}

void OnDisconnect() {
    if (g_step == Step::Done) return;
    g_step = Step::Arm;
    g_stepMs = 0;
    g_hitsMade = 0;
    g_bornHidden = -1;
}

}  // namespace coop::dev::hound_drill
