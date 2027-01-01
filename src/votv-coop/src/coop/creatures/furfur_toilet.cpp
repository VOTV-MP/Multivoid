// coop/creatures/furfur_toilet.cpp -- see coop/creatures/furfur_toilet.h.

#include "coop/creatures/furfur_toilet.h"

#include "coop/creatures/furfur_gaze.h"
#include "coop/creatures/furfur_haunt.h"
#include "coop/dev/furfur_red.h"  // [dev] reds
#include "coop/element/intent_authority.h"
#include "coop/interactables/surface_wash.h"  // a use's reach, and a toilet's key
#include "coop/net/intent_bucket.h"
#include "coop/net/net_clock.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/net/wire_key_util.h"
#include "coop/player/players_registry.h"

#include "ue_wrap/actors/furfur.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/world/daynightcycle.h"
#include "ue_wrap/world/keyed_objects.h"

#include <atomic>
#include <cstdlib>
#include <string>

namespace coop::furfur_toilet {
namespace {

namespace N = coop::net;
namespace F = ue_wrap::furfur;
namespace R = ue_wrap::reflection;
namespace E = ue_wrap::engine;

constexpr int kScareMinute = 3 * 60 + 33;  // the toilet's own test: 03:33
// The game lets a player use a toilet once in 180 s (mainPlayer_C::pooped).
constexpr N::IntentBudget kBudget{1.0f, 1.0f / 180.0f};

std::atomic<N::Session*> g_session{nullptr};
N::IntentBucket g_asks[N::kMaxPeers];
uint32_t g_born = 0, g_refused = 0;
const char* g_why = "";
void* g_last = nullptr;  // the drill's read, checked by its own reference there

bool IsToilet(void* actor) {
    void* base[1] = {ue_wrap::object_index::ClassByName(L"toilet_C")};
    void* const cls = actor ? R::ClassOf(actor) : nullptr;
    return cls && base[0] && R::IsDescendantOfAny(cls, base, 1);
}

// The toilet's own birth, in its own order, with the sitter haunted before the body finishes: its `disappear` reads the
// camera for the totem. Its eyes are aimed once the finish has made its body.
bool Bear(void* toilet, uint8_t slot) {
    void* const cls = ue_wrap::object_index::ClassByName(L"wendussy_C");
    ue_wrap::FVector at{};
    ue_wrap::FRotator rot{};
    if (!cls || !F::EnsureResolved() || !E::TryGetActorLocation(toilet, at) || !E::TryGetActorRotation(toilet, rot))
        return false;
    const ue_wrap::FVector scale = E::GetActorScale3D(toilet);
    void* const f = E::BeginDeferredSpawn(cls, at, rot, 0, &scale);
    if (!f) return false;
    F::SetOneTime(f);
    coop::furfur_haunt::HauntToilet(f, slot);
    if (!E::FinishDeferredSpawn(f, at, rot, &scale)) return false;
    coop::furfur_gaze::LookAt(f, slot);
    E::SetActorHiddenInGame(f, false);
    g_last = f;
    return F::Vanish(f);
}

}  // namespace

void Install(N::Session* session) { g_session.store(session, std::memory_order_release); }

void OnRefusedBirth(void* cls, void* source) {
    if (!cls || !source || cls != ue_wrap::object_index::ClassByName(L"wendussy_C") || !IsToilet(source)) return;
    Ask(source);
}

void Ask(void* toilet) {
    N::Session* const s = g_session.load(std::memory_order_acquire);
    if (!s || !s->running() || s->role() != N::Role::Client || !toilet) return;
    const std::wstring key = coop::surface_wash::KeyOf(toilet);
    if (key.empty()) {
        UE_LOGW("furfur_toilet: the toilet %p has no key -- no scare is asked", toilet);
        return;
    }
    N::ToiletScareAskPayload p{};
    N::WireKeyFromString(key, p.key);
    const bool sent = s->SendReliable(N::ReliableKind::ToiletScareAsk, &p, sizeof(p));
    UE_LOGI("furfur_toilet: the host is asked for the scare at '%ls' (sent %d)", key.c_str(), sent ? 1 : 0);
}

void OnAsk(N::Session& session, const N::ToiletScareAskPayload& p, uint8_t senderSlot) {
    const std::wstring key = N::StringFromWireKey(p.key);
    void* toilet = nullptr;
    const char* why = nullptr;
    coop::element::IntentSubject subject{};
    int32_t hour = 0, minute = 0, day = 0;
    if (coop::players::Registry::Get().LifeOf(senderSlot) != coop::players::PuppetLife::Alive) {
        why = "the sender is not alive";
    } else if (!(toilet = key.empty() ? nullptr : ue_wrap::keyed_objects::Resolve(key.c_str())) || !IsToilet(toilet)) {
        why = "no toilet by that key";
    } else if (!(subject = coop::element::IntentTarget::ForClientIntent(session, senderSlot,
                                                                       coop::surface_wash::kHandReachUU)
                               .Authorize(toilet))) {
        why = coop::element::OutcomeName(subject.outcome);
    } else if (!coop::dev::furfur_red::Is(coop::dev::furfur_red::Red::ToiletHourOff) &&
               (!ue_wrap::daynightcycle::ReadTimeZ(hour, minute, day) ||
                std::abs(hour * 60 + minute - kScareMinute) > 1)) {
        why = "the clock is not at 3:33";
    } else if (!g_asks[senderSlot].Take(kBudget, N::NowMs())) {
        why = "one scare in 180 s";
    }
    if (why) {
        g_why = why;
        const uint32_t n = ++g_refused;
        if ((n & (n - 1)) == 0)
            UE_LOGI("furfur_toilet: DENY slot=%u '%ls' -- %s (clock %d:%02d, #%u)", senderSlot, key.c_str(), why, hour,
                    minute, n);
        return;
    }
    const bool born = Bear(toilet, senderSlot);
    if (born) ++g_born;
    UE_LOGI("furfur_toilet: slot %u's scare at '%ls' %s", senderSlot, key.c_str(),
            born ? "stands and fades" : "could not be born");
}

void OnPeerLeft(uint8_t slot) {
    DevRefill(slot);
    coop::furfur_haunt::OnPeerLeft(slot);
}

void OnDisconnect() {
    for (N::IntentBucket& b : g_asks) b.Reset();
    g_last = nullptr;
}

uint32_t DevBorn() { return g_born; }
uint32_t DevRefused() { return g_refused; }
const char* DevWhy() { return g_why; }
void* DevLast() { return g_last; }
void DevRefill(uint8_t slot) {
    if (slot < N::kMaxPeers) g_asks[slot].Reset();
}

}  // namespace coop::furfur_toilet
