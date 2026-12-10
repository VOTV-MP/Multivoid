// coop/props/trash_roll.cpp -- see coop/props/trash_roll.h.

#include "coop/props/trash_roll.h"

#include "coop/element/element.h"
#include "coop/element/registry.h"      // the clump's eid, read back after the carry opened
#include "coop/net/protocol.h"          // TrashClumpPoseSnapshot
#include "coop/net/session.h"           // TrashCarryPoseTurn / PublishTrashCarryPose
#include "coop/props/trash_channel.h"   // OpenBornCarry / OpenPushedCarry / IsCarrying / CtxForEid
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"

#include <chrono>
#include <cstdint>
#include <vector>

namespace coop::trash_roll {
namespace {

namespace R = ue_wrap::reflection;
namespace E = ue_wrap::engine;

// A clump is held by its object-array index as well as its pointer: it lives across ticks, and a
// dead actor's address can be recycled.
struct Swept {
    void*    clump = nullptr;
    int32_t  idx   = -1;
    uint32_t eid   = 0;
    bool     born  = false;   // opened by NoteBorn: counted against kMaxBirthRows, closed at kBirthRowMaxMs
    int64_t  openedMs = 0;    // steady-clock ms at the open, read for a birth row only
    const char* why = "";     // a birth's route ("birth" or "census"), for the carry's open line
};
std::vector<Swept> g_pending;   // born of a sweep since the last tick, not opened yet
std::vector<Swept> g_pushed;    // pushed by a stroke since the last tick
std::vector<Swept> g_born;      // born of no pile since the last tick, not opened yet
std::vector<Swept> g_rolling;   // opened, streaming until the latch closes
size_t             g_turn = 0;  // where the next tick's publishing starts, so no roll waits forever
bool               g_birthCapSaid = false;   // the cap's refusal said for this burst
dev::RestCloseFn    g_restObserver = nullptr;  // [dev] the drill's: told of each birth row that ended by rest
dev::BornFn         g_bornObserver = nullptr;  // [dev] the drill's: told of each NoteBorn

// What the lane did this session, reported at its end.
int g_noted = 0, g_opened = 0, g_reopened = 0, g_ended = 0;
int g_bornNoted = 0, g_bornOpened = 0, g_bornNotOpened = 0, g_bornCapped = 0, g_bornTimedOut = 0;

int64_t NowMs() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::steady_clock::now().time_since_epoch()).count();
}

// An id already rolling moves onto the new clump: a rolling clump that re-piled and was swept again
// within one tick is one roll whose actor changed, and the old actor is gone. True when the id had
// no row and a new one was added.
bool Roll(void* clump, int32_t idx, bool born = false, int64_t nowMs = 0) {
    const coop::element::ElementId eid = coop::element::Registry::Get().EidForActor(clump);
    if (eid == coop::element::kInvalidId) return false;
    for (Swept& r : g_rolling) {
        if (r.eid == static_cast<uint32_t>(eid)) { r.clump = clump; r.idx = idx; return false; }
    }
    g_rolling.push_back(Swept{clump, idx, static_cast<uint32_t>(eid), born, nowMs});
    return true;
}

size_t BirthRows() {
    size_t n = 0;
    for (const Swept& r : g_rolling) n += r.born ? 1 : 0;
    return n;
}

}  // namespace

void NoteSwept(void* clump) {
    if (!clump) return;
    g_pending.push_back(Swept{clump, R::InternalIndexOf(clump), 0});
    ++g_noted;
}

void NotePushed(void* clump) {
    if (!clump) return;
    g_pushed.push_back(Swept{clump, R::InternalIndexOf(clump), 0});
}

void NoteBorn(void* clump, const char* why) {
    if (!clump) return;
    if (g_bornObserver) g_bornObserver(clump, why);
    g_born.push_back(Swept{clump, R::InternalIndexOf(clump), 0, false, 0, why});
    ++g_bornNoted;
}

