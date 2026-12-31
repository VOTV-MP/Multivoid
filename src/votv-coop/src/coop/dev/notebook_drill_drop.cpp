// coop/dev/notebook_drill_drop.cpp -- the notebook drill's drop arm: a client takes the notebook into its hand and puts
// it down again, three times. See coop/dev/notebook_drill.h.
//
//   hand   -- the client opens the sheet it holds, writes and closes: its claim is let go at the close, with no answer
//             waited for. Judged by the client, on the lane's count at the quit.
//   owed   -- the host reads the notebook, the client takes it and drops it with a page: the host's new copy reads it.
//   reload -- the host opens the new copy before the record lands, then closes: the page is on it and stays.
// In play: a player puts down a notebook whose page the host has not got, while another reads it (owed) or opens it
// right after (reload). The drill writes that page into the copy at the take's own verb instead of typing it, so
// that no record that waited for the copy is applied over it.
// The client runs with drop_record_withheld=1, so the record goes when the drill publishes it: after the host has seen
// the new copy, and in step reload after the host's editor stands open. A step ends on a state or a word; a bound says
// INVALID only. Verdict: the host's `rig: VERDICT notebook-drop`; a failed step also prints "STEP FAIL <step>". With the
// reds armed (drop_red), each for its own step alone, the drill goes on after a failed step.

#include "notebook_drill_detail.h"  // what the two files share (src-local)

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/director/director.h"
#include "coop/dev/director/routes.h"
#include "coop/dev/drill_marker.h"
#include "coop/dev/drill_props.h"
#include "coop/element/element.h"
#include "coop/element/registry.h"
#include "coop/interactables/device_occupancy.h"
#include "coop/interactables/notebook_sync.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"
#include "coop/player/players_registry.h"
#include "coop/player/puppet_drive.h"
#include "coop/player/remote_player.h"
#include "coop/props/prop_act_request.h"
#include "coop/props/prop_save_data.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"

#include "ue_wrap/actors/notebook.h"
#include "ue_wrap/actors/prop.h"
#include "ue_wrap/actors/prop_use.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/desk/device_screen.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_attach.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/engine/engine_player_verbs.h"

