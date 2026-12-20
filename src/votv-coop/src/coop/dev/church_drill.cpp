// coop/dev/church_drill.cpp -- see coop/dev/church_drill.h.
//
// The host flips its church's anger and adds three harvests through the church's own updEyes (ue_wrap::church::
// WriteAndShow), the run a herb or the quartz makes; after the cue has crossed, a client reads its own church. host: slot
// 1 reads it (red church_sync_off on both). join: the host changes its church before slot 2 joins, and slot 2 reads it
// at its world-ready: the host's save carries it, so the arm has no red. A wait past its bound says INVALID, never a verdict.

#include "coop/dev/church_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_chat.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/session/host_world_settle.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"
#include "ue_wrap/actors/church.h"
#include "ue_wrap/core/log.h"

#include <windows.h>

#include <string>

namespace coop::dev::church_drill {
namespace {

namespace N  = coop::net;
namespace DC = coop::dev::drill_chat;
namespace RV = coop::rig_verdict;
namespace CH = ue_wrap::church;

enum class Arm { Off, Host, Join };
Arm ArmOf() {
    static const Arm a = [] {
        const std::string v = coop::config::ResolveEnum(coop::config_registry::rows::church_drill);
        return v == "host" ? Arm::Host : v == "join" ? Arm::Join : Arm::Off;
    }();
    return a;
}

constexpr const char* kTag     = "church";
constexpr const char* kHead    = "[CHURCH-DRILL] ";
constexpr uint32_t    kSettle  = 120;      // ticks from the host's change to a client's read: the cue has crossed
constexpr uint64_t    kBoundMs = 240000;   // any wait: past it the run says INVALID

enum class Step { Wait, Read, Done };
Step g_step = Step::Wait;
uint64_t g_stepMs = 0;
uint32_t g_ticks = 0;
std::string g_want;   // HOST: "angry=A harvests=H", the state it set

void Next(Step s) { g_step = s; g_stepMs = ::GetTickCount64(); g_ticks = 0; }
bool Expired() { return g_stepMs && ::GetTickCount64() - g_stepMs > kBoundMs; }
void End(RV::Outcome o, const std::string& why) {
    UE_LOGI("%s%s", kHead, why.c_str());
    RV::Say(kTag, o, "%s", why.c_str());
    Next(Step::Done);
}
std::string StateOf(void* church) {
    bool angry = false;
    int32_t harvests = 0;
    if (!CH::Read(church, angry, harvests)) return "unread";
    return "angry=" + std::string(angry ? "1" : "0") + " harvests=" + std::to_string(harvests);
}

void HostTick(N::Session& s, Arm arm) {
    std::string rest;
    if (g_step == Step::Wait) {
        if (!coop::host_world_settle::Settled() || !s.IsSlotWorldReady(1) || !DC::SeenHas("church c1 ready")) return;
        void* const church = CH::Find();
        bool angry = false;
        int32_t harvests = 0;
        if (!CH::Read(church, angry, harvests)) return End(RV::Outcome::Invalid, "the level's church could not be read");
        if (!CH::WriteAndShow(church, !angry, harvests + 3)) return End(RV::Outcome::Invalid, "the host's updEyes did not run");
        g_want = StateOf(church);
        UE_LOGI("%shost: the church set to %s", kHead, g_want.c_str());
        if (arm == Arm::Host) DC::Say("church set");
        Next(Step::Read);
        return;
    }
    if (g_step != Step::Read) return;
    if (arm == Arm::Join && s.IsSlotWorldReady(2) && !DC::SeenHas("church set2")) DC::Say("church set2");  // a joiner reads no older chat
    const char* const word = arm == Arm::Host ? "church c1 read " : "church c2 read ";
    if (DC::SeenRestOf(word, &rest))
        return End(rest == g_want ? RV::Outcome::Pass : RV::Outcome::Fail,
                   std::string(arm == Arm::Host ? "the client's" : "the joiner's") + " church " + rest + ", the host's " + g_want);
    if (Expired()) End(RV::Outcome::Invalid, "the other side's word never came");
}

void ClientTick(Arm arm, uint8_t me) {
    void* const church = CH::Find();
    if (g_step == Step::Wait) {
        if (!coop::net_pump::HasAnnouncedWorldReady() || !church) return;
        if (me == 1) DC::Say("church c1 ready");
        Next(Step::Read);
        return;
    }
    if (g_step != Step::Read) return;
    const bool mine = arm == Arm::Host ? me == 1 : me == 2;
    if (!mine || !DC::SeenHas(arm == Arm::Host ? "church set" : "church set2") || ++g_ticks < kSettle) return;
    DC::Say(std::string(me == 1 ? "church c1 read " : "church c2 read ") + StateOf(church));
    Next(Step::Done);
}

}  // namespace

void Tick(N::Session* s) {
    const Arm arm = ArmOf();
    if (arm == Arm::Off || !s || !s->running() || !s->connected() || g_step == Step::Done) return;
    if (s->role() == N::Role::Host) HostTick(*s, arm);
    else ClientTick(arm, coop::players::Registry::Get().LocalPeerId());
}

void OnDisconnect() {
    if (g_step == Step::Done) return;
    g_step = Step::Wait;
    g_stepMs = 0;
    g_ticks = 0;
    g_want.clear();
}

}  // namespace coop::dev::church_drill