void Tick(coop::net::Session& s, void* localPlayer) {
    if (g_pending.empty() && g_pushed.empty() && g_born.empty() && g_rolling.empty()) return;
    const int64_t nowMs = NowMs();
    for (const Swept& p : g_pending) {
        if (!R::IsLiveByIndex(p.clump, p.idx)) continue;   // gone before it was placed; its own destroy spoke
        if (coop::trash_channel::OpenBornCarry(s, p.clump, "SWEEP OPEN") != coop::trash_channel::BornCarry::Opened)
            continue;
        Roll(p.clump, p.idx);
        if (++g_opened <= 3)
            UE_LOGI("[TRASH-ROLL] HOST swept clump %p opened -- its roll streams until it re-piles",
                    p.clump);
    }
    g_pending.clear();
    // A clump the same stroke both made and pushed is carrying already, so only a resting one opens:
    // one still holding its birth certificate -- its grab never reached the hand -- was never a clump
    // anywhere else and opens with its convert, and a tracked one reopens with none.
    for (const Swept& p : g_pushed) {
        if (!R::IsLiveByIndex(p.clump, p.idx)) continue;
        // An unplaceable certificate clump opens neither way: a pushed carry would stream a clump no
        // peer was ever told of.
        const coop::trash_channel::BornCarry born = coop::trash_channel::OpenBornCarry(s, p.clump, "PUSH OPEN");
        if (born == coop::trash_channel::BornCarry::Unplaceable) continue;
        if (born == coop::trash_channel::BornCarry::NoCertificate &&
            !coop::trash_channel::OpenPushedCarry(p.clump, "push"))
            continue;
        Roll(p.clump, p.idx);
        ++g_reopened;
    }
    g_pushed.clear();

    // A clump the game birthed of no pile: it has its id and generation (clump_birth expressed it), so it
    // opens as a pushed carry, with no convert. Past the cap it keeps its id and spawn and does not roll.
    if (!g_born.empty()) {
        size_t rows = BirthRows();
        if (rows < static_cast<size_t>(kMaxBirthRows)) g_birthCapSaid = false;
        for (const Swept& p : g_born) {
            if (!R::IsLiveByIndex(p.clump, p.idx)) continue;   // gone before its turn; its own destroy spoke
            if (rows >= static_cast<size_t>(kMaxBirthRows)) {
                ++g_bornCapped;
                if (!g_birthCapSaid) {
                    g_birthCapSaid = true;
                    UE_LOGW("[TRASH-ROLL] HOST birth rows at the cap %d -- clump %p keeps its id and spawn and does not "
                            "roll (said once per burst)", kMaxBirthRows, p.clump);
                }
                continue;
            }
            if (!coop::trash_channel::OpenPushedCarry(p.clump, p.why)) { ++g_bornNotOpened; continue; }
            if (Roll(p.clump, p.idx, /*born=*/true, nowMs)) {
                ++rows;
                if (++g_bornOpened <= 3)
                    UE_LOGI("[TRASH-ROLL] HOST born clump %p opened -- its roll streams until it lands or rests", p.clump);
            }
        }
        g_born.clear();
    }

    // The local hand now, not as the last pump pass saw it: a clump the host grabbed this tick
    // streams on the hand's channel from here, and on this one no longer.
    E::MainPlayerGrabState hand{};
    if (!localPlayer || !E::ReadMainPlayerGrabState(localPlayer, hand)) hand = E::MainPlayerGrabState{};
    for (auto it = g_rolling.begin(); it != g_rolling.end(); ) {
        // The latch closing is the land (or the rest, or the death, which trash_channel reports);
        // a clump that died with a settle pending has re-piled and the commit will say so.
        const bool latchClosed = !coop::trash_channel::IsCarrying(static_cast<coop::element::ElementId>(it->eid));
        const bool alive = R::IsLiveByIndex(it->clump, it->idx);
        const bool inHand = it->clump == hand.grabbingActor || it->clump == hand.holdingActor;
        if (latchClosed || !alive || inHand) {
            // A birth row whose latch closed with its clump alive and out of every hand ended by the rest rule.
            if (g_restObserver && it->born && latchClosed && alive && !inHand) {
                ue_wrap::FVector at{};
                if (E::TryGetActorLocation(it->clump, at)) g_restObserver(it->eid, at.X, at.Y, at.Z);
            }
            ++g_ended;
            it = g_rolling.erase(it);
        } else if (it->born && nowMs - it->openedMs >= kBirthRowMaxMs) {
            // A clump that jitters for 30 s never rests: its roll is closed here with its latch, so a later
            // push can open it again.
            ++g_bornTimedOut;
            UE_LOGW("[TRASH-ROLL] HOST birth row eid=%u still moving after %d ms -- its roll is closed (a "
                    "pathological jitter)", it->eid, kBirthRowMaxMs);
            // A clump a client's puppet holds keeps its latch: the hold is that player's, not this roll's.
            const auto held = static_cast<coop::element::ElementId>(it->eid);
            if (!coop::trash_channel::IsHeld(held)) coop::trash_channel::CloseCarry(held);
            it = g_rolling.erase(it);
        } else {
            ++it;
        }
    }
    const size_t n = g_rolling.size();
    size_t joined = 0;
    for (size_t k = 0; k < n; ++k) {
        const Swept& r = g_rolling[(g_turn + k) % n];
        // A pose read before its turn would be overwritten before any send: two reflected calls
        // for nothing.
        const coop::net::PoseTurn turn = s.TrashCarryPoseTurn(r.eid, /*ahead=*/false);
        if (turn == coop::net::PoseTurn::Wait) continue;
        ue_wrap::FVector loc{};
        ue_wrap::FRotator rot{};
        if (!E::TryGetActorLocation(r.clump, loc) || !E::TryGetActorRotation(r.clump, rot)) continue;   // no pose this tick
        coop::net::TrashClumpPoseSnapshot snap{};
        snap.eid   = r.eid;
        snap.x = loc.X; snap.y = loc.Y; snap.z = loc.Z;
        snap.pitch = ue_wrap::NormalizeAxis(rot.Pitch);
        snap.yaw   = ue_wrap::NormalizeAxis(rot.Yaw);
        snap.roll  = ue_wrap::NormalizeAxis(rot.Roll);
        snap.ctx   = coop::trash_channel::CtxForEid(static_cast<coop::element::ElementId>(r.eid));
        s.PublishTrashCarryPose(snap, /*ahead=*/false);
        if (turn == coop::net::PoseTurn::Join) ++joined;
    }
    g_turn = n ? (g_turn + joined) % n : 0;
}

