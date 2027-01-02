// coop/dev/vending_drill_host.cpp -- the host's steps of the vending drill: it stands a machine, powers it and writes its fixture,
// spawns a coin, names both to the client, says in a marker when a red arm withheld a grant or refused a coin, and in the join arm
// tells the joiner the machine's balance and stock once its world is whole. See coop/dev/vending_drill.h.

#include "vending_drill_detail.h"

#include "coop/dev/drill_marker.h"
#include "coop/element/registry.h"
#include "coop/items/money_counts.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/props/prop_snapshot.h"
#include "coop/props/prop_act_state.h"
#include "coop/props/prop_act_vending.h"
#include "coop/save/join_window_baseline.h"

#include "coffee_drill_detail.h"  // co-located private header: SpawnProp (a prop of a class, named by a row)
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/engine/engine.h"

#include <cmath>

namespace coop::dev::vending_drill::detail {

namespace CD = coop::dev::coffee_drill::detail;
namespace DM = coop::dev::drill_marker;
namespace VS = coop::prop_act_vending;
namespace E  = ue_wrap::engine;
namespace R  = ue_wrap::reflection;
namespace OI = ue_wrap::object_index;

namespace {

enum class HS { Start, WaitMachine, WaitCoin, WaitPlaced, Wait, Done };
HS g_h = HS::Start;
ue_wrap::CachedObjRef g_machine, g_coin;
uint32_t g_machineEid = 0, g_coinEid = 0;
uint64_t g_stepAt = 0;
bool g_grantSaid = false, g_refusedSaid = false;
bool g_countSaid = false;
uint32_t g_coinCount = 0;   // slot 1's count of the coin, as last read before a grant
bool g_legsDone = false;
enum class JS { WaitLeave, WaitPeer, WaitWhole };
bool g_captured = false;   // the host cut the joiner's world (join_capture::TakeAtCut), after the first life's legs
uint64_t g_hereAt = 0;      // when the next client was first seen connected
JS g_j = JS::WaitLeave;

template <typename T>
struct Arr {
    T* data;
    int32_t num, max;
};

void Go(HS s) {
    g_h = s;
    g_stepAt = Now();
}

bool Late(const char* why, uint64_t boundMs) {
    if (Now() - g_stepAt <= boundMs) return false;
    Invalid("%s", why);
    return true;
}

bool MayStart(coop::net::Session& s) {
    return s.IsSlotWorldReady(1) && coop::prop_snapshot::IsBracketClosed(1) && !coop::join_window_baseline::IsLateWindowOpen(1);
}

// A machine two metres before the host's player.
void SpawnMachine() {
    void* const me = coop::players::Registry::Get().Local();
    ue_wrap::FVector at{};
    if (!me || !E::TryGetActorLocation(me, at)) return;
    const ue_wrap::FVector fwd = E::GetActorForwardVector(me);
    g_machine.Set(CD::SpawnProp(L"prop_vending_C", ue_wrap::FVector{at.X + fwd.X * 200.f, at.Y + fwd.Y * 200.f, at.Z - 60.f}, nullptr));
    Fact("spawned a vending machine two metres ahead (spawned %d)", g_machine.Get() ? 1 : 0);
    Go(HS::WaitMachine);
}

// The join arm's machine is one the level places, which the host's save carries: the machine nearest the host's player. A machine the
// drill spawned reaches a joiner through the prop lane's snapshot, not through the save, so it could not tell the save's numbers from
// the snapshot's.
struct Nearest {
    ue_wrap::FVector from;
    void* best = nullptr;
    float bestSq = 0.f;
};

void ConsiderPlaced(void* c, void* obj, int32_t) {
    Nearest& n = *static_cast<Nearest*>(c);
    ue_wrap::FVector at{};
    if (!obj || !R::IsLive(obj) || R::NameStartsWith(R::NameOf(obj), L"Default__") || !E::TryGetActorLocation(obj, at)) return;
    const float dx = at.X - n.from.X, dy = at.Y - n.from.Y, dz = at.Z - n.from.Z, sq = dx * dx + dy * dy + dz * dz;
    if (!n.best || sq < n.bestSq) {
        n.best = obj;
        n.bestSq = sq;
    }
}

void PickPlaced() {
    void* const me = coop::players::Registry::Get().Local();
    Nearest n;
    if (!me || !E::TryGetActorLocation(me, n.from)) return;
    for (const wchar_t* cls : {L"prop_vending_C", L"prop_vending_soda_C"})
        if (void* const k = OI::ClassByName(cls)) OI::ForEachInstance(k, &ConsiderPlaced, &n);
    if (!n.best) return Invalid("no placed vending machine in this world");
    g_machine.Set(n.best);
    Fact("the placed vending machine nearest the host: class %ls, %.1f m away", R::ClassNameOf(n.best).c_str(), std::sqrt(n.bestSq) / 100.f);
    Go(HS::WaitPlaced);
}

// The coin beside the machine, on the side the host's forward does not point: the client's director walks to it and its
// player takes it. The refused arm's is the name the machine's verb does not know, so the host counts it for the asker.
void SpawnCoin(void* machine) {
    void* const me = coop::players::Registry::Get().Local();
    ue_wrap::FVector at{};
    if (!E::TryGetActorLocation(machine, at) || !me) return;
    const ue_wrap::FVector fwd = E::GetActorForwardVector(me);
    const float d = kNearCm;
    const wchar_t* const name = CurrentArm() == Arm::Refused ? kBadCoin : kCoin;
    g_coin.Set(CD::SpawnProp(L"prop_C", ue_wrap::FVector{at.X - fwd.Y * d, at.Y + fwd.X * d, at.Z + 50.f}, name));
    Fact("spawned a '%ls' coin %.0f cm from the machine (spawned %d)", name, d, g_coin.Get() ? 1 : 0);
    Go(HS::WaitCoin);
}

// The machine's own function powers it (the cord's call, with no cord), then one item gets its stock and price. The fixture is
// written here and told by the family's seam, as the game's own change would have been.
bool Fixture(void* m, MachineView& view) {
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(m), L"cordPlugged"));
    if (!f.valid() || !ue_wrap::Call(m, f)) {
        Invalid("the machine's cordPlugged did not run");
        return false;
    }
    int32_t off = -1;
    uint8_t mask = 0;
    const bool powerKnown = R::FindBoolProperty(R::ClassOf(m), L"powered", off, mask) && off >= 0 && mask;
    const bool powered = powerKnown && (static_cast<const uint8_t*>(m)[off] & mask) != 0;
    char* const base = static_cast<char*>(m);
    const int32_t oa = R::FindPropertyOffset(R::ClassOf(m), L"retarget_amounts"), op = R::FindPropertyOffset(R::ClassOf(m), L"retarget_prices"),
                  ob = R::FindPropertyOffset(R::ClassOf(m), L"balance");
    if (!powered) {
        Invalid("the machine is not powered after cordPlugged (powered known %d)", powerKnown ? 1 : 0);
        return false;
    }
    if (oa < 0 || op < 0 || ob < 0) {
        Invalid("the machine's balance or stock fields do not read");
        return false;
    }
    Arr<int32_t>& amounts = *reinterpret_cast<Arr<int32_t>*>(base + oa);
    Arr<int32_t>& prices = *reinterpret_cast<Arr<int32_t>*>(base + op);
    if (kItem >= amounts.num || kItem >= prices.num || !amounts.data || !prices.data) {
        Invalid("the item list is empty or short (amounts %d, prices %d): a fresh machine's stock fill waits until it is hidden from "
                "the player camera", amounts.num, prices.num);
        return false;
    }
    amounts.data[kItem] = kStock;
    prices.data[kItem] = kPrice;
    *reinterpret_cast<int32_t*>(base + ob) = 0;
    if (!VS::dev::PublishNow(m) || !ReadMachine(m, view)) {
        Invalid("the fixture was not told to the client");
        return false;
    }
    Fact("machine fixture: powered, %d items, item %d stock %d price %d, balance %d -- told to the client", view.items, kItem, view.stock,
         view.price, view.balance);
    return true;
}

