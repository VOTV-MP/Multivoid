// coop/world/easter_sync.cpp -- see coop/world/easter_sync.h.

#include "coop/world/easter_sync.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/element/intent_authority.h"
#include "coop/element/registry.h"
#include "coop/net/intent_bucket.h"
#include "coop/net/net_clock.h"
#include "coop/net/protocol.h"
#include "coop/net/refusal_tally.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/session/host_world_settle.h"
#include "coop/world/world_actor_sync.h"

#include "ue_wrap/actors/ominous_bunny.h"
#include "ue_wrap/actors/prop_use.h"
#include "ue_wrap/core/component_calls.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/facts/function_row.h"

#include <cmath>
#include <cstdint>
#include <cstring>
#include <utility>
#include <vector>

namespace coop::easter_sync {
namespace {

namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace B  = ue_wrap::ominous_bunny;
namespace EL = coop::element;
namespace WA = coop::world_actor_sync;
namespace sg = ue_wrap::script_gate;
using B::Talk;

UE_FACT_FN(kRowBorn, "easter_sync", L"ominousBunny_C", L"ReceiveBeginPlay", Declared);
UE_FACT_FN(kRowTalkEnded, "easter_sync", L"ominousBunny_C", L"fin", Declared);
UE_FACT_FN(kRowRepeated, "easter_sync", L"ominousBunny_C", L"CustomEvent", Declared);
UE_FACT_FN(kRowGive, "easter_sync", L"ominousBunny_C", L"playerUsedOn", Declared);
UE_FACT_FN(kRowGoodbye, "easter_sync", L"ominousBunny_C", L"finishTalking_eggsCollected", Declared);
UE_FACT_FN(kRowRocket, "easter_sync", L"easterZone_C", L"PlayAnimation", Declared);
UE_FACT_FN(kRowSpawner, "easter_sync", L"bunnySpawner_C", L"ExecuteUbergraph_bunnySpawner", Declared);
UE_FACT_FN(kRowSpoke, "easter_sync", L"tutorialHint_C", L"textFinished", Declared);
constexpr int kTag = 0x45535400;                 // 'EST' and the watch's index
constexpr float kReachCm = 800.f;                // a give and a talk are made from around the bunny
constexpr float kHearCm = 1500.f;                // its reply is spoken to a player this near
constexpr uint64_t kReplyMs = 5000;              // the Delay after which its graph ends a reply
constexpr N::IntentBudget kBudget{2.0f, 3.0f};   // a hand's pace

N::Session* g_session = nullptr;
bool g_watchTried = false;
bool g_bunnyDue = false;            // a bunny was born, or stood before the session: Settle looks at it
void* g_leaving = nullptr;          // HOST: the bunny whose goodbye ran; compared, never read
int g_asked = -1;                   // HOST: the eggs the bunny asked for as it was given one
bool g_applying = false;            // the lane runs a body of the game's: its own watches let it
uint64_t g_replyEndsAt = 0;         // CLIENT: when the reply spoken here ends; 0 none
std::vector<Step> g_waiting;        // CLIENT: steps told before the bunny's copy stood here
N::IntentBucket g_bucket[N::kMaxPeers];
N::RefusalTally g_refusals{"easter_sync"};
R::ParamOffset g_hold{L"holdObject"};

bool Is(N::Role role) { return g_session && g_session->running() && g_session->role() == role; }

// [dev] The drill's red arm: nothing of this lane happens, as before it.
bool Off() {
    static const bool off = coop::config::ResolveFlag(coop::config_registry::rows::easter_sync_off);
    return off;
}

struct Applying {
    Applying() { g_applying = true; }
    ~Applying() { g_applying = false; }
};

// The bunny: the host's own, or a client's copy of it. Null when there is none.
void* TheBunny() {
    const bool client = Is(N::Role::Client);
    for (void* b : B::Bunnies())
        if (!client || WA::IsMirroredActor(b)) return b;
    return nullptr;
}

bool Near(void* actor) {
    ue_wrap::FVector a{}, b{};
    void* const me = coop::players::Registry::Get().Local();
    if (!me || !actor || !E::TryGetActorLocation(me, a) || !E::TryGetActorLocation(actor, b)) return false;
    const float dx = a.X - b.X, dy = a.Y - b.Y, dz = a.Z - b.Z;
    return dx * dx + dy * dy + dz * dz <= kHearCm * kHearCm;
}

N::EventCuePayload CueOf(Step s) {
    N::EventCuePayload p{};
    p.cueId = kCueEaster;
    p.x = static_cast<float>(s);
    return p;
}

void Tell(Step s) {
    if (!g_session->connected()) return;
    const N::EventCuePayload p = CueOf(s);
    const bool ok = g_session->SendReliable(N::ReliableKind::EventCue, &p, sizeof(p));
    UE_LOGI("easter_sync: step %u told to every player (ok=%d)", static_cast<unsigned>(s), ok ? 1 : 0);
}

void Ask(Act act, void* bunny, void* egg) {
    const auto idOf = [](void* a) { return static_cast<uint32_t>(a ? EL::Registry::Get().EidForActor(a) : EL::kInvalidId); };
    N::EasterAskPayload p{};
    p.bunny = idOf(bunny);
    p.egg = idOf(egg);
    p.act = static_cast<uint8_t>(act);
    const bool sent = p.bunny != static_cast<uint32_t>(EL::kInvalidId) && g_session->connected() &&
                      g_session->SendReliable(N::ReliableKind::EasterAsk, &p, sizeof(p));
    UE_LOGI("easter_sync: act %u on bunny eid=%u with egg eid=%u asked of the host (sent=%d)", p.act, p.bunny, p.egg, sent ? 1 : 0);
}

void OnBornPost(const sg::Call&) {
    g_bunnyDue = true;
    g_leaving = nullptr;
}

// A talk's end. HOST: once per talk, since two players may hear it out at once. CLIENT: the host's to act on.
sg::Verdict OnTalkEndedPre(const sg::Call& c) {
    if (Is(N::Role::Host)) return B::SpawnedEggs(c.object) ? sg::Verdict::Cancel : sg::Verdict::Run;
    if (!Is(N::Role::Client) || g_applying) return sg::Verdict::Run;
    Ask(Act::TalkEnded, c.object, nullptr);
    return sg::Verdict::Cancel;
}
void OnTalkEndedPost(const sg::Call&) { if (Is(N::Role::Host)) Tell(Step::TalkEnded); }

sg::Verdict OnRepeatedPre(const sg::Call& c) {
    if (Is(N::Role::Host)) return B::TalkActive(c.object, Talk::Repeat) ? sg::Verdict::Run : sg::Verdict::Cancel;
    if (!Is(N::Role::Client) || g_applying) return sg::Verdict::Run;
    Ask(Act::Repeated, c.object, nullptr);
    return sg::Verdict::Cancel;
}
void OnRepeatedPost(const sg::Call&) { if (Is(N::Role::Host)) Tell(Step::Repeated); }

// An egg held to the bunny. Anything else in the hand is nothing to it, on any machine.
sg::Verdict OnGivePre(const sg::Call& c) {
    void* held = nullptr;
    const int32_t off = c.locals ? g_hold.Of(c.function) : -1;
    if (off >= 0) std::memcpy(&held, c.locals + off, sizeof(held));
    g_asked = -1;
    if (!held || !R::IsLive(held) || !B::IsEgg(held)) return sg::Verdict::Run;
    if (Is(N::Role::Host) && !B::CollectedEggs(c.object)) g_asked = B::RequiredEggs(c.object);
    if (!Is(N::Role::Client)) return sg::Verdict::Run;
    Ask(Act::Give, c.object, held);
    return sg::Verdict::Cancel;
}
void OnGivePost(const sg::Call& c) {
    if (!Is(N::Role::Host) || g_asked < 0) return;
    const int left = B::RequiredEggs(c.object);
    Tell(B::CollectedEggs(c.object) ? Step::AllIn : left < g_asked ? Step::EggTaken : Step::EggKnown);
    g_asked = -1;
}

// The bunny goes in this body, so the step is told before it and reaches the copy while that stands. Its end cuts short a
// talk still being typed here, which counts as heard out and calls the body again: once is enough.
sg::Verdict OnGoodbyePre(const sg::Call& c) {
    if (Is(N::Role::Host)) {
        if (c.object == g_leaving) return sg::Verdict::Cancel;
        g_leaving = c.object;
        Tell(Step::Goodbye);
    }
    if (!Is(N::Role::Client) || g_applying) return sg::Verdict::Run;
    Ask(Act::Goodbye, c.object, nullptr);
    return sg::Verdict::Cancel;
}

void OnRocketPost(const sg::Call&) { if (Is(N::Role::Host)) Tell(Step::Rocket); }

// The spawner's begin play and each of its Delays pass here; the last hides the bunny.
void OnSpawnerPost(const sg::Call&) {
    if (!Is(N::Role::Host)) return;
    void* const bunny = TheBunny();
    if (bunny && B::Hidden(bunny)) Tell(Step::Hidden);
}

// CLIENT: the copy's goodbye talk was heard out here. Its bunny listens for that only where it took the last egg itself.
void OnSpokePost(const sg::Call& c) {
    if (!Is(N::Role::Client) || g_applying) return;
    void* const bunny = TheBunny();
    if (bunny && B::CollectedEggs(bunny) && B::TalkOf(bunny, Talk::Collected) == c.object && B::TalkDone(bunny, Talk::Collected))
        Ask(Act::Goodbye, bunny, nullptr);
}

void Reply(void* bunny, Talk t) {
    if (!Near(bunny)) return;
    B::StartTalk(bunny, t);
    g_replyEndsAt = N::NowMs() + kReplyMs;
}

void OnlyTalk(void* bunny, Talk shown) {
    for (int i = 0; i < B::kTalks; ++i) B::ShowTalk(bunny, static_cast<Talk>(i), static_cast<Talk>(i) == shown);
}

// CLIENT: the host's step on this machine's copy.
void Apply(void* bunny, Step s) {
    const Applying scope;
    switch (s) {
    case Step::TalkEnded: ue_wrap::component_calls::CallParamlessNamed(bunny, L"fin"); break;
    case Step::Repeated:  ue_wrap::component_calls::CallParamlessNamed(bunny, L"CustomEvent"); break;
    case Step::EggTaken:  Reply(bunny, Talk::GotReply); break;
    case Step::EggKnown:  Reply(bunny, Talk::ExistsReply); break;
    case Step::AllIn:
        B::WriteFlags(bunny, true, true);
        OnlyTalk(bunny, Talk::Collected);
        if (Near(bunny)) B::StartTalk(bunny, Talk::Collected);
        break;
    case Step::Goodbye: ue_wrap::component_calls::CallParamlessNamed(bunny, L"finishTalking_eggsCollected"); break;
    case Step::Hidden:
        E::SetActorHiddenInGame(bunny, true);
        E::SetActorEnableCollision(bunny, false);
        break;
    case Step::Waiting:   // as its own loadData leaves a bunny whose first talk had ended
        B::WriteFlags(bunny, true, false);
        B::ShowTalk(bunny, Talk::Start, false);
        B::ShowTalk(bunny, Talk::Repeat, true);
        break;
    default: return;
    }
    UE_LOGI("easter_sync: the host's step %u shown on this bunny", static_cast<unsigned>(s));
}

// HOST: its bunny is enrolled, once its world has settled. CLIENT: its own ends, and the copy takes the steps told before it.
void Settle() {
    if (Is(N::Role::Host)) {
        if (!WA::IsInstalled() || !coop::host_world_settle::Settled()) return;
        for (void* b : B::Bunnies())
            if (WA::HostEnrollExSpawn(b)) UE_LOGI("easter_sync: the host's bunny is shared");
    } else if (Is(N::Role::Client)) {
        for (void* b : B::Bunnies())
            if (!WA::IsMirroredActor(b) && E::DestroyActor(b)) UE_LOGI("easter_sync: this client's own bunny ended -- the host's is the one");
        if (void* const bunny = g_waiting.empty() ? nullptr : TheBunny()) {
            for (const Step s : std::exchange(g_waiting, {})) Apply(bunny, s);
        }
    } else {
        return;
    }
    g_bunnyDue = false;
}

const char* RunAsked(Act act, void* bunny, void* egg, void* body) {
    switch (act) {
    case Act::TalkEnded:
        if (B::SpawnedEggs(bunny)) return "the bunny's first talk had ended";
        return ue_wrap::component_calls::CallParamlessNamed(bunny, L"fin") ? nullptr : "the call did not run";
    case Act::Repeated:
        if (!B::TalkActive(bunny, Talk::Repeat)) return "the bunny is not to be asked again yet";
        return ue_wrap::component_calls::CallParamlessNamed(bunny, L"CustomEvent") ? nullptr : "the call did not run";
    case Act::Give: {
        if (B::CollectedEggs(bunny)) return "every egg is in";
        if (!ue_wrap::prop_use::CallPlayerUsedOn(bunny, body, nullptr, {}, nullptr, egg, R::FName{})) return "the call did not run";
        // Its graph speaks the reply to this machine's player, wherever that player is.
        if (!Near(bunny))
            for (const Talk t : {Talk::GotReply, Talk::ExistsReply, Talk::Collected}) B::StopTalk(bunny, t);
        return nullptr;
    }
    case Act::Goodbye:
        if (!B::CollectedEggs(bunny)) return "eggs are still out";
        return ue_wrap::component_calls::CallParamlessNamed(bunny, L"finishTalking_eggsCollected") ? nullptr : "the call did not run";
    default: return "no such act";
    }
}

}  // namespace

void Install(N::Session* session) {
    if (session != g_session) g_bunnyDue = true;   // the host's world began before its session
    g_session = session;
    if (Off()) return;
    if (!g_watchTried) {
        g_watchTried = true;   // a refusal is final for this game build: one attempt, the outcome said once
        const struct { const ue_wrap::facts::Function& row; sg::PreFn pre; sg::PostFn post; } watches[] = {
            {kRowBorn, nullptr, &OnBornPost},          {kRowTalkEnded, &OnTalkEndedPre, &OnTalkEndedPost},
            {kRowRepeated, &OnRepeatedPre, &OnRepeatedPost}, {kRowGive, &OnGivePre, &OnGivePost},
            {kRowGoodbye, &OnGoodbyePre, nullptr},     {kRowRocket, nullptr, &OnRocketPost},
            {kRowSpawner, nullptr, &OnSpawnerPost},    {kRowSpoke, nullptr, &OnSpokePost}};
        int i = 0, taken = 0;
        for (const auto& w : watches) taken += sg::WatchName(w.row, kTag + i++, w.pre, w.post) ? 1 : 0;
        if (taken == i) UE_LOGI("easter_sync: the Easter event is watched (%d bodies)", taken);
        else UE_LOGE("easter_sync: only %d of %d watches were taken", taken, i);
    }
    if (g_refusals.Open()) g_refusals.Flush(N::RefusalTally::Clock::now());
    if (g_bunnyDue) Settle();
    if (g_replyEndsAt && N::NowMs() >= g_replyEndsAt) {
        g_replyEndsAt = 0;
        void* const bunny = Is(N::Role::Client) ? TheBunny() : nullptr;
        if (bunny && !B::CollectedEggs(bunny))
            for (const Talk t : {Talk::GotReply, Talk::ExistsReply}) B::StopTalk(bunny, t);
    }
}

void OnAsk(N::Session& session, const N::EasterAskPayload& p, uint8_t slot) {
    if (Off() || !Is(N::Role::Host)) return;
    const auto now = N::RefusalTally::Clock::now();
    const auto refuse = [&](const char* why) { g_refusals.Note(slot, why, now); };
    if (p.act == 0 || p.act >= static_cast<uint8_t>(Act::Count)) return refuse("no such act");
    if (!g_bucket[slot].Take(kBudget, N::NowMs())) return refuse("past the slot's budget");
    if (!session.IsSlotWorldReady(slot)) return refuse("its world is not ready");
    if (coop::players::Registry::Get().LifeOf(slot) == coop::players::PuppetLife::Dead) return refuse("the sender is dead");
    const EL::IntentTarget reach = EL::IntentTarget::ForClientIntent(session, slot, kReachCm);
    const EL::IntentSubject bunny = reach.Resolve(static_cast<EL::ElementId>(p.bunny), EL::ElementType::WorldActor);
    if (!bunny) return refuse(EL::OutcomeName(bunny.outcome));
    if (!B::IsBunny(bunny.actor) || B::Hidden(bunny.actor)) return refuse("no bunny stands there");
    const Act act = static_cast<Act>(p.act);
    void* egg = nullptr;
    if (act == Act::Give) {
        const EL::IntentSubject held = reach.Resolve(static_cast<EL::ElementId>(p.egg), EL::ElementType::Prop);
        if (!held) return refuse(EL::OutcomeName(held.outcome));
        if (!B::IsEgg(held.actor)) return refuse("not one of its eggs");
        egg = held.actor;
    }
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(slot);
    if (const char* const why = RunAsked(act, bunny.actor, egg, rp && rp->valid() ? rp->GetActor() : nullptr)) return refuse(why);
    UE_LOGI("easter_sync: slot %u's act %u ran here", static_cast<unsigned>(slot), p.act);
}

void QueueConnectBroadcastForSlot(int slot) {
    if (Off() || !Is(N::Role::Host)) return;
    void* const bunny = TheBunny();
    if (!bunny) return;
    const auto tell = [&](Step s) {
        const N::EventCuePayload p = CueOf(s);
        const bool ok = g_session->SendReliableToSlot(slot, N::ReliableKind::EventCue, &p, sizeof(p));
        UE_LOGI("easter_sync: step %u told to joiner slot %d (ok=%d)", static_cast<unsigned>(s), slot, ok ? 1 : 0);
    };
    if (B::CollectedEggs(bunny)) tell(Step::AllIn);
    else if (B::SpawnedEggs(bunny)) tell(Step::Waiting);
    if (B::Hidden(bunny)) tell(Step::Hidden);
}

bool OnCue(const N::EventCuePayload& p) {
    if (p.cueId != kCueEaster) return false;
    if (Off() || !Is(N::Role::Client) || !(p.x >= 1.f && p.x < static_cast<float>(Step::Count)) || p.x != std::floor(p.x)) return true;
    const Step s = static_cast<Step>(static_cast<uint8_t>(p.x));
    if (s == Step::Rocket) {
        // This zone's own animation: its blasts are the host's (coop/world/explosion_sync) and the bunny it ends in goes.
        void* const zone = B::Zone();
        const bool ran = zone && ue_wrap::component_calls::CallParamlessNamed(zone, L"PlayAnimation");
        UE_LOGI("easter_sync: the host's rocket shown here (ran=%d)", ran ? 1 : 0);
    } else if (void* const bunny = TheBunny()) {
        Apply(bunny, s);
    } else if (g_waiting.size() < static_cast<size_t>(Step::Count)) {
        g_waiting.push_back(s);
    }
    return true;
}

void OnDisconnect() {
    for (N::IntentBucket& b : g_bucket) b.Reset();
    g_refusals.Clear();
    g_waiting.clear();
    g_bunnyDue = false;
    g_leaving = nullptr;
    g_replyEndsAt = 0;
    g_asked = -1;
    g_session = nullptr;
}

}  // namespace coop::easter_sync
