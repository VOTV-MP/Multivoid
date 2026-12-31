// coop/dev/flesh_rain_drill.cpp -- see coop/dev/flesh_rain_drill.h.

#include "coop/dev/flesh_rain_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_chat.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/puppet_events.h"
#include "coop/player/remote_player.h"
#include "coop/player/shelter_spot.h"
#include "coop/session/host_world_settle.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"
#include "coop/session/teleport_client.h"
#include "coop/world/flesh_rain_sync.h"

#include "ue_wrap/actors/prop_events.h"   // ReadIgnoreSave: the game's own ignoreSave, of any actor_save
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/world/active_events.h"
#include "ue_wrap/world/flesh_rain.h"

#include <windows.h>

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace coop::dev::flesh_rain_drill {
namespace {

namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace AE = ue_wrap::active_events;
namespace FR = ue_wrap::flesh_rain;
namespace DC = coop::dev::drill_chat;
namespace RV = coop::rig_verdict;
using ue_wrap::FVector;

constexpr const char* kVerdict = "flesh_rain";
constexpr const char* kHead    = "[RAIN-DRILL] ";
constexpr float kReachCm   = 15000.f;   // a rain's reach
constexpr int32_t kClumps  = 9000;      // the drill's rains, half an hour of them, so none runs out under a leg
constexpr int32_t kFallen  = 60;        // the clumps a guest's rain has dropped when that guest is asked
constexpr int kEnough      = 10;        // clumps in the air about a player: five are born a second and fall 100 m
constexpr uint64_t kBoundMs = 400000;   // any step's wait (the guest's restart is the longest); past it, INVALID only

enum class Legs : uint8_t { Off, Run, Share };
Legs Mode() {
    static const Legs legs = [] {
        const std::string v = coop::config::ResolveEnum(::coop::config_registry::rows::flesh_rain_drill);
        return v == "run" ? Legs::Run : v == "share" ? Legs::Share : Legs::Off;
    }();
    return legs;
}

// HOST
enum class Step : uint8_t { Arm, Away, Left, Fall, Answer, Lived, Gone, Back, Done };
Step g_step = Step::Arm;
uint64_t g_stepMs = 0;
ue_wrap::CachedObjRef g_rain;    // the drill's rain, the host's own
ue_wrap::CachedObjRef g_guest;   // the rain begun for the guest under judgement
int32_t g_from = 0;              // its counter when it was first read
int g_slot = 1;                  // that guest
int g_asked = 0;                 // the number of the last question, so an answer is its own
bool g_returned = false;         // the run arm's guest is back in its slot
bool g_due = false;              // a step's event came: it is judged at the next tick, past the lane's own
uint32_t g_gone = 0;             // the slots that left, a bit each
uint32_t g_placed = 0;           // the slots whose puppet took its first pose, a bit each
std::string g_said;              // the legs' readings

// CLIENT
enum class Own : uint8_t { None, Begun, Said };
bool g_readySaid = false;
int g_answered = 0;
Own g_own = Own::None;
void* g_ownRain = nullptr;       // compared with the live rains, never dereferenced
bool g_ownAtReturn = false;
bool g_leftSaid = false;

coop::net::Session* g_session = nullptr;

void OnDeparted(int slot, const std::string&) {
    g_gone |= 1u << slot;
    g_placed &= ~(1u << slot);
}
void OnPlaced(uint8_t slot) { g_placed |= 1u << slot; }

void Next(Step s) { g_step = s; g_stepMs = ::GetTickCount64(); g_due = false; }
std::string W(const std::string& s) { return kHead + s; }
bool LiveRain(void* rain) {
    for (void* r : FR::Live())
        if (r == rain) return true;
    return false;
}

void HostEnds(RV::Outcome o, const std::string& why) {
    UE_LOGI("%shost: %s", kHead, why.c_str());
    RV::Say(kVerdict, o, "%s", why.c_str());
    if (void* const rain = g_rain.Get()) FR::SetLeft(rain, 0);
    Next(Step::Done);
}
void Invalid(const std::string& why) { HostEnds(RV::Outcome::Invalid, g_said + why); }
void Fail(const std::string& why) { HostEnds(RV::Outcome::Fail, g_said + why); }

bool PuppetAt(int slot, FVector& at) {
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(static_cast<uint8_t>(slot));
    return rp && rp->valid() && rp->HasPose() && E::TryGetActorLocation(rp->GetActor(), at);
}

float Apart(const FVector& a, const FVector& b) { return std::hypot(a.X - b.X, a.Y - b.Y); }

// HOST: a guest whose world is up, whose drill runs and whose puppet stands where it does.
bool GuestReady(coop::net::Session& s, int slot) {
    FVector at{};
    return s.IsSlotWorldReady(slot) && DC::SeenHas(W("ready " + std::to_string(slot))) && PuppetAt(slot, at);
}

// HOST: every live rain asked through the game's own ignoreSave. There must be one guest's rain, left out of the save, beside
// the drill's, the host's own, kept. The guest's rain, or null when the run has ended on the reading.
void* SaveMarks(const char* leg) {
    int others = 0, out = 0;
    void* guest = nullptr;
    bool own = false;
    for (void* r : FR::Live()) {
        bool ignored = false;
        if (!ue_wrap::prop::ReadIgnoreSave(r, ignored)) {
            Invalid("the game's ignoreSave did not answer for a rain");
            return nullptr;
        }
        if (r == g_rain.Raw()) {
            own = !ignored;
        } else {
            guest = r;
            ++others;
            out += ignored ? 1 : 0;
        }
    }
    if (others > 1 && Mode() == Legs::Run) {
        Invalid("a rain nobody here began fell");
        return nullptr;
    }
    const bool ok = others == 1 && out == 1 && own;
    g_said += std::string(leg) + ": guests' rains " + std::to_string(others) + ", out of the save " + std::to_string(out) +
              ", the host's own " + (own ? "saved" : "NOT saved") + (ok ? "; " : " WRONG; ");
    if (!ok) HostEnds(RV::Outcome::Fail, g_said);
    return ok ? guest : nullptr;
}

// HOST: `rain` is the one under judgement, for `slot`; its clumps are counted from here.
void Watch(void* rain, int slot) {
    g_guest.Set(rain);
    g_from = FR::Left(rain);
    g_slot = slot;
    Next(Step::Fall);
}

// HOST: with the guest gone, the drill's rain alone lives, and it alone of the rains holds its event in the game's list.
bool AloneJudged() {
    const std::vector<void*> rains = FR::Live();
    const bool live = rains.size() == 1 && rains[0] == g_rain.Raw();
    AE::Senders senders{};
    if (!AE::EnsureResolved() || !AE::ReadSenders(senders) || senders.num < 0 || senders.num > 4096) {
        Invalid("the game's event list cannot be read");
        return false;
    }
    int own = 0, others = 0;
    for (int32_t i = 0; i < senders.num; ++i) {
        void* const sender = senders.data[i];
        if (!sender) continue;
        if (sender == g_rain.Raw()) ++own;
        else if (sender == g_guest.Raw() || (R::IsLive(sender) && R::ClassNameOf(sender) == L"event_fleshRain_C")) ++others;
    }
    const bool ok = live && own > 0 && others == 0;
    g_said += "the guest gone: rains live " + std::to_string(rains.size()) + ", events held by the host's rain " +
              std::to_string(own) + " and by others " + std::to_string(others) + (ok ? "; " : " WRONG; ");
    if (!ok) HostEnds(RV::Outcome::Fail, g_said);
    return ok;
}

// The host to the floor beside the base's bed, far from the KPP gate where a guest of a fresh game appears.
bool HostToBed(void* body) {
    const coop::shelter_spot::Target bed = coop::shelter_spot::Choose(body);
    return bed.kind == coop::shelter_spot::Kind::Bed &&
           coop::teleport_client::ApplyLocally({bed.x, bed.y, bed.z, 0.f, 0.f, 0.f});
}

// The drill's rain, begun as the day cycle begins one, with a longer count.
bool BeginHostRain() {
    void* const rain = FR::Begin();
    if (!rain || !FR::SetLeft(rain, kClumps) || !FR::Finish(rain)) return false;
    g_rain.Set(rain);
    return true;
}

void HostTick(coop::net::Session& s) {
    if (::GetTickCount64() - g_stepMs > kBoundMs)
        return Invalid("a wait ran out at step " + std::to_string(static_cast<int>(g_step)));
    void* const body = coop::players::Registry::Get().Local();
    FVector me{};
    if (!body || !E::TryGetActorLocation(body, me)) return;
    if (g_step > Step::Away && !g_rain.Get()) return Invalid("the host's rain ended before the legs did");
    switch (g_step) {
    case Step::Arm:
        if (!coop::host_world_settle::Settled() || !GuestReady(s, 1)) return;
        if (Mode() == Legs::Share && !GuestReady(s, 2)) return;
        if (!HostToBed(body)) return Invalid("the host could not be put at the base's bed");
        Next(Step::Away);
        return;
    case Step::Away: {
        FVector a{}, b{};
        if (!PuppetAt(1, a) || Apart(a, me) < kReachCm) return;
        if (Mode() == Legs::Share) {
            if (!PuppetAt(2, b) || Apart(b, me) < kReachCm) return;
            if (Apart(a, b) >= kReachCm) return Invalid("the guests stand beyond one rain's reach of each other");
        }
        if (!BeginHostRain()) return Invalid("no rain could be begun");
        UE_LOGI("%shost: a rain begun, slot 1 %.0f m off", kHead, Apart(a, me) / 100.f);
        void* const guest = SaveMarks("at the rain's begin");
        if (!guest) return;
        if (Mode() == Legs::Run) return Watch(guest, 1);
        g_guest.Set(guest);
        DC::Say(W("leave 1"));
        Next(Step::Left);
        return;
    }
    case Step::Left: {
        if (!(g_gone & (1u << 1))) return;
        if (!g_due) { g_due = true; return; }
        void* const guest = SaveMarks("a tick after slot 1 left");
        if (!guest) return;
        if (guest == g_guest.Raw()) return Fail("slot 1's rain did not end, and none was begun for slot 2");
        return Watch(guest, 2);
    }
    case Step::Fall: {
        void* const rain = g_guest.Get();
        if (!rain) return Fail("the rain begun for slot " + std::to_string(g_slot) + " ended before its clumps fell");
        if (FR::Left(rain) > g_from - kFallen) return;
        DC::Say(W("ask " + std::to_string(++g_asked) + " " + std::to_string(g_slot)));
        Next(Step::Answer);
        return;
    }
    case Step::Answer: {
        std::string rest;
        if (!DC::SeenRestOf(W("answer " + std::to_string(g_asked) + " "), &rest)) return;
        int clumps = -1, intros = -1, rains = -1;
        if (std::sscanf(rest.c_str(), "%d %d %d", &clumps, &intros, &rains) != 3)
            return Invalid("slot " + std::to_string(g_slot) + " answered '" + rest + "'");
        const bool ok = clumps >= kEnough && intros == 1 && rains == 0;
        g_said += "slot " + std::to_string(g_slot) + " clumps " + std::to_string(clumps) + " intros " + std::to_string(intros) +
                  " rains of its own " + std::to_string(rains) + (ok ? "; " : " WRONG; ");
        if (!ok) return HostEnds(RV::Outcome::Fail, g_said);
        if (Mode() == Legs::Share || g_returned) return HostEnds(RV::Outcome::Pass, g_said);
        DC::Say(W("begin own 1"));
        Next(Step::Lived);
        return;
    }
    case Step::Lived: {
        std::string rest;
        if (!DC::SeenRestOf(W("lived "), &rest)) return;
        if (rest == "none") return Invalid("slot 1 could begin no rain of its own");
        if (rest != "0 0") return Fail("slot 1's own rain lived (at its begin's return, a tick later: " + rest + ")");
        g_said += "slot 1's own rain refused; ";
        // The guest's rain must still be falling when the guest goes, however long the rig takes to end it.
        if (void* const rain = g_guest.Get()) FR::SetLeft(rain, kClumps);
        UE_LOGI("%sHOST HOLDS LIFE 1", kHead);
        Next(Step::Gone);
        return;
    }
    case Step::Gone:
        if (!(g_gone & (1u << 1))) return;
        if (!g_due) { g_due = true; return; }
        if (!AloneJudged()) return;
        UE_LOGI("%sHOST ALONE JUDGED", kHead);
        Next(Step::Back);
        return;
    case Step::Back: {
        if (!g_due) {
            g_due = (g_placed & (1u << 1)) && s.IsSlotWorldReady(1);
            return;
        }
        FVector a{};
        if (!PuppetAt(1, a)) return Invalid("the returned guest's puppet is gone");
        if (Apart(a, me) < kReachCm) return Invalid("the returned guest stands within a rain's reach of the host");
        void* const guest = SaveMarks("a tick after the returned guest's first pose");
        if (!guest) return;
        g_returned = true;
        return Watch(guest, 1);
    }
    default:
        return;
    }
}

// CLIENT: question `n`: the clumps within a rain's reach of this player, the intros played here and the rains alive here.
void Answer(int n) {
    const std::string head = W("answer " + std::to_string(n) + " ");
    void* const body = coop::players::Registry::Get().Local();
    FVector me{}, at{};
    if (!body || !E::TryGetActorLocation(body, me)) return DC::Say(head + "no body");
    int within = 0;
    for (void* o : R::FindObjectsByClass(L"prop_garbageClump_C")) {
        if (!o || !R::IsLive(o) || R::NameStartsWith(R::NameOf(o), L"Default__") || !E::TryGetActorLocation(o, at)) continue;
        if (Apart(at, me) < kReachCm) ++within;
    }
    DC::Say(head + std::to_string(within) + " " + std::to_string(coop::flesh_rain_sync::DevPlayed()) + " " +
            std::to_string(FR::Live().size()));
}

// CLIENT: does what the host says, each word once.
void ClientTick(coop::net::Session& s, int me) {
    if (!coop::net_pump::HasAnnouncedWorldReady()) return;
    const std::string mine = std::to_string(me);
    if (!g_readySaid) {
        g_readySaid = true;
        DC::Say(W("ready " + mine));
    }
    std::string rest;
    int n = 0, slot = 0;
    if (DC::SeenRestOf(W("ask "), &rest) && std::sscanf(rest.c_str(), "%d %d", &n, &slot) == 2 && slot == me && n > g_answered) {
        g_answered = n;
        Answer(n);
    }
    if (g_own == Own::Begun) {
        g_own = Own::Said;
        DC::Say(W("lived ") + (g_ownAtReturn ? "1 " : "0 ") + (LiveRain(g_ownRain) ? "1" : "0"));
    } else if (g_own == Own::None && DC::SeenHas(W("begin own " + mine))) {
        // A rain as this client's own day cycle would begin it: the lane must end it.
        g_ownRain = FR::Begin();
        if (!g_ownRain) {
            g_own = Own::Said;
            DC::Say(W("lived none"));
            return;
        }
        FR::Finish(g_ownRain);
        g_ownAtReturn = LiveRain(g_ownRain);
        g_own = Own::Begun;
    }
    if (!g_leftSaid && DC::SeenHas(W("leave " + mine))) {
        g_leftSaid = true;
        coop::net_pump::LeaveToMainMenu(s, "flesh rain drill: the guest leaves");
    }
}

}  // namespace

void Tick(coop::net::Session* s) {
    if (Mode() == Legs::Off || !s || !s->running()) return;
    g_session = s;
    if (s->role() != coop::net::Role::Host) {
        if (s->connected()) ClientTick(*s, coop::players::Registry::Get().LocalPeerId());
        return;
    }
    // A host with no guest left still judges: the run arm's middle legs are about exactly that.
    if (g_step == Step::Done || (g_step == Step::Arm && !s->connected())) return;
    if (!g_stepMs) {   // the first step's bound starts at the first connected tick
        g_stepMs = ::GetTickCount64();
        coop::net_pump::SubscribeSlotDeparted(&OnDeparted);
        coop::puppet_events::AddPlacedListener(&OnPlaced);
    }
    HostTick(*s);
}

void OnDisconnect() {
    if (Mode() == Legs::Off) return;
    // A host whose last guest left keeps its session, and its legs go on.
    if (g_session && g_session->running() && g_session->role() == coop::net::Role::Host) return;
    g_step = Step::Arm;
    g_stepMs = 0;
    g_rain.Reset();
    g_guest.Reset();
    g_asked = 0;
    g_returned = false;
    g_due = false;
    g_gone = 0;
    g_placed = 0;
    g_said.clear();
    g_readySaid = false;
    g_answered = 0;
    g_own = Own::None;
    g_ownRain = nullptr;
    g_leftSaid = false;
}

}  // namespace coop::dev::flesh_rain_drill
