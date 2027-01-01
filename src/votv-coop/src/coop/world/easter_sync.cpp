// coop/world/easter_sync.cpp -- see coop/world/easter_sync.h.

#include "coop/world/easter_sync.h"

#include "coop/creatures/served_player.h"
#include "coop/element/mirror_managers.h"  // WaMirrors
#include "coop/element/registry.h"
#include "coop/element/world_actor.h"
#include "coop/net/net_clock.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/props/prop_act_easter.h"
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
namespace EL = coop::element;
namespace SP = coop::served_player;
using B::Talk;

UE_FACT_FN(kRowTalkEnded, "easter_sync", L"ominousBunny_C", L"fin", Declared);
UE_FACT_FN(kRowRepeated, "easter_sync", L"ominousBunny_C", L"CustomEvent", Declared);
UE_FACT_FN(kRowGive, "easter_sync", L"ominousBunny_C", L"playerUsedOn", Declared);
UE_FACT_FN(kRowGoodbye, "easter_sync", L"ominousBunny_C", L"finishTalking_eggsCollected", Declared);
UE_FACT_FN(kRowRocket, "easter_sync", L"easterZone_C", L"PlayAnimation", Declared);
UE_FACT_FN(kRowSpawner, "easter_sync", L"bunnySpawner_C", L"ExecuteUbergraph_bunnySpawner", Declared);
UE_FACT_FN(kRowSpeak, "easter_sync", L"tutorialHint_C", L"startTalking", Declared);
UE_FACT_FN(kRowAngryBegin, "easter_sync", L"superHolyShitAngryBunny_C", L"ReceiveBeginPlay", Declared);
constexpr int kTag = 0x45535400;                 // 'EST' and the watch's index
constexpr float kHearCm = 1500.f;                // its reply is spoken to a player this near
constexpr uint64_t kReplyMs = 5000;              // the Delay after which its graph ends a reply

N::Session* g_session = nullptr;
bool g_watchTried = false;
ue_wrap::CachedObjRef g_leaving;    // the bunny whose goodbye ran here: its body runs once, and a copy asks for it no more
int g_asked = -1;                   // HOST: the eggs the bunny asked for as it was given one
bool g_applying = false;            // the lane runs a body of the game's: its own watches let it
uint64_t g_replyEndsAt = 0;         // CLIENT: when the reply spoken here ends; 0 none
std::vector<Step> g_waiting;        // CLIENT: steps told before their bunny's copy stood here
uint32_t g_waitingFor = 0;          // CLIENT: that bunny's element id
R::ParamOffset g_hold{L"holdObject"};
void* g_unheard = nullptr;          // HOST: the bunny an Unheard keeps silent here, compared inside that span alone
uint32_t g_devHeld = 0;             // HOST: the steps a drill holds back, one bit each
bool g_devFar = false;              // [dev] HeardHere answers false

uint32_t Bit(Step s) { return 1u << static_cast<unsigned>(s); }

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

// CLIENT: this machine's copy of the bunny a cue names, null while it has none.
void* CopyOf(uint32_t eid) {
    EL::WorldActor* const el = EL::WaMirrors().Get(static_cast<EL::ElementId>(eid));
    void* const actor = el ? el->GetActor() : nullptr;
    return actor && el->HoldsLive(actor) && B::IsBunny(actor) ? actor : nullptr;
}

// HOST: a step's cue: x the step, y the bunny's element id, which a birth still queued gets here (the rocket has no bunny
// yet: 0). False when the bunny has none.
bool CueOf(Step s, void* bunny, N::EventCuePayload& p) {
    p = {};
    p.cueId = kCueEaster;
    p.x = static_cast<float>(s);
    if (s == Step::Rocket) return true;
    const unsigned int eid = bunny ? WA::HostEnroll(bunny) : 0;
    p.y = static_cast<float>(eid);
    if (!eid) UE_LOGW("easter_sync: step %u not told: the bunny has no element", static_cast<unsigned>(s));
    return eid != 0;
}

