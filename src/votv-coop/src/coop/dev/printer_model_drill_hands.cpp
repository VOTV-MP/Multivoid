// coop/dev/printer_model_drill_hands.cpp -- both peers' hands on one printed object, the end of the printer model drill's late
// arm. The peers take turns, each at the other's word:
//   the guest holds, the host's grab is let go, the guest lets go, the host takes it;
//   the host holds, the guest's grab is let go, the host lets go, the guest takes it and lets go;
//   it rests, and the guest's copy lies where the host's does;
//   both, aimed, grab at one instant: both hands take it, the host's word leaves it in one, and the other's copy follows
//   the holder's slot;
//   the guest takes it once more and keeps it, for the host to put the guest out of the game (host_late). Run with net.fakelag_ms: without it one hold arrives before the other's grab, which the game then
//   refuses by itself (a copy another hand moves does not simulate), and the race says INVALID.
// Who holds is the player's own grab (director Grabbing) and the drive on the copy (remote_prop DrivingSlotOf).

#include "printer_model_drill_detail.h"

#include "coop/dev/director/aimed_grab.h"
#include "coop/dev/director/director.h"
#include "coop/player/players_registry.h"
#include "coop/player/roster.h"
#include "coop/props/remote_prop.h"

#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_attach.h"
#include "ue_wrap/engine/engine_mainplayer.h"

#include <windows.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <optional>
#include <string>