// What the family's red arms said on the host: a marker per fact, once.
void SayWithheld(coop::net::Session& s) {
    const VS::Counts c = VS::Read();
    if (!g_grantSaid && c.grantsWithheld > 0) {
        g_grantSaid = true;
        DM::SendToSlot(s, 1, DM::Tag::kVending, kGrantWithheld);
        Fact("grant withheld: the balance rose and the coin was answered as refused -- told the client");
    }
    if (!g_refusedSaid && c.refused > 0) {
        g_refusedSaid = true;
        // The reason the host refused: it counts no such coin for the asker, or the machine's own verb gave no balance for it (the
        // coin rule); any other check is neither.
        const uint32_t word = c.uncounted > 0 ? kRefusedUncounted : c.noRise > 0 ? kRefusedNoRise : kRefusedOther;
        DM::SendToSlot(s, 1, DM::Tag::kVending, word);
        Fact("the host refused the client's ask (refused %u, not counted %u, by the machine's own verb %u) -- told the client",
             c.refused, c.uncounted, c.noRise);
    }
}

// The coin and buy arms: whether the host's count of the coin for slot 1 fell by one with the payment, said once. The grant
// and the count's spend run in one call, so the count read before the grant is seen and the count read after it are its two
// sides.
void SayCount(coop::net::Session& s) {
    if (g_countSaid || (CurrentArm() != Arm::Coin && CurrentArm() != Arm::Buy)) return;
    const uint32_t counted = coop::money_counts::dev::Count(1, kCoin);
    if (VS::Read().granted == 0) {
        g_coinCount = counted;
        return;
    }
    g_countSaid = true;
    DM::SendToSlot(s, 1, DM::Tag::kVending, g_coinCount == counted + 1 ? kCountFell : kCountKept);
    Fact("the host's count of '%ls' for slot 1: %u before the payment, %u after", kCoin, g_coinCount, counted);
}