void Tell(Step s, void* bunny) {
    N::EventCuePayload p{};
    if (!g_session->connected() || !CueOf(s, bunny, p)) return;
    if (g_devHeld & Bit(s)) {
        UE_LOGI("easter_sync: [dev] step %u held back", static_cast<unsigned>(s));
        return;
    }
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
void OnTalkEndedPost(const sg::Call& c) { if (Is(N::Role::Host)) Tell(Step::TalkEnded, c.object); }

sg::Verdict OnRepeatedPre(const sg::Call& c) {
    if (Is(N::Role::Host)) return B::TalkActive(c.object, Talk::Repeat) ? sg::Verdict::Run : sg::Verdict::Cancel;
    if (!Is(N::Role::Client) || g_applying) return sg::Verdict::Run;
    PE::Ask(PE::Act::Repeated, c.object);
    return sg::Verdict::Cancel;
}
void OnRepeatedPost(const sg::Call& c) { if (Is(N::Role::Host)) Tell(Step::Repeated, c.object); }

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
    Tell(B::CollectedEggs(c.object) ? Step::AllIn : left < g_asked ? Step::EggTaken : Step::EggKnown, c.object);
    g_asked = -1;
}

// The bunny goes in this body, so the step is told before it and reaches the copy while that stands. Its end cuts short a
// talk still being typed here, which counts as heard out and calls the body again: once is enough. A client's own call is
// asked of the host; the host's step runs it on the copy.
sg::Verdict OnGoodbyePre(const sg::Call& c) {
    const bool host = Is(N::Role::Host), client = Is(N::Role::Client);
    if (!host && !client) return sg::Verdict::Run;
    if (g_leaving.Is(c.object)) return sg::Verdict::Cancel;
    if (client && !g_applying) {
        PE::Ask(PE::Act::Goodbye, c.object);
        return sg::Verdict::Cancel;
    }
    g_leaving.Set(c.object);
    if (host) Tell(Step::Goodbye, c.object);
    return sg::Verdict::Run;
}

void OnRocketPost(const sg::Call&) { if (Is(N::Role::Host)) Tell(Step::Rocket, nullptr); }

// The spawner's begin play and each of its Delays pass here; the last hides the bunny.
void OnSpawnerPost(const sg::Call&) {
    if (!Is(N::Role::Host)) return;
    void* const bunny = TheBunny();
    if (bunny && B::Hidden(bunny)) Tell(Step::Hidden, bunny);
}

// HOST: the angry bunny flies at whoever is near and aims its shots there; its tick, its shot timer and its lasers read
// player 0 for the place alone.
void ServeAngry(void* bunny) {
    if (!SP::ServeNearest(bunny, SP::kPlayerPawn))
        UE_LOGW("easter_sync: the angry bunny could not be served (its seam is not ready); it hunts the host");
}

void OnAngryBeginPost(const sg::Call& c) {
    if (Is(N::Role::Host) && c.object) ServeAngry(c.object);
}

// HOST: a talk of the bunny a guest's egg is carried to, with this machine's player out of its hearing.
sg::Verdict OnSpeakPre(const sg::Call& c) {
    if (!g_unheard || !c.object) return sg::Verdict::Run;
    for (int i = 0; i < B::kTalks; ++i)
        if (B::TalkOf(g_unheard, static_cast<Talk>(i)) == c.object) return sg::Verdict::Cancel;
    return sg::Verdict::Run;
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
        if (!B::ListenGoodbye(bunny))
            UE_LOGW("easter_sync: this bunny does not listen to its goodbye: a player here cannot end it");
        if (HeardHere(bunny)) B::StartTalk(bunny, Talk::Collected);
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

}  // namespace

Unheard::Unheard(void* bunny) { g_unheard = HeardHere(bunny) ? nullptr : bunny; }
Unheard::~Unheard() { g_unheard = nullptr; }

bool HeardHere(void* bunny) {
    if (g_devFar) return false;
    ue_wrap::FVector a{}, b{};
    void* const me = coop::players::Registry::Get().Local();
    if (!me || !bunny || !E::TryGetActorLocation(me, a) || !E::TryGetActorLocation(bunny, b)) return false;
    const float dx = a.X - b.X, dy = a.Y - b.Y, dz = a.Z - b.Z;
    return dx * dx + dy * dy + dz * dz <= kHearCm * kHearCm;
}

