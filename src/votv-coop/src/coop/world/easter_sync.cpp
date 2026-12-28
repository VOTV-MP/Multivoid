// coop/world/easter_sync.cpp -- see coop/world/easter_sync.h.

#include "coop/world/easter_sync.h"

#include "coop/dev/easter_red.h"
#include "coop/net/net_clock.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/props/prop_act_easter.h"
#include "coop/session/host_world_settle.h"
#include "coop/world/world_actor_sync.h"

#include "ue_wrap/actors/ominous_bunny.h"
#include "ue_wrap/core/cached_obj_ref.h"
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
namespace WA = coop::world_actor_sync;
namespace sg = ue_wrap::script_gate;
namespace PE = coop::prop_act_easter;
namespace Rd = coop::dev::easter_red;
using B::Talk;

UE_FACT_FN(kRowTalkEnded, "easter_sync", L"ominousBunny_C", L"fin", Declared);
UE_FACT_FN(kRowRepeated, "easter_sync", L"ominousBunny_C", L"CustomEvent", Declared);
UE_FACT_FN(kRowGive, "easter_sync", L"ominousBunny_C", L"playerUsedOn", Declared);
UE_FACT_FN(kRowGoodbye, "easter_sync", L"ominousBunny_C", L"finishTalking_eggsCollected", Declared);
UE_FACT_FN(kRowRocket, "easter_sync", L"easterZone_C", L"PlayAnimation", Declared);
UE_FACT_FN(kRowSpawner, "easter_sync", L"bunnySpawner_C", L"ExecuteUbergraph_bunnySpawner", Declared);
UE_FACT_FN(kRowSpoke, "easter_sync", L"tutorialHint_C", L"textFinished", Declared);
constexpr int kTag = 0x45535400;                 // 'EST' and the watch's index
constexpr float kHearCm = 1500.f;                // its reply is spoken to a player this near
constexpr uint64_t kReplyMs = 5000;              // the Delay after which its graph ends a reply

N::Session* g_session = nullptr;
bool g_watchTried = false;
bool g_look = false;                // HOST: a loaded save's bunny may stand from before the session: Settle looks
ue_wrap::CachedObjRef g_leaving;    // HOST: the bunny whose goodbye ran
int g_asked = -1;                   // HOST: the eggs the bunny asked for as it was given one
bool g_applying = false;            // the lane runs a body of the game's: its own watches let it
uint64_t g_replyEndsAt = 0;         // CLIENT: when the reply spoken here ends; 0 none
std::vector<Step> g_waiting;        // CLIENT: steps told before the bunny's copy stood here
R::ParamOffset g_hold{L"holdObject"};

bool Is(N::Role role) { return g_session && g_session->running() && g_session->role() == role; }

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

N::EventCuePayload CueOf(Step s) {
    N::EventCuePayload p{};
    p.cueId = kCueEaster;
    p.x = static_cast<float>(s);
    return p;
}

void Tell(Step s) {
    if (!g_session->connected() || Rd::Is(Rd::Red::Tell)) return;
    const N::EventCuePayload p = CueOf(s);
    const bool ok = g_session->SendReliable(N::ReliableKind::EventCue, &p, sizeof(p));
    UE_LOGI("easter_sync: step %u told to every player (ok=%d)", static_cast<unsigned>(s), ok ? 1 : 0);
}

// A talk's end. HOST: once per talk, since two players may hear it out at once. CLIENT: the host's to act on.
sg::Verdict OnTalkEndedPre(const sg::Call& c) {
    if (Is(N::Role::Host)) return B::SpawnedEggs(c.object) ? sg::Verdict::Cancel : sg::Verdict::Run;
    if (!Is(N::Role::Client) || g_applying) return sg::Verdict::Run;
    PE::Ask(PE::Act::TalkEnded, c.object);
    return sg::Verdict::Cancel;
}
void OnTalkEndedPost(const sg::Call&) { if (Is(N::Role::Host)) Tell(Step::TalkEnded); }

sg::Verdict OnRepeatedPre(const sg::Call& c) {
    if (Is(N::Role::Host)) return B::TalkActive(c.object, Talk::Repeat) ? sg::Verdict::Run : sg::Verdict::Cancel;
    if (!Is(N::Role::Client) || g_applying) return sg::Verdict::Run;
    PE::Ask(PE::Act::Repeated, c.object);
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
    PE::Ask(PE::Act::Give, c.object, held);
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
        if (g_leaving.Is(c.object)) return sg::Verdict::Cancel;
        g_leaving.Set(c.object);
        Tell(Step::Goodbye);
    }
    if (!Is(N::Role::Client) || g_applying) return sg::Verdict::Run;
    PE::Ask(PE::Act::Goodbye, c.object);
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
        PE::Ask(PE::Act::Goodbye, bunny);
}

