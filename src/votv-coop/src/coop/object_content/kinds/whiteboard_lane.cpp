// coop/object_content/kinds/whiteboard_lane.cpp -- the whiteboard's claim and its pen (see whiteboard.h).
//
// Seam: ue_wrap/core/script_gate, a name watch on whiteboard_C::initDraw. The board's own prop calls initDraw(true, pen) at
// the pen-down and initDraw(false) at the release through the Blueprint's local calls, which ProcessEvent never sees
// (docs/coop-dispatch-visibility.md), so the gate is the one place both are seen and the pen-down can be refused.
//
// The shape: the claim `wb_<hash>` is held by this lane's DRIVER from the first pen-down until the picture of the last
// stroke reached the host (its BulkEnd): the release never overtakes the picture. A pen-down on a board another peer holds,
// or whose host picture has not landed here yet, is cancelled and told to the player. The picture is sent by the lane's
// core (content_send): a 600 ms trailing debounce after the pen-up, a settle, the capture, the stream.
//
// A stroke's end that this lane causes (a refused claim, a lost one, the host's end request) is one initDraw(false, null)
// under `g_ending`, so the watch ignores its own call. The driver drops only when no stroke is open, no write is armed or in
// flight: `WriteBusy` is the core's word for the last two.

#include "coop/object_content/kinds/whiteboard.h"
#include "whiteboard_detail.h"

#include "coop/object_content/content_detail.h"  // IsHost, Sess: the role and the session of the lane

#include "coop/comms/peer_action_feed.h"  // AnnounceDirect: the busy line
#include "coop/interactables/device_occupancy.h"
#include "coop/net/protocol.h"  // claim_refusal
#include "coop/net/session.h"
#include "coop/object_content/content.h"
#include "coop/object_content/content_dev.h"
#include "coop/player/players_registry.h"
#include "coop/props/prop_sound.h"  // PlayDenyClick
#include "coop/text/utf8_codec.h"
#include "l10n/l10n.h"
#include "ue_wrap/actors/whiteboard.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/world/votv_lib.h"

#include <cstring>
#include <string>
#include <vector>

UE_FACT_FN(kRowInitDraw, "object_content.whiteboard", L"whiteboard_C", L"initDraw", Declared);
UE_FACT_FN(kRowMakeRt, "object_content.whiteboard", L"whiteboard_C", L"makeRT", Declared);

