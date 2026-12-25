// coop/creatures/follower_host.cpp -- see coop/creatures/follower_host.h.

#include "coop/creatures/follower_host.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/creatures/npc_mirror_brain.h"
#include "coop/element/death_seam.h"
#include "coop/element/element.h"
#include "coop/element/registry.h"
#include "coop/net/net_clock.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"
#include "coop/player/player_damage.h"
#include "coop/player/player_hit.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/props/prop_drive_host.h"
#include "coop/props/prop_drop_intent.h"
#include "coop/props/prop_element_tracker.h"
#include "coop/props/prop_snapshot.h"

#include "ue_wrap/actors/arir_follower.h"
#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/hot_path_guard.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_attach.h"

#include <atomic>
#include <cstdint>
#include <cstring>
#include <cwchar>
#include <string>
#include <vector>

namespace coop::follower_host {
namespace {

namespace sg = ue_wrap::script_gate;
namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace AF = ue_wrap::arir_follower;
namespace HI = coop::hand_item;
namespace PD = coop::prop_drive_host;
namespace EL = coop::element;
using ue_wrap::FVector;

constexpr int      kGraphTag = 0x46480000;  // 'FH'
constexpr int      kPickupTag = 0x46480001;
constexpr float    kNearCm = 300.f;         // no pass is asked about while no puppet is this near
constexpr float    kAnswerCm = 300.f;       // a dropped thing this near the puppet answers the request
constexpr float    kMovedCm = 3.f;          // a shoved prop that moved this far is streamed
constexpr uint64_t kRequestMs = 3000;       // how long a request waits for its thing
constexpr uint64_t kShoveSettleMs = 100;    // by then the shove's force has moved what it can
constexpr int32_t  kMaxNear = 64;           // the actors one shove asks about
constexpr size_t   kMaxShoved = 32;

std::atomic<coop::net::Session*> g_session{nullptr};

// A guest asked to let go, one per slot: the first creature owns it. MTA's server takes the item itself (TakeWeapon,
// reference/mtasa-blue/Server/mods/deathmatch/logic/CStaticFunctionDefinitions.cpp:4978); a guest's hand is their own
// machine's here, so it is asked, and its answer is what the server's check falls on.
struct Request {
    bool                  open = false;
    bool                  answered = false;
    ue_wrap::CachedObjRef creature;
    ue_wrap::CachedObjRef prop;      // the answer
    uint32_t              hold = 0;  // the hold it asked about
    uint64_t              deadlineMs = 0;
    bool                  lay = false;       // the guest was seen lying while it was open
};
Request g_requests[coop::players::kMaxPeers];

// The hold a slot let a request pass in: that hold is not asked about again.
struct Passed {
    bool     set = false;
    uint32_t hold = 0;
};
Passed g_passed[coop::players::kMaxPeers];

uint32_t g_lyingPasses = 0;  // rob passes skipped for a guest who lay down
uint32_t g_ownPasses = 0;    // rob passes of the host's own creatures skipped for a guest

// What an enrolled creature of the host's carries, one a creature.
struct Carried {
    ue_wrap::CachedObjRef creature;
    ue_wrap::CachedObjRef prop;
    bool                  claimed = false;
};
std::vector<Carried> g_carried;

// A prop a shove may have pushed, and where it lay.
struct Shoved {
    ue_wrap::CachedObjRef prop;
    FVector               at{};
    uint64_t              atMs = 0;
};
std::vector<Shoved> g_shoved;

// The shove run now in its body, told from the runs nested in it by its depth.
struct ShoveRun {
    void* creature = nullptr;
    int   depth = 0;
};
ShoveRun g_shoveRun;

R::ParamOffset g_entryParam{L"EntryPoint"};
R::ParamOffset g_pickupInput{L"InputPin"};
R::ParamOffset g_pickupTaken{L"NewParam"};

// [dev] follower_red: "request" sends no request, "claim" streams no carried thing, "own" lets the host's own punch a guest.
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

bool PassedThisHold(uint8_t slot) {
    return g_passed[slot].set && g_passed[slot].hold == HI::HoldIdentityGeneration(slot);
}

// The host's rob pass: the graph's own question first, and only where its answer is a guest's puppet is the pass
// decided for them. Returns the entry the pass runs. No overlap is made while no puppet stands near.
int32_t HostRobPass(coop::net::Session& s, void* creature) {
    void* held = nullptr;
    if (!AF::ReadThrowingProp(creature, held) || (held && R::IsLive(held)) || !PuppetNear(creature)) return AF::kEntryRob;
    void* const player = AF::FirstPlayerWithinReach(creature);
    auto& players = coop::players::Registry::Get();
    if (!player || !players.IsPuppet(player)) return AF::kEntryRob;
    // A creature with no element is the host's own (a slapper the game made for this player alone): the guest sees none of
    // it, so it does not spend its one punch on them.
    if (!IsHostCreature(creature)) {
        if (Red() == "own") return AF::kEntryRob;
        ++g_ownPasses;
        return AF::kEntryRobWait;
    }
    const uint8_t slot = players.PeerIdOfActor(player);
    coop::RemotePlayer* const guest = slot < coop::players::kMaxPeers ? players.Puppet(slot) : nullptr;
    // A guest not in the world or lying down is left alone, as the graph passes a player lying down by. So is one whose
    // join still streams: what they dropped now would lie on their machine alone.
    if (!guest || !s.IsSlotWorldReady(slot) || !coop::prop_snapshot::IsBracketClosed(slot)) return AF::kEntryRobWait;
    if (guest->IsRagdollDisplayed()) {
        ++g_lyingPasses;
        return AF::kEntryRobWait;
    }
    // Something between them: the graph ends there by itself, or opens the locker.
    if (!AF::SeesPlayer(creature, player)) return AF::kEntryRob;
    Request& r = g_requests[slot];
    if (r.open) return AF::kEntryRobWait;  // nobody is punched while their thing is on its way
    if (Red() != "request" && HI::HoldsItem(slot) && !PassedThisHold(slot)) {
        if (!coop::player_hit::DeliverForceDrop(slot)) return AF::kEntryRobWait;
        r = Request{};
        r.open = true;
        r.creature.Set(creature);
        r.hold = HI::HoldIdentityGeneration(slot);
        r.deadlineMs = coop::net::NowMs() + kRequestMs;
        UE_LOGI("follower_host: asked the player in slot %u to let go of what they hold", static_cast<unsigned>(slot));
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
        decided = HostRobPass(*s, call.object);
    } else if (entry == AF::kEntryShove && s->connected() && IsHostCreature(call.object)) {
        g_shoveRun = ShoveRun{call.object, call.depth};
    }
    std::memcpy(call.locals + off, &decided, sizeof(decided));
    return sg::Verdict::Run;
}

// The props the shove that just ran may have pushed, with where they lie before its force has moved them.
void NoteShoved(void* creature) {
    void* near[kMaxNear];
    const int32_t n = AF::ThingsWithinShove(creature, near, kMaxNear);
    const uint64_t now = coop::net::NowMs();
    for (int32_t i = 0; i < n && g_shoved.size() < kMaxShoved; ++i) {
        void* const prop = near[i];
        if (!prop || !ue_wrap::prop::IsDescendantOfProp(prop) || PD::IsDriven(prop) || PD::InAHand(prop))
            continue;
        Shoved w;
        if (!E::TryGetRootLocationRaw(prop, w.at)) continue;
        w.prop.Set(prop);
        w.atMs = now;
        g_shoved.push_back(w);
    }
}

// Drop the carried record at `i`, letting its stream coast to where the thing comes to rest.
void Forget(size_t i) {
    const Carried& c = g_carried[i];
    if (c.claimed) {
        if (void* const prop = c.prop.Get()) PD::Release(prop);
        UE_LOGI("follower_host: the thing an ariral carried is let go");
    }
    g_carried.erase(g_carried.begin() + static_cast<std::ptrdiff_t>(i));
}

// The record goes once the creature's `throwingProp` is the thing no longer: thrown, eaten or let go of.
void ForgetDropped(void* creature) {
    for (size_t i = 0; i < g_carried.size(); ++i) {
        if (!g_carried[i].creature.Is(creature)) continue;
        void* held = nullptr;
        if (AF::ReadThrowingProp(creature, held) && held != g_carried[i].prop.Raw()) Forget(i);
        return;
    }
}

void OnGraphPost(const sg::Call& call) {
    if (g_shoveRun.creature == call.object && g_shoveRun.depth == call.depth) {
        g_shoveRun = ShoveRun{};
        NoteShoved(call.object);
    }
    if (!g_carried.empty()) ForgetDropped(call.object);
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
    if (!prop) return;
    for (size_t i = 0; i < g_carried.size(); ++i) {
        if (!g_carried[i].creature.Is(call.object)) continue;
        Forget(i);
        break;
    }
    Carried c;
    c.creature.Set(call.object);
    c.prop.Set(prop);
    g_carried.push_back(c);
}

// A guest's answer: the thing it held, born at the host from its drop, beside its puppet. Another birth is a plain
// drop. It only notes it; the next tick takes it.
void OnBirth(uint8_t slot, coop::prop_drop_intent::BirthSource source, const std::wstring&, const std::wstring& cls,
             void* actor) {
    if (source != coop::prop_drop_intent::BirthSource::DropIntent || slot >= coop::players::kMaxPeers) return;
    Request& r = g_requests[slot];
    coop::net::Session* const s = Running();
    if (!r.open || r.answered || !s) return;
    // The hold announced ahead of the drop, if its pacing still keeps it waiting.
    HI::ApplyOwedNow(*s, slot);
    std::wstring name = ue_wrap::prop::GetPropNameString(actor);
    if (name == L"None") name.clear();
    if (_wcsicmp(cls.c_str(), HI::HeldClass(slot).c_str()) != 0 ||
        _wcsicmp(name.c_str(), HI::HeldName(slot).c_str()) != 0)
        return;
    coop::RemotePlayer* const guest = coop::players::Registry::Get().Puppet(slot);
    void* const body = guest ? guest->GetActor() : nullptr;
    FVector at{}, there{};
    if (!body || !E::TryGetActorLocation(actor, at) || !E::TryGetActorLocation(body, there) ||
        Dist2(at, there) > kAnswerCm * kAnswerCm)
        return;
    r.prop.Set(actor);
    r.answered = true;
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

bool LiesDown(uint8_t slot) {
    coop::RemotePlayer* const guest = coop::players::Registry::Get().Puppet(slot);
    return guest && guest->IsRagdollDisplayed();
}

void TickRequests(uint64_t now) {
    for (uint8_t slot = 1; slot < coop::players::kMaxPeers; ++slot) {
        Request& r = g_requests[slot];
        if (!r.open) continue;
        void* const creature = r.creature.Get();
        if (creature && r.answered) {
            Take(creature, r.prop.Get(), slot);
        } else if (!creature) {
            UE_LOGI("follower_host: the request to slot %u ends unanswered -- the ariral is gone",
                    static_cast<unsigned>(slot));
        } else if (now < r.deadlineMs) {
            // Knocked down with the ask on its way, they drop nothing, and that is no refusal; or the drop is under way.
            r.lay = r.lay || LiesDown(slot);
            continue;
        } else if (r.lay) {
            UE_LOGI("follower_host: the request to slot %u ends unanswered -- they lay down", static_cast<unsigned>(slot));
        } else {
            g_passed[slot] = Passed{true, r.hold};
            UE_LOGI("follower_host: the request to slot %u ends unanswered -- this hold is not asked about again",
                    static_cast<unsigned>(slot));
        }
        r = Request{};
    }
}

// Each carried thing is claimed once it can be, and again after a player who took it has let it go, while its creature
// still has it as `throwingProp`. A thing destroyed (pocketed, eaten) takes its record with it.
void TickCarried() {
    for (size_t i = g_carried.size(); i-- > 0;) {
        Carried& c = g_carried[i];
        void* const creature = c.creature.Get();
        void* const prop = c.prop.Get();
        if (!creature || !prop) {
            Forget(i);
            continue;
        }
        if (Red() == "claim" || PD::InAHand(prop) || (c.claimed && PD::IsDriven(prop))) continue;
        // A thing the host's own hand has just dropped has no element id until the next pump tick.
        const EL::ElementId eid = coop::prop_element_tracker::GetPropElementIdForActor(prop);
        if (eid == EL::kInvalidId || eid == 0u) continue;
        void* held = nullptr;
        if (!AF::ReadThrowingProp(creature, held) || held != prop) {
            Forget(i);
            continue;
        }
        PD::Claim(prop, "an ariral's hand");
        if (!PD::IsDriven(prop) || c.claimed) continue;
        c.claimed = true;
        UE_LOGI("follower_host: the thing an ariral carries is claimed for the stream");
    }
}

// The shoved props that moved are streamed until they rest, as a body's push is.
void CoastShoved(uint64_t now) {
    std::erase_if(g_shoved, [now](const Shoved& w) {
        if (now - w.atMs < kShoveSettleMs) return false;
        void* const prop = w.prop.Get();
        FVector at{};
        if (prop && E::TryGetRootLocationRaw(prop, at) && Dist2(at, w.at) > kMovedCm * kMovedCm &&
            E::IsActorRootSimulatingPhysics(prop) && !PD::CoastCapReached(prop, "an ariral's shove"))
            PD::Coast(prop, "an ariral's shove", PD::CoastCause::BodyPush);
        return true;
    });
}

// A creature of the host's ended: its request ends and the thing it carried is let go. ReceiveDestroyed lets go of it
// and leaves `throwingProp` set, and no run of the graph follows.
void OnNpcEnd(const EL::death_seam::Death& death) {
    UE_ASSERT_GAME_THREAD("follower_host::OnNpcEnd");
    if (death.mirror) return;
    for (size_t i = g_carried.size(); i-- > 0;)
        if (g_carried[i].creature.Raw() == death.actor && g_carried[i].creature.Idx() == death.actorIndex) Forget(i);
    for (uint8_t slot = 1; slot < coop::players::kMaxPeers; ++slot) {
        Request& r = g_requests[slot];
        if (!r.open || r.creature.Raw() != death.actor || r.creature.Idx() != death.actorIndex) continue;
        UE_LOGI("follower_host: the request to slot %u ends unanswered -- the ariral is gone",
                static_cast<unsigned>(slot));
        r = Request{};
    }
}

}  // namespace

void Install(coop::net::Session* session) {
    UE_ASSERT_GAME_THREAD("follower_host::Install");
    g_session.store(session, std::memory_order_release);
    static bool s_registered = false;
    if (s_registered) return;
    s_registered = true;
    g_shoved.reserve(kMaxShoved);
    // A refusal is final for this game build: one attempt, said once.
    if (!sg::WatchName(AF::GraphRow(), kGraphTag, &OnGraphPre, &OnGraphPost))
        UE_LOGW("follower_host: the watch on the following ariral's graph was refused -- it punches a guest as one "
                "whose hand is empty");
    if (!sg::WatchName(AF::PickupRow(), kPickupTag, nullptr, &OnPickupPost))
        UE_LOGW("follower_host: the watch on the following ariral's pickup was refused -- what it carries does not "
                "move on the guests");
    coop::prop_drop_intent::SubscribeBirthAccepted(&OnBirth);
    EL::death_seam::Subscribe(EL::ElementType::Npc, &OnNpcEnd);
}

void Tick() {
    UE_ASSERT_GAME_THREAD("follower_host::Tick");
    coop::net::Session* const s = Running();
    if (!s || s->role() != coop::net::Role::Host) return;
    const uint64_t now = coop::net::NowMs();
    TickRequests(now);
    if (!g_carried.empty()) TickCarried();
    if (!g_shoved.empty()) CoastShoved(now);
}

void OnPeerLeft(int slot) {
    UE_ASSERT_GAME_THREAD("follower_host::OnPeerLeft");
    if (slot < 0 || slot >= coop::players::kMaxPeers) return;
    g_requests[slot] = Request{};
    g_passed[slot] = Passed{};
}

void OnDisconnect(coop::subsystems::DisconnectEdge edge) {
    UE_ASSERT_GAME_THREAD("follower_host::OnDisconnect");
    for (Request& r : g_requests) r = Request{};
    for (Passed& p : g_passed) p = Passed{};
    g_shoveRun = ShoveRun{};
    g_shoved.clear();
    if (edge == coop::subsystems::DisconnectEdge::SessionEnd) g_carried.clear();
}

uint32_t LyingPasses() { return g_lyingPasses; }
uint32_t OwnPasses() { return g_ownPasses; }

}  // namespace coop::follower_host
