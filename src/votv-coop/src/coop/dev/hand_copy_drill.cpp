// coop/dev/hand_copy_drill.cpp -- see coop/dev/hand_copy_drill.h.

#include "coop/dev/hand_copy_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_chat.h"
#include "coop/dev/drill_hand.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"
#include "coop/player/hand_record_sync.h"
#include "coop/player/players_registry.h"
#include "coop/player/puppet_drive.h"
#include "coop/player/remote_player.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"  // HasAnnouncedWorldReady
#include "coop/session/rig_verdict.h"

#include "ue_wrap/actors/prop_flags.h"  // CallSetIgnoreSave (the control of leg 2)
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine_attach.h"
#include "ue_wrap/engine/save_capture.h"  // GatherLiveWorld: the game's own world gather, in memory

#include <windows.h>

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>

namespace coop::dev::hand_copy_drill {
namespace {

namespace E  = ue_wrap::engine;
namespace HI = coop::hand_item;
namespace R  = ue_wrap::reflection;
namespace RV = coop::rig_verdict;
namespace SC = ue_wrap::save_capture;
namespace OI = ue_wrap::object_index;

constexpr const char*    kVerdict = "handcopy";
constexpr const char*    kHead = "[HANDCOPY] ";
constexpr const wchar_t* kRow = L"eriePlush_p";
constexpr const wchar_t* kCls = L"prop_erieHold_C";
constexpr const wchar_t* kEries[] = {L"eriePlushLive_C", L"eriePlushLive_evil_C", L"eriePlushLive_good_C"};

constexpr int kStandTicks = 180;   // a copy stands this long, and no other is built this long after the last
constexpr int kBoundTicks = 3600;  // a leg with no standing copy by then could not measure (INVALID)
constexpr int kCrowd = 10;         // a red counts live Eries up to this many
constexpr int kBuilds = 40;        // and stops at this many builds, whatever the count

bool Flag(const coop::config_registry::FlagRow& row) { return coop::config::ResolveFlag(row); }

// The live Eries of the three exact classes, from the object index.
int LiveEries() {
    int n = 0;
    for (const wchar_t* name : kEries) {
        void* const cls = OI::ClassByName(name);
        if (!cls) continue;
        OI::ForEachInstance(cls, [](void* ctx, void* obj, int32_t) {
            if (R::IsLive(obj) && R::ToString(R::NameOf(obj)).rfind(L"Default__", 0) != 0) ++*static_cast<int*>(ctx);
        }, &n);
    }
    return n;
}

// The game's gather, run now and read: the records of the held Erie and of the live Eries it lists.
struct SaveCounts { int holds = 0; int eries = 0; };
bool ReadSave(SaveCounts& out) {
    void* const save = SC::GatherLiveWorld();
    if (!save) return false;
    out = {};
    void* const hold = OI::ClassByName(kCls);   // a class not loaded has no record
    if (hold) out.holds = SC::CountGathered(save, hold);
    if (out.holds < 0) return false;
    for (const wchar_t* name : kEries) {
        void* const cls = OI::ClassByName(name);
        if (cls) out.eries += SC::CountGathered(save, cls);
    }
    return true;
}

// One leg's copy, judged on the peer that built it.
struct Leg {
    uint8_t slot = 0;          // the holder's
    int eries0 = 0;            // live Eries before the take
    HI::CopyTally tally0;      // the copies before the take
    uint32_t lastBuilt = 0;
    int sinceBuild = 0;
    int stood = 0;             // ticks the current copy has stood with the record written into it
    int age = 0;
    uint64_t firstMs = 0;      // the first copy built
};

enum class Judged { Running, Pass, Fail, Invalid };

Leg StartLeg(uint8_t slot, int eries0, HI::CopyTally tally0) {
    Leg leg;
    leg.slot = slot;
    leg.eries0 = eries0;
    leg.tally0 = tally0;
    leg.lastBuilt = tally0.built;
    return leg;
}

Judged Judge(Leg& leg, std::string& why) {
    static const bool red = Flag(::coop::config_registry::rows::hand_copy_as_before) ||
                            Flag(::coop::config_registry::rows::hand_copy_loose);
    const HI::CopyTally t = HI::CopiesFor(leg.slot);
    const uint32_t built = t.built - leg.tally0.built;
    const uint32_t died = t.destroyedThemselves - leg.tally0.destroyedThemselves;
    if (t.built != leg.lastBuilt) {
        leg.lastBuilt = t.built;
        leg.sinceBuild = 0;
        leg.stood = 0;
        if (!leg.firstMs) leg.firstMs = ::GetTickCount64();
    } else {
        ++leg.sinceBuild;
    }
    ++leg.age;
    char line[200];
    const int eries = LiveEries() - leg.eries0;
    if (eries > 0) {
        // Decided. A red goes on counting while copies are still being built, to show the defect whole.
        if (red && eries < kCrowd && static_cast<int>(built) < kBuilds && leg.sinceBuild < kStandTicks)
            return Judged::Running;
        std::snprintf(line, sizeof(line), "%d live Eries in %llu ms, %u copies built", eries,
                      static_cast<unsigned long long>(leg.firstMs ? ::GetTickCount64() - leg.firstMs : 0), built);
        why = line;
        return Judged::Fail;
    }
    if (died && leg.sinceBuild >= kStandTicks) {
        std::snprintf(line, sizeof(line), "the copy destroyed itself (%u of %u built) and none stands; no live Erie", died, built);
        why = line;
        return Judged::Fail;
    }
    if (static_cast<int>(built) >= kBuilds) {
        std::snprintf(line, sizeof(line), "the copy was built %u times and never stood", built);
        why = line;
        return Judged::Fail;
    }
    void* const copy = HI::MirrorActorForSlot(leg.slot);
    if (copy && R::ClassNameOf(copy) == kCls && coop::hand_record_sync::Settled(leg.slot)) ++leg.stood;
    else leg.stood = 0;
    if (leg.stood < kStandTicks) {
        if (leg.age <= kBoundTicks) return Judged::Running;
        std::snprintf(line, sizeof(line), "no copy stood with its record in %d frames (%u built, copy %s)", leg.age,
                      built, copy ? "here" : "absent");
        why = line;
        return Judged::Invalid;
    }
    coop::RemotePlayer* const pup = coop::players::Registry::Get().Puppet(leg.slot);
    void* parent = nullptr;
    const bool attached = pup && pup->valid() && E::GetAttachParentActor(copy, parent) && parent == pup->GetActor();
    std::snprintf(line, sizeof(line), "the copy stood %d frames with its record, %s, %u built, 0 live Eries above %d",
                  leg.stood, attached ? "attached to the player" : "NOT ATTACHED to the player", built, leg.eries0);
    why = line;
    return attached ? Judged::Pass : Judged::Fail;
}

bool Take(const wchar_t* key) { return coop::dev::drill_hand::TakeIntoHandNow(kRow, kCls, nullptr, key); }
bool EmptyHand() { return coop::dev::drill_hand::TakeIntoHandNow(L"None", nullptr); }

// The lines the peers order their steps with: the host's begin `h`, the client's `c`. Only a row said while this peer
// was here counts (drill_chat), so the rejoined client reads none of its first life's.
std::string Line(const char* who, const char* what) { return std::string(kHead) + who + " " + what; }
void Say(const char* who, const std::string& what) { coop::dev::drill_chat::Say(Line(who, what.c_str())); }
bool Said(const char* who, const char* what) { return coop::dev::drill_chat::SeenHas(Line(who, what)); }
// `what` ends in a space; `rest` receives the text after it.
bool SaidWith(const char* who, const char* what, std::string* rest) {
    return coop::dev::drill_chat::SeenRestOf(Line(who, what), rest);
}

// ---- the host --------------------------------------------------------------------------------

enum class HostStep : uint8_t { Arm, Base, Leg1, Empty1, Leg3, Retake, Announce, Rejoin, Leg5, Done };
HostStep g_host = HostStep::Arm;
Leg g_leg;                   // the leg this peer judges
SaveCounts g_save0;
int g_eries0 = 0;
uint32_t g_gen = 0;          // the client's occupancy before its rejoin

void HostEnd(RV::Outcome o, const std::string& why) {
    UE_LOGI("handcopy: end -- %s", why.c_str());
    RV::Say(kVerdict, o, "%s", why.c_str());
    g_host = HostStep::Done;
}

// The control of leg 2: the standing copy with its ignoreSave off must be listed, or a count that always reads the base
// would pass for a clean save. The flag goes back on before the verdict's own gather.
bool ControlLists(std::string& why) {
    void* const copy = HI::MirrorActorForSlot(1);
    SaveCounts open;
    const bool ran = copy && ue_wrap::prop::CallSetIgnoreSave(copy, false) && ReadSave(open);
    const bool back = copy && ue_wrap::prop::CallSetIgnoreSave(copy, true);
    char line[180];
    std::snprintf(line, sizeof(line), "control: with its ignoreSave off the gathered save lists %d held-Erie record(s) (base %d)",
                  open.holds, g_save0.holds);
    why = line;
    UE_LOGI("handcopy: leg2 %s", line);
    return ran && back && open.holds == g_save0.holds + 1;
}

// Leg 2, with the client's Erie still in its hand. The verdict is the caller's.
Judged SaveLeg(std::string& why) {
    SaveCounts now;
    if (!ReadSave(now)) {
        why = "the world gather did not run";
        UE_LOGI("handcopy: leg2 (save, host) invalid -- %s", why.c_str());
        return Judged::Invalid;
    }
    const bool ok = now.holds <= g_save0.holds && now.eries <= g_save0.eries;
    char line[180];
    std::snprintf(line, sizeof(line), "the gathered save lists %d held-Erie record(s) (base %d) and %d live Erie(s) (base %d)",
                  now.holds, g_save0.holds, now.eries, g_save0.eries);
    why = line;
    UE_LOGI("handcopy: leg2 (save, host) %s -- %s", ok ? "ok" : "failed", line);
    return ok ? Judged::Pass : Judged::Fail;
}

// The client's report of a leg it judged; false until it has come. A report that is not ok ends the run.
bool ClientLegOk(const char* leg) {
    std::string rest;
    if (!SaidWith("c", leg, &rest)) return false;
    if (rest.compare(0, 2, "ok") == 0) return true;
    HostEnd(rest.compare(0, 7, "invalid") == 0 ? RV::Outcome::Invalid : RV::Outcome::Fail,
            std::string(leg) + "on the client: " + rest);
    return false;
}

bool PuppetReady() {
    coop::RemotePlayer& rp = coop::puppet_drive::Puppet(1);
    return rp.valid() && rp.HasPose();
}

void HostTick(coop::net::Session& s) {
    std::string why;
    switch (g_host) {
    case HostStep::Arm:
        if (!Said("c", "ready1") || !s.IsSlotWorldReady(1) || !PuppetReady()) return;
        coop::dev::drill_hand::SayListedOnHost(kCls);
        if (!EmptyHand()) return HostEnd(RV::Outcome::Invalid, "the host's hand could not be emptied");
        g_host = HostStep::Base;
        return;
    case HostStep::Base:   // the base once both hands are empty on this peer
        if (HI::HoldsItem(1) || HI::MirrorActorForSlot(1)) return;
        if (!ReadSave(g_save0)) return HostEnd(RV::Outcome::Invalid, "the world gather did not run");
        g_eries0 = LiveEries();
        UE_LOGI("handcopy: armed -- base: %d live Erie(s), %d held-Erie and %d live-Erie record(s) in the gathered save",
                g_eries0, g_save0.holds, g_save0.eries);
        g_leg = StartLeg(1, g_eries0, HI::CopiesFor(1));
        Say("h", "go1");
        g_host = HostStep::Leg1;
        return;
    case HostStep::Leg1: {
        const Judged j = Judge(g_leg, why);
        if (j == Judged::Running) return;
        UE_LOGI("handcopy: leg1 (the client holds, host judges) %s -- %s",
                j == Judged::Pass ? "ok" : j == Judged::Fail ? "failed" : "invalid", why.c_str());
        if (j == Judged::Invalid) return HostEnd(RV::Outcome::Invalid, "leg1: " + why);
        if (j == Judged::Fail) {
            std::string save;
            if (Flag(::coop::config_registry::rows::hand_copy_as_before)) SaveLeg(save);
            return HostEnd(RV::Outcome::Fail, "leg1: " + why + (save.empty() ? "" : "; " + save));
        }
        if (!ControlLists(why)) return HostEnd(RV::Outcome::Invalid, "leg2: " + why);
        const Judged saved = SaveLeg(why);
        if (saved != Judged::Pass)
            return HostEnd(saved == Judged::Fail ? RV::Outcome::Fail : RV::Outcome::Invalid, "leg2: " + why);
        Say("h", "empty1");
        g_host = HostStep::Empty1;
        return;
    }
    case HostStep::Empty1:
        if (HI::HoldsItem(1) || HI::MirrorActorForSlot(1)) return;
        g_eries0 = LiveEries();
        Say("h", "go3");
        if (!Take(L"handcopy-h3")) return HostEnd(RV::Outcome::Invalid, "leg3: the host could not take the Erie");
        g_host = HostStep::Leg3;
        return;
    case HostStep::Leg3:
        if (!ClientLegOk("leg3 ")) return;
        if (LiveEries() > g_eries0) return HostEnd(RV::Outcome::Fail, "leg3: a live Erie stands on the host");
        EmptyHand();
        g_host = HostStep::Retake;
        return;
    case HostStep::Retake:   // a tick after the emptied hand, so that its announce went
        if (!Take(L"handcopy-h5")) return HostEnd(RV::Outcome::Invalid, "leg5: the host could not take the Erie");
        g_host = HostStep::Announce;
        return;
    case HostStep::Announce:
        if (!HI::OwnAnnounced(kCls)) return;
        g_gen = s.peerGenerationForSlot(1);
        UE_LOGI("handcopy: REJOIN -- the host holds the Erie; the client is to join again");
        g_host = HostStep::Rejoin;
        return;
    case HostStep::Rejoin:
        if (!Said("c", "ready5") || s.peerGenerationForSlot(1) == g_gen || !s.IsSlotWorldReady(1) || !PuppetReady()) return;
        g_eries0 = LiveEries();
        Say("h", "go5 " + std::to_string(g_eries0));
        g_host = HostStep::Leg5;
        return;
    case HostStep::Leg5:
        if (!ClientLegOk("leg5 ")) return;
        if (LiveEries() > g_eries0) return HostEnd(RV::Outcome::Fail, "leg5: a live Erie stands on the host");
        EmptyHand();
        return HostEnd(RV::Outcome::Pass, "the copy held on the host, on the client and on the joiner, and no save listed it");
    case HostStep::Done:
        return;
    }
}

// ---- the client ------------------------------------------------------------------------------

enum class ClientStep : uint8_t { Arm, Go1, Empty1, Go3, Leg3, Go5, Leg5, Done };
ClientStep g_client = ClientStep::Arm;
// Leg 3's base, taken with both hands empty: the host takes its Erie only after it saw this peer's hand empty.
int g_ownEries0 = 0;
HI::CopyTally g_hostCopies0;

void ClientJudge(const char* leg) {
    std::string why;
    const Judged j = Judge(g_leg, why);
    if (j == Judged::Running) return;
    const char* word = j == Judged::Pass ? "ok" : j == Judged::Fail ? "fail" : "invalid";
    UE_LOGI("handcopy: %s (the host holds, client judges) %s -- %s", leg, word, why.c_str());
    Say("c", std::string(leg) + " " + word + " " + why.substr(0, 100));
    g_client = ClientStep::Done;
}

void ClientTick() {
    static const bool second = coop::config::ReadEnv("VOTVCOOP_HAND_COPY_REJOIN") == "1";
    switch (g_client) {
    case ClientStep::Arm:
        if (!coop::net_pump::HasAnnouncedWorldReady() ||
            coop::join_progress::CurrentPhase() != coop::join_progress::Phase::Idle)
            return;
        if (!EmptyHand()) return;
        UE_LOGI("handcopy: client ready (life %d)", second ? 2 : 1);
        Say("c", second ? "ready5" : "ready1");
        g_client = second ? ClientStep::Go5 : ClientStep::Go1;
        return;
    case ClientStep::Go1:
        if (!Said("h", "go1")) return;
        if (!Take(L"handcopy-c1")) {
            RV::Say(kVerdict, RV::Outcome::Invalid, "leg1: the client could not take the Erie");
            g_client = ClientStep::Done;
            return;
        }
        UE_LOGI("handcopy: leg1 the client holds the Erie");
        g_client = ClientStep::Empty1;
        return;
    case ClientStep::Empty1:
        if (!Said("h", "empty1")) return;
        EmptyHand();
        g_ownEries0 = LiveEries();
        g_hostCopies0 = HI::CopiesFor(0);
        UE_LOGI("handcopy: leg1 the client's hand emptied");
        g_client = ClientStep::Go3;
        return;
    case ClientStep::Go3:
        if (!Said("h", "go3")) return;
        g_leg = StartLeg(0, g_ownEries0, g_hostCopies0);
        g_client = ClientStep::Leg3;
        return;
    case ClientStep::Leg3:
        ClientJudge("leg3");
        return;
    case ClientStep::Go5: {
        // The host holds already and this joiner's copy may stand before this peer is ready: the copies count from the
        // process's start, and the base is the host's count.
        std::string rest;
        if (!SaidWith("h", "go5 ", &rest)) return;
        g_leg = StartLeg(0, std::atoi(rest.c_str()), HI::CopyTally{});
        g_client = ClientStep::Leg5;
        return;
    }
    case ClientStep::Leg5:
        ClientJudge("leg5");
        return;
    case ClientStep::Done:
        return;
    }
}

}  // namespace

void Tick(coop::net::Session* s) {
    static const bool on = Flag(::coop::config_registry::rows::hand_copy_drill);
    if (!on || !s || !s->running()) return;
    if (s->role() == coop::net::Role::Host) HostTick(*s);
    else if (s->connected()) ClientTick();
}

}  // namespace coop::dev::hand_copy_drill
