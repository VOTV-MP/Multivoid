// coop/dev/end_drill_guest.cpp -- see coop/dev/end_drill.h: the guest's side. It does what the host's word asks, says
// when a copy stands, judges at the word that follows the lane's own messages, and owns and ends its own eye and hook.
// The host bounds every wait, so none here has a bound of its own.

#include "end_drill_detail.h"  // co-located private header (src tree, not include/)

#include "coop/creatures/npc_mirror_brain.h"
#include "coop/creatures/owner_entity_sync.h"
#include "coop/dev/end_red.h"
#include "coop/dev/hook_plant.h"
#include "coop/element/registry.h"
#include "coop/items/hook_sync.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"
#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"

#include <vector>

namespace coop::dev::end_drill::detail {
namespace {

namespace E   = ue_wrap::engine;
namespace EL  = coop::element;
namespace ER  = coop::dev::end_red;
namespace HD  = coop::hook_sync::dev;
namespace HP  = coop::dev::hook_plant;
namespace NMB = coop::npc_mirror_brain;
namespace OD  = coop::owner_entity_sync::dev;
namespace R   = ue_wrap::reflection;

constexpr int kHost = 0;

enum class Task : uint8_t {
    None,
    NpcStands, ClumpStands, EyeStands,   // waiting for a copy to stand here
    PropStands, BurstStands,             // and for a prop's, and a burst's
    EndCopy,                             // my copy of the host's eye is ending
    EyeRow, EyeAwaitEnd, EyeEnding,      // my own eye
    CupAwait, HookRow, HookAwaitEnd, HookEnding,  // my own hook
};

bool     g_ready = false, g_done = false, g_control = false;
Task     g_task = Task::None;
uint32_t g_id = 0;                      // the element id the task is about
uint16_t g_seq = 0;                     // the number of the eye or hook the task is about
size_t   g_mark = 0;                    // the destroys' count when the judged thing was made
std::vector<uint32_t> g_piles, g_burst;
ue_wrap::CachedObjRef g_mine;           // my own eye or hook
void*    g_raw = nullptr;
int32_t  g_copyIdx = -1, g_copySerial = 0;
uint32_t g_copyFlags = 0;

void Unmeasured(const char* why) {
    UE_LOGW("end-drill: the guest could not measure: %s", why);
    g_task = Task::None;
    Send(Word::kUnmeasured);
}

void Gone() {
    g_task = Task::None;
    Send(Word::kGone);
}

void Result(bool stands, uint32_t told, uint32_t flags = 0) {
    Send(Word::kResult, (stands ? kStandsBit : 0u) | flags | ((told > 0xFFu ? 0xFFu : told) << kCountShift));
}

// Inside the drain that ended my copy of the host's eye, after the lane's handler.
void JudgeCopy() {
    g_copyFlags = (OD::MirrorHeld(kHost, g_seq) ? 0u : kRowGoneBit) |
                  (NMB::MarkStands(g_copyIdx, g_copySerial) ? 0u : kMarkGoneBit);
}

void EndMyCopy(uint16_t seq) {
    void* const copy = OD::MirrorActor(kHost, seq);
    if (!copy) return Gone();
    g_copyIdx = R::InternalIndexOf(copy);
    g_copySerial = R::SlotSerial(g_copyIdx);
    if (!NMB::MarkStands(g_copyIdx, g_copySerial)) return Unmeasured("the copy of the eye was never marked");
    g_seq = seq;
    Watch(copy, &JudgeCopy);
    if (!E::SetActorLifeSpan(copy, kLifeS)) return Unmeasured("the copy of the eye could not be ended");
    g_task = Task::EndCopy;
}

// The host's copy of my eye or hook stands: end mine.
void EndMine() {
    const bool hook = g_task == Task::HookAwaitEnd;
    if (!hook && g_task != Task::EyeAwaitEnd) return;   // it went by itself, and kGone is on its way
    if (!g_mine.Get()) return Gone();
    Watch(g_raw);
    if (hook && g_control) ER::Set(ER::Red::Hook, g_raw);
    if (!E::SetActorLifeSpan(g_raw, kLifeS)) return Unmeasured("my own thing could not be ended");
    g_task = hook ? Task::HookEnding : Task::EyeEnding;
}

void OnWord(Word w, uint32_t v) {
    switch (w) {
    case Word::kNpcMade:
    case Word::kClumpMade:
        g_task = w == Word::kNpcMade ? Task::NpcStands : Task::ClumpStands;
        g_id = v;
        g_mark = DestroyMark();
        return;
    case Word::kNpcJudge:
        return Result(EL::LiveActorOfType(v, EL::ElementType::Npc) != nullptr, DestroysSince(g_mark, v, false));
    case Word::kClumpJudge: {
        bool followed = false;
        const uint32_t piles = PilesSince(g_mark, v, followed);
        UE_LOGI("end-drill: the guest judges eid %u: %u to-pile(s) arrived, one after its destroy=%d", v, piles,
                followed ? 1 : 0);
        return Result(EL::LivePropActor(v) != nullptr, DestroysSince(g_mark, v, true), followed ? kPileAfterBit : 0u);
    }
    case Word::kPropJudge:
        return Result(EL::LivePropActor(v) != nullptr, DestroysSince(g_mark, v, true));
    case Word::kPropMade:
        g_task = Task::PropStands;
        g_id = v;
        g_mark = DestroyMark();
        return;
    case Word::kBurstNew:
        g_task = Task::BurstStands;
        g_id = v;
        g_burst.clear();
        g_mark = DestroyMark();
        return;
    case Word::kBurstEid:
        g_burst.push_back(v);
        return;
    case Word::kBurstJudge: {
        uint32_t stand = 0, notOnce = 0;
        for (const uint32_t eid : g_burst) {
            stand += EL::LivePropActor(eid) ? 1u : 0u;
            notOnce += DestroysSince(g_mark, eid, true) != 1 ? 1u : 0u;
        }
        return Send(Word::kResult, stand | (notOnce << kCountShift));
    }
    case Word::kPile:
        g_piles.push_back(v);
        return;
    case Word::kPileJudge: {
        uint32_t missing = 0;
        for (const uint32_t eid : g_piles) {
            void* const a = EL::LivePropActor(eid);
            if (a && ue_wrap::prop::IsChipPile(a)) continue;
            ++missing;
            UE_LOGW("end-drill: the landed clump eid %u is not a live pile here", eid);
        }
        g_piles.clear();
        return Result(false, missing);
    }
    case Word::kEyerMade:
        g_task = Task::EyeStands;
        g_seq = static_cast<uint16_t>(v);
        return;
    case Word::kEyerJudge:
        return Result(OD::MirrorActor(kHost, static_cast<uint16_t>(v)) != nullptr, 0);
    case Word::kEndYourCopy:
        return EndMyCopy(static_cast<uint16_t>(v));
    case Word::kGuestEyer: {
        void* const me = Me();
        void* const eye = me ? SpawnEye(me) : nullptr;
        if (!eye) return Unmeasured("my eye did not spawn");
        g_mine.Set(eye);
        g_raw = eye;
        g_task = Task::EyeRow;
        return;
    }
    case Word::kGuestHook:
        g_control = (v & kControlBit) != 0;
        g_id = v & (kControlBit - 1u);
        g_task = Task::CupAwait;
        return;
    case Word::kGuestEnd:
        return EndMine();
    case Word::kCleanup:
        ER::Clear();
        HD::DropOwnedRow(g_seq);
        HP::Release(Me(), nullptr);   // the field the item wrote
        g_task = Task::None;
        return Send(Word::kCleaned);
    case Word::kDone:
        ER::Clear();
        g_done = true;
        return;
    default:
        return;
    }
}

void Advance() {
    switch (g_task) {
    case Task::None:
        return;
    case Task::NpcStands:
        if (!EL::LiveActorOfType(g_id, EL::ElementType::Npc)) return;
        g_task = Task::None;
        return Send(Word::kStands, g_id);
    case Task::ClumpStands: {
        void* const a = EL::LivePropActor(g_id);
        if (!a || !ue_wrap::prop::IsGarbageClump(a)) return;
        g_task = Task::None;
        return Send(Word::kStands, g_id);
    }
    case Task::PropStands:
        if (!EL::LivePropActor(g_id)) return;
        g_task = Task::None;
        return Send(Word::kStands, g_id);
    case Task::BurstStands: {
        if (g_burst.size() != static_cast<size_t>(kBurst)) return;
        for (const uint32_t eid : g_burst)
            if (!EL::LivePropActor(eid)) return;
        g_task = Task::None;
        return Send(Word::kStands, g_id);
    }
    case Task::EyeStands:
        if (!OD::MirrorActor(kHost, g_seq)) return;
        g_task = Task::None;
        return Send(Word::kStands, g_seq);
    case Task::EndCopy:
        if (!EndSeen()) return;
        g_task = Task::None;
        return Send(Word::kEnded, g_copyFlags);
    case Task::EyeRow:
        if (!g_mine.Get()) return Gone();
        g_seq = OD::OwnedSeq(g_raw);
        if (!g_seq) return;
        g_task = Task::EyeAwaitEnd;
        return Send(Word::kMade, g_seq);
    case Task::EyeAwaitEnd:
    case Task::HookAwaitEnd:
        if (!g_mine.Get()) Gone();
        return;
    case Task::EyeEnding:
        if (!EndSeen() || OD::OwnedPending(g_seq)) return;
        g_task = Task::None;
        return Send(Word::kEnded, OD::OwnedHeld(g_seq) ? 0u : kRowGoneBit);
    case Task::CupAwait: {
        void* const cup = EL::LivePropActor(g_id);
        void* const me = Me();
        if (!cup || !me) return;
        const char* note = "";
        void* const hook = HP::Plant(me, cup, &note);
        if (!hook) return Unmeasured(note);
        g_mine.Set(hook);
        g_raw = hook;
        g_task = Task::HookRow;
        return;
    }
    case Task::HookRow:
        if (!g_mine.Get()) return Gone();
        g_seq = HD::OwnedSeq(g_raw);
        if (!g_seq) return;
        g_task = Task::HookAwaitEnd;
        return Send(Word::kMade, g_seq);
    case Task::HookEnding: {
        if (!EndSeen() || HD::OwnedPending(g_seq)) return;
        const bool rowGone = HD::OwnedSeq(g_raw) == 0;
        if (!g_control) HP::Release(Me(), nullptr);
        g_task = Task::None;
        return Send(Word::kEnded, rowGone ? kRowGoneBit : 0u);
    }
    }
}

}  // namespace

void GuestTick() {
    if (g_done) return;
    if (!g_ready) {
        if (!coop::net_pump::HasAnnouncedWorldReady() || !coop::net_pump::IsWorldSettled() ||
            coop::join_progress::CurrentPhase() != coop::join_progress::Phase::Idle || !Me())
            return;
        g_ready = true;
        UE_LOGI("end-drill: the guest's world is up");
        Send(Word::kReady);
    }
    Word w{};
    uint32_t v = 0;
    while (!g_done && NextWord(w, v)) OnWord(w, v);
    if (!g_done) Advance();
}

void ResetGuest() {
    g_ready = g_done = g_control = false;
    g_task = Task::None;
    g_id = 0;
    g_seq = 0;
    g_mark = 0;
    g_piles.clear();
    g_burst.clear();
    g_mine.Reset();
    g_raw = nullptr;
}

}  // namespace coop::dev::end_drill::detail
