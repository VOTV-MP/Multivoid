// ui/server_browser_selftest_rows.cpp -- see ui/server_browser_selftest_rows.h.

#include "ui/server_browser_selftest_rows.h"

#include "ui/native_screen.h"            // CursorInWidgetSpace -- where the held pointer is
#include "ui/server_browser_actions.h"   // the Connect button the verdicts read
#include "ui/server_browser_native.h"    // HoveredRow, SelectedRowId -- what the click must change
#include "ui/server_browser_rows.h"      // ShownRows -- the rows a shot can aim at
#include "ui/server_browser_table.h"     // the list's buttons by rank

#include "coop/dev/posted_click.h"       // the hover aim, and LostClick

#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_state.h"   // WidgetIsEnabled, WidgetVisibility -- what the pick must change

#include <cstdint>
#include <string>

namespace ui::server_browser_selftest::rows {
namespace {

namespace U  = ue_wrap::umg;
namespace PC = coop::dev::posted_click;

int      g_rowHovered        = -1;   // the row the pointer was read over before the click
PC::Aim  g_hoverAim;                 // the pointer's walk to a point of the list, where no button is pressed
ue_wrap::FVector2D g_point{};        // ...that point, in widget space
// A skin shot's aim has settled or run out its bound (see kSkinHoldOther), and how many reads in a row found the aimed row.
bool     g_skinAimChecked    = false;
int      g_skinAimReads      = 0;

// One row's height (server_browser_table's kRowH), a constant rather than measured: the aim only
// has to land inside a row, and the verdict prints the index it got, so a drift shows as a
// different index. Slate units, so an aim multiplies it by the list's scale (WidgetScreenRect).
constexpr float kRowPx = 32.f;

// The bound on the wait for a shot's aim to land: the pointer is placed in one tick and the list's hover pass reads it on a
// later one. Running out says INVALID (the aim never settled), never a verdict on the shot.
constexpr uint64_t kSkinAimSettleMs = 3000;
// Reads in a row that must find the aimed row before the capture window opens.
constexpr int kSkinAimReadsNeeded = 2;

}  // namespace

Flow Run(int step, void* list, uint64_t nowMs, uint64_t& holdUntilMs) {
    switch (step) {
        case kActConnCheck: {
            // Nothing is picked yet, and that is the assertion: CONNECT waits for a row, so it reads
            // DISABLED here and is not clicked (a disabled button raises no click). The details
            // column's empty-state line is read at the same moment, since the pick replaces it; the
            // verdict on it is given at the pick (ROW SELECT), which is where it can still change.
            const auto enabled = U::WidgetIsEnabled(ui::server_browser_actions::JoinButton());
            if (enabled.has_value() && !*enabled)
                UE_LOGW("server_browser_native: JOIN PASS -- with no server picked the "
                        "Join button reads disabled, so a click on it can start no join.");
            else
                UE_LOGE("server_browser_native: JOIN FAIL -- with no server picked the "
                        "Join button reads %s (expected disabled).",
                        enabled.has_value() ? "ENABLED" : "UNREADABLE");
            break;
        }
        case kRowMove: {
            // Aim at the second row: the first row's top edge is also the list's, so a rounding
            // error there would be the harness's failure. One and a half rows down is unambiguous.
            ue_wrap::FVector2D ltl{}, lsz{};
            float scale = 0.f;
            if (!U::WidgetScreenRect(list, ltl, lsz, &scale) || scale <= 0.f ||
                lsz.Y < kRowPx * scale * 2.f) {
                UE_LOGE("server_browser_native: ROW HOVER SKIP -- the list is %.0f px tall at "
                        "scale %.2f, too short to hold the two rows this phase aims between",
                        lsz.Y, scale);
                return Flow::SkipToClick;
            }
            g_point = ue_wrap::FVector2D{ltl.X + lsz.X * 0.5f, ltl.Y + kRowPx * scale * 1.5f};
            PC::Forget(g_hoverAim);
            holdUntilMs = nowMs + kWaitMs;
            break;
        }
        case kRowRead: {
            // The wait is for the hover itself; past the bound a pointer that did arrive over a list with no hovered row
            // is read as it stands, and the click below is what gives the verdict.
            const PC::Aimed aimed = PC::AimAtPoint(g_hoverAim, g_point.X, g_point.Y);
            const bool on = aimed == PC::Aimed::On;
            if (!(on && ui::server_browser_native::HoveredRow() >= 0) && nowMs < holdUntilMs) return Flow::Hold;
            if (!on) {
                UE_LOGE("server_browser_native: ROW HOVER INVALID -- the posted pointer never arrived in the list, so "
                        "whether a row can be hovered and picked is UNMEASURED -- not passing.");
                return Flow::SkipToClick;
            }
            g_rowHovered = ui::server_browser_native::HoveredRow();
            UE_LOGW("server_browser_native: ROW HOVER -- the pointer is one and a half rows "
                    "into the list and HoveredRow() reads %d. Anything below zero means the "
                    "highlight is dead, and with it the only way to choose a server.",
                    g_rowHovered);
            if (g_rowHovered < 0) {
                // Two links can produce that -1 and need different fixes: the containment gate said
                // the pointer is not over the list, or it said yes and no row's hit test answered.
                // Print both, plus the row's rect.
                long cx = 0, cy = 0;
                const bool haveCursor = ui::native_screen::CursorInWidgetSpace(cx, cy);
                ue_wrap::FVector2D ltl{}, lsz{};
                const bool haveList = U::WidgetScreenRect(list, ltl, lsz);
                const bool inList = haveCursor && haveList && cx >= ltl.X && cx < ltl.X + lsz.X &&
                                    cy >= ltl.Y && cy < ltl.Y + lsz.Y;
                // The rows shown, of which the list holds widgets for a window from its first rank.
                const int32_t kids = ui::server_browser_rows::ShownRows();
                UE_LOGW("server_browser_native:   gate -- cursor (%ld,%ld), list rect "
                        "%s(%.0f,%.0f) %.0fx%.0f, contains=%d, children=%d",
                        cx, cy, haveList ? "" : "UNREAD ", ltl.X, ltl.Y, lsz.X, lsz.Y,
                        inList ? 1 : 0, kids);
                // Find the row the cursor is actually on, then dump that one: the wheel phases
                // leave the list scrolled, so the top rows are off-screen with stale cached
                // geometry, and a SizeBox is SelfHitTestInvisible by default and answers 0 whatever
                // is true.
                int under = -1;
                const auto& shown = ui::server_browser_table::RowList();
                for (int32_t i = shown.FirstRank(); i < kids; ++i) {
                    void* kid = shown.ButtonOfRank(i);
                    ue_wrap::FVector2D rtl{}, rsz{};
                    if (!kid || !U::WidgetScreenRect(kid, rtl, rsz)) continue;
                    // Intersected with the list: a scrolled-out row's stale rect can still contain
                    // the cursor.
                    const float top = rtl.Y > ltl.Y ? rtl.Y : ltl.Y;
                    const float bot = (rtl.Y + rsz.Y) < (ltl.Y + lsz.Y) ? (rtl.Y + rsz.Y)
                                                                        : (ltl.Y + lsz.Y);
                    if (cy >= top && cy < bot && cx >= rtl.X &&
                        cx < rtl.X + rsz.X) { under = i; break; }
                }
                if (under < 0)
                    UE_LOGW("server_browser_native:   no row's rect contains the cursor, so "
                            "the list is showing a gap there or the rows are laid out "
                            "somewhere other than where the list says it is");
                else {
                    UE_LOGW("server_browser_native:   the cursor is geometrically on row %d "
                            "-- dumping its parts to find which one wins the hit test",
                            under);
                    ui::server_browser_native::LogRowHitDiagnostics(under);
                }
            }
            break;
        }
        case kRowClick: {
            // The hovered row's own button; with no row hovered, the point the pointer stands on.
            void* const btn = g_rowHovered >= 0 ? ui::server_browser_table::RowList().ButtonOfRank(g_rowHovered) : nullptr;
            switch (ClickStep(btn, "ROW SELECT", "the row", g_rowHovered >= 0 ? nullptr : &g_point)) {
                case Click::Waiting: return Flow::Hold;
                case Click::Done: break;
                case Click::NoRect:
                    UE_LOGE("server_browser_native: ROW SELECT INVALID -- the hovered row has no rect to click.");
                    return Flow::SkipToClick;
                case Click::Invalid: return Flow::SkipToClick;
            }
            break;
        }
        case kRowVerify: {
            // A row read unhovered before the click is read once more now that Slate has handled a press there.
            if (g_rowHovered < 0) g_rowHovered = ui::server_browser_native::HoveredRow();
            const char* sel = ui::server_browser_native::SelectedRowId();
            const bool picked = sel && *sel;
            if (!picked) PC::LostClick();
            if (picked && g_rowHovered >= 0)
                UE_LOGW("server_browser_native: ROW SELECT PASS -- hovering row %d and "
                        "clicking it selected lobby '%s'. A player can choose a server.",
                        g_rowHovered, sel);
            else if (g_rowHovered < 0)
                UE_LOGE("server_browser_native: ROW SELECT FAIL -- no row was hovered, so the "
                        "click had nothing to select. The hit test over the list is the "
                        "defect; the click path was never reached.");
            else
                UE_LOGE("server_browser_native: ROW SELECT FAIL -- row %d was hovered and a "
                        "full press-release was delivered, yet nothing is selected. The "
                        "hover is fine and the CLICK path is the defect.", g_rowHovered);
            // What the pick opens: Join enabled.
            const auto connect = U::WidgetIsEnabled(ui::server_browser_actions::JoinButton());
            if (picked && connect.has_value() && *connect)
                UE_LOGW("server_browser_native: ROW SELECT JOIN PASS -- the picked row enabled "
                        "the Join button.");
            else
                UE_LOGE("server_browser_native: ROW SELECT JOIN FAIL -- a row is %s and the "
                        "Join button reads %s (expected enabled).", picked ? "picked" : "not picked",
                        connect.has_value() ? (*connect ? "ENABLED" : "DISABLED") : "UNREADABLE");
            // The click-moment shot, with the cursor not moved. The hold starts here; the next
            // phase waits it out.
            UE_LOGW("server_browser_native: ROW SKIN SHOT C -- the click has just landed on "
                    "row %d and the cursor has NOT moved. That row must read DARK AMBER (#4A2205) "
                    "and the others the plain row fill (#313131).", g_rowHovered);
            holdUntilMs = nowMs + kShotHoldMs;
            break;
        }
        case kSkinAimOther:
        case kSkinAimSelf: {
            // Aim by the same arithmetic kRowMove used, so "the selected row" is the row that was
            // clicked, 1.5 rows in; the other aim is 4.5 rows in, inside the ~470 px list at any
            // window size this rig runs.
            if (nowMs < holdUntilMs) return Flow::Hold;   // HOLDING: the click-moment shot's window
            const bool self = (step == kSkinAimSelf);
            // Never handed straight to %s: SelectedRowId returns a std::string's raw pointer, and a
            // null would be UB in the logger's vsnprintf.
            const char* selId = ui::server_browser_native::SelectedRowId();
            if (!selId) selId = "(none)";
            // Both terms: a pixel height says the list can contain five rows, not that five exist;
            // with three lobbies the aim lands in empty space and the shot would be archived under
            // a line asserting a highlight that is not in it.
            ue_wrap::FVector2D ltl{}, lsz{};
            float scale = 0.f;
            // The rows shown, not the widgets: the list holds widgets for a window of them only, and
            // an aim counted against those could land in empty space.
            const int32_t rows = ui::server_browser_rows::ShownRows();
            if (!U::WidgetScreenRect(list, ltl, lsz, &scale) || scale <= 0.f ||
                lsz.Y < kRowPx * scale * 5.f || rows < 5) {
                UE_LOGE("server_browser_native: ROW SKIN SHOT SKIP -- the list is %.0f px "
                        "tall with %d row(s); these shots need five. Whether the selection "
                        "tint DRAWS is UNMEASURED -- not passing.", lsz.Y, rows);
                return Flow::SkipToClick;
            }
            g_point = ue_wrap::FVector2D{ltl.X + lsz.X * 0.5f, ltl.Y + kRowPx * scale * (self ? 1.5f : 4.5f)};
            PC::Forget(g_hoverAim);
            // The needle the rig captures on; it names what the frame should show, so the shot is
            // falsifiable by looking.
            if (self)
                UE_LOGW("server_browser_native: ROW SKIN SHOT B -- the cursor is back on the "
                        "SELECTED row (lobby '%s'). It must still be DARK AMBER, as with the "
                        "cursor anywhere else: a row's fill has no hover look.",
                        selId);
            else
                UE_LOGW("server_browser_native: ROW SKIN SHOT A -- the cursor is three rows "
                        "BELOW the selected one (lobby '%s'). The frame should show the "
                        "selected row DARK AMBER, the row under the cursor with the plain fill "
                        "of the rest: only its name lights.",
                        selId);
            g_skinAimChecked = false;
            g_skinAimReads = 0;
            holdUntilMs = nowMs + kSkinAimSettleMs;   // the bound on the aim, the capture window opens on its read
            break;
        }
        case kSkinHoldOther:
        case kSkinHoldSelf: {
            // The aim is walked and waited for here, not where it was made: the list's hover pass runs after this
            // self-check in the same tick, so a read at the aim holds the last pointer's row. The capture window
            // opens once the aimed row reads on two ticks in a row; a bound that runs out is INVALID, since no
            // frame holds what the shot's line describes.
            if (!g_skinAimChecked) {
                PC::AimAtPoint(g_hoverAim, g_point.X, g_point.Y);
                const bool self = (step == kSkinHoldSelf);
                const int want = self ? 1 : 4;   // the aims above: one and a half, four and a half
                const int got = ui::server_browser_native::HoveredRow();
                g_skinAimReads = (got == want) ? g_skinAimReads + 1 : 0;
                if (g_skinAimReads >= kSkinAimReadsNeeded) {
                    g_skinAimChecked = true;
                    UE_LOGW("server_browser_native: ROW SKIN SHOT %s AIM PASS -- HoveredRow reads "
                            "%d on %d reads in a row, the row the shot is about", self ? "B" : "A", got,
                            g_skinAimReads);
                    holdUntilMs = nowMs + kShotHoldMs;
                } else if (nowMs >= holdUntilMs) {
                    g_skinAimChecked = true;
                    UE_LOGE("server_browser_native: ROW SKIN SHOT %s AIM INVALID -- HoveredRow reads "
                            "%d, not %d, after %llu ms: the pointer never settled on the row, so the "
                            "capture holds another frame than the shot's line describes and the "
                            "shot says nothing", self ? "B" : "A", got, want,
                            static_cast<unsigned long long>(kSkinAimSettleMs));
                    holdUntilMs = nowMs;
                } else {
                    return Flow::Hold;   // WAITING: the hover pass has not read the pointer yet
                }
            }
            if (nowMs < holdUntilMs) return Flow::Hold;   // HOLDING: give the capture poll a window
            break;
        }

        default:
            break;
    }
    return Flow::Advance;
}

}  // namespace ui::server_browser_selftest::rows