// The machine changed after the joiner's world was cut, through its OWN verb: playerUsedOn with a coin name and no held object, as
// the host runs a client's coin. The balance rises inside the machine's ubergraph, so the family's POST tells the state at once (a
// joiner still loading is not told: it is sent the snapshot at its world-ready edge). False when the verb did not run or no state
// was told for it.
bool ChangeMachine(void* m) {
    void* const me = coop::players::Registry::Get().Local();
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(m), L"playerUsedOn"));
    const uint32_t told = coop::prop_act_state::Read().changes;
    if (!me || !f.valid() || !f.Set<void*>(L"player", me) ||
        !f.Set<R::FName>(L"holdPropName", ue_wrap::fname_utils::StringToFName(kJoinCoin)) || !ue_wrap::Call(m, f))
        return false;
    return coop::prop_act_state::Read().changes > told;
}

// The recordgate arm's verdict, at the host's own refusal: the client's forged record of its copy (a balance and a price of 999) is
// refused by the vending record gate and the host's machine keeps both; with the gate off the price lands (the balance is the state
// kind's, which keeps the host's own either way, so the price is the field the gate alone protects). The client's marker follows its
// record on the one ordered lane, so by the marker the host has judged the record.
void JudgeRecordGate() {
    static uint64_t seenAt = 0;
    if (!PeerSaid(kForged)) {
        Late("the client never sent the forged record", kBoundMs * 2);
        return;
    }
    if (!seenAt) seenAt = Now();
    MachineView v;
    if (!ReadMachine(g_machine.Get(), v)) return Invalid("the machine left the host's world");
    const VS::Counts c = VS::Read();
    if (v.price == kForgedPrice) return Fail("the forged price landed on the host (records refused %u, taken %u)", c.recordsRefused, c.recordsTaken);
    if (v.balance == kForgedBalance) return Fail("the forged balance landed on the host (records refused %u, taken %u)", c.recordsRefused, c.recordsTaken);
    if (c.recordsRefused > 0) {
        Fact("the record gate refused %u record(s); the host's machine holds balance %d and price %d", c.recordsRefused, v.balance, v.price);
        return Pass("the host refused the client's forged record of the machine and its price and balance stayed");
    }
    if (Now() - seenAt > kBoundMs) Invalid("the forged record was neither refused by the gate nor applied (see the host's record lane lines)");
}

