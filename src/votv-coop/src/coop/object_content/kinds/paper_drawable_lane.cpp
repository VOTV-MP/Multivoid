// coop/object_content/kinds/paper_drawable_lane.cpp -- the drawable paper's claim, its close and its baseline (see
// paper_drawable.h).

// Seam: ue_wrap/core/script_gate, a name watch on ui_paperDraw_C::quit. The widget calls quit from its own graph (Escape, the
// crumple, a spent pencil), which ProcessEvent never sees (docs/coop-dispatch-visibility.md), so the gate is the one place it is
// seen; the notebook's quit is watched the same way (coop/interactables/notebook_sync.cpp). The screen's own forced exits (the
// host's end request, a fall) run no quit: device_occupancy calls OnClose for them before it closes the interface, and a claim that
// ends with no close at all is caught by the claim-ended hook.

// The shape: the interface driver of `draw_<hash>` is dropped at the screen's falling edge, which would leave the host refusing the
// drawing (it holds the writer to the claim). So ONE function, OnClose, takes this lane's driver on the record while the interface
// still holds it and arms the write; the driver is dropped when the picture's end is reached (onSendEnd), when nothing is armed or in
// flight. The claim that outlives its screen is our divergence: MTA has no claim, its element data is last-write-wins
// (reference/mtasa-blue/Server/mods/deathmatch/logic/CGame.cpp:2715-2790); the precedent is the notebook's lane, which keeps its claim
// past the editor for the host's answer (coop/interactables/notebook_sync.cpp, RegisterLane).

#include "coop/object_content/kinds/paper_drawable.h"
#include "paper_drawable_detail.h"

#include "coop/object_content/content_detail.h"  // Sess: the session of the lane
#include "coop/interactables/device_occupancy.h"
#include "coop/net/session.h"
#include "coop/object_content/content.h"
#include "coop/object_content/content_dev.h"
#include "coop/player/players_registry.h"
#include "coop/notice/hint_feed.h"
#include "l10n/l10n.h"
#include "ue_wrap/actors/notebook.h"
#include "ue_wrap/actors/whiteboard.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/desk/device_screen.h"
#include "ue_wrap/facts/function_row.h"

#include <cstring>
#include <string>
#include <vector>

// The baseline: when the screen opens, the paper's picture is hashed; the capture of the write is compared with it by the lane's
// core (Hooks::unchangedSinceOpen) after the render thread has settled, so a read with no stroke sends nothing and a picture
// the paper held as saved is never re-sent. A paper has no stroke gate: its gate is taken once, at the screen's opening
// (OpenRefused, called by device_occupancy before the claim is asked).
UE_FACT_FN(kRowQuit, "object_content.paper", L"ui_paperDraw_C", L"quit", Declared);

