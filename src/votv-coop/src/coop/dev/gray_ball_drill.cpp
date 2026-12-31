// coop/dev/gray_ball_drill.cpp -- see coop/dev/gray_ball_drill.h.

#include "coop/dev/gray_ball_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_chat.h"
#include "coop/dev/restore_vitals.h"
#include "coop/dev/spawn_npc.h"
#include "coop/element/mirror_managers.h"
#include "coop/element/npc.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/session/host_world_settle.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"

#include "ue_wrap/actors/creature_body.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_skel_physics.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/world/world_instances.h"

#include <windows.h>

#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace coop::dev::gray_ball_drill {
namespace {

namespace R    = ue_wrap::reflection;
namespace E    = ue_wrap::engine;
namespace DC   = coop::dev::drill_chat;
namespace RV   = coop::rig_verdict;
namespace name = ue_wrap::profile::name;
namespace sg   = ue_wrap::script_gate;

UE_FACT_FN(kRowHum, "gray_ball_drill", L"grayTest_C", L"sound", Declared);
UE_FACT_FN(kRowTalk, "gray_ball_drill", L"tentacleBall_C", L"talk", Declared);
constexpr int kTagHum  = 0x47424855;   // 'GBHU'
constexpr int kTagTalk = 0x4742544B;   // 'GBTK'

constexpr const char* kVerdict = "gray-ball";
constexpr const char* kHead    = "[GRAY-BALL-DRILL] ";
constexpr uint64_t kEarlyMs = 3000;    // under the shortest wait, 5 s: a sound by then was made at the birth
// The host's own hums at which a copy still short of its sounds is judged: a hum waits 5 to 10 s, so the seventh is past
// 35 s, later than any copy's second hum (20 s) and first chatter (30 s). The host's ball chatters from its brain too.
constexpr unsigned kHostHums = 7;
constexpr float kBeside     = 2500.f;   // cm from slot 1, one creature on each side
constexpr float kUp         = 150.f;
constexpr uint64_t kBoundMs = 240000;   // any wait; past it the run says INVALID

bool On() {
    static const bool on = coop::config::ResolveFlag(::coop::config_registry::rows::gray_ball_drill);
    return on;
}

enum class Step : uint8_t { Arm, Watch, Done };
Step g_step = Step::Arm;
uint64_t g_stepMs = 0, g_vitalsMs = 0;
unsigned g_hums = 0, g_talks = 0;   // the sound events that ran on this machine
int g_early = -1;                   // CLIENT: how many of them by kEarlyMs
bool g_toldEnough = false;          // HOST: its own counts have been said
bool g_watchTried = false;

void Next(Step s) { g_step = s; g_stepMs = ::GetTickCount64(); }
uint64_t InStep() { return ::GetTickCount64() - g_stepMs; }
std::string W(const std::string& s) { return kHead + s; }

sg::Verdict OnHum(const sg::Call&) { ++g_hums; return sg::Verdict::Run; }
sg::Verdict OnTalk(const sg::Call&) { ++g_talks; return sg::Verdict::Run; }

void* One(const wchar_t* cls) {
    void* one[1];
    return ue_wrap::world_instances::Find(cls, one, 1) > 0 && one[0] && R::IsLive(one[0]) ? one[0] : nullptr;
}
void* Gray() { return One(name::NpcClass_GrayTest); }
void* Ball() { return One(name::NpcClass_TentacleBall); }

// CLIENT: whether this copy is installed. A copy's set-up runs within its install, so an installed one is set up.
bool Mirrored(void* actor) {
    static std::vector<coop::element::Npc*> all;
    coop::element::NpcMirrors().Snapshot(all);
    for (coop::element::Npc* el : all)
        if (el && el->GetActor() == actor) return true;
    return false;
}

bool OnArm(void* creature) {
    void* const mesh = ue_wrap::creature_body::ComponentOf(creature, L"Mesh");
    void* const arm = ue_wrap::creature_body::ComponentOf(creature, L"SpringArm");
    return mesh && arm && E::GetComponentAttachParent(mesh) == arm;
}

// What this machine shows and has heard: "<gray on arm> <hums> <ball on arm> <talks>", -1 for a creature it lacks.
std::string Seen() {
    void* const g = Gray();
    void* const b = Ball();
    char line[80];
    std::snprintf(line, sizeof(line), "%d %u %d %u", g ? (OnArm(g) ? 1 : 0) : -1, g_hums,
                  b ? (OnArm(b) ? 1 : 0) : -1, g_talks);
    return line;
}

// The ball hunts who is near: both peers' vitals are kept full.
void KeepAlive() {
    if (::GetTickCount64() - g_vitalsMs < 2000) return;
    g_vitalsMs = ::GetTickCount64();
    coop::dev::restore_vitals::ApplyLocally();
}

void HostEnds(RV::Outcome o, const std::string& why) {
    UE_LOGI("%shost: %s", kHead, why.c_str());
    RV::Say(kVerdict, o, "%s", why.c_str());
    for (void* const a : {Gray(), Ball()})
        if (a) E::DestroyActor(a);
    Next(Step::Done);
}

bool SpawnBoth() {
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(1);
    void* const body = rp && rp->valid() && rp->HasPose() ? rp->GetActor() : nullptr;
    ue_wrap::FVector at{};
    if (!body || !E::TryGetActorLocation(body, at)) return false;
    if (!Gray() && !coop::dev::spawn_npc::SpawnAt(name::NpcClass_GrayTest, {at.X + kBeside, at.Y, at.Z + kUp})) return false;
    return Ball() || coop::dev::spawn_npc::SpawnAt(name::NpcClass_TentacleBall, {at.X - kBeside, at.Y, at.Z + kUp});
}

void HostJudges(const std::string& said) {
    int gray = -1, ball = -1;
    int early = -1;
    unsigned hums = 0, talks = 0;
    std::sscanf(said.c_str(), "%d %u %d %u %d", &gray, &hums, &ball, &talks, &early);
    char why[240];
    std::snprintf(why, sizeof(why), "slot 1's Gray %s and hummed %u time(s), its scout ball %s and chattered %u time(s), "
                  "%d of them at birth; the host's own: %s", gray == 1 ? "is on its arm" : gray == 0 ? "is off its arm" : "is gone", hums,
                  ball == 1 ? "is on its arm" : ball == 0 ? "is off its arm" : "is gone", talks, early,
                  Seen().c_str());
    const bool good = gray == 1 && ball == 1 && early == 0 && hums >= 2 && talks >= 1;
    HostEnds(gray < 0 || ball < 0 ? RV::Outcome::Invalid : good ? RV::Outcome::Pass : RV::Outcome::Fail, why);
}

void HostTick(coop::net::Session* s) {
    std::string rest;
    if (g_step == Step::Arm) {
        if (coop::host_world_settle::Settled() && s->IsSlotWorldReady(1) && DC::SeenHas(W("c1 ready")) && SpawnBoth()) {
            UE_LOGI("%shost: a Gray and a scout ball stand beside slot 1", kHead);
            return Next(Step::Watch);
        }
        if (InStep() > kBoundMs) HostEnds(RV::Outcome::Invalid, "slot 1 never got ready, or a creature did not spawn");
        return;
    }
    if (DC::SeenRestOf(W("c1 saw="), &rest)) return HostJudges(rest);
    if (!g_toldEnough && g_hums >= kHostHums) {
        g_toldEnough = true;
        DC::Say(W("host heard enough"));
    }
    if (InStep() > kBoundMs) HostEnds(RV::Outcome::Invalid, "the client never reported");
}

// CLIENT: what stands and was heard goes to the host, which judges it.
void Report() {
    if (g_early < 0) g_early = static_cast<int>(g_hums + g_talks);
    const std::string seen = Seen() + " " + std::to_string(g_early);
    UE_LOGI("%sclient: gray on arm, hums, ball on arm, talks, at birth = %s", kHead, seen.c_str());
    DC::Say(W("c1 saw=" + seen));
    Next(Step::Done);
}

void ClientTick(uint8_t me) {
    if (me != 1 || !coop::net_pump::HasAnnouncedWorldReady()) return;
    static bool s_said = false;
    if (!s_said) {
        s_said = true;
        DC::Say(W("c1 ready"));
    }
    void* const g = Gray();
    void* const b = Ball();
    if (g_step == Step::Arm) {
        if (!g || !b || !Mirrored(g) || !Mirrored(b)) return;
        Next(Step::Watch);
        if (!OnArm(g) || !OnArm(b)) Report();   // off its arm after its set-up: nothing later changes that
        return;
    }
    // The first kEarlyMs are the birth: a sound in them is said at once.
    if (g_early < 0 && InStep() < kEarlyMs && g_hums + g_talks > 0) return Report();
    if (g_early < 0 && InStep() >= kEarlyMs) g_early = static_cast<int>(g_hums + g_talks);
    const bool heard = g_early == 0 && g_hums >= 2 && g_talks >= 1;
    if (heard || !g || !b || DC::SeenHas(W("host heard enough"))) Report();
}

}  // namespace

void Tick(coop::net::Session* s) {
    if (!On() || !s || !s->running() || g_step == Step::Done) return;
    if (!g_stepMs) g_stepMs = ::GetTickCount64();
    if (!g_watchTried) {
        g_watchTried = true;
        const bool hum = sg::WatchName(kRowHum, kTagHum, &OnHum, nullptr);
        const bool talk = sg::WatchName(kRowTalk, kTagTalk, &OnTalk, nullptr);
        UE_LOGI("%swatches: the hum %d, the chatter %d", kHead, hum ? 1 : 0, talk ? 1 : 0);
    }
    KeepAlive();
    if (s->role() == coop::net::Role::Host) HostTick(s);
    else if (s->connected()) ClientTick(coop::players::Registry::Get().LocalPeerId());
}

void OnDisconnect() {
    if (g_step == Step::Done) return;
    g_step = Step::Arm;
    g_stepMs = 0;
    g_hums = g_talks = 0;
    g_early = -1;
    g_toldEnough = false;
}

}  // namespace coop::dev::gray_ball_drill