namespace coop::object_content::whiteboard::impl {
namespace {

namespace DO = coop::device_occupancy;
namespace SG = ue_wrap::script_gate;
namespace WB = ue_wrap::whiteboard_draw;
namespace R  = ue_wrap::reflection;

constexpr int kWatchTag = 0x5742;   // "WB": the tag of this lane's watches
// The longest the lane's driver may stand on a record: the class's age cap (300 s), the bound the holder has to answer an end
// request in (10 s), and 5 s past it so the host's bound ends a stuck row first.
constexpr uint32_t kKeepMaxMs = (300 + 10 + 5) * 1000;
// The game's own refusal hint type (the colour the other lanes' refusals use).
constexpr uint8_t kRefusalHint = 1;

DO::LaneId g_lane = DO::kNoLane;
bool g_ending = false;         // the lane's own initDraw(false): the watch lets it pass

// One board this peer holds the lane's driver for.
struct Held {
    Key  key = 0;
    bool strokeOpen = false;   // a pen-down was granted and its release has not come
    bool unsent = false;       // ink that no capture has covered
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

uint8_t MySlot() { return coop::players::Registry::Get().LocalPeerId(); }

// ---- what the player is told ----

enum class Say : uint8_t { SomeoneElse, OtherBoard, Saving, Cooldown, NotHere, TurnEnded };

const char* TextOf(Say what) {
    switch (what) {
    case Say::SomeoneElse: return l10n::T("Someone else is drawing on this board.");
    case Say::OtherBoard:  return l10n::T("Finish saving your other board first.");
    case Say::Saving:      return l10n::T("This board is still being saved.");
    case Say::Cooldown:    return l10n::T("Wait a moment before drawing on this board again.");
    case Say::NotHere:     return l10n::T("You cannot draw on this board from here.");
    case Say::TurnEnded:   return l10n::T("Your turn on this board has ended.");
    }
    return nullptr;
}

void SayHint(Say what) {
    void* const local = coop::players::Registry::Get().Local();
    const char* const line = TextOf(what);
    std::wstring text;
    if (!local || !line || !coop::text::FromUtf8Strict(line, std::strlen(line), &text)) return;
    ue_wrap::votv_lib::AddHint(text, kRefusalHint, local);
}

// The busy line: "<nick> is using the whiteboard" and the deny click, for a board another peer holds. The class's display name
// is the one the line is given.
void SayBusy(uint8_t holder) {
    void* const local = coop::players::Registry::Get().Local();
    if (local) coop::prop_sound::PlayDenyClick(local);
    if (holder == 0xFF || holder == MySlot()) {
        SayHint(Say::SomeoneElse);
        return;
    }
    coop::peer_action_feed::AnnounceDirect(holder, coop::peer_action_feed::Action::UsingDevice, L"the whiteboard");
}

// The host's op 4 reason (claim_refusal::k*) said to the player. 0 is a lost race (the table names the holder: busy) or
// the host's bound end of this peer's own claim (the table names none: its turn ended). The class's validator refusing the
// board (kUnknownClass) is a board the host does not hold or that this player stands too far from.
void SayRefusal(const wchar_t* claimKey, uint8_t reason) {
    namespace CR = coop::net::claim_refusal;
    switch (reason) {
    case CR::kClassCap:
    case CR::kRowCap:
        SayHint(Say::OtherBoard);
        return;
    case CR::kCooldown:
    case CR::kRate:
        SayHint(Say::Cooldown);
        return;
    case CR::kUnknownClass:
        SayHint(Say::NotHere);
        return;
    default: {
        const uint8_t holder = DO::HolderOf(claimKey);
        if (holder == 0xFF) SayHint(Say::TurnEnded);
        else SayBusy(holder);
        return;
    }
    }
}

// ---- the stroke ----

bool ActiveParam(const SG::Call& c) {
    static R::ParamOffset sActive{L"active"};
    const int32_t off = sActive.Of(c.function);
    return off >= 0 && c.locals && c.locals[off] != 0;
}

// The stroke this lane ends itself: one initDraw(false, null) the watch lets pass.
void EndStroke(void* surface) {
    if (!surface) return;
    g_ending = true;
    WB::InitDraw(surface, false, nullptr);
    g_ending = false;
}

// The driver goes when no stroke is open and no picture is armed or on its way.
void MaybeDrop(Key key) {
    Held* const h = FindHeld(key);
    if (!h || h->strokeOpen || WriteBusy(kKind, key)) return;
    wchar_t claimKey[kClaimKeyCap];
    EraseHeld(key);
    if (ClaimKeyOf(key, claimKey, kClaimKeyCap)) DO::Drop(claimKey, DO::LaneDriver(g_lane));
}

// The pen-down opened a canvas: the claim, or the stroke ended again.
void StrokeBegan(void* surface, Key key) {
    wchar_t claimKey[kClaimKeyCap];
    if (!ClaimKeyOf(key, claimKey, kClaimKeyCap)) return;
    uint8_t holder = 0xFF;
    uint8_t refusal = 0;
    if (DO::Claim(claimKey, DO::LaneDriver(g_lane), &holder, &refusal) == DO::ClaimResult::Granted) {
        Held* h = FindHeld(key);
        if (!h) {
            g_held.push_back(Held{key, false, false});
            h = &g_held.back();
        }
        h->strokeOpen = true;
        h->unsent = true;
        CancelWrite(kKind, key);   // a new pen-down by the holder cancels the debounce
        UE_LOGI("object_content: whiteboard %016llx: the pen-down holds the claim", static_cast<unsigned long long>(key));
        dev::Note(dev::Event(dev::Seen::PenGranted, kKind, key));
        return;
    }
    // Busy: another slot holds it in this peer's table, or the host refused the claim at once (one board per player).
    EndStroke(surface);
    OnCanvasClosed(kKind, key);
    UE_LOGI("object_content: whiteboard %016llx: the claim was refused (holder %u) -- the stroke is ended",
            static_cast<unsigned long long>(key), static_cast<unsigned>(holder));
    dev::Note(dev::Event(dev::Seen::PenForced, kKind, key, -1, 0, dev::kForceBusy, holder));
    if (holder != 0xFF) SayBusy(holder);
    else if (refusal != 0) SayRefusal(claimKey, refusal);   // the host's own claim, refused by its classes: the same words
    else SayHint(Say::OtherBoard);
}

// The release closed the canvas.
void StrokeEnded(Key key) {
    OnCanvasClosed(kKind, key);   // a copy held for the closed canvas lands now
    Held* const h = FindHeld(key);
    if (!h || !h->strokeOpen) return;   // a board this peer does not hold, or the stray release of a cancelled pen-down
    h->strokeOpen = false;
    ArmWrite(kKind, key, false);
}

SG::Verdict OnInitDrawPre(const SG::Call& c) {
    if (g_ending || !Live() || !ActiveParam(c)) return SG::Verdict::Run;
    Key key = 0;
    if (!KeyOfSurface(c.object, key)) return SG::Verdict::Run;   // a board with no prop key is not synced and takes no claim
    wchar_t claimKey[kClaimKeyCap];
    if (!ClaimKeyOf(key, claimKey, kClaimKeyCap)) return SG::Verdict::Run;
    const uint8_t holder = DO::HolderOf(claimKey);
    // The drill's red (never set in play): a board another peer holds is not refused here.
    if (holder != 0xFF && holder != MySlot() && !dev::Red().claimOff) {
        UE_LOGI("object_content: whiteboard %016llx: the pen-down is cancelled -- slot %u holds the board",
                static_cast<unsigned long long>(key), static_cast<unsigned>(holder));
        SayHint(Say::SomeoneElse);
        dev::Note(dev::Event(dev::Seen::PenCancelled, kKind, key, -1, 0, dev::kCancelHolder, holder));
        return SG::Verdict::Cancel;
    }
    if (GateBlocked(kKind, key)) {
        UE_LOGI("object_content: whiteboard %016llx: the pen-down is cancelled -- the host's picture has not landed",
                static_cast<unsigned long long>(key));
        SayHint(Say::Saving);
        dev::Note(dev::Event(dev::Seen::PenCancelled, kKind, key, -1, 0, dev::kCancelGate, holder));
        return SG::Verdict::Cancel;
    }
    dev::Note(dev::Event(dev::Seen::PenRan, kKind, key, -1, 0, 0, holder));
    return SG::Verdict::Run;
}

void OnInitDrawPost(const SG::Call& c) {
    if (g_ending || !Live()) return;
    bool canvas = false, active = false;
    if (!WB::ReadFlags(c.object, canvas, active)) return;
    Key key = 0;
    if (!KeyOfSurface(c.object, key)) return;
    if (ActiveParam(c)) {
        // Only a pen-down that opened the canvas holds a claim: during a playing signal the board refuses and opens none.
        if (active) StrokeBegan(c.object, key);
    } else if (!active) {
        // A release during a playing signal leaves the canvas open and arms nothing.
        StrokeEnded(key);
    }
}

void OnMakeRtPost(const SG::Call& c) { NoteMadeRt(c.object); }

// ---- the claim's end ----

// The lane's EndFn: the host asked this peer to end the claim, or the claim is over.
void WbEnd(const wchar_t* claimKey, DO::EndCause cause, uint8_t reason) {
    Key key = 0;
    if (!ParseClaimKey(claimKey, key)) return;
    // The drill's red (never set in play): the loss of a claim changes nothing here, so the stroke runs on and its picture is sent.
    if (cause == DO::EndCause::Lost && dev::Red().crossOff) return;
    Held* const h = FindHeld(key);
    switch (cause) {
    case DO::EndCause::Requested: {
        if (!h) {
            DO::Drop(claimKey, DO::LaneDriver(g_lane));
            return;
        }
        if (h->strokeOpen) {
            EndStroke(SurfaceOfKey(key));
            OnCanvasClosed(kKind, key);
            h->strokeOpen = false;
            dev::Note(dev::Event(dev::Seen::PenForced, kKind, key, -1, 0, dev::kForceRequested));
        }
        // The picture of the ink not yet captured goes now, after the core's settle; a picture on its way is waited for.
        if (h->unsent) ArmWrite(kKind, key, true);
        MaybeDrop(key);
        return;
    }
    case DO::EndCause::Lost:
    case DO::EndCause::Expired:
        if (h && h->strokeOpen) {
            EndStroke(SurfaceOfKey(key));
            OnCanvasClosed(kKind, key);
        }
        CancelWrite(kKind, key);
        EraseHeld(key);
        UE_LOGI("object_content: whiteboard %016llx: the claim is %s (reason %u) -- nothing is sent", static_cast<unsigned long long>(key),
                cause == DO::EndCause::Lost ? "lost" : "expired", static_cast<unsigned>(reason));
        dev::Note(dev::Event(dev::Seen::PenForced, kKind, key, -1, 0,
                             cause == DO::EndCause::Lost ? dev::kForceLost : dev::kForceExpired, reason));
        if (cause == DO::EndCause::Lost) SayRefusal(claimKey, reason);
        return;
    case DO::EndCause::Closed:
        // The world or the session went down: the board may be dead, so no engine call.
        CancelWrite(kKind, key);
        EraseHeld(key);
        return;
    }
}

// HOST: the claims base ended, refused or lost a peer's claim of a board: the host's picture of the board goes to that peer, so
// whatever it drew over the host's value is pushed back (the claims base calls this after the verdict is queued). MTA's
// push-back is the same shape (CGame.cpp:2774-2790), sent at once; ours is queued under the budget.
void WbHostVerdict(const wchar_t* claimKey, uint8_t slot, uint8_t, uint8_t) {
    Key key = 0;
    if (!ParseClaimKey(claimKey, key)) return;
    coop::object_content::QueueBoardTo(slot, kKind, key);
}

}  // namespace

void InstallLane() {
    g_lane = DO::RegisterLane("whiteboard", &WbEnd, kKeepMaxMs);
    if (g_lane == DO::kNoLane) UE_LOGE("object_content: the lane 'whiteboard' did not register -- no board can be claimed");
    DO::RegisterHostVerdict(L"wb_", &WbHostVerdict);
    // A refusal is final for this game build: one attempt each, the outcome said once.
    if (SG::WatchName(kRowInitDraw, kWatchTag, &OnInitDrawPre, &OnInitDrawPost))
        UE_LOGI("object_content: the watch on a board's initDraw is registered");
    else
        UE_LOGE("object_content: the watch on a board's initDraw was refused -- a board's first draw is not seen");
    if (SG::WatchName(kRowMakeRt, kWatchTag, nullptr, &OnMakeRtPost))
        UE_LOGI("object_content: the watch on a board's render target is registered");
    else
        UE_LOGE("object_content: the watch on a board's render target was refused -- a board is read at its deadline only");
}

void LaneTick() {
    Key gone = 0;
    while (TakeGone(gone)) {
        OnObjectGone(kKind, gone);
        DropBoard(gone);
    }
}

void DropBoard(Key key) {
    if (!FindHeld(key)) return;
    wchar_t claimKey[kClaimKeyCap];
    CancelWrite(kKind, key);
    EraseHeld(key);
    if (g_lane != DO::kNoLane && ClaimKeyOf(key, claimKey, kClaimKeyCap)) DO::Drop(claimKey, DO::LaneDriver(g_lane));
}

void ForgetAll() { g_held.clear(); }

void OnSendEnd(Key key, bool applied) {
    Held* const h = FindHeld(key);
    if (!h) return;
    if (!applied)
        UE_LOGI("object_content: whiteboard %016llx: the picture was not applied -- the host's board comes back",
                static_cast<unsigned long long>(key));
    // The host's own picture is captured and numbered in one step: the ink is covered when it ends.
    if (coop::object_content::detail::IsHost()) h->unsent = false;
    MaybeDrop(key);
}

void NoteCaptured(void* surface) {
    Key key = 0;
    if (coop::object_content::detail::IsHost() || !KeyOfSurface(surface, key)) return;
    if (Held* const h = FindHeld(key)) h->unsent = false;
}

}  // namespace coop::object_content::whiteboard::impl