namespace coop::dev::printer_model_drill::detail {

namespace D = coop::director;
namespace E = ue_wrap::engine;

namespace {

constexpr float kReachCm = 150.f;
constexpr float kRestCm = 5.f;
constexpr float kStillCmS = 2.f;
constexpr uint64_t kGoLeadMs = 9000;   // the go line may wait for the chat budget; both have heard the instant by then
constexpr uint64_t kRaceMs = 3000;     // from the instant to this player's hand on it

// A turn's steps. `Take` must end in the hand, `Try` must not; each walks up first.
enum class T { Near, Take, Hold, Wait, Try, Rest, Place, Aim, Go, Race, Done };
T g_t = T::Near;
int g_turn = 0;
bool g_said = false;
bool g_lost = false;                   // the race: this player's hand had it and lost it
bool g_tookSaid = false, g_bothSaid = false;
bool g_took = false;                   // this player's hand held the object at some tick of the try or the race
int g_ticks = 0;
uint64_t g_goMs = 0;
std::shared_ptr<D::BackgroundWalk> g_walk;
std::optional<D::AimedGrab> g_grab;
uint32_t g_object = 0;

bool Host() { return coop::roster::LocalIsHost(); }
void* Me() { return coop::players::Registry::Get().Local(); }
int OtherSlot() { return Host() ? 1 : 0; }

uint64_t WallMs() {   // both games run on one machine
    FILETIME ft;
    ::GetSystemTimeAsFileTime(&ft);
    return ((static_cast<uint64_t>(ft.dwHighDateTime) << 32) | ft.dwLowDateTime) / 10000ull;
}

void TGo(T t) {
    g_t = t;
    g_ticks = 0;
    g_said = false;
    g_took = g_lost = g_tookSaid = g_bothSaid = false;
    g_grab.reset();
    Go();
}

std::string Word(const char* what, int turn) { return std::string("hand-") + what + std::to_string(turn); }

// This player stands within reach of the object. False while it walks, and with INVALID said.
bool Near(void* obj) {
    void* const me = Me();
    ue_wrap::FVector at{}, mine{};
    if (!me || !E::TryGetActorLocation(obj, at) || !E::TryGetActorLocation(me, mine)) return false;
    if (g_walk) {
        const int state = g_walk->state.load();
        if (state == 0) {
            Late("the walk to the printed object never ended");
            return false;
        }
        g_walk.reset();
        if (state == 2) {
            Invalid("the walk to the printed object did not reach it");
            return false;
        }
        return true;
    }
    if (std::hypot(at.X - mine.X, at.Y - mine.Y) <= kReachCm) return true;
    g_walk = D::StartBackgroundWalk(at, kReachCm - 20.f, 60, false, obj);
    return false;
}

void LetGo(void* obj) {
    if (void* const me = Me()) E::ReleaseMainPlayerGrabIfHolding(me, obj);
}

// Turns 1, 3 and 4 are the guest's to take, 2 the host's; the other peer tries in turns 1 and 2.
bool Mine(int turn) { return Host() == (turn == 2); }

void NextTurn() {
    ++g_turn;
    if (g_turn > 3) {
        TGo(T::Rest);
        return;
    }
    TGo(Mine(g_turn) ? T::Take : (g_turn == 3 ? T::Wait : T::Try));
}

void Take(void* obj) {
    if (!g_grab) {
        // The other's let-go has arrived: no drive of its hand is on this copy.
        if (coop::remote_prop::DrivingSlotOf(obj) >= 0) {
            Late("the other player's hold never ended here");
            return;
        }
        if (++g_ticks < kSettleTicks || !Near(obj)) return;
        Fact("turn %d: taking the object, its collision is %d (3 query and physics, 2 physics alone)", g_turn,
             E::GetActorRootCollisionEnabled(obj));
        g_grab.emplace(Me(), obj);
        return;
    }
    const D::GrabState g = g_grab->Tick();
    if (g == D::GrabState::Working) {
        Late("the grab never ended");
        return;
    }
    if (g == D::GrabState::Failed) {
        const int collision = E::GetActorRootCollisionEnabled(obj);
        if (collision != 1 && collision != 3)
            Fail("turn %d: no hand can take the object here, its collision is %d after the other player let go", g_turn, collision);
        else if (g_grab->NoAim()) Invalid("turn %d: no aim took the object: %s", g_turn, g_grab->Why());
        else Fail("turn %d: the object did not come into the hand: %s", g_turn, g_grab->Why());
        return;
    }
    TGo(T::Hold);
}

// In the hand, for as long as the other tries.
void Hold(void* obj) {
    if (D::Grabbing(Me()) != obj) {
        Fail("turn %d: the holder lost the object%s", g_turn, g_said ? " while the other player tried" : "");
        return;
    }
    if (!g_said) {
        if (++g_ticks < kSettleTicks) return;
        g_said = true;
        Say(Word("held", g_turn));
        return;
    }
    if (g_turn == 4) return;   // the guest's last hold, which only its leaving ends
    if (g_turn < 3 && !Seen(Word("refused", g_turn))) {
        Late("the other player never tried");
        return;
    }
    LetGo(obj);
    Fact("turn %d: held through the other's grab, let go now", g_turn);
    Say(Word("free", g_turn));
    NextTurn();
}

void Try(void* obj) {
    if (!g_grab) {
        if (!Seen(Word("held", g_turn)) || coop::remote_prop::DrivingSlotOf(obj) != OtherSlot()) {
            Late("the other player's hold never drove this copy");
            return;
        }
        if (Near(obj)) g_grab.emplace(Me(), obj);
        return;
    }
    g_took = g_took || D::Grabbing(Me()) == obj;
    if (g_ticks == 0 && g_grab->Tick() == D::GrabState::Working) {
        Late("the try never ended");
        return;
    }
    if (g_ticks == 0 && !g_grab->ChainUse()) {
        Invalid("turn %d: the try never pressed: %s", g_turn, g_grab->Why());
        return;
    }
    if (++g_ticks < kSettleTicks) return;
    if (D::Grabbing(Me()) == obj) {
        Fail("turn %d: both players hold the object", g_turn);
        return;
    }
    if (coop::remote_prop::DrivingSlotOf(obj) != OtherSlot()) {
        Fail("turn %d: the holder's hold ended here after a refused grab", g_turn);
        return;
    }
    Fact("turn %d: this player's grab %s, slot %d still holds", g_turn, g_took ? "took it and was let go" : "never took it",
         OtherSlot());
    Say(Word("refused", g_turn));
    TGo(T::Wait);
}

// The host says where it lies once it is still; the guest's copy must lie there too.
void Settle(void* obj) {
    ue_wrap::FVector lin{}, ang{}, at{};
    if (!Host()) {
        TGo(T::Place);
        return;
    }
    if (!E::GetActorRootPhysicsVelocity(obj, lin, ang) || !E::TryGetActorLocation(obj, at)) return;
    const float speed = std::sqrt(lin.X * lin.X + lin.Y * lin.Y + lin.Z * lin.Z);
    g_ticks = speed <= kStillCmS ? g_ticks + 1 : 0;
    if (g_ticks < 3 * kSettleTicks) {
        Late("the object never came to rest on the host");
        return;
    }
    char line[120];
    std::snprintf(line, sizeof(line), "rest %.1f %.1f %.1f", at.X, at.Y, at.Z);
    Say(line);
    TGo(T::Aim);
}

void Place(void* obj) {
    std::string rest;
    ue_wrap::FVector at{};
    if (!Rest("rest ", &rest) || !E::TryGetActorLocation(obj, at)) {
        Late("the host never said where the object rests");
        return;
    }
    char* end = nullptr;
    const float x = std::strtof(rest.c_str(), &end), y = std::strtof(end, &end), z = std::strtof(end, &end);
    const float off = std::sqrt((at.X - x) * (at.X - x) + (at.Y - y) * (at.Y - y) + (at.Z - z) * (at.Z - z));
    if (off > kRestCm) {
        if (++g_ticks > kFollowTicks) Fail("the object rests %.1f cm from the host's place here", off);
        return;
    }
    Fact("the object rests %.1f cm from the host's place", off);
    TGo(T::Aim);
}

// Aimed and held there; a trace that drifts off aims again.
bool Aimed(void* obj) {
    if (!g_grab) {
        if (!Near(obj)) return false;
        g_grab.emplace(Me(), obj);
        g_grab->HoldAtAim();
    }
    if (g_grab->Aimed() && E::ReadMainPlayerHitActor(Me()) != obj) g_grab->Reaim();
    if (!g_grab->Aimed() && g_grab->Tick() == D::GrabState::Failed) {
        Invalid("the race: no aim took the object: %s", g_grab->Why());
        return false;
    }
    return g_grab->Aimed();
}

void Aim(void* obj) {
    const bool aimed = Aimed(obj);
    if (Ended()) return;
    if (aimed && !g_said) {
        g_said = true;
        Say(Host() ? "race-h" : "race-c");
    }
    std::string go;
    if (Host() && g_said && Seen("race-c")) {
        g_goMs = WallMs() + kGoLeadMs;
        Say("race-go " + std::to_string(g_goMs));
        g_t = T::Go;
        Go();
    } else if (!Host() && Rest("race-go ", &go)) {
        g_goMs = std::strtoull(go.c_str(), nullptr, 10);
        g_t = T::Go;
        Go();
    } else Late("both players never aimed at the object");
}

void AtGo(void* obj) {
    const bool aimed = Aimed(obj);
    if (Ended() || WallMs() < g_goMs) return;
    if (!aimed) {
        Invalid("the race: the aim was off the object at the instant");
        return;
    }
    g_grab->Fire();
    g_t = T::Race;
    g_said = g_lost = g_tookSaid = g_bothSaid = false;
    g_ticks = 0;
    Go();
}

// Read by what happens, never by when: a hand that lost it says so, and that its copy follows the other's hand once it does;
// the hand that still has it then has it alone. Both lost it: FAIL. Neither did: the guest, once the host's word that both had it is here,
// and the host's refusal before it, still holds it some ticks later: FAIL. No copy follows: INVALID at the bound.
void Race(void* obj) {
    const D::GrabState g = g_grab->Tick();
    const bool holds = D::Grabbing(Me()) == obj;
    g_took = g_took || holds;
    if (g == D::GrabState::Failed && !g_grab->ChainUse()) {
        Invalid("the race: this player's grab never pressed");
        return;
    }
    if (!g_took) {
        if (WallMs() >= g_goMs + kRaceMs)
            Invalid("the race: this player's hand never took the object, so the grabs did not cross (net.fakelag_ms?)");
        return;
    }
    const std::string me = Host() ? "h" : "c", other = Host() ? "c" : "h";
    if (!g_tookSaid) {
        g_tookSaid = true;
        Say(Host() ? "race-took-h" : "race-took-c");
    }
    if (Host() && holds && !g_bothSaid && Seen("race-took-c")) {   // the guest's hold came before its word, and was refused by now
        g_bothSaid = true;
        Say("race-both");
    }
    if (!Host() && holds && Seen("race-both") && !Seen("race-lost-h") && ++g_ticks > 3 * kSettleTicks) {
        Fail("after two grabs at one instant both players hold the object");
        return;
    }
    const int slot = coop::remote_prop::DrivingSlotOf(obj);
    if (!holds && !g_lost) {
        g_lost = true;
        Fact("the race: this player's hand took it and lost it, the copy is driven by slot %d", slot);
        Say("race-lost-" + me);
    }
    if (g_lost && Host() && Seen("race-lost-c")) {
        Fail("after two grabs at one instant no player holds the object");
        return;
    }
    if (g_lost && !g_said && slot == OtherSlot()) {
        g_said = true;
        Say("race-follows-" + me);
    }
    const bool won = holds && slot == -1 && Seen("race-follows-" + other);
    if (!Host() && won && !g_said) {
        g_said = true;
        Say("race-won-c");
    }
    if (!(Host() ? won || (g_said && Seen("race-won-c")) : Seen("race-ok"))) {
        Late("the race never left the object in one hand with the other's copy following");
        return;
    }
    LetGo(obj);
    if (Host()) {
        Fact("the race: the %s holds alone, and the other's copy follows", won ? "host" : "guest");
        Say("race-ok");
        TGo(T::Done);
    } else {
        g_turn = 4;
        TGo(T::Take);
    }
}

}  // namespace

bool HandsStep(uint32_t eid) {
    g_object = eid;
    void* const obj = ActorOfEid(eid);
    if (!obj || !Me()) {
        Late("the printed object is gone");
        return false;
    }
    switch (g_t) {
    case T::Near:
        if (!g_said && Near(obj)) {
            g_said = true;
            Say(Host() ? "near-h" : "near-c");
        }
        if (g_said && Seen(Host() ? "near-c" : "near-h")) NextTurn();
        else if (!Ended()) Late("the other player never came to the object");
        return false;
    case T::Take: Take(obj); return false;
    case T::Hold: Hold(obj); return false;
    case T::Try: Try(obj); return false;
    case T::Wait:
        if (Seen(Word("free", g_turn))) NextTurn();
        else Late("the holder never let go");
        return false;
    case T::Rest: Settle(obj); return false;
    case T::Place: Place(obj); return false;
    case T::Aim: Aim(obj); return false;
    case T::Go: AtGo(obj); return false;
    case T::Race: Race(obj); return false;
    case T::Done: return true;
    }
    return false;
}

void HandsCleanup() {
    if (g_walk) D::CancelBackgroundWalk(*g_walk);
    g_walk.reset();
    g_grab.reset();
    if (void* const obj = g_object ? ActorOfEid(g_object) : nullptr) LetGo(obj);
}

void ResetHands() {
    g_t = T::Near;
    g_turn = 0;
    g_said = false;
    g_ticks = 0;
    g_goMs = 0;
    g_took = g_lost = g_tookSaid = g_bothSaid = false;
    g_walk.reset();
    g_grab.reset();
    g_object = 0;
}

}  // namespace coop::dev::printer_model_drill::detail
