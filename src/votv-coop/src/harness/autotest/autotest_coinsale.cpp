// harness/autotest/autotest_coinsale.cpp -- TEST-ONLY: a client shoots a lump of coal with the coin gun. Its shot asks
// the host, which sells or refuses. The host says `rig: VERDICT coinsale PASS|FAIL|INVALID -- <arm>: ...` (a peer says
// its own measured failure at once), every FAIL ends the drill, every wait is an event, a bound says INVALID. What ends
// each arm in FAIL:
//   sold     the shot asks nothing, the gun says "Cannot sell", the answer is not a sale, the client's copy goes by its
//            own act, a coin is born on the client's machine, or the host's coal stays.
//   refused  the refused item is gone (red: the row coinsale_ask_off), the answer is not the store's refusal, the seller
//            is not told, or the second shot, after the drill lifts the refusal, does not sell it.
//   twice    two shots before the answer send other than one ask, or the gun says "Cannot sell" to either.
//   heldsale the host sells the coal it holds (red: the row coinsale_held_off), a coin is born, or the coal leaves its
//            hand or the client is not told somebody holds it. No shot: a guest's trace goes through its copy of a prop the
//            host holds, so no guest can aim at one and the host's check is for a race. With the gun in its hand the guest
//            sends the ask by the lane's own function.
// A step of the drill's own that did not happen (a shot that reached no sale, an ask not sent) is INVALID.

#include "harness/autotest.h"

#include "fixture_stage.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_hand.h"
#include "harness/autotest/meet.h"
#include "coop/items/coingun_sync.h"
#include "coop/net/protocol.h"
#include "coop/notice/hint_feed.h"
#include "coop/player/hand_item.h"
#include "coop/player/players_registry.h"
#include "coop/props/prop_echo_suppress.h"
#include "coop/world/world_actor_sync.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/world/economy.h"

#include <windows.h>

#include <cstdint>
#include <string>

// The HOST spawns the coal in front of the client's body; in heldsale in front of its own, and takes it into its hand. The
// client takes a gun into its own, turns its camera until its own trace is on the coal, and shoots by the gun's use verb
// (in heldsale it walks to the coal first and asks without aim or shot). How to run each arm, as mp.py arguments (give
// every run its own VOTVCOOP_CAN_DIR):
//   VOTVCOOP_RUN_COINSALE=1 VOTVCOOP_CAN_DIR=<folder> mp.py smoke --done-marker "rig: VERDICT coinsale PASS" --duration 600
//   sold      as above
//   refused   VOTVCOOP_COINSALE_ARM=refused  and  --host-config coinsale_refuse_all=1; its red adds
//             --client-config coinsale_ask_off=1
//   twice     VOTVCOOP_COINSALE_ARM=twice
//   heldsale  VOTVCOOP_COINSALE_ARM=heldsale; its red adds  --host-config coinsale_held_off=1

