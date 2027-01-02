// coop/dev/vending_drill_client.cpp -- the client's steps of the vending drill: the director walks it to the coin the host named,
// its player takes the coin by the game's own hold, uses it on the machine's mirror, and judges the host's answer where it is
// applied; the buy and join arms go on to a buy, and a joiner of the next life judges its copy against the host's word. See
// coop/dev/vending_drill.h.

#include "vending_drill_detail.h"

#include "atm_drill_acts.h"  // TakeByHand: the player's own pickup (co-located private header)

#include "coop/dev/director/director.h"
#include "coop/dev/drill_marker.h"
#include "coop/element/registry.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"
#include "coop/player/players_registry.h"
#include "coop/dev/drill_hand.h"
#include "coop/props/prop_save_data.h"
#include "coop/props/prop_act_vending.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"

#include "ue_wrap/actors/prop.h"
#include "ue_wrap/actors/prop_use.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_mainplayer.h"

#include <cstring>
#include <memory>
#include <string>
#include <vector>

namespace coop::dev::vending_drill::detail {

namespace AA  = coop::dev::atm_drill_acts;
namespace DM  = coop::dev::drill_marker;
namespace VS  = coop::prop_act_vending;
namespace HB  = coop::hand_item;
namespace drill_hand = coop::dev::drill_hand;
namespace E   = ue_wrap::engine;
namespace R   = ue_wrap::reflection;

namespace {

enum class CSt { WaitReady, WaitWords, Walk, Hold, HoldWait, Use, WaitAnswer, BuyWait, Forge, Finished };
CSt g_c = CSt::WaitReady;
std::shared_ptr<coop::director::BackgroundWalk> g_walk;
uint32_t g_machineEid = 0, g_coinEid = 0;
uint64_t g_stepAt = 0;
bool g_joiner = false;   // the host's words say this client joined a machine already stood and used: it needs no coin
ue_wrap::CachedObjRef g_coin;   // the hand actor the use put in the machine
VS::Counts g_before;
MachineView g_viewBefore;

void Go(CSt s) {
    g_c = s;
    g_stepAt = Now();
}

bool Late(const char* why, uint64_t boundMs) {
    if (Now() - g_stepAt <= boundMs) return false;
    Invalid("%s", why);
    return true;
}

bool MayStart() {
    return coop::net_pump::HasAnnouncedWorldReady() && coop::join_progress::CurrentPhase() == coop::join_progress::Phase::Idle;
}

void* Machine() { return coop::element::LivePropActor(static_cast<coop::element::ElementId>(g_machineEid)); }

// What each vending machine of this world held when first seen, before this client announced its world ready: the world as the
// save carried it, before the host's state of the machine can have reached it.
struct Seen {
    ue_wrap::CachedObjRef actor;
    MachineView view;
};
std::vector<Seen> g_seen;
bool g_snapped = false;

void CollectSeen(void*, void* obj, int32_t) {
    MachineView v;
    if (g_seen.size() >= 8 || !obj || !R::IsLive(obj) || R::NameStartsWith(R::NameOf(obj), L"Default__") || !ReadMachine(obj, v)) return;
    for (const Seen& s : g_seen)
        if (s.actor.Get() == obj) return;
    g_seen.emplace_back();
    g_seen.back().actor.Set(obj);
    g_seen.back().view = v;
    Fact("a vending machine of this world, first seen before world-ready: balance %d, stock %d", v.balance, v.stock);
}

// Each tick of the join arm until this client announces its world ready: the machines the world holds, each as first seen. The
// host's record of a machine reaches a client only after that announce, so a machine read before it holds what the save carried.
void SnapshotSeen() {
    if (g_snapped) return;
    if (coop::net_pump::HasAnnouncedWorldReady()) {
        g_snapped = true;
        if (g_seen.empty()) Fact("no vending machine was in this world before world-ready");
        return;
    }
    for (const wchar_t* cls : {L"prop_vending_C", L"prop_vending_soda_C"})
        if (void* const k = ue_wrap::object_index::ClassByName(cls)) ue_wrap::object_index::ForEachInstance(k, &CollectSeen, nullptr);
}

// The joiner's verdict, at the host's word: the host changed the machine after this world was cut, so the numbers first seen (the
// save's) must differ from the host's, and the copy must show the host's once the state snapshot has landed.
void JudgeJoiner() {
    void* const m = Machine();
    MachineView v;
    if (!m || !ReadMachine(m, v)) {
        Late("the joiner's copy of the machine never appeared", kBoundMs);
        return;
    }
    const uint32_t tok = MarkerToken(1);
    const int32_t balance = static_cast<int32_t>((tok >> 8) & 0xFFFF), stock = static_cast<int32_t>(tok & 0xFF);
    const Seen* first = nullptr;
    for (const Seen& s : g_seen)
        if (s.actor.Get() == m) first = &s;
    Fact("the host's word: balance %d, stock %d; this copy: balance %d, stock %d; as first seen: %s", balance, stock, v.balance,
         v.stock, first ? "read" : "not in this world");
    if (!first) return Invalid("the joiner's copy of the machine was not in its world before world-ready: the save did not carry it");
    uint32_t runs = 0;
    int32_t restored = -1;
    const bool loaded = VS::LoadOf(m, runs, restored);   // this machine's own loadData runs, not another machine's
    Fact("the save carried balance %d, stock %d; this machine's own loadData ran %u times (last restored balance %d)", first->view.balance,
         first->view.stock, loaded ? runs : 0u, loaded ? restored : -1);
    if (first->view.balance == balance && first->view.stock == stock)
        return Invalid("the save carried the change: the copy as first seen already shows the post-change numbers");
    // The host's change is made after the cut and its live state is not told to a loading joiner: the copy shows it when the state
    // snapshot, sent at the joiner's world-ready edge, lands (the balance and the stock are the state kind's alone).
    if (v.balance == balance && v.stock == stock) Pass("the joiner's copy shows the host's change made after its cut");
    else if (v.balance == first->view.balance && v.stock == first->view.stock) Fail("the joiner's copy kept the save's numbers");
    else Fail("the copy differs: balance %d (host %d), stock %d (host %d)", v.balance, balance, v.stock, stock);
    Go(CSt::Finished);
}

// The recordgate arm: this client's copy of the machine is given a balance of kForgedBalance and its item's a price of kForgedPrice, and
// its save record is sent to the host as the client's own claim (PropSaveDataIntent), which the host's vending record gate must refuse.
// The host judges; its verdict reaches this peer as the end word.
void ForgeRecord(coop::net::Session& s) {
    void* const m = Machine();
    const std::wstring key = m ? ue_wrap::prop::GetKeyString(m) : std::wstring();
    const int32_t ob = m ? R::FindPropertyOffset(R::ClassOf(m), L"balance") : -1;
    const int32_t op = m ? R::FindPropertyOffset(R::ClassOf(m), L"retarget_prices") : -1;
    if (!m || key.empty() || ob < 0 || op < 0) {
        Late("the client's copy of the machine has no mirror or no key yet", kBoundMs);
        return;
    }
    struct IntArr {
        int32_t* data;
        int32_t num, max;
    };
    const IntArr& prices = *reinterpret_cast<const IntArr*>(static_cast<const char*>(m) + op);
    if (kItem >= prices.num || !prices.data) return Invalid("the copy's price list is empty or short");
    *reinterpret_cast<int32_t*>(static_cast<char*>(m) + ob) = kForgedBalance;
    prices.data[kItem] = kForgedPrice;
    const bool sent = coop::prop_save_data::Publish(&s, m, key);
    Fact("the copy's balance was set to %d and item %d's price to %d, and its record of '%ls' sent to the host (sent=%d)", kForgedBalance,
         kItem, kForgedPrice, key.c_str(), sent ? 1 : 0);
    if (!sent) return Invalid("the forged record was not sent (the record lane refused it)");
    DM::Send(s, DM::Tag::kVending, kForged);
    Go(CSt::Finished);
}

void StartWalk() {
    void* const coin = coop::element::LivePropActor(static_cast<coop::element::ElementId>(g_coinEid));
    ue_wrap::FVector at{};
    if (!coin || !Machine()) {
        Late("no mirror of the coin or of the machine", kBoundMs);
        return;
    }
    if (!E::TryGetActorLocation(coin, at)) return;
    g_walk = coop::director::StartBackgroundWalk(at, kWalkReachCm, kWalkDeadlineS);
    if (!g_walk) return Invalid("the walk to the coin did not start");
    Fact("walking to the coin mirror eid=%u by the director", g_coinEid);
    Go(CSt::Walk);
}

// The coin into the player's hand: the host's coin by the client's own pickup, which the host counts. The staged arm instead
// writes a coin of the same name into the hand slot, which the host never saw.
void TakeCoin(void* me) {
    if (CurrentArm() == Arm::Staged) {
        if (!drill_hand::TakeIntoHandNow(kCoin, L"prop_C"))
            return Invalid("the hand did not take '%ls': the hold slot write or updateHold was refused", kCoin);
        Fact("the hand took a '%ls' the host never saw (hold slot written, updateHold run)", kCoin);
        Go(CSt::HoldWait);
        return;
    }
    void* const coin = coop::element::LivePropActor(static_cast<coop::element::ElementId>(g_coinEid));
    if (!coin) {
        Late("the coin's mirror is gone before it was taken", kBoundMs);
        return;
    }
    if (!AA::TakeByHand(me, coin)) return Invalid("the client's own pickup did not run on the coin's mirror");
    Fact("taking the coin mirror eid=%u by the player's own pickup", g_coinEid);
    Go(CSt::HoldWait);
}

// The player's use of the machine with the held coin: playerUsedOn with the hand actor and the player's holding_name, the call the
// use key makes through the interface.
void UseCoin(void* me) {
    void* const m = Machine();
    void* const hand = HB::LocalHandActor();
    ue_wrap::FVector at{};
    const int32_t off = R::FindPropertyOffset(R::ClassOf(me), L"holding_name");
    if (!m || !hand || off < 0 || !E::TryGetActorLocation(m, at)) {
        Late("the machine's mirror or the hand is gone", kBoundMs);
        return;
    }
    R::FName held;
    std::memcpy(&held, static_cast<const char*>(me) + off, sizeof(held));
    const std::wstring name = R::ToString(held);
    if (name.rfind(L"pmoney_", 0) != 0) return Invalid("the hand holds '%ls', not a coin", name.c_str());
    if (!ReadMachine(m, g_viewBefore)) return Invalid("the machine's copy does not read");
    g_before = VS::Read();
    g_coin.Set(hand);
    if (!ue_wrap::prop_use::CallPlayerUsedOn(m, me, nullptr, at, nullptr, hand, held)) return Invalid("playerUsedOn did not run on the mirror");
    Fact("used the held coin '%ls' on the machine (balance %d, stock %d before)", name.c_str(), g_viewBefore.balance, g_viewBefore.stock);
    Go(CSt::WaitAnswer);
}

void StartBuy(void* me) {
    void* const m = Machine();
    ue_wrap::FVector at{};
    const int32_t oi = m ? R::FindPropertyOffset(R::ClassOf(m), L"retarget_items") : -1;
    const int32_t ol = m ? R::FindPropertyOffset(R::ClassOf(m), L"lookAtItem") : -1;
    int32_t bOff = -1;
    uint8_t bMask = 0;
    if (!m || oi < 0 || ol < 0 || !R::FindBoolProperty(R::ClassOf(m), L"lookAtButtons", bOff, bMask) || !E::TryGetActorLocation(m, at))
        return Invalid("the machine's look-at fields do not read");
    struct ItemArr {
        R::FName* data;
        int32_t num, max;
    };
    const ItemArr& items = *reinterpret_cast<const ItemArr*>(static_cast<const char*>(m) + oi);
    if (kItem >= items.num || !items.data) return Invalid("the machine's item list is empty");
    *reinterpret_cast<R::FName*>(static_cast<char*>(m) + ol) = items.data[kItem];   // the player's look, as the game would have set it
    static_cast<uint8_t*>(m)[bOff] = static_cast<uint8_t>(static_cast<uint8_t*>(m)[bOff] | bMask);
    if (!ReadMachine(m, g_viewBefore)) return Invalid("the machine's copy does not read");
    g_before = VS::Read();
    if (!ue_wrap::prop_use::CallActionOptionIndex(m, me, nullptr, at, 4, nullptr)) return Invalid("actionOptionIndex did not run on the mirror");
    Fact("bought item %d (balance %d, stock %d before)", kItem, g_viewBefore.balance, g_viewBefore.stock);
    Go(CSt::BuyWait);
}

// The host's answer to the coin, at the moment this peer applied it. The state of the coin came ahead of its answer on the one
// ordered lane, so the copy read here is the host's. A refusal is told apart by the host's marker, which follows it.
void JudgeAnswer(void* me) {
    const VS::Counts c = VS::Read();
    const bool kept = g_coin.Get() != nullptr;
    MachineView v;
    if (c.refusalsHeard > g_before.refusalsHeard) {
        if (PeerSaid(kGrantWithheld)) {
            if (kept) return Fail("the coin stayed in hand: the host raised the balance and did not grant it");
            return Invalid("the host withheld the grant and the coin is gone");
        }
        if (CurrentArm() == Arm::Staged) {
            if (!ReadMachine(Machine(), v)) return Invalid("the machine's copy does not read");
            if (!kept) return Fail("the coin the host never saw was lost on its refusal");
            if (v.balance != g_viewBefore.balance)
                return Fail("the balance moved to %d though the host refused the coin", v.balance);
            if (PeerSaid(kRefusedUncounted))
                return Pass("a coin the host never saw is refused as not counted: the balance is unchanged, the coin in hand");
            if (PeerSaid(kRefusedNoRise) || PeerSaid(kRefusedOther)) return Invalid("the host refused the coin by another check");
            Late("the host never said why it refused the coin", kBoundMs);
            return;
        }
        if (PeerSaid(kRefusedUncounted)) return Fail("the host counts no coin the player took from its world");
        if (CurrentArm() != Arm::Refused) {
            if (PeerSaid(kRefusedNoRise) || PeerSaid(kRefusedOther)) return Invalid("the host refused the coin (see its log)");
            Late("the host never said why it refused the coin", kBoundMs);
            return;
        }
        if (!ReadMachine(Machine(), v)) return Invalid("the machine's copy does not read");
        static bool said = false;
        if (!said) Fact("the host's refusal applied: the coin is %s, the balance %d (was %d)", kept ? "in hand" : "gone", v.balance, g_viewBefore.balance);
        said = true;
        if (!kept) return Fail("a refused coin was lost");
        if (v.balance != g_viewBefore.balance) return Fail("the balance moved to %d though the host refused the coin", v.balance);
        // Only the coin rule counts: the machine's own verb gave no balance for a name it does not know. A refusal by any other
        // check of the host (reach, rate, the hand's record) did not test it.
        if (PeerSaid(kRefusedOther)) return Invalid("the host refused the coin by one of its other checks, not the coin rule (see its log)");
        if (PeerSaid(kRefusedNoRise)) return Pass("a coin the machine does not know stays in hand and the balance is unchanged");
        Late("the host never said why it refused the coin", kBoundMs);
        return;
    }
    if (c.grantsApplied > g_before.grantsApplied) {
        if (CurrentArm() == Arm::Refused) return Fail("the host took a coin whose name the machine does not know");
        if (CurrentArm() == Arm::Staged) return Fail("the host took a coin it never saw: the balance rose");
        if (CurrentArm() == Arm::Coin || CurrentArm() == Arm::Buy) {   // the host's word on its count of the coin
            if (PeerSaid(kCountKept)) return Fail("the host's count of the coin did not fall by one with the payment");
            if (!PeerSaid(kCountFell)) {
                Late("the host never said what its count of the coin did", kBoundMs);
                return;
            }
        }
        if (!ReadMachine(Machine(), v)) return Invalid("the machine's copy does not read");
        Fact("the grant applied: the coin is %s, the copy's balance %d, at the grant %d", kept ? "in hand" : "gone", v.balance, c.lastGrantBalance);
        if (kept) return Fail("the coin stayed in hand after the grant");
        if (CurrentArm() == Arm::Coin) {
            if (v.balance != c.lastGrantBalance || v.balance != g_viewBefore.balance + kCoinValue)
                return Fail("the balance is %d, at the grant %d, a coin of %d on %d", v.balance, c.lastGrantBalance, kCoinValue, g_viewBefore.balance);
            return Pass("the grant destroyed the asked coin and the copy's balance is the host's");
        }
        StartBuy(me);   // the buy arm: the buy is judged against the copy as the coin's state left it
        return;
    }
    Late("the host never answered the coin", kBoundMs);
}

// The host's answer to the buy, at the moment this peer applied it. The state of the buy came ahead of its answer, so the copy's stock
// and balance have each fallen by one buy's worth, or the host's state did not reach it.
void JudgeBuy() {
    const VS::Counts c = VS::Read();
    if (c.answered <= g_before.answered) {
        Late("the host never answered the buy", kBoundMs);
        return;
    }
    if (!c.lastGranted) return Invalid("the host refused the buy (see its log)");
    MachineView v;
    if (!ReadMachine(Machine(), v)) return Invalid("the machine's copy does not read");
    Fact("the buy answered: balance %d (was %d), stock %d (was %d)", v.balance, g_viewBefore.balance, v.stock, g_viewBefore.stock);
    if (v.stock != g_viewBefore.stock - 1 || v.balance != g_viewBefore.balance - kPrice)
        return Fail("the buy's state is not on the copy: balance %d (want %d), stock %d (want %d)", v.balance, g_viewBefore.balance - kPrice, v.stock,
                    g_viewBefore.stock - 1);
    Pass("the buy's state reached the copy: stock and balance fell by one buy");
}


}  // namespace

void ClientTick(coop::net::Session& s) {
    void* const me = coop::players::Registry::Get().Local();
    if (!me || !R::IsLive(me)) return;
    if (CurrentArm() == Arm::Join) SnapshotSeen();
    if (g_c != CSt::WaitReady && PeerEnded()) return EndedByPeer();
    switch (g_c) {
    case CSt::WaitReady:
        if (!MayStart()) return;
        Fact("in the host's world");
        Go(CSt::WaitWords);
        return;
    case CSt::WaitWords: {
        // The host's words: the machine, then the coin; to a joiner of a later life, the machine and the host's balance and stock.
        const uint32_t need = 2;
        if (MarkersSince() < need) {
            Late("the host never named the machine and the coin", kBoundMs * 2);
            return;
        }
        g_machineEid = MarkerToken(0);
        if (g_machineEid <= kControlMax || (g_machineEid & kData)) return Invalid("the host's first word %u names no machine", g_machineEid);
        // The joiner is told by the words, not by what this process ran before (the rig may relaunch it): a data word second means
        // the host has the machine standing and reports its balance and stock; a coin's element id second means a first life.
        if (MarkerToken(1) & kData) {
            g_joiner = true;
            Go(CSt::HoldWait);   // the joiner's wait for its copy: HoldWait judges it again each frame
            return JudgeJoiner();
        }
        if (MarkerToken(1) == kRecordGate) {
            Go(CSt::Forge);
            return;
        }
        if (MarkerToken(1) == kPlaced) {
            // The join arm's first life asks nothing of the machine: the host named a placed one, and the rig's rejoin follows.
            Fact("the host named a placed machine (eid %u)", g_machineEid);
            UE_LOGI("[VENDING-DRILL] client join life 1 DONE");
            DM::Send(s, DM::Tag::kVending, kLegsDone);
            Go(CSt::Finished);
            return;
        }
        g_coinEid = MarkerToken(1);
        if (g_coinEid <= kControlMax || (g_coinEid & kData)) return Invalid("the host's second word %u names no coin", g_coinEid);
        StartWalk();
        return;
    }
    case CSt::Walk:
        if (g_walk && g_walk->state.load() == 1) {
            Fact("the walk reached the coin");
            Go(CSt::Hold);
            return;
        }
        if (g_walk && g_walk->state.load() == 2) return Invalid("the walk to the coin did not arrive");
        Late("the walk to the coin never ended", kWalkBoundMs);
        return;
    case CSt::Hold:
        TakeCoin(me);
        return;
    case CSt::HoldWait: {
        if (g_joiner) return JudgeJoiner();
        void* const hand = HB::LocalHandActor();
        if (!hand || !HB::OwnAnnounced(R::ClassNameOf(hand).c_str())) {
            Late("the hand never showed the coin the hand lane announces to the host", kBoundMs);
            return;
        }
        const int32_t off = R::FindPropertyOffset(R::ClassOf(me), L"holding_name");
        R::FName held{};
        if (off >= 0) std::memcpy(&held, static_cast<const char*>(me) + off, sizeof(held));
        Fact("the hand holds '%ls' (class %ls, announced to the host)", R::ToString(held).c_str(), R::ClassNameOf(hand).c_str());
        Go(CSt::Use);
        return;
    }
    case CSt::Use:
        UseCoin(me);
        return;
    case CSt::WaitAnswer:
        JudgeAnswer(me);
        return;
    case CSt::BuyWait:
        JudgeBuy();
        return;
    case CSt::Forge:
        ForgeRecord(s);
        return;
    case CSt::Finished:
        return;
    }
}

void ClientOnDisconnect() {
    g_c = CSt::WaitReady;
    if (g_walk) coop::director::CancelBackgroundWalk(*g_walk);
    g_walk.reset();
    g_coin.Reset();
    g_machineEid = g_coinEid = 0;
    g_joiner = false;
    g_snapped = false;
    NewLife();
}

}  // namespace coop::dev::vending_drill::detail