// The join arm, after the first life's legs. The joiner's world is the host's live save cut at its join, which carries the machine
// as it stood; the host waits for that cut, changes the machine before the joiner is world-ready, and tells the joiner the new
// balance and stock once it is whole, so only the machine's record can have taught it.
void TellJoiner(coop::net::Session& s) {
    const bool here = s.HasPeerConn(1);
    switch (g_j) {
    case JS::WaitLeave:
        if (!here) {
            g_captured = false;
            g_hereAt = 0;
            g_j = JS::WaitPeer;
        }
        return;
    case JS::WaitPeer: {
        if (!here) return;
        if (s.IsSlotWorldReady(1)) return Invalid("the joiner was world-ready before the host could change the machine");
        if (!g_captured) {
            if (!g_hereAt) g_hereAt = Now();
            else if (Now() - g_hereAt > kBoundMs) Invalid("the host never cut the joiner's world");
            return;
        }
        void* const m = g_machine.Get();
        MachineView before, after;
        if (!m || !ReadMachine(m, before)) return Invalid("the placed machine left the host's world");
        if (!ChangeMachine(m) || !ReadMachine(m, after)) return Invalid("the machine's own verb did not run or sent no state after the cut");
        if (s.IsSlotWorldReady(1)) return Invalid("the joiner was world-ready when the machine's change was sent: the replay was not the only path");
        Fact("the joiner is loading, not world-ready -- the machine's own verb changed it after the cut and its state went out: balance %d -> %d, stock %d -> %d", before.balance,
             after.balance, before.stock, after.stock);
        g_j = JS::WaitWhole;
        return;
    }
    case JS::WaitWhole: {
        if (!here) return Invalid("the joiner left before its world was whole");
        if (!MayStart(s)) return;
        MachineView v;
        if (!ReadMachine(g_machine.Get(), v)) return Invalid("the machine left the host's world");
        DM::SendToSlot(s, 1, DM::Tag::kVending, g_machineEid);
        DM::SendToSlot(s, 1, DM::Tag::kVending, kData | (static_cast<uint32_t>(v.balance & 0xFFFF) << 8) | static_cast<uint32_t>(v.stock & 0xFF));
        Fact("the joiner is whole in slot 1 -- told it the machine's balance %d and stock %d", v.balance, v.stock);
        g_j = JS::WaitLeave;
        return;
    }
    }
}

}  // namespace

