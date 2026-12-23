// coop/object_content/content.cpp -- the lane's lifecycle (see content.h): what Install hangs on the engine and the claims
// base, the tick that drives every file of the lane, the world-ready announce to a joiner, and the revision a kind asks.

#include "coop/object_content/content.h"

#include "coop/content_budget/content_budget.h"  // its session, its world change, the drill's red
#include "coop/interactables/device_occupancy.h"  // RegisterFreeRev, AnnounceRev: the claims base's revision seams
#include "coop/net/net_clock.h"
#include "coop/net/session.h"
#include "coop/object_content/content_dev.h"
#include "coop/object_content/kinds/paper_drawable.h"
#include "coop/object_content/kinds/whiteboard.h"
#include "coop/object_content/kinds/window_grime.h"
#include "coop/player/players_registry.h"  // LocalPeerId: whose free it is
#include "coop/player/roster_ledger.h"     // OccupiedCount: the peers a fan-out goes to
#include "coop/object_content/content_detail.h"  // the lane's own calls
#include "ue_wrap/actors/inventory.h"      // ResolveSaveSlot: the hosted world's save object
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/engine/save_to_slot_hook.h"
#include "ue_wrap/engine/world_identity.h"

#include <atomic>
#include <cwchar>

namespace coop::object_content {
namespace {

std::atomic<coop::net::Session*> g_session{nullptr};
// The listeners need the game thread, which boot is not: Tick takes them on its first runs.
bool g_birthListening = false;
bool g_worldListening = false;

// CLIENT: a free of a board's claim, as the host sent it, carrying the host's revision of the board. The slot is the
// peer that ended it (the host's own announce, which ends no row, names kAnnounceNoHolder).
void OnFreeRev(const wchar_t* claimKey, uint32_t rev, uint8_t endingSlot) {
    if (detail::IsHost()) return;
    Key key = 0;
    const Adapter* const a = ForClaimKey(claimKey, key);
    if (!a) return;
    const detail::BoardKey board{a->kind, key};
    detail::state::NoteAnnounced(board, rev, endingSlot, coop::players::Registry::Get().LocalPeerId(), coop::net::NowMs());
    // A copy of the board that waited for this announce lands on the next tick, never inside the claim dispatch.
    detail::join::NoteAnnounce(board);
}

// HOST: the engine wrote a world save: the revisions as they stand are what the host's disk holds. Only THE world counts:
// the live save object under a slot of the game's own (the join capture writes a scratch slot; the save-slot menu writes
// save objects of its own).
void OnWorldSaveWritten(void* saveObject, const wchar_t* slotName) {
    if (!detail::IsHost() || std::wcsncmp(slotName, L"zcoop_", 6) == 0) return;
    if (saveObject != ue_wrap::inventory::ResolveSaveSlot()) return;
    detail::state::RecordDiskSnapshot();
}

void OnBorn(void*, void*, void* cls, int32_t) { detail::join::NoteBirth(cls); }

// The world the boards named is gone: every table of the lane drops what it holds of it.
void OnWorldChange() noexcept {
    detail::state::Clear();
    coop::content_budget::Clear();
    detail::join::ClearHeld();
    dev::ClearHeldCopies();
    detail::send::Clear();
    whiteboard::OnWorldChange();
    paper_drawable::OnWorldChange();
    for (int slot = 1; slot < coop::players::kMaxPeers; ++slot) detail::join::ClearSlot(slot);
}

void EnsureListeners() {
    if (!g_birthListening) {
        g_birthListening = ue_wrap::object_index::AddListener(ue_wrap::object_index::Listener{nullptr, &OnBorn, nullptr});
        static bool sRefusalSaid = false;
        if (!g_birthListening && !sRefusalSaid) {
            sRefusalSaid = true;
            UE_LOGE("object_content: the object index refused the birth listener (a drain was running); the next tick retries");
        }
    }
    if (!g_worldListening) {
        ue_wrap::world_identity::AddWorldChangeListener(&OnWorldChange);
        g_worldListening = true;
    }
}

}  // namespace

namespace detail {

coop::net::Session* Sess() { return g_session.load(std::memory_order_acquire); }

bool IsHost() {
    coop::net::Session* const s = Sess();
    return s && s->role() == coop::net::Role::Host;
}

}  // namespace detail

void Install(coop::net::Session* session) {
    g_session.store(session, std::memory_order_release);
    coop::content_budget::SetSession(session);
    coop::content_budget::SetOff(dev::Red().budgetOff);
    if (!detail::sink::Register()) UE_LOGE("object_content: the Picture type did not register -- no picture can cross");
    whiteboard::Install();
    paper_drawable::Install();
    window_grime::Install();
    dev::InstallHolds();
    coop::device_occupancy::RegisterFreeRev(&OnFreeRev);
    if (!ue_wrap::save_to_slot_hook::AddWritten(&OnWorldSaveWritten))
        UE_LOGE("object_content: the save-written list is full -- a stale join is owed every board changed this session");
}

void Tick() {
    coop::net::Session* const s = g_session.load(std::memory_order_acquire);
    if (!s) return;
    EnsureListeners();
    const uint64_t now = coop::net::NowMs();
    whiteboard::Tick(now);
    paper_drawable::Tick(now);
    window_grime::Tick(now);
    detail::sink::DrainStrikes();
    detail::sink::FlushTally(now);
    detail::send::Tick(now);
    if (s->role() != coop::net::Role::Host) {
        detail::join::TickHeld(now);
        dev::TickHeldCopies(now);
        return;
    }
    static std::vector<detail::state::Due> due;
    due.clear();
    detail::state::TakeDue(now, coop::roster_ledger::OccupiedCount(), due);
    for (const detail::state::Due& d : due) {
        // The host's own picture of the board is what goes out; the author's board already is it.
        detail::state::Picture pic;
        const detail::state::Got got = detail::state::Capture(d.board, now, pic);
        if (got == detail::state::Got::Ok) detail::join::FanOut(d.board, d.except, d.except);
        else if (got == detail::state::Got::Soon) detail::state::MarkChanged(d.board, d.except);  // owed still: the capture is not due
    }
    detail::join::Pump(now);
}

// The session ended: the tables of the world go, and so do the counts a client earned in it. When the last client leaves
// and the session lives on, the boards' revisions, the disk record, the held boards, an armed write and those counts (kept
// per proved guid for the session's life) are the host's own and stay; each leaver's send set and snapshot went with its
// slot (OnPeerLeft). Only the pacing of traffic to the departed goes.
void OnDisconnect(coop::subsystems::DisconnectEdge edge) {
    if (edge == coop::subsystems::DisconnectEdge::LastPeerLeft) {
        coop::content_budget::Clear();
        return;
    }
    OnWorldChange();
    detail::sink::ForgetStrikeCounts();
}

uint32_t RevisionOf(Kind kind, Key key) { return detail::state::Revision(detail::BoardKey{kind, key}); }

bool GateBlocked(Kind kind, Key key) {
    return detail::state::GateBlocked(detail::BoardKey{kind, key}, coop::net::NowMs(), coop::roster_ledger::OccupiedCount());
}

}  // namespace coop::object_content
