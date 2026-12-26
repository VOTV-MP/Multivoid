// coop/creatures/follower_host.cpp -- see coop/creatures/follower_host.h.

#include "coop/creatures/follower_host.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/creatures/creature_carry.h"
#include "coop/creatures/creature_shove.h"
#include "coop/creatures/let_go_request.h"
#include "coop/creatures/npc_mirror_brain.h"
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

#include <atomic>
#include <cstdint>
#include <cstring>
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

std::atomic<coop::net::Session*> g_session{nullptr};

uint32_t g_lyingPasses = 0;  // rob passes skipped for a guest who lay down
uint32_t g_ownPasses = 0;    // rob passes of the host's own creatures skipped for a guest

// The shove run now in its body, told from the runs nested in it by its depth.
struct ShoveRun {
    void* creature = nullptr;
    int   depth = 0;
};
ShoveRun g_shoveRun;

R::ParamOffset g_entryParam{L"EntryPoint"};
R::ParamOffset g_pickupInput{L"InputPin"};
R::ParamOffset g_pickupTaken{L"NewParam"};

// [dev] follower_red: "request" sends no request, "claim" streams no carried thing, "own" lets the host's own punch a
// guest.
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

// The host's rob pass: the graph's own question first, and only where its answer is a guest's puppet is the pass
// decided for them. Returns the entry the pass runs. No overlap is made while no puppet stands near.
int32_t HostRobPass(void* creature) {
    void* held = nullptr;
    if (!AF::ReadThrowingProp(creature, held) || (held && R::IsLive(held)) || !PuppetNear(creature)) return AF::kEntryRob;
    void* const player = AF::FirstPlayerWithinReach(creature);
    auto& players = coop::players::Registry::Get();
    if (!player || !players.IsPuppet(player)) return AF::kEntryRob;
    // A creature with no element is the host's own (a slapper the game made for this player alone): the guest sees none
    // of it, so it does not spend its one punch on them.
    if (!IsHostCreature(creature)) {
        if (Red() == "own") return AF::kEntryRob;
        ++g_ownPasses;
        return AF::kEntryRobWait;
    }
    const uint8_t slot = players.PeerIdOfActor(player);
    // A guest not in the world or lying down is left alone, as the graph passes a player lying down by. So is one whose
    // join still streams: what they dropped now would lie on their machine alone.
    const LG::State state = LG::StateOf(slot);
    if (state == LG::State::NotReady) return AF::kEntryRobWait;
    if (state == LG::State::Lying) {
        ++g_lyingPasses;
        return AF::kEntryRobWait;
    }
    // Something between them: the graph ends there by itself, or opens the locker.
    if (!AF::SeesPlayer(creature, player)) return AF::kEntryRob;
    if (state == LG::State::Open) return AF::kEntryRobWait;  // nobody is punched while their thing is on its way
    if (Red() != "request" && state != LG::State::Passed && HI::HoldsItem(slot)) {
        LG::Ask(slot, creature, &OnAskEnd);  // asked or not, this pass waits
        return AF::kEntryRobWait;
    }
    // The punch runs on the puppet and is delivered to its owner, with the slap the graph plays ahead of it.
    bool slapped = false;
    if (AF::ReadSlapped(creature, slapped) && !slapped) coop::player_damage::HushNextSound(creature);
    return AF::kEntryRob;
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
        decided = HostRobPass(call.object);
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
        void* near[kMaxNear];
        const int32_t n = AF::ThingsWithinShove(call.object, near, kMaxNear);
        coop::creature_shove::Note(near, n);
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

void OnDisconnect() {
    UE_ASSERT_GAME_THREAD("follower_host::OnDisconnect");
    g_shoveRun = ShoveRun{};
}

uint32_t LyingPasses() { return g_lyingPasses; }
uint32_t OwnPasses() { return g_ownPasses; }

}  // namespace coop::follower_host
