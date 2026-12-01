// coop/dev/tower_drill_radio_stolen.cpp -- the tower drill's stolen-tower arms (radiostolen, radiostolenjoin); see
// coop/dev/tower_drill.h. The arm table and what the arms share are tower_drill.cpp's and tower_drill_detail.h; how an
// arm ends is tower_drill_radio.cpp's (RadioDone, RadioFail, RadioAbandon).

// The gamemode's hourly ticker_radiotowerPoof spawns radiotowerPoof_C, which waits `d` seconds, then each second hides
// the radio tower through its own setHidden once its peer's view has not rendered it, and `d2` seconds later gives it
// back. A client refuses its own ticker, and the host's radio row carries the hidden state (kFuseTowerStolen), which a
// client's tower takes through the event's own calls. Neither arm walks or climbs: what is read is a part's hidden bit.

// HOST: once the client's world is up (radiostolenjoin: at its own world-ready, before any client joins) it spawns the
// event's actor as the ticker does, `d` 2 s and `d2` 600 s, so the tower stays hidden past the drill. When its own
// tower reads hidden it says so in the lobby chat, with a client in its world: the row of that change went out before
// the line, and the lane applies a row as it is received, so the line is the point after which a copy's tower
// cannot change for this row. CLIENT: at the line, its tower must read hidden and the host's row must carry the bit
// (radiostolenjoin: the FIRST row the tower took must carry it, the joiner's copy reading the host's state on
// arrival). The red of both is the host row tower_stolen_send_off: the row does not carry the bit, the copy stands, and
// the arm says `<arm> FAIL:`.

#include "tower_drill_radio_steps.h"

#include "coop/creatures/npc_sync.h"
#include "coop/dev/drill_chat.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/session/host_world_settle.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"  // HasAnnouncedWorldReady
#include "coop/world/fuse_tower_rows.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/devices/radio_tower.h"

#include <cstdint>