void Install(N::Session* session) {
    g_session = session;
    if (!g_watchTried) {
        g_watchTried = true;   // a refusal is final for this game build: one attempt, the outcome said once
        const struct { const ue_wrap::facts::Function& row; sg::PreFn pre; sg::PostFn post; } watches[] = {
            {kRowTalkEnded, &OnTalkEndedPre, &OnTalkEndedPost},
            {kRowRepeated, &OnRepeatedPre, &OnRepeatedPost}, {kRowGive, &OnGivePre, &OnGivePost},
            {kRowGoodbye, &OnGoodbyePre, nullptr},     {kRowRocket, nullptr, &OnRocketPost},
            {kRowSpawner, nullptr, &OnSpawnerPost},    {kRowAngryBegin, nullptr, &OnAngryBeginPost},
            {kRowSpeak, &OnSpeakPre, nullptr}};
        int i = 0, taken = 0;
        for (const auto& w : watches) taken += sg::WatchName(w.row, kTag + i++, w.pre, w.post) ? 1 : 0;
        if (taken == i) UE_LOGI("easter_sync: the Easter event is watched (%d bodies)", taken);
        else UE_LOGE("easter_sync: only %d of %d watches were taken", taken, i);
    }
    if (!g_waiting.empty())
        if (void* const bunny = CopyOf(g_waitingFor))
            for (const Step s : std::exchange(g_waiting, {})) Apply(bunny, s);
    if (g_replyEndsAt && N::NowMs() >= g_replyEndsAt) {
        g_replyEndsAt = 0;
        void* const bunny = Is(N::Role::Client) ? TheBunny() : nullptr;
        if (bunny && !B::CollectedEggs(bunny))
            for (const Talk t : {Talk::GotReply, Talk::ExistsReply}) B::StopTalk(bunny, t);
    }
}

void QueueConnectBroadcastForSlot(int slot) {
    if (!Is(N::Role::Host)) return;
    for (void* angry : B::AngryBunnies()) ServeAngry(angry);   // the records went with the last guest
    void* const bunny = TheBunny();
    if (!bunny) return;
    const auto tell = [&](Step s) {
        N::EventCuePayload p{};
        if (!CueOf(s, bunny, p)) return;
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
        // This zone's own animation: its blasts are the host's (coop/world/explosion_sync) and the bunny it ends in
        // is refused its birth.
        void* const zone = B::Zone();
        const bool ran = zone && ue_wrap::component_calls::CallParamlessNamed(zone, L"PlayAnimation");
        UE_LOGI("easter_sync: the host's rocket shown here (ran=%d)", ran ? 1 : 0);
        return true;
    }
    // The bunny's id: a whole one in the host's range before it is cast.
    if (!std::isfinite(p.y) || p.y != std::floor(p.y) || p.y < 1.f || p.y >= static_cast<float>(EL::kHostRangeSize))
        return true;
    const uint32_t eid = static_cast<uint32_t>(p.y);
    if (eid != g_waitingFor) g_waiting.clear();   // steps of another bunny
    g_waitingFor = eid;
    if (void* const bunny = g_waiting.empty() ? CopyOf(eid) : nullptr) {
        Apply(bunny, s);
    } else if (g_waiting.size() < static_cast<size_t>(Step::Count)) {
        g_waiting.push_back(s);
    }
    return true;
}

void OnMirrorsEnding() {
    for (void* b : B::Bunnies())
        if (WA::IsMirroredActor(b)) B::WriteFlags(b, B::SpawnedEggs(b), true);
}

void OnDisconnect() {
    g_waiting.clear();
    g_waitingFor = 0;
    g_leaving.Reset();
    g_replyEndsAt = 0;
    g_asked = -1;
    g_devHeld = 0;
    g_devFar = false;
    g_session = nullptr;
}

void DevHold(Step s, bool held) {
    if (held)
        g_devHeld |= Bit(s);
    else
        g_devHeld &= ~Bit(s);
}

void DevFar(bool on) { g_devFar = on; }

}  // namespace coop::easter_sync