void Reply(void* bunny, Talk t) {
    if (!HeardHere(bunny)) return;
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
        if (HeardHere(bunny)) B::StartTalk(bunny, Talk::Collected);
        break;
    case Step::Goodbye: ue_wrap::component_calls::CallParamlessNamed(bunny, L"finishTalking_eggsCollected"); break;
    case Step::Hidden:
        if (Rd::Is(Rd::Red::Hide)) return;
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

// HOST: a loaded save's bunny is enrolled, once its world has settled; one born later is enrolled at its birth.
void Settle() {
    if (!Is(N::Role::Host) || !WA::IsInstalled() || !coop::host_world_settle::Settled()) return;
    for (void* b : B::Bunnies()) WA::HostEnroll(b);
    g_look = false;
}

}  // namespace

bool HeardHere(void* bunny) {
    ue_wrap::FVector a{}, b{};
    void* const me = coop::players::Registry::Get().Local();
    if (!me || !bunny || !E::TryGetActorLocation(me, a) || !E::TryGetActorLocation(bunny, b)) return false;
    const float dx = a.X - b.X, dy = a.Y - b.Y, dz = a.Z - b.Z;
    return dx * dx + dy * dy + dz * dz <= kHearCm * kHearCm;
}

void Install(N::Session* session) {
    if (session != g_session) g_look = true;   // the host's world began before its session
    g_session = session;
    if (!g_watchTried) {
        g_watchTried = true;   // a refusal is final for this game build: one attempt, the outcome said once
        const struct { const ue_wrap::facts::Function& row; sg::PreFn pre; sg::PostFn post; } watches[] = {
            {kRowTalkEnded, &OnTalkEndedPre, &OnTalkEndedPost},
            {kRowRepeated, &OnRepeatedPre, &OnRepeatedPost}, {kRowGive, &OnGivePre, &OnGivePost},
            {kRowGoodbye, &OnGoodbyePre, nullptr},     {kRowRocket, nullptr, &OnRocketPost},
            {kRowSpawner, nullptr, &OnSpawnerPost},    {kRowSpoke, nullptr, &OnSpokePost}};
        int i = 0, taken = 0;
        for (const auto& w : watches) taken += sg::WatchName(w.row, kTag + i++, w.pre, w.post) ? 1 : 0;
        if (taken == i) UE_LOGI("easter_sync: the Easter event is watched (%d bodies)", taken);
        else UE_LOGE("easter_sync: only %d of %d watches were taken", taken, i);
    }
    if (g_look) Settle();
    if (!g_waiting.empty())
        if (void* const bunny = TheBunny())
            for (const Step s : std::exchange(g_waiting, {})) Apply(bunny, s);
    if (g_replyEndsAt && N::NowMs() >= g_replyEndsAt) {
        g_replyEndsAt = 0;
        void* const bunny = Is(N::Role::Client) ? TheBunny() : nullptr;
        if (bunny && !B::CollectedEggs(bunny))
            for (const Talk t : {Talk::GotReply, Talk::ExistsReply}) B::StopTalk(bunny, t);
    }
}

void QueueConnectBroadcastForSlot(int slot) {
    if (Rd::Is(Rd::Red::Join) || !Is(N::Role::Host)) return;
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
    if (!Is(N::Role::Client) || !(p.x >= 1.f && p.x < static_cast<float>(Step::Count)) || p.x != std::floor(p.x)) return true;
    const Step s = static_cast<Step>(static_cast<uint8_t>(p.x));
    if (s == Step::Rocket) {
        g_waiting.clear();   // steps of a bunny that is gone
        if (Rd::Is(Rd::Red::Rocket)) return true;
        // This zone's own animation: its blasts are the host's (coop/world/explosion_sync) and the bunny it ends in
        // is refused its birth.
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
    g_waiting.clear();
    g_look = false;
    g_leaving.Reset();
    g_replyEndsAt = 0;
    g_asked = -1;
    g_session = nullptr;
}

}  // namespace coop::easter_sync