#include <windows.h>

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace coop::dev::notebook_drill::detail {
namespace {

namespace D  = coop::director;
namespace DM = coop::dev::drill_marker;
namespace DP = coop::dev::drill_props;
namespace DS = ue_wrap::device_screen;
namespace E  = ue_wrap::engine;
namespace EL = coop::element;
namespace N  = ue_wrap::notebook;
namespace NS = coop::notebook_sync;
namespace OI = ue_wrap::object_index;
namespace PU = ue_wrap::prop_use;
namespace R  = ue_wrap::reflection;
namespace RV = coop::rig_verdict;
namespace DO = coop::device_occupancy;
using ue_wrap::FVector;

constexpr const wchar_t* kBookClass = L"prop_notebook_C";
constexpr uint8_t kActOpen = 4;   // prop_notebook_C's open action
constexpr uint8_t kClientSlot = 1;
constexpr const wchar_t* kSeedPage   = L"notebook drop drill: the page the host wrote";
constexpr const wchar_t* kHandPage   = L"notebook drop drill: the page written in the hand";
constexpr const wchar_t* kOwedPage   = L"notebook drop drill: the page dropped while the host reads";
constexpr const wchar_t* kReloadPage = L"notebook drop drill: the page that lands under the host's editor";
constexpr float    kReachCm = 150.f;
constexpr int      kWalkDeadlineS = 300;
constexpr uint64_t kCheckEveryMs = 250;
constexpr uint64_t kLegBoundMs = 60000;      // failure bounds only: each leg ends on a state or a word
constexpr uint64_t kWalkBoundMs = 480000;    // the client's join and walk
constexpr int      kReloadTicks = 30;        // the reload is posted behind the apply: ticks after the page landed

// The words of the two peers: the word in the top byte, its value below it.
enum class Word : uint32_t { None, HandDone, Dropped, Published, Open, Seen, Next };

uint64_t NowMs() { return ::GetTickCount64(); }

void Send(coop::net::Session& s, Word w, uint32_t value) {
    DM::Send(s, DM::Tag::kNotebookDrop, (static_cast<uint32_t>(w) << 24) | (value & 0xFFFFFF));
}

uint32_t g_read = 0;   // markers of this peer's inbox taken so far

// The next word of the other peer, when one has arrived.
bool Take(Word& w, uint32_t& value) {
    if (DM::Count(DM::Tag::kNotebookDrop) <= g_read) return false;
    const uint32_t t = DM::TokenAt(DM::Tag::kNotebookDrop, g_read++);
    w = static_cast<Word>(t >> 24);
    value = t & 0xFFFFFF;
    return true;
}

struct Find {
    const std::wstring* key = nullptr;
    void* skip = nullptr;
    void* found = nullptr;
};

void OnBook(void* ctx, void* obj, int32_t) {
    Find& f = *static_cast<Find*>(ctx);
    // A hand's own actor, here or mirrored, carries the item's key and is no copy in the world.
    if (!f.found && obj != f.skip && ue_wrap::prop::GetKeyString(obj) == *f.key && !coop::hand_item::IsHandAxisActor(obj))
        f.found = obj;
}

// The live world notebook of that key, other than `skip`.
void* BookOfKey(const std::wstring& key, void* skip) {
    void* const cls = OI::ClassByName(kBookClass);
    if (!cls || key.empty()) return nullptr;
    Find f{&key, skip, nullptr};
    OI::ForEachInstance(cls, &OnBook, &f);
    return f.found;
}

std::wstring FirstPage(void* book) {
    std::vector<std::wstring> pages;
    return book && N::ReadPages(book, pages) && !pages.empty() ? pages[0] : std::wstring(L"(no page read)");
}

// The game's open on `book`, as a press runs it. True when the editor then stands on it.
bool OpenOn(void* me, void* book) {
    void* const root = E::RootComponentOf(book);
    FVector at{};
    return DS::EnsureResolved() && root && E::TryGetActorLocation(book, at) &&
           PU::CallActionOptionIndex(book, me, root, at, kActOpen, root) &&
           N::NotebookOf(DS::ReadActiveInterface(me)) == book;
}

struct State {
    int step = 0;
    int ticks = 0;
    uint64_t since = 0, next = 0;
    bool over = false;
};
void Enter(State& st, int step) {
    st.step = step;
    st.ticks = 0;
    st.since = NowMs();
    st.next = 0;
}
bool Expired(const State& st, uint64_t bound) { return NowMs() - st.since > bound; }
bool Due(State& st) {
    if (NowMs() < st.next) return false;
    st.next = NowMs() + kCheckEveryMs;
    return true;
}

void Invalid(State& st, const std::string& why) {
    coop::prop_act_request::dev::SetBeforeVerb(nullptr);
    UE_LOGW("[NOTE-DRILL] ABANDONED drop: %s", why.c_str());
    RV::Say("notebook-drop", RV::Outcome::Invalid, "%s", why.c_str());
    NS::dev::SetRed(0);
    st.over = true;
}

void StepFail(const char* step, const std::wstring& what) {
    UE_LOGW("[NOTE-DRILL] STEP FAIL %s: %ls", step, what.c_str());
}

// ---- HOST ---------------------------------------------------------------------------------------

enum class H : int { Arm, Settle, Hand, Drop1, Published1, Claim2, Drop2, Land2, Release2, Drop3, Claim3, Land3, Close };

struct Host {
    State st;
    ue_wrap::CachedObjRef book;   // the host's copy of the moment
    std::wstring key, claim;
    NS::dev::Stats before;
    bool dropped = false;         // the client's word of this leg's drop
    std::string failed;
} g_h;

void HostEnd() {
    Host& h = g_h;
    h.st.over = true;
    NS::dev::SetRed(0);
    if (h.failed.empty())
        RV::Say("notebook-drop", RV::Outcome::Pass, "the held sheet waited for no answer, the dropped page landed, and "
                "the open editor kept it");
    else
        RV::Say("notebook-drop", RV::Outcome::Fail, "steps: %s", h.failed.c_str());
}

void HostFailed(const char* step, const std::wstring& what, bool red) {
    Host& h = g_h;
    StepFail(step, what);
    if (!h.failed.empty()) h.failed += ", ";
    h.failed += step;
    if (!red) HostEnd();
}

// The new copy of the client's drop: the live notebook of the key that is not the one that went.
void* NewCopy() {
    void* const b = BookOfKey(g_h.key, g_h.book.Get());   // null once the old one died
    return b && EL::Registry::Get().EidForActor(b) != EL::kInvalidId ? b : nullptr;
}

void HostTick(coop::net::Session& s, void* me, bool red) {
    Host& h = g_h;
    State& st = h.st;
    Word w = Word::None;
    uint32_t value = 0;
    const bool heard = st.step > static_cast<int>(H::Settle) && st.step != static_cast<int>(H::Close) && Take(w, value);
    if (heard && w == Word::Dropped) h.dropped = true;
    switch (static_cast<H>(st.step)) {
    case H::Arm: {
        coop::RemotePlayer& rp = coop::puppet_drive::Puppet(kClientSlot);
        if (!rp.valid() || !rp.HasPose() || !Due(st)) return;
        if (!st.since) st.since = NowMs();
        void* book = nullptr;
        if (const char* why = DropBook(me, &book)) {
            if (Expired(st, kLegBoundMs)) Invalid(st, why);
            return;
        }
        h.book.Set(book);
        return Enter(st, static_cast<int>(H::Settle));
    }
    case H::Settle: {
        if (!Due(st)) return;
        void* const book = h.book.Get();
        if (!book) return Invalid(st, "the host's notebook died before it was seeded");
        if (!DP::HasKey(book) || EL::Registry::Get().EidForActor(book) == EL::kInvalidId) {
            if (Expired(st, kLegBoundMs)) Invalid(st, "the dropped notebook took no key or element id");
            return;
        }
        h.key = ue_wrap::prop::GetKeyString(book);
        h.claim = DS::ClassifyDeviceActorClaimKey(book);
        if (h.claim.empty() || !N::WritePages(book, {std::wstring(kSeedPage)}))
            return Invalid(st, "the notebook's claim key or its seed page did not take");
        coop::prop_save_data::Publish(&s, book, h.key);
        return Enter(st, static_cast<int>(H::Hand));
    }
    case H::Hand:
        if (heard && w == Word::HandDone) {
            if (value != 1) HostFailed("hand", L"the client's claim waited for an answer (the client's line)", red);
            if (!st.over) Enter(st, static_cast<int>(H::Drop1));
        } else if (Expired(st, kWalkBoundMs)) {
            Invalid(st, "the client never said how its held sheet closed");
        }
        return;
    case H::Drop1:
    case H::Drop2:
    case H::Drop3: {
        void* const copy = h.dropped && Due(st) ? NewCopy() : nullptr;
        if (!copy) {
            if (Expired(st, kLegBoundMs)) Invalid(st, "the client's dropped notebook never stood on the host");
            return;
        }
        h.dropped = false;
        h.book.Set(copy);
        if (st.step == static_cast<int>(H::Drop1)) {
            Send(s, Word::Seen, 1);
            return Enter(st, static_cast<int>(H::Published1));
        }
        h.before = NS::dev::StatsNow();
        if (st.step == static_cast<int>(H::Drop2)) {
            if (DO::HolderOf(h.claim.c_str()) != 0)
                return Invalid(st, "the host no longer held the claim of the copy that went into the pocket");
            if (red) NS::dev::SetRed(NS::dev::kRedOwed);
            Send(s, Word::Seen, 2);
            return Enter(st, static_cast<int>(H::Land2));
        }
        if (!OpenOn(me, copy)) return Invalid(st, "the host's editor did not open on the new copy");
        return Enter(st, static_cast<int>(H::Claim3));
    }
    case H::Published1: {
        if (!heard || w != Word::Published) {
            if (Expired(st, kLegBoundMs)) Invalid(st, "the client never said it published its first drop");
            return;
        }
        void* const copy = h.book.Get();
        if (!copy || !OpenOn(me, copy)) return Invalid(st, "the host's editor did not open on the dropped notebook");
        return Enter(st, static_cast<int>(H::Claim2));
    }
    case H::Claim2:
    case H::Claim3: {
        // The claim follows the open by the occupancy poll: the leg goes on when the host's table names the host.
        if (DO::HolderOf(h.claim.c_str()) != 0) {
            if (Expired(st, kLegBoundMs)) Invalid(st, "the host's open editor never held the notebook's claim");
            return;
        }
        if (st.step == static_cast<int>(H::Claim2)) {
            Send(s, Word::Open, 2);
            return Enter(st, static_cast<int>(H::Drop2));
        }
        if (red) NS::dev::SetRed(NS::dev::kRedReload);
        Send(s, Word::Seen, 3);
        return Enter(st, static_cast<int>(H::Land3));
    }
    case H::Land2: {
        void* const copy = h.book.Get();
        if (!copy) return Invalid(st, "the host's new copy died before its record");
        const bool landed = FirstPage(copy) == kOwedPage;
        const bool refused = NS::dev::StatsNow().refused > h.before.refused;
        if (!landed && !refused) {
            if (DO::HolderOf(h.claim.c_str()) != 0) return Invalid(st, "the host's claim ended before the record came");
            if (Expired(st, kLegBoundMs)) Invalid(st, "the record of the second drop neither landed nor was refused");
            return;
        }
        NS::dev::SetRed(0);
        if (refused) HostFailed("owed", L"the host refused the record its own spawn waited for", red);
        else UE_LOGI("[NOTE-DRILL] host STEP PASS owed: the new copy reads the dropped page while the host held the claim");
        if (st.over) return;
        DS::ForceExitInterface(me);
        return Enter(st, static_cast<int>(H::Release2));
    }
    case H::Release2:
        if (DO::HolderOf(h.claim.c_str()) != 0xFF) {
            if (Expired(st, kLegBoundMs)) Invalid(st, "the host's claim was not let go");
            return;
        }
        Send(s, Word::Next, 3);
        return Enter(st, static_cast<int>(H::Drop3));
    case H::Land3: {
        void* const copy = h.book.Get();
        if (!copy) return Invalid(st, "the host's new copy died before its record");
        if (NS::dev::StatsNow().refused > h.before.refused) {
            HostFailed("reload", L"the host refused the record, so nothing landed under its editor", red);
            if (!st.over) HostEnd();
            return;
        }
        if (FirstPage(copy) != kReloadPage) {
            if (Expired(st, kLegBoundMs)) Invalid(st, "the record of the third drop never landed");
            return;
        }
        NS::dev::SetRed(0);
        return Enter(st, static_cast<int>(H::Close));
    }
    case H::Close: {
        if (++st.ticks < kReloadTicks) return;
        void* const copy = h.book.Get();
        void* const widget = DS::ReadActiveInterface(me);
        if (!copy || N::NotebookOf(widget) != copy) return Invalid(st, "the host's editor left the new copy unasked");
        if (!N::CallQuit(widget, false)) return Invalid(st, "the editor's quit did not dispatch");
        DS::ForceExitInterface(me);
        const std::wstring page = FirstPage(copy);
        if (page != kReloadPage) HostFailed("reload", L"the close left the page reading '" + page + L"'", red);
        else UE_LOGI("[NOTE-DRILL] host STEP PASS reload: the editor showed the landed page and its close kept it");
        if (!st.over) HostEnd();
        return;
    }
    }
}

// ---- CLIENT -------------------------------------------------------------------------------------

enum class C : int { Arm, Find, Walk, Take, Held, HandOpen, HandClose, HandRelease, Drop, Seen, Wait };

struct Client {
    State st;
    int leg = 1;                  // which of the three drops
    std::wstring key, claim;
    ue_wrap::CachedObjRef book;   // the world notebook before the take, then the dropped one
    bool handFailed = false;
    std::shared_ptr<D::BackgroundWalk> walk;
} g_c;

void CEnter(C step) { Enter(g_c.st, static_cast<int>(step)); }

struct Seeded { void* found = nullptr; };
void OnSeeded(void* ctx, void* obj, int32_t) {
    Seeded& f = *static_cast<Seeded*>(ctx);
    if (!f.found && FirstPage(obj) == kSeedPage) f.found = obj;
}

// The page the leg's drop carries: none on the first, whose page the hand step types.
const wchar_t* LegPage(int leg) { return leg == 2 ? kOwedPage : leg == 3 ? kReloadPage : nullptr; }

// At the replayed take's verb, after a record that waited for the copy was applied to it: the leg's page goes on last.
void WritePageAtTake(void* target) {
    const wchar_t* const page = LegPage(g_c.leg);
    if (page && target == g_c.book.Get()) N::WritePages(target, {std::wstring(page)});
}

// False, the drill's INVALID said, when `book` does not read the leg's page: what it carries on is not the drill's.
bool CarriesLegPage(State& st, void* book, int leg, const char* what) {
    const wchar_t* const page = LegPage(leg);
    if (!page) return true;
    const std::wstring read = FirstPage(book);
    if (read == page) return true;
    UE_LOGW("[NOTE-DRILL] the %s of leg %d reads '%ls'", what, leg, read.c_str());
    Invalid(st, std::string("the ") + what + " carries no " + (leg == 2 ? "owed" : "reload") +
                    " page: its first page has " + std::to_string(read.size()) + " characters, not " +
                    std::to_string(std::wstring(page).size()));
    return false;
}

void ClientTick(coop::net::Session& s, void* me, bool red) {
    Client& c = g_c;
    State& st = c.st;
    Word w = Word::None;
    uint32_t value = 0;
    switch (static_cast<C>(st.step)) {
    case C::Arm:
        if (!coop::net_pump::HasAnnouncedWorldReady() ||
            coop::join_progress::CurrentPhase() != coop::join_progress::Phase::Idle)
            return;
        if (!coop::config::ResolveFlag(::coop::config_registry::rows::drop_record_withheld))
            return Invalid(st, "the client runs without drop_record_withheld=1");
        return CEnter(C::Find);
    case C::Find: {
        if (!Due(st)) return;
        Seeded f;
        if (void* const cls = OI::ClassByName(kBookClass)) OI::ForEachInstance(cls, &OnSeeded, &f);
        FVector from{}, at{};
        if (!f.found) {
            if (Expired(st, kWalkBoundMs)) Invalid(st, "the host's notebook never stood in this world with its page");
            return;
        }
        if (!E::TryGetActorLocation(f.found, at) || !E::TryGetActorLocation(me, from) ||
            !D::RouteInLegs(me, from, at, kReachCm))
            return Invalid(st, "no NavMesh route reaches the notebook");
        c.book.Set(f.found);
        c.key = ue_wrap::prop::GetKeyString(f.found);
        c.claim = DS::ClassifyDeviceActorClaimKey(f.found);
        c.walk = D::StartBackgroundWalk(at, kReachCm, kWalkDeadlineS);
        return CEnter(C::Walk);
    }
    case C::Walk: {
        const int state = c.walk ? c.walk->state.load() : 2;
        if (state == 0) return;
        if (state == 2) return Invalid(st, "the walk to the notebook did not arrive");
        return CEnter(C::Take);
    }
    case C::Take: {
        // A guest's take of a world prop is asked of the host and replayed on its grant, so this call answers
        // `collected` false: the hand holding the notebook (Held) is what says the take happened.
        void* const book = c.book.Get();
        coop::prop_act_request::dev::SetBeforeVerb(&WritePageAtTake);
        bool collected = false;
        if (!book || !E::CallMainPlayerHoldObject(me, book, collected))
            return Invalid(st, "the game's take of the notebook did not run");
        return CEnter(C::Held);
    }
    case C::Held: {
        void* const held = coop::hand_item::LocalHandActor();
        if (!held || ue_wrap::prop::GetKeyString(held) != c.key) {
            if (Expired(st, kLegBoundMs)) Invalid(st, "the hand never held the notebook");
            return;
        }
        coop::prop_act_request::dev::SetBeforeVerb(nullptr);
        if (!CarriesLegPage(st, held, c.leg, "hand's sheet")) return;
        return CEnter(c.leg == 1 ? C::HandOpen : C::Drop);
    }
    case C::HandOpen: {
        void* const held = coop::hand_item::LocalHandActor();
        if (!held || !OpenOn(me, held)) return Invalid(st, "the editor did not open on the sheet in the hand");
        return CEnter(C::HandClose);
    }
    case C::HandClose: {
        if (DO::HolderOf(c.claim.c_str()) != coop::players::Registry::Get().LocalPeerId() ||
            DO::LocalClaimUnanswered(c.claim.c_str())) {
            if (Expired(st, kLegBoundMs)) Invalid(st, "the host never granted the claim of the sheet in the hand");
            return;
        }
        void* const widget = DS::ReadActiveInterface(me);
        const uint32_t published = NS::dev::StatsNow().published;
        const uint32_t kept = DO::dev::LaneStatsOf("notebook").claimedOnClose;
        if (red) NS::dev::SetRed(NS::dev::kRedHand);
        const bool closed = N::SetEditorText(widget, kHandPage) && N::CallQuit(widget, false);
        NS::dev::SetRed(0);
        if (!closed) return Invalid(st, "the editor's box or its quit did not dispatch");
        DS::ForceExitInterface(me);
        if (NS::dev::StatsNow().published == published) return Invalid(st, "the close of the held sheet published nothing");
        // Judged at the quit's own edge: the lane kept the claim for an answer the host cannot give, or it did not.
        c.handFailed = DO::dev::LaneStatsOf("notebook").claimedOnClose != kept;
        if (c.handFailed) StepFail("hand", L"the lane kept the claim past the close of a sheet in the hand");
        return CEnter(C::HandRelease);
    }
    case C::HandRelease:
        if (DO::LocalHolds(c.claim.c_str())) {
            if (Expired(st, kLegBoundMs)) Invalid(st, "the claim of the held sheet was never let go");
            return;
        }
        if (!c.handFailed) UE_LOGI("[NOTE-DRILL] client STEP PASS hand: the claim went with the close");
        Send(s, Word::HandDone, c.handFailed ? 2 : 1);
        if (c.handFailed && !red) {   // the host says the verdict
            st.over = true;
            return;
        }
        return CEnter(C::Drop);
    case C::Drop: {
        void* const held = coop::hand_item::LocalHandActor();
        if (!held || !E::InvokeMainPlayerSimulateDrop(me, false, false, true))
            return Invalid(st, "the client's drop did not run");
        c.book.Reset();
        CEnter(C::Seen);
        Send(s, Word::Dropped, static_cast<uint32_t>(c.leg));
        return;
    }
    case C::Seen: {
        if (!Take(w, value) || w != Word::Seen) {
            if (Expired(st, kLegBoundMs)) Invalid(st, "the host never said it saw the dropped notebook");
            return;
        }
        void* const book = BookOfKey(c.key, nullptr);
        if (book && !CarriesLegPage(st, book, c.leg, "dropped copy")) return;
        if (!book || !coop::prop_save_data::Publish(&s, book, c.key))
            return Invalid(st, "the dropped notebook's record could not be published");
        c.book.Set(book);
        Send(s, Word::Published, static_cast<uint32_t>(c.leg));
        if (c.leg == 3) {
            UE_LOGI("[NOTE-DRILL] client drop DONE");
            st.over = true;
            return;
        }
        return CEnter(C::Wait);
    }
    case C::Wait:   // the host's word opens the next leg: its editor stands on the copy, or has let go of it
        if (!Take(w, value) || (w != Word::Open && w != Word::Next)) {
            if (Expired(st, kLegBoundMs)) Invalid(st, "the host never opened the next leg");
            return;
        }
        c.leg = static_cast<int>(value);
        return CEnter(C::Take);
    }
}

}  // namespace

void DropArmTick(coop::net::Session& s, bool red) {
    void* const me = coop::players::Registry::Get().Local();
    if (!me) return;
    DM::Enable();
    if (s.role() == coop::net::Role::Host) {
        if (!g_h.st.over) HostTick(s, me, red);
    } else if (coop::players::Registry::Get().LocalPeerId() == kClientSlot && !g_c.st.over) {
        ClientTick(s, me, red);
    }
}

void DropArmReset() {
    if (g_c.walk && g_c.walk->state.load() == 0) D::CancelBackgroundWalk(*g_c.walk);
    coop::prop_act_request::dev::SetBeforeVerb(nullptr);
    g_h = Host{};
    g_c = Client{};
    g_read = 0;
}

}  // namespace coop::dev::notebook_drill::detail
