// coop/dev/sleep_events_drill_guest.cpp -- see coop/dev/sleep_events_drill.h. A guest: the host's words taken in order,
// one at a time, each a thing this player does or judges, its answer said back.

#include "sleep_events_drill_detail.h"

#include "coop/dev/director/director.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/death_revive.h"
#include "coop/player/sleep_sync.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"
#include "coop/world/shared_births.h"
#include "coop/world/sleep_events.h"

#include "ue_wrap/actors/sleep.h"
#include "ue_wrap/actors/vitals.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/engine/engine_player_verbs.h"

#include <windows.h>

#include <cstring>

namespace coop::dev::sleep_events_drill::detail {
namespace {

namespace E   = ue_wrap::engine;
namespace SE  = coop::sleep_events;
namespace SLP = ue_wrap::sleep;
namespace V   = ue_wrap::vitals;

constexpr const wchar_t* kDream = L"dream_dreambase_C";

// What the guest is doing; Idle takes the host's next word.
enum class Task : uint8_t { Idle, Resting, Dreaming, Killing, Reviving };

Task             g_task = Task::Idle;
uint64_t         g_since = 0;      // the start of the task
bool             g_certain = false;
bool             g_here = false;   // said once: in the host's world
Rest             g_rest;
ue_wrap::FVector g_at{};           // the event's place, as the host says it

void Begin(Task task) {
    g_task = task;
    g_since = ::GetTickCount64();
}

// What the join brought of the class a wake event is: the copy must have been refused, and none may stand.
void JudgeCopy(const wchar_t* cls) {
    const uint32_t refused = coop::shared_births::RefusalsOf(cls);
    const int stands = CountOf(cls);
    if (stands > 0) return Fail("its own copy of the %ls stands (%u refused)", cls, refused);
    if (refused == 0) return Invalid("the save brought no copy of the %ls", cls);
    Fact("the join's %ls was refused (%u) and none stands", cls, refused);
    Say(Word::kCopyRefused, refused);
}

// The dream arm's join: the save's own dreamer refused, and the host's told by the join replay alone.
void JudgeDreamer() {
    constexpr const wchar_t* kDreamer = L"dreamer_dreambase_C";
    const uint32_t refused = coop::shared_births::RefusalsOf(kDreamer);
    const int stands = CountOf(kDreamer);
    if (stands > 0) return Fail("its own copy of the dreamer stands (%u refused)", refused);
    if (refused == 0) return Invalid("the save brought no copy of the dreamer");
    if (!SE::DevRead().waitingHere) return Fail("the join did not tell the waiting dreamer");
    Fact("the join told the waiting dreamer, and the save's copy was refused");
    Say(Word::kDreamerHeld);
}

// A claim the game never asked for: this player is awake, with no nightmare.
void SendAwakeClaim() {
    coop::net::DreamerPayload p{};
    p.waiting = 1;
    const char* const name = "dream_dreambase_C";
    p.dream.len = static_cast<uint8_t>(std::strlen(name));
    std::memcpy(p.dream.data, name, p.dream.len);
    Sess()->SendReliable(coop::net::ReliableKind::DreamerClaim, &p, sizeof(p));
    Fact("a claim sent while awake");
    Say(Word::kClaimed);
}

void StartRest(void* me, bool certain) {
    if (!g_rest.Start(me)) return;
    g_certain = certain;
    Begin(Task::Resting);
}

void Handle(Word w, int32_t value, void* me) {
    switch (w) {
    case Word::kAtX: g_at.X = static_cast<float>(value); return;
    case Word::kAtY: g_at.Y = static_cast<float>(value); return;
    case Word::kAtZ: g_at.Z = static_cast<float>(value); return;
    case Word::kEnded:
        Fact("the host said the verdict -- this peer stops");
        return Stop();
    case Word::kReady:
        if (CurrentArm() == Arm::Dream) return JudgeDreamer();
        return JudgeCopy(CurrentArm() == Arm::Two ? L"event_arirTreehouseSleep_C" : L"bedEvent_C");
    case Word::kSleep: return StartRest(me, false);
    case Word::kDreamNow: return StartRest(me, true);
    case Word::kRestNoBed:
        V::Write(V::Field::Sleep, kNeed);
        if (!SLP::CallSleepBedless()) return Invalid("the rest in no bed did not run");
        Fact("rests in no bed");
        return Say(Word::kSlept);
    case Word::kKill: return Begin(Task::Killing);
    case Word::kWake:
        Fact("wakes (ran=%d)", GmCall(L"wakeup") ? 1 : 0);
        return;
    case Word::kCheckOwnBed: {
        void* const bed = g_rest.bed.Get();
        ue_wrap::FVector at{};
        if (!bed || !LocationOf(bed, at)) return Invalid("the bed this player slept in does not read");
        if (DistanceCm(at, g_at) > kLandedCm)
            return Fail("this player's own bed stands %.0f cm from the event's place", DistanceCm(at, g_at));
        Fact("its own bed stands at the event's place");
        return Say(Word::kBedHere);
    }
    case Word::kCheckAnyBed: {
        for (void* bed : SLP::Beds()) {
            if (!StandsAt(bed, g_at)) continue;
            Fact("a bed stands at the event's place");
            return Say(Word::kBedHere);
        }
        return Fail("no bed stands at the event's place on this screen");
    }
    case Word::kHostDreamt:
        if (SE::DevRead().waitingHere) return Fail("the end of the dreamer the host dreamed was never told");
        Fact("the dreamer is gone here");
        return Say(Word::kGoneHeld);
    case Word::kClaimAwake: return SendAwakeClaim();
    default: return;
    }
}

// A death the revive can answer: the game's own kill, which leaves the health (a killer wisp's), and the revive armed.
void TickKilling(void* me) {
    bool invinc = true;
    if (!coop::net_pump::IsWorldSettled() || coop::death_revive::ArmReadyAfterPawnMs() < 0 ||
        !E::ReadMainPlayerStartInvinc(me, invinc) || invinc)
        return;
    float health = 0.f;
    bool ragdoll = false, dead = false;
    if (!E::InvokeMainPlayerKill(me) || !E::ReadMainPlayerRagdollState(me, ragdoll, dead) || !dead ||
        !V::Read(V::Field::Health, &health) || health <= 0.f)
        return Invalid("the game's own kill did not leave a dead player with health above 0");
    Fact("killed asleep, health %.0f", static_cast<double>(health));
    Begin(Task::Reviving);
}

void TickDreaming() {
    V::Write(V::Field::Sleep, kNeed);  // a rest runs the need at the game's 20 and would end before the roll 25 s in
    if (!SLP::IsDreaming()) {
        if (!SLP::IsSleeping() && !coop::sleep_sync::LocalInBed()) return Invalid("the rest ended before its roll");
        return;
    }
    if (CountOf(kDream) == 0)
        return Fail("this nightmare is not the host's waiting dream (claimed %u, held %d)", SE::DevRead().dreamsClaimed,
                    SE::DevRead().waitingHere ? 1 : 0);
    Fact("dreams the host's waiting dream");
    Say(Word::kDreamt);
    Begin(Task::Idle);
}

}  // namespace

void GuestTick() {
    void* const me = Me();
    if (!me || !coop::net_pump::HasAnnouncedWorldReady() ||
        coop::join_progress::CurrentPhase() != coop::join_progress::Phase::Idle)
        return;
    if (!g_here) {
        g_here = true;
        Fact("in the host's world");
    }
    if (g_task != Task::Idle && ::GetTickCount64() - g_since > kBoundMs)
        return Invalid("this guest's step did not end within %llu s", static_cast<unsigned long long>(kBoundMs / 1000));
    switch (g_task) {
    case Task::Idle: {
        Word w;
        int32_t value = 0;
        while (g_task == Task::Idle && !Ended() && NextWord(w, value)) Handle(w, value, me);
        return;
    }
    case Task::Resting: {
        const int slept = g_rest.Tick(g_certain);
        if (slept != 1) return;
        if (g_certain) return Begin(Task::Dreaming);
        Say(Word::kSlept);
        return Begin(Task::Idle);
    }
    case Task::Dreaming: return TickDreaming();
    case Task::Killing: return TickKilling(me);
    case Task::Reviving: {
        bool ragdoll = false, dead = false;
        if (!E::ReadMainPlayerRagdollState(me, ragdoll, dead) || ragdoll || dead) return;
        Fact("revived");
        Say(Word::kRevived);
        return Begin(Task::Idle);
    }
    }
}

void GuestReset() {
    g_rest.Cancel();
    g_task = Task::Idle;
}

}  // namespace coop::dev::sleep_events_drill::detail
