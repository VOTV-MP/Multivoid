// coop/dev/hand_record_drill_park.cpp -- the held item's record drill's park arm, both halves; see
// coop/dev/hand_record_drill.h and hand_record_drill_detail.h (the step state it shares with hand_record_drill.cpp).
//
// The client sends an honest record of its held can that also names a prop class of the game's catalog the host has not
// loaded. The host's lane must PARK it (its counter and log line), the drill then loads that class on the host through the
// engine, and the lane must finish the record on the first serve after the object index's announce. The verdict is decided
// on the lane's own events, never on a clock:
//   PASS     the host's stored record names the class, nothing was refused, no serve after the announce left it parked.
//   FAIL     the host refused the record instead of parking it, stored it before its class loaded, never heard the
//            announce of the load, or served the record after the announce and left it parked (the red arm,
//            hand_record_park_red: the lane counts the announce and wakes nothing).
//   INVALID  the record never parked, or the class did not load. A time bound only says this.

#include "hand_record_drill_detail.h"

#include "coop/dev/drill_chat.h"
#include "coop/dev/drill_class_pick.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"
#include "coop/player/hand_record_park.h"
#include "coop/player/hand_record_sync.h"
#include "coop/session/rig_verdict.h"

#include "ue_wrap/core/class_resolve.h"
#include "ue_wrap/core/object_index.h"

#include <cstdint>
#include <string>
#include <vector>