namespace coop::dev::tower_drill {
namespace {

using namespace detail;

namespace RT = ue_wrap::radio_tower;
namespace R  = ue_wrap::reflection;
namespace DC = coop::dev::drill_chat;
using coop::net::FuseTowerRow;

// The event's own two waits, as radiotowerPoof_C reads them: `d` before its first look, `d2` hidden.
constexpr float kEventDelayS = 2.f;
constexpr float kEventHoldS = 600.f;
// Failure bounds of the instrument, never a wait for a milestone: the event hiding the host's tower, and the copy's
// tower resolving.
constexpr uint64_t kHideBoundMs = 90000;
constexpr uint64_t kTowerBoundMs = 30000;

// The host's two reports, each said once in the lobby chat; the client reads them as the drill's live lines.
constexpr const char* kLineHidden = "tower-stolen: the host's tower is hidden";
constexpr const char* kLineNever = "tower-stolen: the host's tower never hid";

const char* Name() { return ArmOf() == Arm::RadioStolenJoin ? "radiostolenjoin" : "radiostolen"; }

// ---- the host: fires the event, reports its own tower ---------------------------------------------------------------

bool     g_fired = false;
bool     g_fireOk = false;
bool     g_hostHidden = false;
bool     g_said = false;
uint64_t g_firedMs = 0;

bool WriteFloat(void* obj, const wchar_t* name, float v) {
    const int32_t off = R::FindPropertyOffset(R::ClassOf(obj), name);
    if (off < 0) return false;
    *reinterpret_cast<float*>(static_cast<char*>(obj) + off) = v;
    return true;
}

// The event's actor spawned as the ticker spawns it: a deferred spawn of radiotowerPoof_C, its waits set, then finished.
bool Fire() {
    void* const me = coop::players::Registry::Get().Local();
    void* const cls = R::FindClass(L"radiotowerPoof_C");
    coop::npc_sync::DevSpawnRefs refs;
    if (!me || !cls || !coop::npc_sync::GetDevSpawnRefs(refs)) return false;
    ue_wrap::FTransform xf{};
    ue_wrap::ParamFrame begin(refs.beginDeferredFn);
    if (!begin.valid()) return false;
    begin.Set<void*>(L"WorldContextObject", me);
    begin.Set<void*>(L"ActorClass", cls);
    begin.SetRaw(L"SpawnTransform", &xf, sizeof(xf));
    if (!ue_wrap::Call(refs.gsCdo, begin)) return false;
    void* const poof = begin.Get<void*>(L"ReturnValue");
    if (!poof || !WriteFloat(poof, L"d", kEventDelayS) || !WriteFloat(poof, L"d2", kEventHoldS)) return false;
    ue_wrap::ParamFrame finish(refs.finishSpawnFn);
    if (!finish.valid()) return false;
    finish.Set<void*>(L"Actor", poof);
    finish.SetRaw(L"SpawnTransform", &xf, sizeof(xf));
    return ue_wrap::Call(refs.gsCdo, finish);
}

void HostTick(coop::net::Session& s) {
    if (g_said) return;
    void* const tower = RT::Instance();
    if (!tower) return;
    if (!g_fired) {
        const bool ready = ArmOf() == Arm::RadioStolenJoin ? coop::host_world_settle::Settled() : s.IsSlotWorldReady(1);
        if (!ready) return;
        g_fired = true;
        g_firedMs = NowMs();
        g_fireOk = Fire();
        UE_LOGI("[TOWER-DRILL] host radio stolen: fired the tower's event (ok=%d)", g_fireOk ? 1 : 0);
    }
    bool hidden = false;
    if (g_fireOk && !g_hostHidden && RT::ReadStolen(tower, hidden) && hidden) {
        g_hostHidden = true;
        UE_LOGI("[TOWER-DRILL] host radio stolen=1, %llu ms after the event",
                static_cast<unsigned long long>(NowMs() - g_firedMs));
        return;  // the row of this change goes out in this tick's lane pass; the line is said in the next
    }
    const bool never = !g_fireOk || (!g_hostHidden && NowMs() - g_firedMs > kHideBoundMs);
    if (!g_hostHidden && !never) return;
    // The report goes out with a client in the world: the live arm's was there to fire the event, the join arm's is the
    // joiner, whose rows the host has replayed by then.
    if (!s.connected() || !s.IsSlotWorldReady(1)) return;
    DC::Say(g_hostHidden ? kLineHidden : kLineNever);
    g_said = true;
    UE_LOGI("[TOWER-DRILL] host radio stolen: said %s", g_hostHidden ? "hidden" : "never hid");
}

// ---- the client: judges its own copy at the host's report -----------------------------------------------------------

enum class Step : uint8_t { Arm, Wait, Done };
Step     g_step = Step::Arm;
uint64_t g_armMs = 0;

// At the host's report: what this copy and the host's row say of the tower.
void Judge() {
    void* const tower = RT::Instance();
    bool hidden = false;
    if (!tower || !RT::ReadStolen(tower, hidden)) {
        RadioAbandon("this copy's tower does not read");
        g_step = Step::Done;
        return;
    }
    const bool join = ArmOf() == Arm::RadioStolenJoin;
    FuseTowerRow w{};
    const bool haveW = FindRow(coop::net::kFuseTowerKindRadio, 0, w);
    const bool rowBit = haveW && (w.flags & coop::net::kFuseTowerStolen) != 0;
    uint8_t first = 0;
    const bool haveFirst = coop::fuse_tower_rows::FirstAppliedFlags(coop::net::kFuseTowerKindRadio, 0, first);
    const bool firstBit = haveFirst && (first & coop::net::kFuseTowerStolen) != 0;
    UE_LOGI("[TOWER-DRILL] client %s: the host's report is in: this copy hidden=%d, the host's row bit=%d, the first "
            "row's bit=%d", Name(), hidden ? 1 : 0, rowBit ? 1 : 0, haveFirst ? (firstBit ? 1 : 0) : -1);
    g_step = Step::Done;
    if (join) {
        if (!haveFirst) return RadioFail("no row for the tower had gone onto this copy at the host's report");
        if (!firstBit) return RadioFail("the host's tower is hidden and this copy's first row for it did not say so");
        if (!hidden) return RadioFail("the first row said stolen and this copy's tower stands");
        UE_LOGI("[TOWER-DRILL] radiostolenjoin PASS the joiner's copy reads the host's stolen tower on arrival");
    } else {
        if (!rowBit) return RadioFail("the host's tower is hidden and its row does not carry the bit");
        if (!hidden) return RadioFail("the host's row says stolen and this copy's tower stands");
        UE_LOGI("[TOWER-DRILL] radiostolen PASS this copy's tower hid as the host's row said");
    }
    RadioDone("PASS");
}

}  // namespace

namespace detail {

void StolenHostTick(coop::net::Session& s) { HostTick(s); }

void StolenClientTick() {
    if (g_step == Step::Done) return;
    if (g_step == Step::Arm) {
        if (!coop::net_pump::HasAnnouncedWorldReady() ||
            coop::join_progress::CurrentPhase() != coop::join_progress::Phase::Idle)
            return;
        if (g_armMs == 0) g_armMs = NowMs();
        void* const tower = RT::Instance();
        bool hidden = false;
        if (!tower || !RT::ReadStolen(tower, hidden)) {
            if (NowMs() - g_armMs > kTowerBoundMs) {
                RadioAbandon("no radio tower here");
                g_step = Step::Done;
            }
            return;
        }
        // The live arm's tower stands until the event: one that is already hidden is a fixture's fault, not the lane's.
        if (hidden && ArmOf() == Arm::RadioStolen) {
            RadioAbandon("this copy's tower was hidden before the event (fixture)");
            g_step = Step::Done;
            return;
        }
        DC::SeenHas(kLineHidden);  // arms the chat history, so the host's report is kept whenever it comes
        UE_LOGI("[TOWER-DRILL] client %s census: this copy's tower hidden=%d", Name(), hidden ? 1 : 0);
        g_step = Step::Wait;
        return;
    }
    if (!DC::PollDue()) return;
    if (DC::SeenHas(kLineNever)) {
        RadioAbandon("the host's tower never hid");
        g_step = Step::Done;
        return;
    }
    if (DC::SeenHas(kLineHidden)) Judge();
}

void StolenReset() {
    g_fired = g_fireOk = g_hostHidden = g_said = false;
    g_firedMs = 0;
    g_step = Step::Arm;
    g_armMs = 0;
}

}  // namespace detail
}  // namespace coop::dev::tower_drill