namespace harness::autotest {
namespace {

namespace PS = harness::autotest::peer_signal;
namespace R = ue_wrap::reflection;
namespace RV = coop::rig_verdict;
namespace fs = harness::autotest::fixture_stage;
namespace coin = coop::coingun_sync;

constexpr const char* kTag = "coinsale";
constexpr const wchar_t* kCoalPath = L"/Game/objects/prop_coal.prop_coal_C";
constexpr const wchar_t* kGunClass = L"prop_coingun_C";
constexpr const wchar_t* kCoinClass = L"baocoin_C";
constexpr float kCoinNearCm = 1000.f;   // a minted coin is thrown from the sold prop
constexpr const char* kStaysLine = "could not sell that, and the item stays";

std::string Arm() {
    const std::string arm = coop::config::ReadEnv("VOTVCOOP_COINSALE_ARM");
    return arm.empty() ? "sold" : arm;
}

struct Coins {
    int hosts = 0, own = 0;   // the host's mirrored coins, and coins this machine made
};

// The coins within kCoinNearCm of `at`.
Coins CoinsNear(const ue_wrap::FVector& at) {
    Coins c;
    fs::OnGameThread([&] {
        for (void* o : R::FindObjectsByClass(kCoinClass)) {
            ue_wrap::FVector l{};
            if (!R::IsLive(o) || R::NameStartsWith(R::NameOf(o), L"Default__") || !ue_wrap::engine::TryGetActorLocation(o, l))
                continue;
            const float dx = l.X - at.X, dy = l.Y - at.Y, dz = l.Z - at.Z;
            if (dx * dx + dy * dy + dz * dz > kCoinNearCm * kCoinNearCm) continue;
            ++(coop::world_actor_sync::IsMirroredActor(o) ? c.hosts : c.own);
        }
    });
    return c;
}

int Points() {
    int32_t p = -1;
    fs::OnGameThread([&] {
        if (!ue_wrap::economy::ReadPoints(&p)) p = -1;
    });
    return p;
}

// CLIENT: its hand takes a coin gun by the game's own hold.
bool TakeGun(void*& gun) {
    return fs::Wait("the coin gun in hand", 60, [&] {
        fs::OnGameThread([&] {
            void* me = coop::players::Registry::Get().Local();
            ue_wrap::engine::MainPlayerGrabState gs{};
            void* h = me && ue_wrap::engine::ReadMainPlayerGrabState(me, gs) ? gs.holdingActor : nullptr;
            if (h && R::IsLive(h) && R::ClassNameOf(h) == kGunClass) gun = h;
            else coop::dev::drill_hand::TakeIntoHandNow(L"coingun", kGunClass);
        });
        return gun != nullptr;
    });
}

// What the client's shots at the prop left (in heldsale, its ask), read in the task that fired them, before any answer can arrive.
struct Shot {
    coin::SaleSeen before, after;
    uint64_t seqBefore = 0;   // the hint feed's newest row
    bool ran = false;
    bool stands = false;      // the prop is still there
};

Shot Fire(void* gun, const fs::Target& t, int shots) {
    Shot s;
    fs::OnGameThread([&] {
        void* me = coop::players::Registry::Get().Local();
        s.before = coin::Sales();
        s.seqBefore = coop::hint_feed::NewestSeq();
        s.ran = me && R::IsLive(gun);
        for (int i = 0; i < shots && s.ran; ++i) {
            void* fn = R::FindDispatchFunctionCached(R::ClassOf(gun), L"playerHandUse_LMB");
            ue_wrap::ParamFrame f(fn);
            s.ran = fn && f.valid() && f.Set<void*>(L"player", me) && ue_wrap::Call(gun, f);
        }
        s.after = coin::Sales();
        s.stands = fs::FindProp(t) != nullptr;
    });
    return s;
}

// CLIENT, the arm heldsale: the ask of a sale of the prop, sent by the lane's own function with no shot, once the hand
// lane has announced the gun the host judges it against. False after a verdict.
bool AskOfHeld(const fs::Target& t, Shot& s) {
    if (!fs::Wait("the hand lane's announce of the gun", 60, [] {
            bool a = false;
            fs::OnGameThread([&] { a = coop::hand_item::OwnAnnounced(kGunClass); });
            return a;
        }))
        return false;
    fs::OnGameThread([&] {
        void* prop = fs::FindProp(t);
        s.before = coin::Sales();
        s.seqBefore = coop::hint_feed::NewestSeq();
        s.ran = coin::AskSaleOf(prop);
    });
    if (!s.ran) fs::Verdict(RV::Outcome::Invalid, "the ask of a sale of the held '%ls' was not sent", t.cls.c_str());
    return s.ran;
}

// The shots sent one ask and the gun said nothing of them. False after a verdict.
bool OneAsk(const Shot& s, int shots) {
    if (!s.ran) {
        fs::Verdict(RV::Outcome::Invalid, "the gun's playerHandUse_LMB did not run");
        return false;
    }
    const uint32_t asked = s.after.asked - s.before.asked;
    if (asked == 0) {
        if (s.stands)
            fs::Verdict(RV::Outcome::Invalid, "%d shot(s) at one prop asked nothing and it stands: no shot reached a sale of it",
                        shots);
        else
            fs::Verdict(RV::Outcome::Fail, "the refused item is gone: the shot sold it on the client and asked the host nothing");
        return false;
    }
    if (asked != 1) {
        fs::Verdict(RV::Outcome::Fail, "%d shot(s) at one prop sent %u asks, not one", shots, asked);
        return false;
    }
    if (s.after.muted - s.before.muted != static_cast<uint32_t>(shots)) {
        fs::Verdict(RV::Outcome::Fail, "%d shot(s) asked of the host, and the gun's \"Cannot sell\" was muted %u time(s)", shots,
                    s.after.muted - s.before.muted);
        return false;
    }
    return true;
}

// The answer to the ask of `s`, or the prop gone. False after a verdict.
bool Answered(const Shot& s, const fs::Target& t, coin::SaleSeen& seen) {
    return fs::Wait("the host's answer to the sale", fs::kStepSec, [&] {
        bool gone = false;
        fs::OnGameThread([&] {
            seen = coin::Sales();
            gone = fs::FindProp(t) == nullptr;
        });
        return seen.answered != s.before.answered || gone;
    });
}

// The sale of the prop of `copy` as the seller sees it. False after a verdict.
bool SoldHere(const Shot& s, const fs::Target& t, void* copy, const Coins& coins, int points) {
    coin::SaleSeen seen;
    if (!Answered(s, t, seen)) return false;
    if (seen.answered == s.before.answered) {
        fs::Verdict(RV::Outcome::Fail, "the item went before the host answered its sale");
        return false;
    }
    if (seen.lastCode != static_cast<uint8_t>(coop::net::CoinGunResultCode::Sold)) {
        fs::Verdict(RV::Outcome::Fail, "the host did not sell the item (answer %u)", seen.lastCode);
        return false;
    }
    bool byWire = false;
    if (!fs::Wait("the sold prop gone here", fs::kStepSec, [&] {
            bool gone = false;
            fs::OnGameThread([&] {
                gone = fs::FindProp(t) == nullptr;
                if (gone) byWire = coop::prop_echo_suppress::IsIncomingDestroy(copy);
            });
            return gone;
        }))
        return false;
    if (!byWire) {
        fs::Verdict(RV::Outcome::Fail, "the client's copy went by its own act, not by the host's destroy");
        return false;
    }
    Coins now;
    if (!fs::Wait("the host's coins here", fs::kStepSec, [&] {
            now = CoinsNear(t.at);
            return now.hosts > coins.hosts || Points() > points;
        }))
        return false;
    if (now.own != coins.own) {
        fs::Verdict(RV::Outcome::Fail, "%d coin(s) born on the seller's own machine", now.own - coins.own);
        return false;
    }
    UE_LOGI("coinsale: CLIENT sold for %d points; new near: %d of the host's coins, %d of its own", seen.lastPoints,
            now.hosts - coins.hosts, now.own - coins.own);
    return true;
}

void RunClient() {
    if (!fs::HostPuppetUp()) return;
    PS::Mark("client_ready");
    const std::string arm = Arm();
    fs::Target t;
    std::string text;
    if (!fs::WaitText("picked", text) || !fs::Decode(text, t)) return;
    if (!fs::Wait("the fixture's copy binds here", fs::kStepSec, [&] { return fs::StillThere(t); })) return;
    if (arm == "heldsale" && !meet::WalkToPoint(kTag, t.at, 150.f, "the coal the host holds")) {
        fs::Verdict(RV::Outcome::Invalid, "the client could not walk to the coal the host holds");
        return;
    }
    const bool heldsale = arm == "heldsale";
    void* gun = nullptr;
    if (!TakeGun(gun) || (!heldsale && !fs::AimAt(t))) return;
    void* copy = nullptr;
    fs::OnGameThread([&] { copy = fs::FindProp(t); });
    Coins coins = CoinsNear(t.at);
    int points = Points();
    const int shots = arm == "twice" ? 2 : 1;
    Shot s;
    if (heldsale) {
        if (!AskOfHeld(t, s)) return;
    } else {
        s = Fire(gun, t, shots);
        if (!OneAsk(s, shots)) return;
    }
    if (arm == "refused" || heldsale) {
        const auto refusal = heldsale ? coop::net::CoinGunResultCode::Held : coop::net::CoinGunResultCode::NotSellable;
        coin::SaleSeen seen;
        if (!Answered(s, t, seen)) return;
        bool same = false;
        fs::OnGameThread([&] { same = fs::FindProp(t) == copy; });
        if (!same) {
            fs::Verdict(RV::Outcome::Fail, "the refused item is gone");
            return;
        }
        if (seen.lastCode != static_cast<uint8_t>(refusal)) {
            fs::Verdict(RV::Outcome::Fail, "the host answered %u, not the refusal %u", seen.lastCode,
                        static_cast<unsigned>(refusal));
            return;
        }
        if (!fs::Wait("the seller reads the refusal", fs::kStepSec, [&] {
                int rows = 0;
                fs::OnGameThread([&] { rows = coop::hint_feed::CountEmitted(kStaysLine, s.seqBefore); });
                return rows > 0;
            }))
            return;
        PS::Mark("client_refused_ok");
        if (heldsale) {
            fs::Wait("the host's verdict", fs::kStepSec, [&] { return PS::Peek("host_done", text); });
            UE_LOGI("coinsale: DONE on client (%s arm)", arm.c_str());
            return;
        }
        if (!fs::Wait("the host lifted its refusal", fs::kStepSec, [&] { return PS::Peek("lifted", text); })) return;
        if (!fs::AimAt(t)) return;
        coins = CoinsNear(t.at);
        points = Points();
        s = Fire(gun, t, 1);
        if (!OneAsk(s, 1)) return;
    }
    if (!SoldHere(s, t, copy, coins, points)) return;
    PS::Mark("client_ok");
    fs::Wait("the host's verdict", fs::kStepSec, [&] { return PS::Peek("host_done", text); });
    UE_LOGI("coinsale: DONE on client (%s arm)", arm.c_str());
}

void RunHost() {
    const std::string arm = Arm();
    if (arm == "refused" && !coop::config::ResolveFlag(coop::config_registry::rows::coinsale_refuse_all)) {
        fs::Verdict(RV::Outcome::Invalid, "the host's row coinsale_refuse_all is off");
        return;
    }
    if (!fs::HostWorldUp() || !fs::Wait("the client", 480, [] { std::string s; return PS::Peek("client_ready", s); })) return;
    fs::Target t;
    const bool heldsale = arm == "heldsale";
    if (!fs::SpawnInFront(heldsale ? 0 : 1, kCoalPath, t) || (heldsale && !fs::HostTakes(t))) return;
    const Coins coins = CoinsNear(t.at);
    const int points = Points();
    PS::Mark("picked", fs::Encode(t));
    std::string text;
    if (heldsale) {
        if (!fs::WaitText("client_refused_ok", text)) return;
        const bool whole = fs::StillThere(t);
        const bool inHand = fs::HostHolds(t);
        const Coins now = CoinsNear(t.at);
        const int born = now.hosts + now.own - coins.hosts - coins.own;
        fs::Verdict(whole && inHand && born == 0 && Points() == points ? RV::Outcome::Pass : RV::Outcome::Fail,
                    "a client's ask to sell the coal the host holds: refused as held; on the host the coal is %s and %s its hand, "
                    "%d coin(s) born", whole ? "whole" : "gone", inHand ? "in" : "out of", born);
        PS::Mark("host_done");
        UE_LOGI("coinsale: DONE on host (%s arm)", arm.c_str());
        return;
    }
    if (arm == "refused") {
        if (!fs::WaitText("client_refused_ok", text)) return;
        if (!fs::StillThere(t)) {
            fs::Verdict(RV::Outcome::Fail, "the refused item is gone on the host");
            return;
        }
        fs::OnGameThread([] { coin::LiftSaleRefusal(); });
        PS::Mark("lifted");
    }
    if (!fs::WaitText("client_ok", text)) return;
    if (!fs::Wait("the sold prop gone on the host", fs::kStepSec, [&] { return !fs::StillThere(t); })) return;
    Coins now;
    if (!fs::Wait("the coins of the sale on the host", fs::kStepSec, [&] {
            now = CoinsNear(t.at);
            return now.hosts + now.own > coins.hosts + coins.own || Points() > points;
        }))
        return;
    fs::Verdict(RV::Outcome::Pass, "the client's coal sold by the host: gone on both peers, the coins the host's, %d near it on "
                "the host%s", now.hosts + now.own - coins.hosts - coins.own,
                arm == "refused" ? ", after a refusal that left it standing on both" :
                arm == "twice" ? ", two shots sending one ask" : "");
    PS::Mark("host_done");
    UE_LOGI("coinsale: DONE on host (%s arm)", arm.c_str());
}

}  // namespace

DWORD WINAPI CoinsaleThread(LPVOID /*arg*/) {
    if (!PS::Begin(kTag)) return 0;
    static const std::string s_arm = Arm();
    fs::Begin(kTag, s_arm.c_str());
    if (s_arm != "sold" && s_arm != "refused" && s_arm != "twice" && s_arm != "heldsale") fs::Verdict(RV::Outcome::Invalid, "VOTVCOOP_COINSALE_ARM names no arm");
    else if (IsClientRole()) RunClient();
    else RunHost();
    return 0;
}

}  // namespace harness::autotest
