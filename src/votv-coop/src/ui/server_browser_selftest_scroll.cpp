// ui/server_browser_selftest_scroll.cpp -- see ui/server_browser_selftest_scroll.h.

#include "ui/server_browser_selftest_scroll.h"

#include "ui/server_browser_rows.h"           // ShownRows -- the rows the list must hold
#include "ui/server_browser_selftest_scrim.h"  // scrim::kScrimMoveOut -- where a skipped probe hands over
#include "ui/server_browser_table.h"          // the list the offsets are driven through

#include "coop/dev/game_window.h"             // PostWheel -- the wheel step
#include "coop/text/utf8_codec.h"             // the model's name, as the widget holds it

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/umg_build.h"

#include <windows.h>

#include <algorithm>

#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>

namespace ui::server_browser_selftest::scroll {
namespace {

namespace U = ue_wrap::umg;
namespace P = ue_wrap::profile;

// The forced offset for the positive control, far past any real extent: a getter that returns it
// unchanged echoes the request rather than reading Slate.
constexpr float    kHugeOffset   = 1.0e6f;
// The precondition takes two terms: an empty UScrollBox one tick after Show() reports offsetOfEnd
// = 1.0 (measured), so a positive maximum does not imply content. Rows answers "is there content";
// overflow answers "is there anywhere to go", at one whole row rather than > 0. The viewport holds
// ~8 rows at 1920x1080, so 12 overflow it at any plausible size.
constexpr int   kMinRows     = 12;
constexpr float kMinOverflow = 64.f;   // == kRowH: one whole row past the viewport

// Every reading starts at a value no measurement can produce, so an unrun phase is
// distinguishable from one that read zero, which is a legitimate answer to three of these.
uint64_t g_scrollWaitStartMs = 0;
float    g_endAtRest         = -1.f;   // GetScrollOffsetOfEnd -- the max offset that exists
float    g_offAtRest         = -1.f;
float    g_offAfterBig       = -1.f;
float    g_offAfterZero      = -1.f;
float    g_fracAtRest        = -1.f;   // GetViewOffsetFraction -- where the view ACTUALLY is
float    g_fracAfterBig      = -1.f;
float    g_wheelPre          = -1.f;   // ScrollOffset: the REQUEST, kept only as context
float    g_wheelPost         = -1.f;
float    g_fracWheelPre      = -1.f;   // the verdict rides on these two
float    g_fracWheelPost     = -1.f;
float    g_fracLast          = -1.f;   // the view fraction one tick ago, while a phase waits for it to settle
bool     g_haveFracLast      = false;
int      g_listHovered       = -1;   // the cursor is inside the list's rect (1) or not (0)
int      g_firstPre          = -1;   // the window's first row before the wheel
int      g_rowsSeen          = -1;
bool     g_controlPassed     = false;

// The view has settled when it reads the same on two ticks in a row: Slate lays a new offset out on a frame of its own.
bool Settled(float frac) {
    const bool same = g_haveFracLast && std::fabs(frac - g_fracLast) < 1.0e-4f;
    g_fracLast = frac;
    g_haveFracLast = true;
    return same;
}

// One wheel step down over the middle of the window, where the list is. False with no window to post to.
bool PostNotch(const Frame& f) {
    g_haveFracLast = false;
    f.holdUntilMs = f.nowMs + kWaitMs;
    InputPosted();
    return coop::dev::game_window::PostWheel(f.w / 2, f.h / 2, -WHEEL_DELTA);
}

// The wheel was never delivered or never settled: no answer about the widget. "SKIPPED" is what the rig reads as not asked.
Move WheelUnasked(const Frame& f, const char* why) {
    UE_LOGE("server_browser_native: WHEEL VERDICT SKIPPED -- INVALID: %s, so whether the wheel reaches the list is "
            "UNMEASURED -- not passing.", why);
    f.holdUntilMs = f.nowMs + kShotHoldMs;
    return Jump(kScrollHoldB);
}

// The four fields that decide whether a wheel event moves a UScrollBox; the box is hand-spawned,
// so each is whatever the CDO carries. ConsumeMouseWheel=Never, a zero multiplier and a
// Horizontal orientation each produce "the wheel did nothing" and are indistinguishable without
// this.
void LogWheelFields(void* list) {
    const auto* base = reinterpret_cast<const uint8_t*>(list);
    const uint8_t orientation = base[P::off::UScrollBox_Orientation];
    const uint8_t consume     = base[P::off::UScrollBox_ConsumeMouseWheel];
    const uint8_t animate     = base[P::off::UScrollBox_AnimateWheelScroll];
    float mult = 0.f;
    std::memcpy(&mult, base + P::off::UScrollBox_WheelScrollMult, sizeof(mult));
    UE_LOGW("server_browser_native: scroll fields -- Orientation=%u (Vertical=1) "
            "ConsumeMouseWheel=%u (WhenScrollingPossible=0 Always=1 Never=2) "
            "AnimateWheelScrolling=%u WheelScrollMultiplier=%.3f",
            orientation, consume, animate, mult);
}

// After a real wheel step the rows must stand where the box stands: the list moves its rows only on the box's
// OnUserScrolled. The offset names a row (offset / row height): it must be past the window's first row before the wheel, be
// that first row now, stand at the list's top and read as the model's row of that rank.
void CheckRowsFollow(void* list) {
    namespace TB = ui::server_browser_table;
    const int top = static_cast<int>((std::min)(g_wheelPost, g_endAtRest) / TB::kRowH);   // windows.h has a min macro
    const int first = TB::RowList().FirstRank();
    void* const btn = TB::RowList().ButtonOfRank(top);
    ue_wrap::FVector2D listTl{}, listSz{}, tl{}, sz{};
    // Two Slate units into the list: inside the top row, whether or not the offset sits on a row's edge.
    const bool atTop = btn && U::WidgetScreenRect(list, listTl, listSz) && U::WidgetScreenRect(btn, tl, sz) &&
                       tl.Y <= listTl.Y + 2.f && tl.Y + sz.Y > listTl.Y + 2.f;
    std::wstring model;
    if (top >= 0 && top < ui::server_browser_rows::ShownRows()) {
        const std::string& name = ui::server_browser_rows::ShownAt(top).name;
        model = coop::text::FromUtf8Lossy(name.data(), name.size());
    }
    const std::wstring shown = TB::ShownName(top);
    // The widget may carry the own-server tag after the name.
    const bool named = !model.empty() && shown.compare(0, model.size(), model) == 0;
    if (top > g_firstPre && first == top && atTop && named)
        UE_LOGW("server_browser_native: ROWS FOLLOW PASS -- offset %.1f names row %d (first shown was %d, is %d), and it "
                "stands at the list's top reading '%ls'",
                g_wheelPost, top, g_firstPre, first, shown.c_str());
    else
        UE_LOGE("server_browser_native: ROWS FOLLOW FAIL -- offset %.1f names row %d, first shown was %d and is %d, at the "
                "list's top=%d, the widget reads '%ls' and the model '%ls'",
                g_wheelPost, top, g_firstPre, first, atTop ? 1 : 0, shown.c_str(), model.c_str());
}

}  // namespace

Move Run(int step, const Frame& f) {
    void* const list = f.list;
    const uint64_t nowMs = f.nowMs;
    uint64_t& holdUntilMs = f.holdUntilMs;
    switch (step) {
        // ---- does the wheel scroll this widget at all ----
        // Not a screenshot test: an unchanged capture is three-way ambiguous (the wheel never
        // arrived, the box does not scroll, the capture beat Slate's layout). The offset is read
        // back instead, and a positive control runs first so a green answer means something.
        case kScrollWait:
            // Holding: rows arrive over HTTP, so at Show() the list is empty and
            // GetScrollOffsetOfEnd is legitimately 0. Wait for the content to overflow, the exact
            // quantity the question needs.
            if (!list) {
                UE_LOGE("server_browser_native: SCROLL CONTROL SKIP -- no list widget");
                return Jump(scrim::kScrimMoveOut);
            }
            if (!g_scrollWaitStartMs) g_scrollWaitStartMs = nowMs;
            {
                float end  = 0.f;
                if (!U::ScrollOffsetOfEnd(list, end)) {
                    UE_LOGE("server_browser_native: SCROLL CONTROL SKIP -- "
                            "UScrollBox::GetScrollOffsetOfEnd did not resolve or did not "
                            "call; the instrument is absent, not the behaviour");
                    return Jump(scrim::kScrimMoveOut);
                }
                const int rows = ui::server_browser_rows::ShownRows();
                if (rows >= kMinRows && end >= kMinOverflow) break;   // both terms -- proceed
                if (nowMs - g_scrollWaitStartMs >= kRowWaitMs) {
                    g_rowsSeen = rows;
                    UE_LOGE("server_browser_native: SCROLL CONTROL SKIP -- after %llu ms "
                            "the list still has rows=%d (want %d) and overflow=%.1f (want "
                            "%.0f). With nothing past the viewport there is nowhere to "
                            "scroll and the wheel question is not askable. Seed rows "
                            "first: put a master with rows on it in net.master_custom (the env "
                            "twin is VOTVCOOP_NET_MASTER_CUSTOM).",
                            static_cast<unsigned long long>(kRowWaitMs), rows, kMinRows,
                            static_cast<double>(end), static_cast<double>(kMinOverflow));
                    return Jump(scrim::kScrimMoveOut);
                }
            }
            return Hold();   // HOLDING: do not advance the counter
        case kScrollProbe:
            g_rowsSeen = ui::server_browser_rows::ShownRows();
            U::ScrollOffset(list, g_offAtRest);
            U::ScrollOffsetOfEnd(list, g_endAtRest);
            U::ViewOffsetFraction(list, g_fracAtRest);
            LogWheelFields(list);
            UE_LOGW("server_browser_native: scroll at rest -- rows=%d offset=%.1f "
                    "offsetOfEnd=%.1f viewFraction=%.4f",
                    g_rowsSeen, g_offAtRest, g_endAtRest, g_fracAtRest);
            break;
        case kScrollSetBig:
            // The positive control: ask for an offset far past the end. About offsetOfEnd means
            // Slate clamped it and the getter reads real state; about kHugeOffset means the getter
            // echoes the request (blind); 0 means the box refused to move. Through the list, whose rows follow the box only
            // when it is told: setting the offset raises no scroll event.
            ui::server_browser_table::RowList().DevScrollTo(kHugeOffset);
            g_haveFracLast = false;
            holdUntilMs = nowMs + kWaitMs;
            break;
        case kScrollReadBig: {
            // The verdict is the view fraction, not the offset: GetScrollOffset echoes the request
            // (measured on an empty box and on 30 rows of real overflow), while
            // GetViewOffsetFraction reads the scrollbar's own post-layout distance from the top.
            // The offset is logged as the request it is.
            U::ScrollOffset(list, g_offAfterBig);
            U::ViewOffsetFraction(list, g_fracAfterBig);
            if (!Settled(g_fracAfterBig)) {
                if (nowMs < holdUntilMs) return Hold();   // WAITING: the view is still moving
                UE_LOGE("server_browser_native: SCROLL CONTROL SKIP -- the view fraction never settled after a forced "
                        "offset (reads %.4f)", g_fracAfterBig);
                holdUntilMs = nowMs + kShotHoldMs;
                break;
            }
            const bool moved = g_fracAfterBig - g_fracAtRest > 0.1f;
            g_controlPassed  = moved && g_endAtRest > 0.f;
            if (g_controlPassed)
                UE_LOGW("server_browser_native: SCROLL CONTROL PASS -- a forced offset "
                        "moved the view fraction %.4f -> %.4f over a maximum of %.1f (so "
                        "the content is %.1f), so this widget DOES scroll and "
                        "GetViewOffsetFraction reads real state. (GetScrollOffset returned "
                        "%.1f for a request of %.0f -- it echoes the request, which is why "
                        "it is not the verdict.) The capture below should show the list at "
                        "the BOTTOM.",
                        g_fracAtRest, g_fracAfterBig, g_endAtRest,
                        g_fracAfterBig > 0.f ? g_endAtRest / g_fracAfterBig : 0.f,
                        g_offAfterBig, kHugeOffset);
            else
                UE_LOGE("server_browser_native: SCROLL CONTROL FAIL -- a forced offset of "
                        "%.0f left the view fraction at %.4f (was %.4f) with a maximum of "
                        "%.1f. The box did not move when told to, so a wheel that moves "
                        "nothing would be uninterpretable.",
                        kHugeOffset, g_fracAfterBig, g_fracAtRest, g_endAtRest);
            holdUntilMs = nowMs + kShotHoldMs;
            break;
        }
        case kScrollHoldA:
            if (nowMs < holdUntilMs) return Hold();   // HOLDING: give the capture poll a window
            break;
        case kScrollSetZero:
            ui::server_browser_table::RowList().DevScrollTo(0.f);
            if (!g_controlPassed) {
                UE_LOGE("server_browser_native: WHEEL VERDICT SKIPPED -- the control did "
                        "not pass, so no wheel result could be read either way");
                // Jump, but only after the same hold every other verdict gets: without it the scrim
                // and ESC phases run at once and ESC closes the screen before the capture
                // poll arrives.
                holdUntilMs = nowMs + kShotHoldMs;
                return Jump(kScrollHoldB);
            }
            break;
        case kScrollMoveCur:
            U::ScrollOffset(list, g_offAfterZero);
            MovePointer(f.w / 2, f.h / 2);   // the list occupies the middle of the window
            holdUntilMs = nowMs + kWaitMs;
            break;
        case kScrollWheelPre: {
            // The first notch waits for the pointer to be there and for the list to be back at its top.
            float frac = -1.f;
            U::ViewOffsetFraction(list, frac);
            if (!(PointerAt(f.w / 2, f.h / 2) && std::fabs(frac - g_fracAtRest) < 1.0e-3f)) {
                if (nowMs < holdUntilMs) return Hold();
                return WheelUnasked(f, "the pointer never reached the list or the list never came back to its top");
            }
            // Ask whether the cursor is over the list before blaming the wheel: a false here means
            // the notches went somewhere else, a different finding from "the box ignores the
            // wheel". By geometry: Slate's IsHovered read 0 for this list, a UScrollBox, whatever
            // the pointer did, and a run whose four notches did scroll it read hovered=0.
            g_listHovered = CursorInside(list);
            U::ScrollOffset(list, g_wheelPre);
            g_fracWheelPre = frac;
            g_firstPre = ui::server_browser_table::RowList().FirstRank();
            UE_LOGW("server_browser_native: posting wheel notches at the list centre "
                    "(hovered=%d, viewFraction before=%.4f, request field=%.1f)",
                    g_listHovered, g_fracWheelPre, g_wheelPre);
            if (!PostNotch(f)) return WheelUnasked(f, "there is no game window to post the wheel to");
            break;
        }
        case kScrollNotch2:
        case kScrollNotch3:
        case kScrollNotch4:
            // Four notches, each after the one before it was read, not four in one: a real hand spaces them, and one
            // notch may sit inside a settling read's tolerance.
            if (!InputRead(WM_MOUSEWHEEL, WM_MOUSEWHEEL)) {
                if (nowMs < holdUntilMs) return Hold();
                return WheelUnasked(f, "a posted notch was never read");
            }
            if (!PostNotch(f)) return WheelUnasked(f, "there is no game window to post the wheel to");
            break;
        case kScrollReadPost: {
            U::ScrollOffset(list, g_wheelPost);
            U::ViewOffsetFraction(list, g_fracWheelPost);
            if (!InputRead(WM_MOUSEWHEEL, WM_MOUSEWHEEL) || !Settled(g_fracWheelPost)) {
                if (nowMs < holdUntilMs) return Hold();
                return WheelUnasked(f, "the last notch was never read or the view never settled");
            }
            const float delta = g_fracWheelPost - g_fracWheelPre;
            // A verdict on movement, not direction: which sign a negative WHEEL_DELTA produces here
            // is unmeasured, and the question is whether the wheel reaches the widget at all. The
            // threshold is one row, as a share of what the view fraction measures: the CONTENT, not
            // the travel. The forced control shows which -- the offset's maximum, the travel, reads
            // as g_fracAfterBig rather than 1 -- so the content is the travel over that fraction. A
            // row as a share of the travel (this check's first form) is larger by content/travel,
            // and it read four notches that moved two rows of a 12-row list as less than one.
            const float content = g_fracAfterBig > 0.f ? g_endAtRest / g_fracAfterBig : 0.f;
            const float oneRow = content > 0.f ? kMinOverflow / content : 1.f;
            if (std::fabs(delta) >= oneRow) {
                UE_LOGW("server_browser_native: WHEEL VERDICT YES -- four notches moved "
                        "the view fraction %.4f -> %.4f (delta %+.4f, one row = %.4f, "
                        "hovered=%d). The wheel reaches this widget and scrolls it.",
                        g_fracWheelPre, g_fracWheelPost, delta, oneRow, g_listHovered);
                CheckRowsFollow(list);
            } else if (g_listHovered == 0)
                UE_LOGE("server_browser_native: WHEEL VERDICT NO -- view fraction %.4f -> "
                        "%.4f, but the cursor was not over the list, so the notches were not "
                        "delivered there. This is a harness fault, not a widget answer.",
                        g_fracWheelPre, g_fracWheelPost);
            else
                UE_LOGE("server_browser_native: WHEEL VERDICT NO -- the cursor was over "
                        "the list (hovered=%d) and the box provably scrolls (the forced "
                        "offset moved it to %.4f), yet four notches moved the view "
                        "fraction only %.4f -> %.4f (delta %+.4f, one row = %.4f). The "
                        "wheel does not reach this widget: read the scroll-fields line "
                        "above, then section 8c.-1's T0 row -- no step prices this.",
                        g_listHovered, g_fracAfterBig, g_fracWheelPre, g_fracWheelPost,
                        delta, oneRow);
            holdUntilMs = nowMs + kShotHoldMs;
            break;
        }
        case kScrollHoldB:
            if (nowMs < holdUntilMs) return Hold();   // HOLDING
            return Jump(scrim::kScrimMoveOut);          // the next phase, by either route in
        default:
            break;
    }
    return Advance();
}

}  // namespace ui::server_browser_selftest::scroll
