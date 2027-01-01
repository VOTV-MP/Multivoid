// coop/creatures/follower_host.cpp -- see coop/creatures/follower_host.h.

#include "coop/creatures/follower_host.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/creatures/creature_carry.h"
#include "coop/creatures/creature_shove.h"
#include "coop/creatures/let_go_request.h"
#include "coop/creatures/npc_mirror_brain.h"
#include "coop/creatures/slapper_target.h"
#include "coop/dev/slapper_red.h"  // [dev] the births drill's red arm `anyone`
#include "coop/element/element.h"
#include "coop/element/registry.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"
#include "coop/player/player_damage.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"

#include "ue_wrap/actors/arir_follower.h"
#include "ue_wrap/core/hot_path_guard.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine_attach.h"
#include "ue_wrap/engine/engine_mainplayer.h"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <optional>
#include <string>

namespace coop::follower_host {
namespace {

namespace sg = ue_wrap::script_gate;
namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace AF = ue_wrap::arir_follower;
namespace HI = coop::hand_item;
namespace LG = coop::let_go_request;
namespace CC = coop::creature_carry;
namespace EL = coop::element;
using ue_wrap::FVector;

constexpr int      kGraphTag = 0x46480000;  // 'FH'
constexpr int      kPickupTag = 0x46480001;
constexpr float    kNearCm = 300.f;         // no pass is asked about while no puppet is this near
constexpr int32_t  kMaxNear = 64;           // the actors one shove asks about
constexpr int32_t  kMaxCreatures = 8;       // the creatures the rare line tells of
constexpr uint64_t kSayEveryMs = 30000;

std::atomic<coop::net::Session*> g_session{nullptr};

uint32_t g_lyingPasses = 0;  // players met lying down by a rob pass, and left alone
uint32_t g_ownPasses = 0;    // rob passes of the host's own creatures skipped for a guest

// The shove run now in its body, told from the runs nested in it by its depth.
struct ShoveRun {
    void* creature = nullptr;
    int   depth = 0;
};
ShoveRun g_shoveRun;
ShoveRun g_meeting;          // the run that meets another player than the graph's first
uint32_t g_otherMet = 0;     // such meetings, this process

R::ParamOffset g_entryParam{L"EntryPoint"};
R::ParamOffset g_pickupInput{L"InputPin"};
R::ParamOffset g_pickupTaken{L"NewParam"};

// [dev] follower_red: "request" sends no request, "claim" streams no carried thing, "own" lets the host's own punch a
// guest, "first" looks at the graph's first player alone.
const std::string& Red() {
    static const std::string red = coop::config::ResolveEnum(::coop::config_registry::rows::follower_red);
    return red;
}

coop::net::Session* Running() {
    coop::net::Session* const s = g_session.load(std::memory_order_acquire);
    return s && s->running() ? s : nullptr;
}

float Dist2(const FVector& a, const FVector& b) {
    const float x = a.X - b.X, y = a.Y - b.Y, z = a.Z - b.Z;
    return x * x + y * y + z * z;
}

// A creature of the host's own that the guests see: it has an Npc element that mirrors nothing.
bool IsHostCreature(void* actor) {
    const EL::Registry& registry = EL::Registry::Get();
    const EL::Element* const el = registry.Get(registry.EidForActor(actor));
    return el && el->GetType() == EL::ElementType::Npc && !el->IsMirror();
}

bool PuppetNear(void* creature) {
    FVector at{};
    if (!E::TryGetRootLocationRaw(creature, at)) return false;
    auto& players = coop::players::Registry::Get();
    for (uint8_t slot = 1; slot < coop::players::kMaxPeers; ++slot) {
        coop::RemotePlayer* const guest = players.Puppet(slot);
        void* const body = guest ? guest->GetActor() : nullptr;
        FVector there{};
        if (body && R::IsLive(body) && E::TryGetRootLocationRaw(body, there) && Dist2(at, there) <= kNearCm * kNearCm)
            return true;
    }
    return false;
}

// The graph's own two lines for the thing a guest let go of. Nothing is called for a creature that carries one already,
// as when its eyes' loop took this one first; a thing it cannot carry (heavy, still) lies there, as in the game.
void Take(void* creature, void* prop, uint8_t slot) {
    void* held = nullptr;
    bool taken = false;
    if (prop && AF::ReadThrowingProp(creature, held) && !(held && R::IsLive(held))) {
        if (AF::Pickup(creature, prop, taken) && taken) AF::PickupAnim(creature);
    }
    UE_LOGI("follower_host: the player in slot %u let go; the ariral %s", static_cast<unsigned>(slot),
            taken ? "took it" : "did not take it");
}

// The request made for a guest's thing ended. Only a drop is acted on.
void OnAskEnd(void* creature, uint8_t slot, LG::End end, void* prop) {
    if (end == LG::End::Fell) Take(creature, prop, slot);
}

// What one player within the creature's reach is to it now.
enum class Fit : uint8_t {
    Punch,      // on their feet, seen, their hand empty or the hold not to be asked about again
    Rob,        // the same, and they hold a thing
    Wait,       // their thing is on its way
    Lies, Loads, Behind, NotTheirs,   // nothing for this creature
};
constexpr const char* kFitName[] = {"may be punched", "holds a thing", "is letting a thing go", "lies down", "is loading",
                                    "stands behind something", "is no player of this creature"};

Fit FitOf(void* creature, void* player, bool hostCreature) {
    auto& players = coop::players::Registry::Get();
    if (!players.IsPuppet(player)) {
        bool lies = false, dead = false;
        if (ue_wrap::engine::ReadMainPlayerRagdollState(player, lies, dead) && (lies || dead)) return Fit::Lies;
        if (!AF::SeesPlayer(creature, player)) return Fit::Behind;
        return HI::LocalHandActor() ? Fit::Rob : Fit::Punch;
    }
    // A creature with no element is the host's own (the slapper the treehouse or a wake made for the host alone): the
    // guest sees none of it, so it does not spend its one punch on them.
    if (!hostCreature && Red() != "own") return Fit::NotTheirs;
    // A guest not in the world or lying down is left alone, as the graph passes a player lying down by. So is one whose
    // join still streams: what they dropped now would lie on their machine alone.
    const uint8_t slot = players.PeerIdOfActor(player);
    const LG::State state = LG::StateOf(slot);
    if (state == LG::State::NotReady) return Fit::Loads;
    if (state == LG::State::Lying) return Fit::Lies;
    if (!AF::SeesPlayer(creature, player)) return Fit::Behind;
    if (state == LG::State::Open) return Fit::Wait;  // nobody is punched while their thing is on its way
    return Red() != "request" && state != LG::State::Passed && HI::HoldsItem(slot) ? Fit::Rob : Fit::Punch;
}

// What each creature's last rob pass came to, for the rare line (Tick).
struct Pass {
    void* creature = nullptr;
    const char* why = "";
};
Pass g_lastPass[kMaxCreatures];

void NotePass(void* creature, const char* why) {
    Pass* row = &g_lastPass[0];
    for (Pass& p : g_lastPass) {
        if (p.creature == creature) { row = &p; break; }
        if (!p.creature) row = &p;
    }
    *row = Pass{creature, why};
}

struct Decision {
    int32_t entry = AF::kEntryRob;
    void* meets = nullptr;   // the player kEntryRobMeet is run with
};

// The rob pass of a slapper that hunts one player (coop/creatures/slapper_target): it meets that player or nobody, so
// the graph is never run from its start, which meets whoever is first.
Decision HuntPass(void* creature, uint8_t slot) {
    void* held = nullptr;
    if (!AF::ReadThrowingProp(creature, held) || (held && R::IsLive(held)))
        return NotePass(creature, "it carries a thing"), Decision{AF::kEntryRobWait};
    bool slapped = false;
    AF::ReadSlapped(creature, slapped);
    if (slapped) return NotePass(creature, "it is leaving"), Decision{AF::kEntryRobWait};
    auto& players = coop::players::Registry::Get();
    const bool ofHost = slot == coop::players::kPeerIdHost;
    coop::RemotePlayer* const guest = ofHost ? nullptr : players.Puppet(slot);
    void* const hunted = ofHost ? players.Local() : guest ? guest->GetActor() : nullptr;
    void* about[coop::players::kMaxPeers];
    const int32_t n = AF::PlayersWithinReach(creature, about, coop::players::kMaxPeers);
    if (!hunted || std::find(about, about + n, hunted) == about + n)
        return NotePass(creature, "its player is not within its reach"), Decision{AF::kEntryRobWait};
    const Fit fit = FitOf(creature, hunted, /*hostCreature=*/true);
    if (fit == Fit::Lies) ++g_lyingPasses;
    if (fit == Fit::Rob && !ofHost) {
        LG::Ask(slot, creature, &OnAskEnd);  // asked or not, this pass waits
        return NotePass(creature, "it takes a thing"), Decision{AF::kEntryRobWait};
    }
    if (fit != Fit::Punch && fit != Fit::Rob && fit != Fit::Behind)
        return NotePass(creature, kFitName[static_cast<int>(fit)]), Decision{AF::kEntryRobWait};
    NotePass(creature, fit == Fit::Rob ? "it takes a thing" : fit == Fit::Punch ? "it meets a player"
                                                                             : kFitName[static_cast<int>(fit)]);
    if (fit == Fit::Punch && !ofHost) coop::player_damage::HushNextSound(creature);
    return Decision{AF::kEntryRobMeet, hunted};
}

// The host's rob pass. A slapper that hunts one player has a pass of its own while a client is connected. The graph
// meets the first player its overlap answers and nobody else, so with several about it a player who lies down kept it
// from the rest for as long as they lay there. Here the first who suits it is met: one it can punch, else one whose
// thing it can take; when that is not the graph's first, the graph is run from its meeting on with them. No overlap is
// made while no puppet stands near.
Decision HostRobPass(void* creature, bool connected) {
    if (connected && !coop::dev::slapper_red::AnyoneMet())
        if (const std::optional<uint8_t> slot = coop::slapper_target::Hunted(creature)) return HuntPass(creature, *slot);
    void* held = nullptr;
    if (!AF::ReadThrowingProp(creature, held)) return {};
    if (held && R::IsLive(held)) return NotePass(creature, "it carries a thing"), Decision{};
    if (!PuppetNear(creature)) return NotePass(creature, "no guest is near"), Decision{};
    void* about[coop::players::kMaxPeers];
    const int32_t n = AF::PlayersWithinReach(creature, about, coop::players::kMaxPeers);
    if (n == 0) return NotePass(creature, "nobody is within its reach"), Decision{};
    auto& players = coop::players::Registry::Get();
    const bool hostCreature = IsHostCreature(creature);
    static const bool redFirst = Red() == "first";
    bool slapped = false;
    AF::ReadSlapped(creature, slapped);
    int32_t punch = -1, rob = -1;
    bool waits = false;
    Fit first = Fit::Punch;
    for (int32_t i = 0; i < n && !(redFirst && i > 0); ++i) {
        const Fit fit = FitOf(creature, about[i], hostCreature);
        if (i == 0) first = fit;
        if (fit == Fit::NotTheirs) ++g_ownPasses;
        if (fit == Fit::Lies) ++g_lyingPasses;
        waits = waits || fit == Fit::Wait;
        if (fit == Fit::Punch && punch < 0) punch = i;
        if (fit == Fit::Rob && rob < 0) rob = i;
    }
    // One thing at a time: while one player's is on its way no other's is asked for, but another may be punched.
    if (waits && (punch < 0 || slapped))
        return NotePass(creature, kFitName[static_cast<int>(Fit::Wait)]), Decision{AF::kEntryRobWait};
    if (waits) rob = -1;
    // Its one punch is spent: it still takes what it can.
    const int32_t met = punch >= 0 && !(slapped && rob >= 0) ? punch : rob;
    if (met < 0) {
        // Nobody suits it. Something between it and the first: the graph ends there by itself, or opens the locker.
        NotePass(creature, kFitName[static_cast<int>(first)]);
        return Decision{first == Fit::Behind || !players.IsPuppet(about[0]) ? AF::kEntryRob : AF::kEntryRobWait};
    }
    NotePass(creature, met == rob ? "it takes a thing" : "it meets a player");
    if (players.IsPuppet(about[met])) {
        const uint8_t slot = players.PeerIdOfActor(about[met]);
        if (met == rob) {
            LG::Ask(slot, creature, &OnAskEnd);  // asked or not, this pass waits
            return Decision{AF::kEntryRobWait};
        }
        // The punch runs on the puppet and is delivered to its owner, with the slap the graph plays ahead of it.
        if (!slapped) coop::player_damage::HushNextSound(creature);
    }
    return met == 0 ? Decision{} : Decision{AF::kEntryRobMeet, about[met]};
}

// A guest's body of the class that no element has claimed yet (a save's twin that waits for its adoption) takes
// nothing, punches nobody, eats nothing and moves nothing: its three loops go to their waits.
int32_t GuestPass(void* creature, int32_t entry) {
    if (!AF::IsFollowerOrPigBeater(creature) || coop::npc_mirror_brain::IsMarkedMirror(creature)) return entry;
    if (entry == AF::kEntryRob) return AF::kEntryRobWait;
    return entry == AF::kEntryEyes ? AF::kEntryEyesWait : AF::kEntryShoveWait;
}

// Before the graph's body reads its EntryPoint, the entry it runs is decided. The frame is the actor's persistent one,
// which a run nested in the questions asked here overwrites, so the decided entry is written last.
sg::Verdict OnGraphPre(const sg::Call& call) {
    const int32_t off = g_entryParam.Of(call.function);
    if (off < 0 || !call.locals) return sg::Verdict::Run;
    int32_t entry = 0;
    std::memcpy(&entry, call.locals + off, sizeof(entry));
    if (entry != AF::kEntryRob && entry != AF::kEntryEyes && entry != AF::kEntryShove) return sg::Verdict::Run;
    coop::net::Session* const s = Running();
    if (!s) return sg::Verdict::Run;
    int32_t decided = entry;
    if (s->role() == coop::net::Role::Client) {
        decided = GuestPass(call.object, entry);
    } else if (entry == AF::kEntryRob) {
        const Decision d = HostRobPass(call.object, s->connected());
        decided = d.entry;
        if (d.meets && AF::MeetPlayer(call.function, call.locals, d.meets)) g_meeting = ShoveRun{call.object, call.depth};
        else if (d.meets) decided = AF::kEntryRobWait;
    } else if (entry == AF::kEntryShove && s->connected() && IsHostCreature(call.object)) {
        g_shoveRun = ShoveRun{call.object, call.depth};
    }
    std::memcpy(call.locals + off, &decided, sizeof(decided));
    return sg::Verdict::Run;
}

// The thing the creature carries, as the carry asks: its `throwingProp`.
CC::Has StillHas(void* creature, void* prop) {
    void* held = nullptr;
    if (!AF::ReadThrowingProp(creature, held)) return CC::Has::Unread;
    return held == prop ? CC::Has::Yes : CC::Has::No;
}

void OnGraphPost(const sg::Call& call) {
    if (g_shoveRun.creature == call.object && g_shoveRun.depth == call.depth) {
        g_shoveRun = ShoveRun{};
        void* about[kMaxNear];
        const int32_t n = AF::ThingsWithinShove(call.object, about, kMaxNear);
        coop::creature_shove::Note(about, n);
    }
    if (g_meeting.creature == call.object && g_meeting.depth == call.depth) {
        // The meeting's entry lies behind the graph's order for its own wait, so the loop is given its wait here.
        g_meeting = ShoveRun{};
        ++g_otherMet;
        if (R::IsLive(call.object) && !AF::RunGraph(call.object, AF::kEntryRobWait))
            UE_LOGW("follower_host: an ariral's look for players could not be set going again");
    }
    CC::Recheck(call.object);
}

// The graph took a thing: the host's creature carries it now.
void OnPickupPost(const sg::Call& call) {
    coop::net::Session* const s = Running();
    if (!s || s->role() != coop::net::Role::Host || !call.locals || !IsHostCreature(call.object)) return;
    const int32_t in = g_pickupInput.Of(call.function);
    const int32_t out = g_pickupTaken.Of(call.function);
    if (in < 0 || out < 0) return;
    const uint8_t* const taken = sg::OutParamPtr(call, out);
    if (!taken || !*taken) return;
    void* prop = nullptr;
    std::memcpy(&prop, call.locals + in, sizeof(prop));
    if (!prop || Red() == "claim") return;
    CC::Took(call.object, prop, &StillHas);
}

// Whom it walks after, for the rare line: what its `getTarget` answers.
std::string TargetText(void* creature) {
    void* const target = AF::SpecificTarget(creature);
    if (!target) return "; it follows the host's player";
    auto& players = coop::players::Registry::Get();
    if (players.IsPuppet(target)) return "; it follows slot " + std::to_string(players.PeerIdOfActor(target));
    const std::wstring name = R::ToString(R::NameOf(R::ClassOf(target)));
    return "; it follows a " + std::string(name.begin(), name.end());
}

}  // namespace

void Install(coop::net::Session* session) {
    UE_ASSERT_GAME_THREAD("follower_host::Install");
    g_session.store(session, std::memory_order_release);
    static bool s_registered = false;
    if (s_registered) return;
    s_registered = true;
    // A refusal is final for this game build: one attempt, said once.
    if (!sg::WatchName(AF::GraphRow(), kGraphTag, &OnGraphPre, &OnGraphPost))
        UE_LOGW("follower_host: the watch on the following ariral's graph was refused -- it punches a guest as one "
                "whose hand is empty");
    if (!sg::WatchName(AF::PickupRow(), kPickupTag, nullptr, &OnPickupPost))
        UE_LOGW("follower_host: the watch on the following ariral's pickup was refused -- what it carries does not "
                "move on the guests");
}

// Where each such creature stands on this machine, whether anything hides it here, and what the host's waits for: a player
// who does not see one another player sees is then read from the two logs. Its own look is a cloak
// (mat_arirCloak, the class's own materials), which is hard to see on every machine.
void Tick() {
    static uint64_t s_nextMs = 0;
    const uint64_t now = ::GetTickCount64();
    if (now < s_nextMs) return;
    s_nextMs = now + kSayEveryMs;
    coop::net::Session* const s = Running();
    if (!s) return;
    void* all[kMaxCreatures];
    const int32_t n = AF::ListAll(all, kMaxCreatures);
    for (Pass& p : g_lastPass) {
        bool stands = false;
        for (int32_t i = 0; i < n; ++i) stands = stands || all[i] == p.creature;
        if (!stands) p = Pass{};
    }
    const bool host = s->role() == coop::net::Role::Host;
    void* const me = coop::players::Registry::Get().Local();
    for (int32_t i = 0; i < n; ++i) {
        FVector at{}, mine{};
        E::TryGetRootLocationRaw(all[i], at);
        const float cm = me && E::TryGetRootLocationRaw(me, mine) ? std::sqrt(Dist2(at, mine)) : -1.f;
        const char* why = "";
        for (const Pass& p : g_lastPass)
            if (p.creature == all[i]) why = p.why;
        const std::string target = host ? TargetText(all[i]) : std::string();
        UE_LOGI("follower_host: '%ls' eid=%u stands at (%.0f, %.0f, %.0f), %.0f cm from this player, %s, wears '%ls'%s%s%s",
                R::ToString(R::NameOf(R::ClassOf(all[i]))).c_str(),
                static_cast<unsigned>(EL::Registry::Get().EidForActor(all[i])), at.X, at.Y, at.Z, cm,
                AF::IsHidden(all[i]) ? "HIDDEN" : "shown", AF::WornMaterial(all[i]).c_str(), target.c_str(),
                host ? "; its last look for a player: " : "", host ? why : "");
    }
}

void OnDisconnect() {
    UE_ASSERT_GAME_THREAD("follower_host::OnDisconnect");
    g_shoveRun = ShoveRun{};
    g_meeting = ShoveRun{};
    for (Pass& p : g_lastPass) p = Pass{};
}

uint32_t LyingPasses() { return g_lyingPasses; }
uint32_t OwnPasses() { return g_ownPasses; }
uint32_t OtherMeetings() { return g_otherMet; }

}  // namespace coop::follower_host
