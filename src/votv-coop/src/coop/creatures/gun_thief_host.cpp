// coop/creatures/gun_thief_host.cpp -- see coop/creatures/gun_thief_host.h.

#include "coop/creatures/gun_thief_host.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/creatures/creature_carry.h"
#include "coop/creatures/creature_shove.h"
#include "coop/creatures/let_go_request.h"
#include "coop/net/net_clock.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"
#include "coop/player/player_damage.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/props/remote_prop.h"

#include "ue_wrap/actors/gun_thief.h"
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
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/world/keyed_objects.h"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace coop::gun_thief_host {
namespace {

namespace sg = ue_wrap::script_gate;
namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace GT = ue_wrap::gun_thief;
namespace HI = coop::hand_item;
namespace LG = coop::let_go_request;
namespace CC = coop::creature_carry;
using ue_wrap::FVector;

constexpr int     kGraphTag = 0x47540000;  // 'GT'
constexpr float   kNearCm = 300.f;         // the fists are not asked for the punch while no puppet is this near
constexpr int32_t kMaxNear = 64;           // the actors one pass of the fists asks about
constexpr float   kReachCm = 300.f;        // a gun farther than this from the thief is away: it walks there first
constexpr float   kMovedCm = 100.f;        // a gun this far from where it was walked after has moved on
constexpr uint64_t kJudgeMs = 500;         // between two judgements of one waiting thief

std::atomic<coop::net::Session*> g_session{nullptr};

// What the next run of a thief's graph at kEntryFailed becomes.
enum class Next : uint8_t {
    Look,   // the game's own: it judges the gun again
    Walk,   // its walk to the gun, this once
    Leave,  // its walk off: it has given the gun up
};

// What is noted of one thief, from the first until its actor is gone.
struct Thief {
    ue_wrap::CachedObjRef actor;
    ue_wrap::CachedObjRef gun;  // the gun it waits beside, while it waits
    bool waiting = false;       // it stands beside a gun that a guest holds
    bool mirror = false;        // that gun is a guest's hand mirror
    bool asked = false;         // the request that they let go is open
    bool pulled = false;        // the pull is over: the gun is on it
    bool guests = false;        // the gun it is after was in a guest's hold when last seen
    bool walked = false;        // it has been sent after the gun, which was at `walkedTo` then
    FVector walkedTo{};
    Next next = Next::Look;
    uint64_t nextMs = 0;        // no judgement of it before this
};
std::vector<Thief> g_thieves;

// The run of a thief's graph that has something to do after its body, told from the runs nested in it by its depth.
struct AfterRun {
    void*   thief = nullptr;
    int     depth = 0;
    int32_t entry = 0;
};
AfterRun g_after;

R::ParamOffset g_entryParam{L"EntryPoint"};

// [dev] gun_thief_red: "carry" records no carried gun, "hand" gives a gun in a guest's hand up without asking, "hush"
// lets the host hear a guest's slap, "end" lets the thief's end destroy a guest's gun. "own" is
// coop/creatures/creature_class's.
const std::string& Red() {
    static const std::string red = coop::config::ResolveEnum(::coop::config_registry::rows::gun_thief_red);
    return red;
}

coop::net::Session* Running() {
    coop::net::Session* const s = g_session.load(std::memory_order_acquire);
    return s && s->running() ? s : nullptr;
}

Thief* Find(void* thief) {
    for (Thief& t : g_thieves)
        if (t.actor.Is(thief)) return &t;
    return nullptr;
}

Thief& Ensure(void* thief) {
    if (Thief* const t = Find(thief)) return *t;
    Thief t;
    t.actor.Set(thief);
    g_thieves.push_back(t);
    return g_thieves.back();
}

float Dist2(const FVector& a, const FVector& b) {
    const float x = a.X - b.X, y = a.Y - b.Y, z = a.Z - b.Z;
    return x * x + y * y + z * z;
}

bool PuppetNear(void* thief) {
    FVector at{};
    if (!E::TryGetRootLocationRaw(thief, at)) return false;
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

// The thing the thief holds, as the carry asks: the gun it is after, until the pull is over; from then whether it is
// still attached to the thief.
CC::Has StillHas(void* thief, void* gun) {
    const Thief* const t = Find(thief);
    if (!t || !t->pulled) return CC::Has::Yes;
    void* parent = nullptr;
    if (!R::IsLive(gun) || !E::GetAttachParentActor(gun, parent)) return CC::Has::Unread;
    return parent == thief ? CC::Has::Yes : CC::Has::No;
}

// a. The walk reached the gun and pulls it to its hand: the gun moves on the guests from here.
void Took(void* thief) {
    void* gun = nullptr;
    if (Red() == "carry" || !GT::ReadGun(thief, gun) || !gun || !R::IsLive(gun) ||
        !ue_wrap::prop::IsDescendantOfProp(gun))
        return;
    Ensure(thief).pulled = false;
    CC::Took(thief, gun, &StillHas);
}

// Whether the gun the thief is after is in a guest's hold, as it is read twice a second with the fists: a gun that is
// gone by the walk's end no longer says whose it was.
void NoteHolder(void* thief) {
    void* gun = nullptr;
    if (!GT::ReadGun(thief, gun) || !gun || !R::IsLive(gun)) return;
    const bool guests = HI::SlotOfHandActor(gun) >= 0 || coop::remote_prop::IsActorUnderAnyDrive(gun);
    if (guests || Find(thief)) Ensure(thief).guests = guests;
}

// The gun was a guest's, and there is none to look up now: stowed, or gone with its holder. Its graph would walk to the
// host and slap them for what a guest did, so it walks off.
bool StowedByGuest(void* thief) {
    const Thief* const t = Find(thief);
    void* gun = nullptr;
    return t && t->guests && !(GT::ReadGun(thief, gun) && gun && R::IsLive(gun)) &&
           !ue_wrap::keyed_objects::Resolve(GT::kGunKey);
}

// b. A gun a guest holds is not pulled out of their grip: the thief stands beside them. The entry the walk's success
// runs.
int32_t Arrival(void* thief) {
    void* gun = nullptr;
    if (!GT::ReadGun(thief, gun) || !gun || !R::IsLive(gun))
        return StowedByGuest(thief) ? GT::kEntryWander : GT::kEntryArrived;
    const bool mirror = HI::SlotOfHandActor(gun) >= 0;
    if (!mirror && !coop::remote_prop::IsActorUnderAnyDrive(gun)) return GT::kEntryArrived;
    Thief& t = Ensure(thief);
    t.gun.Set(gun);
    t.waiting = true;
    t.mirror = mirror;
    t.asked = false;
    t.guests = true;
    UE_LOGI("gun_thief_host: the ariral reached a gun a guest holds (%s) and waits", mirror ? "in the hand" : "by E");
    return GT::kEntryStay;
}

// d. Whether the thief's end must leave the gun alone: a guest's hand mirror, or a gun in a guest's grip that it never
// had in its own hand.
bool SparesGun(void* thief) {
    void* gun = nullptr;
    if (Red() == "end" || !GT::ReadGun(thief, gun) || !gun || !R::IsLive(gun)) return false;
    if (HI::SlotOfHandActor(gun) >= 0) return true;
    if (!coop::remote_prop::IsActorUnderAnyDrive(gun)) return false;
    const Thief* const t = Find(thief);
    return !t || !t->pulled;
}

// e. The fists' one punch, with its slap, falls on the first player standing in their reach. The graph reads no
// lie-down of a puppet, so a pass that would meet a guest lying down or not in the world is skipped; the slap of a
// punch on a guest is theirs, hushed here before the graph plays it. The entry the pass runs.
int32_t Fists(void* thief) {
    bool slapped = true;
    if (!GT::ReadSlapped(thief, slapped) || slapped || !PuppetNear(thief)) return GT::kEntryFists;
    void* near[kMaxNear];
    const int32_t n = GT::WithinFists(thief, near, kMaxNear);
    auto& players = coop::players::Registry::Get();
    bool met = false, guestFirst = false;
    for (int32_t i = 0; i < n; ++i) {
        void* const actor = near[i];
        if (players.IsPuppet(actor)) {
            const LG::State state = LG::StateOf(players.PeerIdOfActor(actor));
            if (state == LG::State::NotReady || state == LG::State::Lying) return GT::kEntryStay;
            if (!met) met = guestFirst = true;
        } else if (!met && players.IsLocal(actor)) {
            bool down = false, dead = false;
            met = !E::ReadMainPlayerRagdollState(actor, down, dead) || !down;
        }
    }
    if (guestFirst && Red() != "hush") coop::player_damage::HushNextSound(thief);
    return GT::kEntryFists;
}

// f. What its fists may have shoved is streamed until it rests.
void NoteShoved(void* thief) {
    void* near[kMaxNear];
    coop::creature_shove::Note(near, GT::WithinFists(thief, near, kMaxNear));
}

// Before the graph's body reads its EntryPoint, the entry it runs is decided. The frame is the actor's persistent one,
// which a run nested in the questions asked here overwrites, so the decided entry is written last.
sg::Verdict OnGraphPre(const sg::Call& call) {
    const int32_t off = g_entryParam.Of(call.function);
    if (off < 0 || !call.locals) return sg::Verdict::Run;
    int32_t entry = 0;
    std::memcpy(&entry, call.locals + off, sizeof(entry));
    if (entry != GT::kEntryArrived && entry != GT::kEntryPulled && entry != GT::kEntryFailed &&
        entry != GT::kEntryUnseen && entry != GT::kEntryAway && entry != GT::kEntryFists)
        return sg::Verdict::Run;
    coop::net::Session* const s = Running();
    if (!s || s->role() != coop::net::Role::Host) return sg::Verdict::Run;
    void* const thief = call.object;
    int32_t decided = entry;
    if (entry == GT::kEntryArrived) {
        decided = Arrival(thief);
        if (decided == GT::kEntryArrived) g_after = AfterRun{thief, call.depth, decided};
    } else if (entry == GT::kEntryPulled) {
        Ensure(thief).pulled = true;
    } else if (entry == GT::kEntryFailed) {
        // c. The walk told as failed goes where the judgement sent it.
        Thief* const t = Find(thief);
        if (t && t->next == Next::Leave) {
            decided = GT::kEntryWander;
        } else if (t && t->next == Next::Walk) {
            t->next = Next::Look;
            decided = GT::kEntryWalk;
        } else if (StowedByGuest(thief)) {
            decided = GT::kEntryWander;
        }
    } else if (entry == GT::kEntryUnseen) {
        if (SparesGun(thief)) decided = GT::kEntryUnseenSelf;
    } else if (entry == GT::kEntryAway) {
        if (SparesGun(thief)) decided = GT::kEntryAwaySelf;
    } else {
        NoteHolder(thief);
        decided = Fists(thief);
        if (decided == GT::kEntryFists && s->connected()) g_after = AfterRun{thief, call.depth, decided};
    }
    std::memcpy(call.locals + off, &decided, sizeof(decided));
    return sg::Verdict::Run;
}

void OnGraphPost(const sg::Call& call) {
    if (g_after.thief != call.object || g_after.depth != call.depth) return;
    const int32_t ran = g_after.entry;
    g_after = AfterRun{};
    if (ran == GT::kEntryArrived)
        Took(call.object);
    else
        NoteShoved(call.object);
}

// c. The thief's walk is told as failed, and the pre at kEntryFailed sends that run where `next` says.
void GoOn(void* thief, Next next) {
    Thief& t = Ensure(thief);
    t.waiting = false;
    t.asked = false;
    t.next = next;
    GT::GaveUp(thief);
}

// The thief gives the gun up and walks off.
void Leave(void* thief) {
    UE_LOGI("gun_thief_host: the ariral gives the gun up and walks off");
    GoOn(thief, Next::Leave);
}

// Whether the gun is out of the thief's reach; not where either place does not read.
bool Away(void* thief, void* gun) {
    FVector at{}, there{};
    return E::TryGetActorLocation(thief, at) && E::TryGetActorLocation(gun, there) &&
           Dist2(at, there) > kReachCm * kReachCm;
}

// It is sent after the gun, once for each place the gun is at: its walk may end short of one it cannot reach.
void WalkAfter(void* thief, void* gun) {
    Thief& t = Ensure(thief);
    t.walked = E::TryGetActorLocation(gun, t.walkedTo);
    GoOn(thief, Next::Walk);
}

// Whether that walk was made already and the gun is still where it was then.
bool WalkedThere(const Thief& t, void* gun) {
    FVector at{};
    return t.walked && E::TryGetActorLocation(gun, at) && Dist2(at, t.walkedTo) <= kMovedCm * kMovedCm;
}

// The gun is free: one within reach the game's own pull takes; to one farther it walks first, and the pull that follows
// is the game's own.
void Fetch(void* thief, void* gun) {
    if (Away(thief, gun)) {
        WalkAfter(thief, gun);
        return;
    }
    Ensure(thief).waiting = false;
    GT::Arrived(thief);
}

// The request that a guest let go ended.
void OnAskEnd(void* thief, uint8_t, LG::End end, void* prop) {
    Thief* const t = thief ? Find(thief) : nullptr;
    if (!t) return;
    t->asked = false;
    if (end == LG::End::Lay) return;  // no refusal: it waits on, and asks again once they stand
    if (end == LG::End::Fell) {
        if (!GT::IsGun(prop)) {  // it waits on, and judges by what the guest holds now
            UE_LOGI("gun_thief_host: %s, not the gun; the ariral waits on",
                    prop ? "the guest dropped something else" : "what the guest dropped is gone already");
            return;
        }
        if (GT::WriteGun(thief, prop)) {
            UE_LOGI("gun_thief_host: the guest let go of the gun; the ariral goes for it");
            Fetch(thief, prop);
            return;
        }
    }
    Leave(thief);
}

// c. One waiting thief, judged again: the gun it waits beside is gone, let go of, carried off, or still in a guest's
// hand. `t` is not read past the calls into the game, which may add a state.
void Judge(void* thief, Thief& t) {
    void* const gun = t.gun.Get();
    const int slot = t.mirror ? HI::SlotOfHandActor(gun) : -1;
    if (!gun || (t.mirror && slot < 0)) {
        if (StowedByGuest(thief))
            Leave(thief);
        else
            GoOn(thief, Next::Look);
        return;
    }
    if (!t.mirror && !coop::remote_prop::IsActorUnderAnyDrive(gun)) {  // let go of
        Fetch(thief, gun);
        return;
    }
    // Carried off: it walks after the holder, and its arrival judges anew. One it could not reach there it waits for,
    // and asks for from where it stands.
    if (Away(thief, gun) && !WalkedThere(t, gun)) {
        WalkAfter(thief, gun);
        return;
    }
    if (!t.mirror) return;
    const auto guest = static_cast<uint8_t>(slot);
    const LG::State state = LG::StateOf(guest);
    if (Red() == "hand" || state == LG::State::Passed)
        Leave(thief);
    else if (state == LG::State::Free)
        t.asked = LG::Ask(guest, thief, &OnAskEnd);
}

}  // namespace

void Install(coop::net::Session* session) {
    UE_ASSERT_GAME_THREAD("gun_thief_host::Install");
    g_session.store(session, std::memory_order_release);
    static bool s_registered = false;
    if (s_registered) return;
    s_registered = true;
    // A refusal is final for this game build: one attempt, said once.
    if (!sg::WatchName(GT::GraphRow(), kGraphTag, &OnGraphPre, &OnGraphPost))
        UE_LOGW("gun_thief_host: the watch on the gun-stealing ariral's graph was refused -- it takes a guest's gun as "
                "its own game would");
}

void Tick() {
    UE_ASSERT_GAME_THREAD("gun_thief_host::Tick");
    if (g_thieves.empty()) return;
    coop::net::Session* const s = Running();
    if (!s || s->role() != coop::net::Role::Host) return;
    // A poll: what ends a wait is told by three lanes' states (the drive's end, the hand mirror's end, the guest
    // lying), and a thief waits rarely. Twice a second also bounds a walk that ends at once and a request not sent.
    const uint64_t now = coop::net::NowMs();
    // From the last down: a call into a thief runs its graph, which may add a state at the end.
    for (size_t i = g_thieves.size(); i-- > 0;) {
        Thief& t = g_thieves[i];
        void* const thief = t.actor.Get();
        if (!thief) {
            g_thieves.erase(g_thieves.begin() + static_cast<std::ptrdiff_t>(i));
        } else if (t.waiting && !t.asked && now >= t.nextMs) {
            t.nextMs = now + kJudgeMs;
            Judge(thief, t);
        }
    }
}

void OnDisconnect(coop::subsystems::DisconnectEdge edge) {
    UE_ASSERT_GAME_THREAD("gun_thief_host::OnDisconnect");
    g_after = AfterRun{};
    if (edge != coop::subsystems::DisconnectEdge::SessionEnd) return;
    // The session is over and the world may stay: a thief that waits goes on as in a game alone.
    for (size_t i = g_thieves.size(); i-- > 0;) {
        void* const thief = g_thieves[i].actor.Get();
        if (thief && g_thieves[i].waiting) GoOn(thief, Next::Look);
    }
    g_thieves.clear();
}

bool GivesUp(void* thief) {
    const Thief* const t = Find(thief);
    return t && t->next == Next::Leave;
}

bool Waits(void* thief) {
    const Thief* const t = Find(thief);
    return t && t->waiting;
}

}  // namespace coop::gun_thief_host
