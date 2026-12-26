// coop/dev/erie_drill_turn.cpp -- the Erie drill's feed-turn arm: after eating, does the host's Erie face the guest who fed
// it. See coop/dev/erie_drill.h.
//
// The client walks by the director to a side of its mirrored Erie at least 60 degrees round from where the host's player
// stands, seen from the Erie, takes a cheese and feeds it. The host's Erie turns to player 0 inside its own body, which the
// host answers with the feeder's puppet. The host sends its Erie's yaw once it has run; the client judges at the end of the
// eat montage on its copy: both yaws point at the guest within 10 degrees.

#include "erie_drill_detail.h"

#include "coop/dev/director/director.h"
#include "coop/dev/drill_hand.h"
#include "coop/net/session.h"
#include "coop/player/hand_carry.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/props/prop_act_erie.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"

#include <cmath>
#include <memory>

namespace coop::dev::erie_drill::detail {

namespace E  = ue_wrap::engine;
namespace R  = ue_wrap::reflection;
namespace PE = coop::prop_act_erie;

namespace {

constexpr float kApartDeg = 60.f;     // the guest stands at least this far round from the host, seen from the Erie
constexpr float kFacingDeg = 10.f;    // the Erie faces the guest
constexpr float kStandCm = 180.f;     // the goal's distance from the Erie
constexpr float kReachCm = 60.f;      //   and how near it the walk ends
constexpr float kActDistCm = 250.f;   // a press from no farther than this is well inside the family's reach
constexpr int kWalkDeadlineS = 120;
constexpr int kWalks = 6;             // the Erie wanders: walked after again when it has moved off
constexpr float kRad = 0.01745329252f;

int Feed() { return static_cast<int>(PE::Op::Feed); }

float BearingDeg(const ue_wrap::FVector& from, const ue_wrap::FVector& to) {
    return std::atan2(to.Y - from.Y, to.X - from.X) / kRad;
}

void* HostsPuppet() {
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(0);
    return rp ? rp->GetActor() : nullptr;
}

// ---- the host's half ----

enum class HS { Start, WaitNamed, WaitRun, WaitIdle, WaitVerdict };
HS g_h = HS::Start;
Wait g_hostWait;
uint32_t g_hostEid = 0;

void HostGo(HS s) {
    g_h = s;
    g_hostWait.Start();
}

// ---- the client's half ----

enum class CSt { WaitReady, WaitWord, Walk, Hand, WaitReply, WaitMeal, Done };
CSt g_c = CSt::WaitReady;
Wait g_clientWait;
std::shared_ptr<coop::director::BackgroundWalk> g_walk;
uint32_t g_eid = 0;
int g_walks = 0;
uint32_t g_asked = 0, g_replies = 0;
Meal g_meal;

void ClientGo(CSt s) {
    g_c = s;
    g_clientWait.Start();
}

// How this player stands to the Erie: its distance, and how far round from the host's player, seen from the Erie.
bool Stands(void* me, void* copy, float& dist, float& round) {
    ue_wrap::FVector erie{}, mine{}, hosts{};
    void* const host = HostsPuppet();
    if (!host || !E::TryGetActorLocation(copy, erie) || !E::TryGetActorLocation(me, mine) ||
        !E::TryGetActorLocation(host, hosts))
        return false;
    dist = std::hypot(mine.X - erie.X, mine.Y - erie.Y, mine.Z - erie.Z);
    round = YawOff(BearingDeg(erie, mine), BearingDeg(erie, hosts));
    return true;
}

void StartWalk(void* copy) {
    ue_wrap::FVector erie{}, hosts{};
    void* const host = HostsPuppet();
    if (!host || !E::TryGetActorLocation(copy, erie) || !E::TryGetActorLocation(host, hosts))
        return Invalid("the Erie's place or the host's did not read");
    if (++g_walks > kWalks) return Invalid("no walk left this player near the Erie and round from the host");
    const float turns[] = {120.f, -120.f, 180.f};
    const float yaw = (BearingDeg(erie, hosts) + turns[(g_walks - 1) % 3]) * kRad;
    const ue_wrap::FVector goal{erie.X + kStandCm * std::cos(yaw), erie.Y + kStandCm * std::sin(yaw), erie.Z};
    g_walk = coop::director::StartBackgroundWalk(goal, kReachCm, kWalkDeadlineS, false, copy);
    if (!g_walk) return Invalid("the walk to the Erie's side did not start");
    Fact("walking to the Erie's side by the director, walk %d", g_walks);
    ClientGo(CSt::Walk);
}

// The feed, pressed once this player stands near the Erie and round from the host.
void Press(void* me, void* copy, void* held) {
    ue_wrap::ParamFrame pf(R::FindDispatchFunctionCached(R::ClassOf(copy), L"playerUsedOn"));
    g_asked = PE::dev::Read().asked[Feed()];
    g_replies = PE::dev::Read().replies[Feed()];
    if (!pf.valid() || !pf.Set<void*>(L"player", me) || !pf.Set<void*>(L"holdObject", held) || !ue_wrap::Call(copy, pf))
        return Invalid("the feed on the mirror did not dispatch");
    if (PE::dev::Read().asked[Feed()] == g_asked) return Fail("the feed of the mirrored Erie asked nothing of the host");
    ClientGo(CSt::WaitReply);
}

// The meal over: where each Erie faces, against where the guest stands.
void Judge(void* me, void* copy) {
    uint32_t word = 0;
    ue_wrap::FVector erie{}, mine{};
    ue_wrap::FRotator turn{};
    if (!DataWord(1, word) || !E::TryGetActorLocation(copy, erie) || !E::TryGetActorLocation(me, mine) ||
        !E::TryGetActorRotation(copy, turn))
        return Invalid("the yaws to judge did not read");
    const float toGuest = BearingDeg(erie, mine);
    const float hosts = YawOff(static_cast<float>(Unsigned(word)), toGuest), copys = YawOff(turn.Yaw, toGuest);
    Fact("after the meal the Erie's yaw is %.0f degrees off the guest on the host, %.0f on this copy", hosts, copys);
    if (hosts > kFacingDeg || copys > kFacingDeg)
        return Fail("after the meal the Erie faces %.0f degrees off the guest who fed it on the host, %.0f on this copy",
                    hosts, copys);
    Pass("the Erie turned to the guest who fed it, on both");
}

}  // namespace

void TurnHostTick(coop::net::Session& s) {
    switch (g_h) {
    case HS::Start:
        if (!HostMayStart(s)) return;
        if (CountLiving().all > 0) return Invalid("the host's world already holds an Erie");
        if (!LayProp(L"prop_erieHold_C")) return Invalid("the Erie hold did not spawn");
        HostGo(HS::WaitNamed);
        return;
    case HS::WaitNamed: {
        const Counted n = CountLiving();
        if (!n.eid) {
            g_hostWait.Late("nothing with an element id stood where it was laid");
            return;
        }
        g_hostEid = n.eid;
        Say(s, kData | g_hostEid);
        Fact("named eid %u to the client", g_hostEid);
        return HostGo(HS::WaitRun);
    }
    case HS::WaitRun: {
        if (PE::dev::Read().ran[Feed()] == 0) {
            g_hostWait.Late("the guest's feed never ran on the host's Erie", kBoundMs * 4);
            return;
        }
        void* const erie = MirrorOf(g_hostEid, kErieType);
        ue_wrap::FRotator turn{};
        if (!erie || !E::TryGetActorRotation(erie, turn)) return Invalid("the host's Erie did not read after the feed");
        Say(s, kData | Signed(static_cast<int>(std::lround(turn.Yaw))));
        Say(s, kActed);
        Fact("the guest's feed ran; the Erie's yaw is %.0f", turn.Yaw);
        return HostGo(HS::WaitIdle);
    }
    case HS::WaitIdle: {
        void* const erie = MirrorOf(g_hostEid, kErieType);
        if (!erie) return Invalid("the host's Erie is gone during its meal");
        if (Eating(erie)) {
            g_hostWait.Late("the host's Erie never finished eating");
            return;
        }
        Say(s, kAgain);
        return HostGo(HS::WaitVerdict);
    }
    case HS::WaitVerdict:
        g_hostWait.Late("the client never said its verdict", kBoundMs * 2);
        return;
    }
}

void TurnClientTick(coop::net::Session&) {
    void* const me = coop::players::Registry::Get().Local();
    if (!me || !R::IsLive(me)) return;
    if (g_c == CSt::WaitReady) {
        if (!ClientMayStart()) return;
        Fact("in the host's world");
        return ClientGo(CSt::WaitWord);
    }
    if (g_c == CSt::Done) return;
    if (g_c == CSt::WaitWord) g_eid = NamedEid();
    void* const copy = g_eid ? MirrorOf(g_eid, kErieType) : nullptr;
    if (!copy) {
        if (g_c != CSt::WaitWord) return Invalid("the mirrored Erie left this client's world");
        g_clientWait.Late("the host's Erie never stood here as a mirror", kBoundMs * 2);
        return;
    }
    if (g_c >= CSt::WaitReply) g_meal.Sample(copy);
    switch (g_c) {
    case CSt::WaitWord:
        if (!HostsPuppet()) {
            g_clientWait.Late("the host's player never stood here");
            return;
        }
        return StartWalk(copy);
    case CSt::Walk: {
        if (g_walk && g_walk->state.load() == 0) {
            g_clientWait.Late("the walk to the Erie's side never ended",
                              static_cast<uint64_t>(kWalkDeadlineS) * 1000 + 30000);
            return;
        }
        float dist = 0.f, round = 0.f;
        if (!Stands(me, copy, dist, round)) return Invalid("where this player stands to the Erie did not read");
        if (dist > kActDistCm || round < kApartDeg) return StartWalk(copy);
        if (!coop::dev::drill_hand::TakeIntoHandNow(L"cheese", L"prop_food_cheese_C"))
            return Invalid("a cheese did not come into the guest's hand");
        return ClientGo(CSt::Hand);
    }
    case CSt::Hand: {
        void* const held = coop::hand_carry::LocalHeld();
        if (!held) {
            g_clientWait.Late("the cheese never stood in the guest's hand");
            return;
        }
        float dist = 0.f, round = 0.f;
        if (!Stands(me, copy, dist, round)) return Invalid("where this player stands to the Erie did not read");
        if (dist > kActDistCm || round < kApartDeg) return StartWalk(copy);
        Fact("feeding from %.0f cm, %.0f degrees round from the host's player", dist, round);
        return Press(me, copy, held);
    }
    case CSt::WaitReply:
        if (PE::dev::Read().replies[Feed()] == g_replies) {
            g_clientWait.Late("the host never answered the feed");
            return;
        }
        if (!PE::dev::Read().lastEaten) return Invalid("the host's Erie did not eat the guest's cheese");
        return ClientGo(CSt::WaitMeal);
    case CSt::WaitMeal:
        if (Heard(kActed) && g_meal.played && !g_meal.playing) {
            g_c = CSt::Done;
            return Judge(me, copy);
        }
        if (Heard(kAgain) && !g_meal.played) return Fail("the copy never played the meal the host's Erie finished");
        g_clientWait.Late("the copy's meal never ended", kBoundMs * 2);
        return;
    case CSt::WaitReady:
    case CSt::Done:
        return;
    }
}

void TurnOnDisconnect() {
    if (g_walk) coop::director::CancelBackgroundWalk(*g_walk);
    g_walk.reset();
}

}  // namespace coop::dev::erie_drill::detail
