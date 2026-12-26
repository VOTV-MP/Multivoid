// coop/creatures/let_go_request.cpp -- see coop/creatures/let_go_request.h.

#include "coop/creatures/let_go_request.h"

#include "coop/element/death_seam.h"
#include "coop/element/element.h"
#include "coop/net/net_clock.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"
#include "coop/player/player_hit.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/props/prop_drop_intent.h"
#include "coop/props/prop_snapshot.h"

#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/hot_path_guard.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"

#include <atomic>
#include <cwchar>
#include <string>

namespace coop::let_go_request {
namespace {

namespace E  = ue_wrap::engine;
namespace HI = coop::hand_item;
namespace EL = coop::element;
using ue_wrap::FVector;

constexpr float    kAnswerCm = 300.f;   // a dropped thing this near the puppet answers the request
constexpr uint64_t kRequestMs = 3000;   // how long a request waits for its thing

std::atomic<coop::net::Session*> g_session{nullptr};

// A guest asked to let go, one per slot: the first creature owns it.
struct Request {
    bool                  open = false;
    bool                  answered = false;
    ue_wrap::CachedObjRef creature;
    ue_wrap::CachedObjRef prop;      // the answer
    OnEnd                 onEnd = nullptr;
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

coop::net::Session* Running() {
    coop::net::Session* const s = g_session.load(std::memory_order_acquire);
    return s && s->running() ? s : nullptr;
}

float Dist2(const FVector& a, const FVector& b) {
    const float x = a.X - b.X, y = a.Y - b.Y, z = a.Z - b.Z;
    return x * x + y * y + z * z;
}

bool PassedThisHold(uint8_t slot) {
    return g_passed[slot].set && g_passed[slot].hold == HI::HoldIdentityGeneration(slot);
}

bool LiesDown(uint8_t slot) {
    coop::RemotePlayer* const guest = coop::players::Registry::Get().Puppet(slot);
    return guest && guest->IsRagdollDisplayed();
}

// The slot's request ends. It is taken out before its asker hears of it, so a request ends once whatever the game runs
// inside the answer.
void Close(uint8_t slot, void* creature, End end, void* prop) {
    const Request ended = g_requests[slot];
    g_requests[slot] = Request{};
    ended.onEnd(creature, slot, end, prop);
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

// A creature of the host's ended: its request ends.
void OnNpcEnd(const EL::death_seam::Death& death) {
    UE_ASSERT_GAME_THREAD("let_go_request::OnNpcEnd");
    if (death.mirror) return;
    for (uint8_t slot = 1; slot < coop::players::kMaxPeers; ++slot) {
        const Request& r = g_requests[slot];
        if (!r.open || r.creature.Raw() != death.actor || r.creature.Idx() != death.actorIndex) continue;
        UE_LOGI("let_go_request: the request to slot %u ends unanswered -- the creature is gone",
                static_cast<unsigned>(slot));
        Close(slot, nullptr, End::CreatureGone, nullptr);
    }
}

}  // namespace

void Install(coop::net::Session* session) {
    UE_ASSERT_GAME_THREAD("let_go_request::Install");
    g_session.store(session, std::memory_order_release);
    static bool s_registered = false;
    if (s_registered) return;
    s_registered = true;
    coop::prop_drop_intent::SubscribeBirthAccepted(&OnBirth);
    EL::death_seam::Subscribe(EL::ElementType::Npc, &OnNpcEnd);
}

State StateOf(uint8_t slot) {
    coop::net::Session* const s = Running();
    coop::RemotePlayer* const guest =
        slot < coop::players::kMaxPeers ? coop::players::Registry::Get().Puppet(slot) : nullptr;
    if (!s || !guest || !s->IsSlotWorldReady(slot) || !coop::prop_snapshot::IsBracketClosed(slot))
        return State::NotReady;
    if (guest->IsRagdollDisplayed()) return State::Lying;
    if (g_requests[slot].open) return State::Open;
    return PassedThisHold(slot) ? State::Passed : State::Free;
}

bool Ask(uint8_t slot, void* creature, OnEnd onEnd) {
    if (slot >= coop::players::kMaxPeers || g_requests[slot].open || !coop::player_hit::DeliverForceDrop(slot))
        return false;
    Request& r = g_requests[slot];
    r = Request{};
    r.open = true;
    r.creature.Set(creature);
    r.onEnd = onEnd;
    r.hold = HI::HoldIdentityGeneration(slot);
    r.deadlineMs = coop::net::NowMs() + kRequestMs;
    UE_LOGI("let_go_request: asked the player in slot %u to let go of what they hold", static_cast<unsigned>(slot));
    return true;
}

void Tick() {
    UE_ASSERT_GAME_THREAD("let_go_request::Tick");
    coop::net::Session* const s = Running();
    if (!s || s->role() != coop::net::Role::Host) return;
    const uint64_t now = coop::net::NowMs();
    for (uint8_t slot = 1; slot < coop::players::kMaxPeers; ++slot) {
        Request& r = g_requests[slot];
        if (!r.open) continue;
        void* const creature = r.creature.Get();
        End end = End::Fell;
        if (!creature) {
            UE_LOGI("let_go_request: the request to slot %u ends unanswered -- the creature is gone",
                    static_cast<unsigned>(slot));
            end = End::CreatureGone;
        } else if (!r.answered) {
            if (now < r.deadlineMs) {
                // Knocked down with the ask on its way, they drop nothing, and that is no refusal; or the drop is
                // under way.
                r.lay = r.lay || LiesDown(slot);
                continue;
            }
            if (r.lay) {
                UE_LOGI("let_go_request: the request to slot %u ends unanswered -- they lay down",
                        static_cast<unsigned>(slot));
                end = End::Lay;
            } else {
                g_passed[slot] = Passed{true, r.hold};
                UE_LOGI("let_go_request: the request to slot %u ends unanswered -- this hold is not asked about again",
                        static_cast<unsigned>(slot));
                end = End::RanOut;
            }
        }
        Close(slot, creature, end, end == End::Fell ? r.prop.Get() : nullptr);
    }
}

void OnPeerLeft(int slot) {
    UE_ASSERT_GAME_THREAD("let_go_request::OnPeerLeft");
    if (slot < 0 || slot >= coop::players::kMaxPeers) return;
    if (g_requests[slot].open)
        Close(static_cast<uint8_t>(slot), g_requests[slot].creature.Get(), End::Left, nullptr);
    g_passed[slot] = Passed{};
}

void OnDisconnect() {
    UE_ASSERT_GAME_THREAD("let_go_request::OnDisconnect");
    for (uint8_t slot = 0; slot < coop::players::kMaxPeers; ++slot)
        if (g_requests[slot].open) Close(slot, g_requests[slot].creature.Get(), End::SessionEnded, nullptr);
    for (Passed& p : g_passed) p = Passed{};
}

}  // namespace coop::let_go_request