void HostTick(coop::net::Session& s) {
    if (g_h == HS::Done) {
        if (PeerEnded()) return EndedByPeer();
        return TellJoiner(s);
    }
    if (g_h != HS::Start && PeerEnded()) return EndedByPeer();
    switch (g_h) {
    case HS::Start:
        if (!MayStart(s)) return;
        if (CurrentArm() == Arm::Join) PickPlaced();
        else SpawnMachine();
        return;
    case HS::WaitMachine: {
        void* const m = g_machine.Get();
        if (!m) return Invalid("the vending machine did not spawn");
        const coop::element::ElementId eid = coop::element::Registry::Get().EidForActor(m);
        MachineView v;
        if (eid == coop::element::kInvalidId || !ReadMachine(m, v) || v.items < 1) {
            Late("the machine never took an element id or an item list", kBoundMs);
            return;
        }
        g_machineEid = static_cast<uint32_t>(eid);
        if (g_machineEid <= kControlMax) return Invalid("the machine's element id %u collides with a marker word", g_machineEid);
        if (!Fixture(m, v)) return;
        DM::SendToSlot(s, 1, DM::Tag::kVending, g_machineEid);   // the first word of the life: which machine is the drill's
        if (CurrentArm() == Arm::RecordGate) {
            // No coin and no walk: the client forges a record of its copy of the machine at once.
            MarkBase();
            DM::SendToSlot(s, 1, DM::Tag::kVending, kRecordGate);
            Fact("machine eid %u -- told the client to forge a record of its copy", g_machineEid);
            Go(HS::Wait);
            return;
        }
        SpawnCoin(m);
        return;
    }
    case HS::WaitCoin: {
        void* const c = g_coin.Get();
        if (!c) return Invalid("the coin did not spawn");
        const coop::element::ElementId eid = coop::element::Registry::Get().EidForActor(c);
        if (eid == coop::element::kInvalidId) {
            Late("the coin never took an element id", kBoundMs);
            return;
        }
        g_coinEid = static_cast<uint32_t>(eid);
        if (g_coinEid <= kControlMax) return Invalid("the coin's element id %u collides with a marker word", g_coinEid);
        MarkBase();
        DM::SendToSlot(s, 1, DM::Tag::kVending, g_coinEid);   // the second word: the coin to take
        Fact("machine eid %u, coin eid %u -- named to the client", g_machineEid, g_coinEid);
        Go(HS::Wait);
        return;
    }
    case HS::WaitPlaced: {
        void* const m = g_machine.Get();
        if (!m) return Invalid("the placed vending machine left the host's world");
        const coop::element::ElementId eid = coop::element::Registry::Get().EidForActor(m);
        MachineView v;
        if (eid == coop::element::kInvalidId || !ReadMachine(m, v)) {
            Late("the placed machine never took an element id or its fields do not read", kBoundMs);
            return;
        }
        g_machineEid = static_cast<uint32_t>(eid);
        if (g_machineEid <= kControlMax) return Invalid("the placed machine's element id %u collides with a marker word", g_machineEid);
        MarkBase();
        DM::SendToSlot(s, 1, DM::Tag::kVending, g_machineEid);
        DM::SendToSlot(s, 1, DM::Tag::kVending, kPlaced);
        Fact("placed machine eid %u holds balance %d, stock %d -- named to the client", g_machineEid, v.balance, v.stock);
        Go(HS::Wait);
        return;
    }
    case HS::Wait:
        if (CurrentArm() == Arm::RecordGate) return JudgeRecordGate();
        SayWithheld(s);
        SayCount(s);
        if (CurrentArm() == Arm::Join && PeerSaid(kLegsDone)) {
            g_legsDone = true;
            g_j = JS::WaitLeave;
            Go(HS::Done);
            Fact("the client's legs are done; the next client is told the machine's state once it is whole");
            return;
        }
        Late("the client never said a verdict", kWalkBoundMs + 2 * kBoundMs);
        return;
    case HS::Done:
        return;
    }
}

// The host cut slot `peerSlot`'s world (join_capture::TakeAtCut): after the first life's legs, the joiner's machine may now change.
void HostNoteCaptured(int peerSlot) {
    if (peerSlot != 1 || !g_legsDone || g_j != JS::WaitPeer || g_captured) return;
    g_captured = true;
    // The order: save_capture's SaveGameToSlot (save_capture.cpp, "4. Serialize it to a SCRATCH slot") returned and save_transfer
    // read the scratch file before it calls join_capture::TakeAtCut (save_transfer.cpp, after BeginStreamFromBlob_), which calls
    // this. The blob's bytes are final here, so the balance read now is the one the save carries.
    MachineView v;
    if (ReadMachine(g_machine.Get(), v)) Fact("the cut: the capture carries the placed machine at balance %d, stock %d", v.balance, v.stock);
    else Fact("the cut: the placed machine does not read");
    Fact("the joiner's world was cut -- the host may change the machine now");
}

// A session end before the legs were done is a run that did not happen: the first step again. Legs that were done are kept for
// the joiner of the next life.
void HostOnDisconnect() {
    NewLife();
    if (g_legsDone || g_h == HS::Done) return;
    g_h = HS::Start;
    g_machine.Reset();
    g_coin.Reset();
    g_machineEid = g_coinEid = 0;
    g_grantSaid = g_refusedSaid = g_countSaid = false;
    g_coinCount = 0;
}

}  // namespace coop::dev::vending_drill::detail