namespace dev {
void SetRestCloseObserver(RestCloseFn fn) { g_restObserver = fn; }
void SetBornObserver(BornFn fn) { g_bornObserver = fn; }
int BirthRowsOpened() { return g_bornOpened; }
int BirthRowsLive() { return static_cast<int>(BirthRows()); }
}  // namespace dev

void OnDisconnect() {
    if (g_noted > 0 || g_reopened > 0)
        UE_LOGI("[TRASH-ROLL] session tally -- %d swept clump(s) noted, %d opened, %d resting clump(s) "
                "pushed back into a roll, %d rolls ended", g_noted, g_opened, g_reopened, g_ended);
    if (g_bornNoted > 0)
        UE_LOGI("[TRASH-ROLL] session tally -- %d born clump(s) noted, %d opened, %d not opened (a carry already open, "
                "held, or no generation), %d past the cap, %d closed at the time limit", g_bornNoted, g_bornOpened,
                g_bornNotOpened, g_bornCapped, g_bornTimedOut);
    g_pending.clear();
    g_pushed.clear();
    g_born.clear();
    g_rolling.clear();
    g_turn = 0;
    g_birthCapSaid = false;
    g_noted = g_opened = g_reopened = g_ended = 0;
    g_bornNoted = g_bornOpened = g_bornNotOpened = g_bornCapped = g_bornTimedOut = 0;
}

}  // namespace coop::trash_roll