namespace coop::dev::hand_record_drill::detail {
namespace {

namespace CR = ue_wrap::class_resolve;
namespace DC = coop::dev::drill_chat;
namespace HP = coop::hand_record_park;
namespace HS = coop::hand_record_sync;
namespace OI = ue_wrap::object_index;
namespace RV = coop::rig_verdict;

constexpr uint8_t kClientSlot = 1;
constexpr size_t  kCandidates = 1;   // the class the record names: the first prop class of the registry this host has not loaded

std::wstring g_parkClass;        // the class the record names (the host's pick, told to the client in the go line)
uint32_t     g_parked0 = 0;      // the host's parked count at the go
uint32_t     g_idleAtAnnounce = 0;  // the host's serves that left a waiting record parked, read right after the announce

std::string Narrow(const std::wstring& w) { return std::string(w.begin(), w.end()); }
std::wstring Widen(const std::string& s) { return std::wstring(s.begin(), s.end()); }

uint32_t RefusedTotal() {
    uint32_t n = 0;
    for (int i = 0; i < static_cast<int>(HS::Refusal::kCount); ++i) n += HS::RefusedCount(kClientSlot, static_cast<HS::Refusal>(i));
    return n;
}

// The host causes the load the parked record waits on, and reads the lane's counters at the announce: the class is loaded and
// listed before ResolveClass returns, and DrainAll delivers the announce to the lane's listener in this call.
bool LoadAndAnnounce() {
    const HP::ParkCounts before = HP::ParkCountsFor(kClientSlot);
    const CR::Resolved r = CR::ResolveClass(g_parkClass.c_str(), CR::AnyFamily(), CR::Load::Immediate);
    if (r.state != CR::ClassState::Found || !r.cls) {
        Abandon("the class the record names did not load on the host");
        return false;
    }
    OI::DrainAll();
    const HP::ParkCounts after = HP::ParkCountsFor(kClientSlot);
    if (after.woken == before.woken) {
        Fail("the class loaded on the host and its announce never reached the parked record");
        return false;
    }
    g_idleAtAnnounce = after.idleServes;
    return true;
}

}  // namespace

// park: the can in the hand, announced and its own record sent; then, on the host's go, the record that also names the class.
void ClientPark() {
    enum { Arm, Take, Hold, Go };
    switch (g_step) {
    case Arm:
        if (!ClientReady()) return;
        Next(Take);
        return;
    case Take:
        if (!PutCanInHand()) { Abandon("the can could not be taken into the hand"); return; }
        Next(Hold);
        return;
    case Hold: {
        void* can = HeldCan();
        if (!can || !coop::hand_item::OwnAnnounced(kCanClass)) {
            if (Expired()) Abandon("the hand never held the can, announced");
            return;
        }
        if (!PrepareHeldCan(can)) { Abandon("the can's foods could not be set"); return; }
        // The can's own record is sent before the mark, so no record of this hand follows the go and replaces the parked one.
        if (coop::hand_record_sync::LaneCountsNow().ownPending) {
            if (Expired()) Abandon("the can's record was never sent");
            return;
        }
        g_mark = ReadCan(can);
        DC::Say(ClientLine("m1 " + Fmt(g_mark)));
        Next(Go);
        return;
    }
    case Go: {
        std::string cls;
        if (!DC::SeenRestOf(HostLine("go "), &cls)) { if (Expired()) Abandon("the host never said go"); return; }
        if (!SendForged(*g_s, Forgery::ParkedClass, Widen(cls))) { Abandon("the record naming the class could not be sent"); return; }
        DC::Say(ClientLine("m2 sent"));
        ClientReport("ok", "the record naming the unloaded class sent");
        return;
    }
    default:
        return;
    }
}

// park: the client's can is applied here; the host picks the class and says go; the record must park (and nothing may be
// stored or refused meanwhile); the host loads the class; the lane then finishes the record, or it does not.
void HostPark() {
    enum { Arm, M1, Parked, Loaded };
    switch (g_step) {
    case Arm: {
        if (!g_s->IsSlotWorldReady(kClientSlot)) return;
        OI::DrainAll();   // the index holds every class the world loaded, so "not listed" means "not loaded"
        size_t registrySize = 0;
        const std::vector<std::wstring> pick = coop::dev::drill_class_pick::UnloadedPropClasses(kCandidates, &registrySize);
        if (pick.empty()) { Abandon(registrySize == 0 ? "the asset registry gave no prop class" : "every prop class of the registry is loaded already"); return; }
        g_parkClass = pick[0];
        Next(M1);
        return;
    }
    case M1: {
        std::string mark;
        if (!DC::SeenRestOf(std::string(kC) + "m1 ", &mark)) { if (Expired()) Abandon("the client's mark never came"); return; }
        if (coop::hand_item::HandStateOwed(kClientSlot) || !coop::hand_item::HeldClassIs(kClientSlot, kCanClass)) {
            if (Expired()) Abandon("the client's can was never applied as its hand here");
            return;
        }
        g_c0 = RefusedTotal();
        g_parked0 = HP::ParkCountsFor(kClientSlot).parked;
        DC::Say(HostLine("go " + Narrow(g_parkClass)));
        Next(Parked);
        return;
    }
    case Parked:
        if (RefusedTotal() != g_c0) { Fail("the host refused the record naming an unloaded class instead of parking it"); return; }
        if (HS::StoredNamesClass(kClientSlot, g_parkClass.c_str())) { Fail("the host stored the record before its class loaded: it did not park"); return; }
        if (HP::ParkCountsFor(kClientSlot).parked == g_parked0) { if (Expired()) Abandon("the record naming the unloaded class never parked"); return; }
        if (!LoadAndAnnounce()) return;
        Next(Loaded);
        return;
    case Loaded:
        if (RefusedTotal() != g_c0) { Fail("the host refused the parked record when its class loaded"); return; }
        if (HS::StoredNamesClass(kClientSlot, g_parkClass.c_str())) {
            HostEnds(RV::Outcome::Pass, "the host parked the record, and finished it on the first serve after its class loaded");
            return;
        }
        if (HP::ParkCountsFor(kClientSlot).idleServes != g_idleAtAnnounce) {
            Fail("the class loaded, the object index announced it, and a serve after the announce left the record parked");
            return;
        }
        if (Expired()) Abandon("no serve of the parked record followed the announce");
        return;
    default:
        return;
    }
}

}  // namespace coop::dev::hand_record_drill::detail
