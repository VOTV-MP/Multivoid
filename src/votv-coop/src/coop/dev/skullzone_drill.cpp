// coop/dev/skullzone_drill.cpp -- see coop/dev/skullzone_drill.h.
//
// The host acts and then sends its marker (coop/dev/drill_marker) on the stream its cue took, so a client reads on the tick
// the marker is there and the reading is final. A wrong reading says FAIL at once; a bound says only INVALID.

#include "coop/dev/skullzone_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_chat.h"
#include "coop/dev/drill_marker.h"
#include "coop/element/element.h"
#include "coop/element/registry.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/session/host_world_settle.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"
#include "ue_wrap/actors/skullzone.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/world/world_instances.h"

#include <windows.h>

#include <string>

namespace coop::dev::skullzone_drill {
namespace {

namespace N  = coop::net;
namespace DC = coop::dev::drill_chat;
namespace DM = coop::dev::drill_marker;
namespace EL = coop::element;
namespace R  = ue_wrap::reflection;
namespace RV = coop::rig_verdict;
namespace sg = ue_wrap::script_gate;
namespace SZ = ue_wrap::skullzone;

UE_FACT_FN(kRowAward, "skullzone_drill", L"save_main_C", L"progressAchievement", Declared);
constexpr int kTagAward = 0x534B4441;   // 'SKDA'

enum class Arm { Off, Host, Client, Join };
Arm ArmOf() {
    static const Arm a = [] {
        const std::string v = coop::config::ResolveEnum(coop::config_registry::rows::skullzone_drill);
        return v == "host" ? Arm::Host : v == "client" ? Arm::Client : v == "join" ? Arm::Join : Arm::Off;
    }();
    return a;
}

constexpr const char* kTag     = "skullzone";
constexpr const char* kHead    = "[SKULLZONE-DRILL] ";
constexpr uint64_t    kBoundMs = 240000;   // any wait: past it the run says INVALID, never a verdict

// The words of the host's markers.
constexpr uint8_t kAskActive = 1, kAskPortal = 2, kTry = 3, kJoined = 4, kEnded = 5;

// What the zone's finish bears: a prop_h, or a prop_argbl when it took offerings.
constexpr const wchar_t* kRewardClasses[] = {L"prop_h_C", L"prop_argbl_C"};
constexpr int kMaxRewards = 64;
struct Rewards {
    void* actor[kMaxRewards];
    int count = 0;
};

enum class Step { Wait, Active, Portal, Finish, Reward, Read, End, Done };
Step g_step = Step::Wait;
uint64_t g_stepMs = 0;
Rewards g_before;            // the rewards that stood before the ritual
bool g_saidActive = false;   // CLIENT: its read after the host's activation went out
bool g_askedJoin = false;    // HOST: slot 2 has its marker
bool g_watchAsked = false, g_watchOn = false;

void Next(Step s) { g_step = s; g_stepMs = ::GetTickCount64(); }
bool Expired() { return g_stepMs && ::GetTickCount64() - g_stepMs > kBoundMs; }
void End(RV::Outcome o, const std::string& why) {
    UE_LOGI("%s%s", kHead, why.c_str());
    RV::Say(kTag, o, "%s", why.c_str());
    Next(Step::Done);
}
std::string Bit(bool b) { return b ? "1" : "0"; }

// The run progresses no achievement of the player's profile, on any peer.
sg::Verdict OnAward(const sg::Call& c) {
    static R::ParamOffset sAchievement{L"achievement"};
    const int32_t off = c.function && c.locals ? sAchievement.Of(c.function) : -1;
    if (off < 0 || !R::NameEquals(*reinterpret_cast<const R::FName*>(c.locals + off), L"hellportal")) return sg::Verdict::Run;
    UE_LOGI("%sachievement hellportal cancelled", kHead);
    return sg::Verdict::Cancel;
}

bool AwardWatched() {
    if (!g_watchAsked && sg::IsInstalled()) {
        g_watchAsked = true;
        g_watchOn = sg::WatchName(kRowAward, kTagAward, &OnAward, nullptr);
        UE_LOGI("%swatch: progressAchievement %s", kHead, g_watchOn ? "on" : "REFUSED");
    }
    return g_watchOn;
}

void ReadRewards(Rewards& out) {
    out.count = 0;
    for (const wchar_t* cls : kRewardClasses)
        out.count += ue_wrap::world_instances::Find(cls, out.actor + out.count, kMaxRewards - out.count);
}

// The rewards that did not stand before the ritual.
void NewRewards(Rewards& out) {
    Rewards now;
    ReadRewards(now);
    out.count = 0;
    for (int i = 0; i < now.count; ++i) {
        bool old = false;
        for (int j = 0; j < g_before.count && !old; ++j) old = g_before.actor[j] == now.actor[i];
        if (!old) out.actor[out.count++] = now.actor[i];
    }
}

bool Mark(N::Session& s, uint8_t word, uint32_t value = 0) {
    return DM::Send(s, DM::Tag::kSkullzone, DM::WordToken(word, value));
}
bool Marked(uint8_t word, uint32_t& value) { return DM::FindWord(DM::Tag::kSkullzone, word, value); }

// ---- HOST ----
void HostTick(N::Session& s, Arm arm) {
    void* const zone = SZ::Find();
    std::string rest;
    switch (g_step) {
    case Step::Wait:
        if (!coop::host_world_settle::Settled() || !s.IsSlotWorldReady(1) || !DC::SeenHas("skull c1 ready")) return;
        if (!g_watchOn) return End(RV::Outcome::Invalid, "the host could not refuse the achievement");
        if (!zone) return End(RV::Outcome::Invalid, "the level holds no skull zone");
        if (SZ::IsActive(zone)) return End(RV::Outcome::Invalid, "the host's zone was active before the drill");
        if (arm == Arm::Client) {
            if (!Mark(s, kTry)) return End(RV::Outcome::Invalid, "the host's marker did not go out");
            Next(Step::Read);
            return;
        }
        // The ritual ends by itself about a minute after the portal, so the host acts while slot 2 is on its way in.
        if (arm == Arm::Join && !s.IsSlotConnected(2)) break;
        if (arm == Arm::Join && s.IsSlotWorldReady(2)) return End(RV::Outcome::Invalid, "slot 2 was in before the host acted");
        ReadRewards(g_before);
        if (!SZ::CallActivate(zone)) return End(RV::Outcome::Invalid, "the host's Activate did not run");
        UE_LOGI("%shost: the zone activated", kHead);
        if (arm == Arm::Join) {   // the portal too, before slot 2 is in
            if (!SZ::CallBhole(zone)) return End(RV::Outcome::Invalid, "the host's bhole did not run");
            Next(Step::Read);
            return;
        }
        if (!Mark(s, kAskActive)) return End(RV::Outcome::Invalid, "the host's marker did not go out");
        Next(Step::Active);
        return;
    case Step::Active:
        if (!DC::SeenRestOf("skull c1 active=", &rest)) break;
        if (rest != "1") return End(RV::Outcome::Fail, "the host's zone activated: the client's zone active=" + rest);
        if (!zone || !SZ::CallBhole(zone)) return End(RV::Outcome::Invalid, "the host's bhole did not run");
        if (!Mark(s, kAskPortal)) return End(RV::Outcome::Invalid, "the host's marker did not go out");
        Next(Step::Portal);
        return;
    case Step::Portal:
        if (!DC::SeenRestOf("skull c1 portal=", &rest)) break;
        if (rest != "1") return End(RV::Outcome::Fail, "the host's zone opened its portal: the client's zone portal=" + rest);
        if (!zone || !SZ::CallSuccIn(zone)) return End(RV::Outcome::Invalid, "the host's succIn did not run");
        Next(Step::Finish);
        return;
    case Step::Finish: {   // the host's zone is gone and what it bore has its element
        if (zone) break;
        Rewards born;
        NewRewards(born);
        if (born.count > 1) return End(RV::Outcome::Invalid, "the host's finish left more than one new reward");
        const EL::ElementId eid = born.count == 1 ? EL::Registry::Get().EidForActor(born.actor[0]) : EL::kInvalidId;
        if (eid == EL::kInvalidId) break;
        if (!Mark(s, kEnded, eid)) return End(RV::Outcome::Invalid, "the host's marker did not go out");
        Next(Step::Reward);
        return;
    }
    case Step::Reward:
        if (!DC::SeenRestOf("skull c1 end ", &rest)) break;
        return End(rest == "zone=0 new=1 own=0 host=1" ? RV::Outcome::Pass : RV::Outcome::Fail,
                   "the host's zone finished and bore one reward: the client's " + rest);
    case Step::Read:
        if (arm == Arm::Client) {
            if (!DC::SeenRestOf("skull c1 own active=", &rest)) break;
            if (rest != "0" && rest != "1") return End(RV::Outcome::Invalid, "the client's own Activate did not run");
            const bool host = SZ::IsActive(zone);
            return End(rest == "0" && !host ? RV::Outcome::Pass : RV::Outcome::Fail,
                       "the client ran its own zone's Activate: its zone active=" + rest + ", the host's=" + Bit(host));
        }
        // The joiner's world-ready answer has gone out by the time its slot reads world-ready, so the marker is behind it.
        if (g_askedJoin) {
            if (!DC::SeenRestOf("skull c2 ", &rest)) break;
            return End(rest == "active=1 portal=1" ? RV::Outcome::Pass : RV::Outcome::Fail,
                       "the host's ritual reached its portal before the join: the joiner's zone " + rest);
        }
        if (!s.IsSlotWorldReady(2)) break;
        // The portal's timeline runs about a minute: a slower join finds no ritual, which proves nothing either way.
        if (!SZ::PortalOpen(zone)) return End(RV::Outcome::Invalid, "the host's ritual ended before slot 2 was in");
        if (!DM::SendToSlot(s, 2, DM::Tag::kSkullzone, DM::WordToken(kJoined)))
            return End(RV::Outcome::Invalid, "the host's marker did not go out");
        g_askedJoin = true;
        return;
    default:
        return;
    }
    if (Expired()) End(RV::Outcome::Invalid, "the other side's word never came");
}

// ---- CLIENTS ----
void ClientTick(Arm arm, uint8_t me) {
    void* const zone = SZ::Find();
    uint32_t value = 0;
    if (g_step == Step::Wait) {
        if (!g_watchOn || !coop::net_pump::HasAnnouncedWorldReady() || !zone) return;
        ReadRewards(g_before);
        if (me == 1) DC::Say("skull c1 ready");
        Next(Step::Read);
        return;
    }
    if (arm == Arm::Join) {
        if (g_step != Step::Read || me != 2 || !Marked(kJoined, value)) return;
        DC::Say("skull c2 active=" + Bit(SZ::IsActive(zone)) + " portal=" + Bit(SZ::PortalOpen(zone)));
        Next(Step::Done);
        return;
    }
    if (me != 1) return;
    if (arm == Arm::Client) {
        if (g_step != Step::Read || !Marked(kTry, value)) return;
        const bool ran = SZ::CallActivate(zone);   // this client's own, as its gatherSkulls would at seven skulls
        DC::Say("skull c1 own active=" + (ran ? Bit(SZ::IsActive(zone)) : std::string("none")));
        Next(Step::Done);
        return;
    }
    // Host arm: one read at each of the host's markers.
    if (g_step == Step::Read) {
        if (!g_saidActive && Marked(kAskActive, value)) {
            DC::Say("skull c1 active=" + Bit(SZ::IsActive(zone)));
            g_saidActive = true;
        }
        if (g_saidActive && Marked(kAskPortal, value)) {
            DC::Say("skull c1 portal=" + Bit(SZ::PortalOpen(zone)));
            Next(Step::End);
        }
        return;
    }
    if (g_step != Step::End || !Marked(kEnded, value)) return;
    // The end's cue is ahead of the marker; the host's reward crosses as a prop, so the read waits for its mirror.
    const EL::Element* const reward = EL::Registry::Get().Get(value);
    void* const mirror = reward ? reward->LiveActor() : nullptr;
    if (!mirror) return;
    ue_wrap::object_index::DrainAll();   // a birth of this frame counts
    Rewards born;
    NewRewards(born);
    int own = 0;
    bool host = false;
    for (int i = 0; i < born.count; ++i) {
        if (EL::Registry::Get().EidForActor(born.actor[i]) == EL::kInvalidId) ++own;
        host = host || born.actor[i] == mirror;
    }
    DC::Say("skull c1 end zone=" + Bit(zone != nullptr) + " new=" + std::to_string(born.count) + " own=" + std::to_string(own) +
            " host=" + Bit(host));
    Next(Step::Done);
}

}  // namespace

void Tick(N::Session* s) {
    const Arm arm = ArmOf();
    if (arm == Arm::Off || !s || !s->running() || !s->connected() || g_step == Step::Done) return;
    DM::Enable();
    AwardWatched();
    if (s->role() == N::Role::Host) HostTick(*s, arm);
    else ClientTick(arm, coop::players::Registry::Get().LocalPeerId());
}

void OnDisconnect() {
    if (g_step == Step::Done) return;
    g_step = Step::Wait;
    g_stepMs = 0;
    g_saidActive = g_askedJoin = false;
}

}  // namespace coop::dev::skullzone_drill