namespace coop::object_content::paper_drawable::impl {
namespace {

namespace DO = coop::device_occupancy;
namespace SG = ue_wrap::script_gate;
namespace WB = ue_wrap::whiteboard_draw;
namespace N  = ue_wrap::notebook;

constexpr int kWatchTag = 0x5044;   // "PD": the tag of this lane's watch
// The longest the lane's driver may stand on a record: the bound the holder has to answer an end request in (the class's 10 s),
// and 5 s past it, so the host's bound ends a stuck row first.
constexpr uint32_t kKeepMaxMs = (10 + 5) * 1000;
// The game's own refusal hint type (the colour the other lanes' refusals use).
// The reads of a picture that fails with the render target in place, before the baseline is given up (the encode fails for a
// reason that stays, so a read each tick would only repeat it).
constexpr uint8_t kBaselineTries = 8;

DO::LaneId g_lane = DO::kNoLane;
ue_wrap::CachedObjRef g_closing;   // the paper the closing screen was open on: quit clears the widget's `paperDraw`

// One paper this peer's screen opened on, or holds the lane's driver for.
struct Held {
    Key      key = 0;
    bool     opened = false;        // the screen opened on it and has not closed through OnClose or the backstop
    bool     closed = false;        // OnClose ran for this opening
    bool     hasBaseline = false;
    uint64_t baseline = 0;
    uint8_t  baselineTries = 0;     // reads of the paper's picture that failed with its target there (kBaselineTries ends them)
};
std::vector<Held> g_held;

Held* FindHeld(Key key) {
    for (Held& h : g_held)
        if (h.key == key) return &h;
    return nullptr;
}

void EraseHeld(Key key) {
    for (size_t i = 0; i < g_held.size(); ++i)
        if (g_held[i].key == key) {
            g_held.erase(g_held.begin() + static_cast<std::ptrdiff_t>(i));
            return;
        }
}

bool Live() {
    coop::net::Session* const s = coop::object_content::detail::Sess();
    return s && s->running();
}

void Hint(const char* line) {
    if (line) coop::hint_feed::Say(line, coop::hint_feed::Kind::Refusal);
}

// The paper's picture as it is now, hashed, for the baseline. False when its render target does not exist yet.
bool HashPaper(void* paper, uint64_t& out) {
    void* const rt = N::PaperRt(paper);
    if (!rt) return false;
    WB::FlushRenderThread();
    coop::net::bulk::Bytes png;
    if (!WB::EncodeTarget(rt, 1, 1, png) || png.empty()) return false;
    out = HashOf(png);
    return true;
}

// Whether a drawing of this opening goes down with its claim: a picture already on its way (its capture differed from the open's), or
// a write armed over a paper that is no longer as its screen opened. Without a baseline the armed write would have sent.
bool DrawingLost(Key key, bool inFlight) {
    if (inFlight) return true;
    const Held* const h = FindHeld(key);
    void* const paper = PaperOfKey(key);
    if (!h || !paper) return false;
    if (!h->hasBaseline) return true;
    uint64_t now = 0;
    return HashPaper(paper, now) && now != h->baseline;
}

// The screen of this peer shows `paper` now.
bool ScreenShows(void* paper) {
    void* const local = coop::players::Registry::Get().Local();
    void* const widget = local ? ue_wrap::device_screen::ReadActiveInterface(local) : nullptr;
    return widget && N::PaperOf(widget) == paper;
}

// The driver goes when nothing is armed or on its way: the picture's end was reached, or the write was never armed.
void MaybeDrop(Key key) {
    if (WriteBusy(kKind, key)) return;
    wchar_t claimKey[kClaimKeyCap];
    EraseHeld(key);
    if (ClaimKeyOf(key, claimKey, kClaimKeyCap)) DO::Drop(claimKey, DO::LaneDriver(g_lane));
}

// ---- the close ----

// The one close: the paper's screen is closing on this peer. `reclaim`: the screen closed on its own and its claim's record ended
// with it (the claim-ended backstop), so the lane takes the claim anew for the write.
void Close(void* paper, const char* why, bool reclaim) {
    if (!paper || !Live() || g_lane == DO::kNoLane) return;
    Key key = 0;
    wchar_t claimKey[kClaimKeyCap];
    if (!KeyOfPaper(paper, key) || !ClaimKeyOf(key, claimKey, kClaimKeyCap)) return;
    Held* h = FindHeld(key);
    if (h && h->closed) return;       // one close per opening: the watch and a forced exit may both run, said once
    // MEASURE: whether the interface's claim still stands at each way the screen closes.
    const bool holds = DO::LocalHolds(claimKey);
    UE_LOGI("object_content: paper %016llx closes (%s): the claim %s", static_cast<unsigned long long>(key), why,
            holds ? "stands" : "does not stand");
    if (!holds && !reclaim) {         // no claim, no write: a refused claim, or a paper this peer never opened
        if (h) EraseHeld(key);        // and the opening ends here
        return;
    }
    if (!h) {
        g_held.push_back(Held{key});
        h = &g_held.back();
    }
    h->closed = true;
    h->opened = false;
    if (DO::Claim(claimKey, DO::LaneDriver(g_lane)) != DO::ClaimResult::Granted) {
        EraseHeld(key);
        return;
    }
    coop::object_content::OnCanvasClosed(kKind, key);   // a copy held for the screen lands now
    ArmWrite(kKind, key, true);                         // the picture is read after the core's settle
}

// The quit watch is registered from boot, so single-player runs it too: both halves return unless a session is live.
SG::Verdict OnQuitPre(const SG::Call& c) {
    if (!Live()) return SG::Verdict::Run;
    g_closing.Set(N::PaperOf(c.object));
    return SG::Verdict::Run;
}

void OnQuitPost(const SG::Call&) {
    if (!Live()) return;
    void* const paper = g_closing.Get();
    g_closing.Reset();
    Close(paper, "quit", false);
}

// ---- the opening ----

// device_occupancy: the open interface took the local claim `claimKey`.
void ClaimBegan(const wchar_t* claimKey) {
    Key key = 0;
    if (!ParseClaimKey(claimKey, key)) return;
    Held* h = FindHeld(key);
    if (!h) {
        g_held.push_back(Held{key});
        h = &g_held.back();
    }
    h->opened = true;
    h->closed = false;
    h->hasBaseline = false;
    h->baselineTries = 0;
    if (void* const paper = PaperOfKey(key)) h->hasBaseline = HashPaper(paper, h->baseline);
    dev::Note(dev::Event(dev::Seen::PenGranted, kKind, key));   // the screen's claim stands and its baseline is taken
}

// device_occupancy: the local claim `claimKey` is over, whichever way. A screen that opened and closed on its own (nothing ran quit and
// nothing forced it shut) is closed here, and the claim is taken anew for its write. A claim taken from a screen that still shows
// the paper (the host refused it, another peer holds it, the host ended it) is not: the claims base forces that screen shut with
// the same call, nothing was drawn under a claim, and a second claim would only be refused again.
void ClaimEnded(const wchar_t* claimKey) {
    Key key = 0;
    if (!ParseClaimKey(claimKey, key)) return;
    Held* const h = FindHeld(key);
    if (!h || !h->opened || h->closed) return;
    h->opened = false;   // once per opening
    // A paper destroyed under its screen (the crumple) has no live object: PaperOfKey answers null and nothing is armed.
    void* const paper = PaperOfKey(key);
    if (paper && ScreenShows(paper)) {
        EraseHeld(key);
        return;
    }
    Close(paper, "the claim ended", true);
}

// ---- the claim's end ----

// The lane's EndFn: the host asked this peer to end the claim, or the claim is over.
void PaperEnd(const wchar_t* claimKey, DO::EndCause cause, uint8_t) {
    Key key = 0;
    if (!ParseClaimKey(claimKey, key)) return;
    switch (cause) {
    case DO::EndCause::Requested:
        // A picture armed or on its way is waited for; nothing owed, the driver goes now.
        if (!FindHeld(key)) {
            DO::Drop(claimKey, DO::LaneDriver(g_lane));
            return;
        }
        MaybeDrop(key);
        return;
    case DO::EndCause::Lost:
    case DO::EndCause::Expired: {
        // A write still armed is cancelled; a picture already on its way is not (the host judges it and answers).
        const bool armed = WriteBusy(kKind, key);
        CancelWrite(kKind, key);
        const bool inFlight = WriteBusy(kKind, key);
        const bool lost = armed && DrawingLost(key, inFlight);
        EraseHeld(key);
        UE_LOGI("object_content: paper %016llx: the claim is %s -- %s", static_cast<unsigned long long>(key),
                cause == DO::EndCause::Lost ? "lost" : "expired",
                inFlight ? "the picture on its way is judged by the host" : lost ? "the drawing is not sent" : "nothing is owed");
        if (lost) dev::Note(dev::Event(dev::Seen::Unsent, kKind, key));
        if (lost) Hint(l10n::T("Your drawing on this paper was not saved."));
        return;
    }
    case DO::EndCause::Closed:
        // The world or the session went down: the paper may be dead, so no engine call.
        CancelWrite(kKind, key);
        EraseHeld(key);
        return;
    }
}

// HOST: the claims base ended, refused or lost a peer's claim of a paper: the host's picture of the paper goes to that peer, so
// whatever it drew over the host's value is pushed back (the claims base calls this after the verdict is queued).
void PaperHostVerdict(const wchar_t* claimKey, uint8_t slot, uint8_t, uint8_t) {
    Key key = 0;
    if (!ParseClaimKey(claimKey, key)) return;
    coop::object_content::QueueBoardTo(slot, kKind, key);
}

}  // namespace

uint64_t HashOf(const coop::net::bulk::Bytes& bytes) {
    uint64_t h = 1469598103934665603ull;   // FNV-1a
    for (uint8_t b : bytes) {
        h ^= b;
        h *= 1099511628211ull;
    }
    return h;
}

void InstallLane() {
    g_lane = DO::RegisterLane("paper_draw", &PaperEnd, kKeepMaxMs);
    if (g_lane == DO::kNoLane) UE_LOGE("object_content: the lane 'paper_draw' did not register -- no paper's drawing can be sent");
    DO::RegisterHostVerdict(L"draw_", &PaperHostVerdict);
    DO::RegisterClaimBegan(&ClaimBegan);
    DO::RegisterClaimEnded(&ClaimEnded);
    RegisterRtWatch();
    // A refusal is final for this game build: one attempt, the outcome said once.
    if (SG::WatchName(kRowQuit, kWatchTag, &OnQuitPre, &OnQuitPost))
        UE_LOGI("object_content: the watch on a paper's quit is registered");
    else
        UE_LOGE("object_content: the watch on a paper's quit was refused -- a paper's screen close is not seen");
}

void LaneTick() {
    Key gone = 0;
    while (TakeGone(gone)) {
        OnObjectGone(kKind, gone);
        DropPaper(gone);
    }
    // A screen opened on a paper that had no render target yet (it was just made): its baseline is taken once the target is there.
    for (Held& h : g_held) {
        if (!h.opened || h.closed || h.hasBaseline || h.baselineTries >= kBaselineTries) continue;
        void* const paper = PaperOfKey(h.key);
        if (!paper || !N::PaperRt(paper)) continue;   // no target yet: nothing is read and nothing counted
        h.hasBaseline = HashPaper(paper, h.baseline);
        if (!h.hasBaseline && ++h.baselineTries == kBaselineTries)
            UE_LOGW("object_content: paper %016llx: its picture could not be read at its open -- its write sends whatever the screen holds",
                    static_cast<unsigned long long>(h.key));
    }
}

void DropPaper(Key key) {
    if (!FindHeld(key)) return;
    wchar_t claimKey[kClaimKeyCap];
    CancelWrite(kKind, key);
    EraseHeld(key);
    if (g_lane != DO::kNoLane && ClaimKeyOf(key, claimKey, kClaimKeyCap)) DO::Drop(claimKey, DO::LaneDriver(g_lane));
}

void ForgetAll() {
    g_held.clear();
    g_closing.Reset();
}

void OnSendEnd(Key key, bool applied) {
    if (!FindHeld(key)) return;
    if (!applied)
        UE_LOGI("object_content: paper %016llx: the picture was not applied -- the host's paper comes back",
                static_cast<unsigned long long>(key));
    MaybeDrop(key);
}

bool WriteWaits(Key key) {
    wchar_t claimKey[kClaimKeyCap];
    return !dev::Red().newClaimEarly && ClaimKeyOf(key, claimKey, kClaimKeyCap) && DO::LocalClaimUnanswered(claimKey);
}

bool UnchangedSinceOpen(Key key, const coop::net::bulk::Bytes& bytes) {
    const Held* const h = FindHeld(key);
    return h && h->hasBaseline && HashOf(bytes) == h->baseline;
}

}  // namespace coop::object_content::paper_drawable::impl

namespace coop::object_content::paper_drawable {

void OnClose(void* paper, const char* why) { impl::Close(paper, why, false); }

bool OpenRefused(void* paper) {
    Key key = 0;
    if (!paper || !impl::Live() || !impl::KeyOfPaper(paper, key) || !coop::object_content::GateBlocked(kKind, key)) return false;
    UE_LOGI("object_content: paper %016llx: the screen is closed -- the host's picture has not landed",
            static_cast<unsigned long long>(key));
    impl::Hint(l10n::T("This paper is still being saved."));
    dev::Note(dev::Event(dev::Seen::PenCancelled, kKind, key, -1, 0, dev::kCancelGate, 0xFF));
    return true;
}

}  // namespace coop::object_content::paper_drawable
