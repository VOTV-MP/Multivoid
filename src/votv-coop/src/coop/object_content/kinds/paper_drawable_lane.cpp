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
#include "coop/text/utf8_codec.h"
#include "l10n/l10n.h"
#include "ue_wrap/actors/notebook.h"
#include "ue_wrap/actors/whiteboard.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/world/votv_lib.h"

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
constexpr uint8_t kRefusalHint = 1;

DO::LaneId g_lane = DO::kNoLane;
bool g_quitWatched = false;
ue_wrap::CachedObjRef g_closing;   // the paper the closing screen was open on: quit clears the widget's `paperDraw`

// One paper this peer's screen opened on, or holds the lane's driver for.
struct Held {
    Key      key = 0;
    bool     opened = false;        // the screen opened on it and has not closed through OnClose or the backstop
    bool     closed = false;        // OnClose ran for this opening
    bool     hasBaseline = false;
    uint64_t baseline = 0;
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
    void* const local = coop::players::Registry::Get().Local();
    std::wstring text;
    if (!local || !line || !coop::text::FromUtf8Strict(line, std::strlen(line), &text)) return;
    ue_wrap::votv_lib::AddHint(text, kRefusalHint, local);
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

// The driver goes when nothing is armed or on its way: the picture's end was reached, or the write was never armed.
void MaybeDrop(Key key) {
    if (WriteBusy(kKind, key)) return;
    wchar_t claimKey[kClaimKeyCap];
    EraseHeld(key);
    if (ClaimKeyOf(key, claimKey, kClaimKeyCap)) DO::Drop(claimKey, DO::LaneDriver(g_lane));
}

// ---- the close ----

// The one close: the paper's screen is closing on this peer. `reclaim`: the claim's record has ended already (the claim-ended
// backstop), so the lane takes the claim anew for the write.
void Close(void* paper, const char* why, bool reclaim) {
    if (!paper || !Live() || g_lane == DO::kNoLane) return;
    Key key = 0;
    wchar_t claimKey[kClaimKeyCap];
    if (!KeyOfPaper(paper, key) || !ClaimKeyOf(key, claimKey, kClaimKeyCap)) return;
    // MEASURE: whether the interface's claim still stands at each way the screen closes.
    const bool holds = DO::LocalHolds(claimKey);
    UE_LOGI("object_content: paper %016llx closes (%s): the claim %s", static_cast<unsigned long long>(key), why,
            holds ? "stands" : "does not stand");
    if (!holds && !reclaim) return;   // no claim, no write: a refused claim, or a paper this peer never opened
    Held* h = FindHeld(key);
    if (h && h->closed) return;       // one close per opening: the watch and a forced exit may both run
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

SG::Verdict OnQuitPre(const SG::Call& c) {
    g_closing.Set(N::PaperOf(c.object));
    return SG::Verdict::Run;
}

void OnQuitPost(const SG::Call&) {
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
    if (void* const paper = PaperOfKey(key)) h->hasBaseline = HashPaper(paper, h->baseline);
    dev::Note(dev::Event(dev::Seen::PenGranted, kKind, key));   // the screen's claim stands and its baseline is taken
}

// device_occupancy: the local claim `claimKey` is over, whichever way. A screen that opened and ended with no close (nothing ran quit
// and nothing forced it shut) is closed here; a claim lost to another peer is not re-taken (Claim answers Busy).
void ClaimEnded(const wchar_t* claimKey) {
    Key key = 0;
    if (!ParseClaimKey(claimKey, key)) return;
    Held* const h = FindHeld(key);
    if (!h || !h->opened || h->closed) return;
    h->opened = false;   // once: a refusal that ends the re-taken claim finds the screen no longer open
    // A paper destroyed under its screen (the crumple) has no live object: PaperOfKey answers null and nothing is armed.
    Close(PaperOfKey(key), "the claim ended", true);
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
    case DO::EndCause::Expired:
        CancelWrite(kKind, key);
        EraseHeld(key);
        UE_LOGI("object_content: paper %016llx: the claim is %s -- nothing is sent", static_cast<unsigned long long>(key),
                cause == DO::EndCause::Lost ? "lost" : "expired");
        if (cause == DO::EndCause::Lost) Hint(l10n::T("Your drawing on this paper was not saved."));
        return;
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
}

void LaneTick() {
    if (!g_quitWatched) g_quitWatched = SG::WatchName(kRowQuit, kWatchTag, &OnQuitPre, &OnQuitPost);
    Key gone = 0;
    while (TakeGone(gone)) {
        OnObjectGone(kKind, gone);
        DropPaper(gone);
    }
    // A screen opened on a paper that had no render target yet (it was just made): its baseline is taken once the target is there.
    for (Held& h : g_held) {
        if (!h.opened || h.closed || h.hasBaseline) continue;
        if (void* const paper = PaperOfKey(h.key)) h.hasBaseline = HashPaper(paper, h.baseline);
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
