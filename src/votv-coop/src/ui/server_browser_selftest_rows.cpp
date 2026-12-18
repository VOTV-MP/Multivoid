// ui/server_browser_selftest_rows.cpp -- see ui/server_browser_selftest_rows.h.

#include "ui/server_browser_selftest_rows.h"

#include "ui/mod_settings/mod_settings_calls.h"   // GetText -- what the name line reads
#include "ui/server_browser_actions.h"   // the Connect button the verdicts read
#include "ui/server_browser_native.h"    // HoveredRow, SelectedRowId -- what the click must change
#include "ui/server_browser_panels.h"    // the details column the pick must fill
#include "ui/server_browser_rows.h"      // ShownRows -- the rows a shot can aim at

#include "coop/net/lobby_client.h"      // LobbyRow -- the picked server the column must show
#include "coop/text/utf8_codec.h"       // the name line is wide text, the row's name UTF-8
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_state.h"   // WidgetIsEnabled, WidgetVisibility -- what the pick must change

#include <windows.h>

#include <cstdint>
#include <string>

namespace ui::server_browser_selftest::rows {
namespace {

namespace U = ue_wrap::umg;

int      g_rowHovered        = -1;   // ...and the same for the row the click phase aims at
bool     g_emptyShownAtStart = false;   // the details column's empty-state line read Visible while nothing was picked
// A skin shot's aim has been checked on this hold (the first tick after the aim, see kSkinHoldOther).
bool     g_skinAimChecked    = false;

// One row's height (server_browser_native's kRowH), a constant rather than measured: the aim only
// has to land inside a row, and the verdict prints the index it got, so a drift shows as a
// different index. Slate units, so an aim multiplies it by the list's scale (WidgetScreenRect).
constexpr float kRowPx = 64.f;

}  // namespace

Flow Run(int step, void* list, uint64_t nowMs, uint64_t& holdUntilMs) {
    switch (step) {
        case kActConnCheck: {
            // Nothing is picked yet, and that is the assertion: CONNECT waits for a row, so it reads
            // DISABLED here and is not clicked (a disabled button raises no click). The details
            // column's empty-state line is read at the same moment, since the pick replaces it; the
            // verdict on it is given at the pick (ROW SELECT), which is where it can still change.
            const auto enabled = U::WidgetIsEnabled(ui::server_browser_actions::ConnectButton());
            if (enabled.has_value() && !*enabled)
                UE_LOGW("server_browser_native: CONNECT PASS -- with no server picked the "
                        "Connect button reads disabled, so a click on it can start no join.");
            else
                UE_LOGE("server_browser_native: CONNECT FAIL -- with no server picked the "
                        "Connect button reads %s (expected disabled).",
                        enabled.has_value() ? "ENABLED" : "UNREADABLE");
            const auto vis = U::WidgetVisibility(ui::server_browser_panels::DetailsEmptyLine());
            g_emptyShownAtStart = vis.has_value() && *vis == 0;   // ESlateVisibility::Visible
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
            PlaceCursorOnAbsolute(ltl.X + lsz.X * 0.5f,
                                ltl.Y + kRowPx * scale * 1.5f);
            break;
        }
        case kRowRead: {
            g_rowHovered = ui::server_browser_native::HoveredRow();
            UE_LOGW("server_browser_native: ROW HOVER -- the pointer is one and a half rows "
                    "into the list and HoveredRow() reads %d. Anything below zero means the "
                    "highlight is dead, and with it the only way to choose a server.",
                    g_rowHovered);
            if (g_rowHovered < 0) {
                // Two links can produce that -1 and need different fixes: the containment gate said
                // the pointer is not over the list, or it said yes and no row's hit test answered.
                // Print both, plus the row's rect.
                POINT cur{};
                ::GetCursorPos(&cur);
                ue_wrap::FVector2D ltl{}, lsz{};
                const bool haveList = U::WidgetScreenRect(list, ltl, lsz);
                const bool inList = haveList && cur.x >= ltl.X && cur.x < ltl.X + lsz.X &&
                                    cur.y >= ltl.Y && cur.y < ltl.Y + lsz.Y;
                // The rows shown: a collapsed row keeps the rect it last painted with.
                const int32_t kids = ui::server_browser_rows::ShownRows();
                UE_LOGW("server_browser_native:   gate -- cursor (%ld,%ld), list rect "
                        "%s(%.0f,%.0f) %.0fx%.0f, contains=%d, children=%d",
                        cur.x, cur.y, haveList ? "" : "UNREAD ", ltl.X, ltl.Y, lsz.X, lsz.Y,
                        inList ? 1 : 0, kids);
                // Find the row the cursor is actually on, then dump that one: the wheel phases
                // leave the list scrolled, so the top rows are off-screen with stale cached
                // geometry, and a SizeBox is SelfHitTestInvisible by default and answers 0 whatever
                // is true.
                int aimed = -1;
                for (int32_t i = 0; i < kids; ++i) {
                    void* kid = U::ChildAt(list, i);
                    ue_wrap::FVector2D rtl{}, rsz{};
                    if (!kid || !U::WidgetScreenRect(kid, rtl, rsz)) continue;
                    // Intersected with the list: a scrolled-out row's stale rect can still contain
                    // the cursor.
                    const float top = rtl.Y > ltl.Y ? rtl.Y : ltl.Y;
                    const float bot = (rtl.Y + rsz.Y) < (ltl.Y + lsz.Y) ? (rtl.Y + rsz.Y)
                                                                        : (ltl.Y + lsz.Y);
                    if (cur.y >= top && cur.y < bot && cur.x >= rtl.X &&
                        cur.x < rtl.X + rsz.X) { aimed = i; break; }
                }
                if (aimed < 0)
                    UE_LOGW("server_browser_native:   no row's rect contains the cursor, so "
                            "the list is showing a gap there or the rows are laid out "
                            "somewhere other than where the list says it is");
                else {
                    UE_LOGW("server_browser_native:   the cursor is geometrically on row %d "
                            "-- dumping its parts to find which one wins the hit test",
                            aimed);
                    ui::server_browser_native::LogRowHitDiagnostics(aimed);
                }
            }
            break;
        }
        case kRowDown:
            ::mouse_event(MOUSEEVENTF_LEFTDOWN, 0, 0, 0, 0);
            break;
        case kRowUp:
            ::mouse_event(MOUSEEVENTF_LEFTUP, 0, 0, 0, 0);
            break;
        case kRowVerify: {
            const char* sel = ui::server_browser_native::SelectedRowId();
            const bool picked = sel && *sel;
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
            // What the pick opens: Connect enabled and the picked server's name in the details column, where
            // the column held its empty-state line a moment ago. One verdict for the column, its own line.
            const auto connect = U::WidgetIsEnabled(ui::server_browser_actions::ConnectButton());
            if (picked && connect.has_value() && *connect)
                UE_LOGW("server_browser_native: ROW SELECT CONNECT PASS -- the picked row enabled "
                        "the Connect button.");
            else
                UE_LOGE("server_browser_native: ROW SELECT CONNECT FAIL -- a row is %s and the "
                        "Connect button reads %s (expected enabled).", picked ? "picked" : "not picked",
                        connect.has_value() ? (*connect ? "ENABLED" : "DISABLED") : "UNREADABLE");
            coop::net::lobby::LobbyRow pickedRow;
            const bool haveRow = ui::server_browser_native::SelectedRow(pickedRow);
            const auto nameVis = U::WidgetVisibility(ui::server_browser_panels::DetailsName());
            const bool nameShown = nameVis.has_value() && *nameVis == 0;   // ESlateVisibility::Visible
            std::wstring nameRead;
            const bool nameReadOk = ui::mod_settings::calls::GetText(ui::server_browser_panels::DetailsName(),
                                                                     L"TextBlock", L"GetText", nameRead);
            const std::string nameUtf8 = nameReadOk ? coop::text::ToUtf8(nameRead) : std::string();
            if (g_emptyShownAtStart && haveRow && nameShown && nameUtf8 == pickedRow.name)
                UE_LOGW("server_browser_native: DETAILS COLUMN PASS -- the empty-state line was Visible "
                        "while nothing was picked and the column shows '%s' after the pick.",
                        nameUtf8.c_str());
            else
                UE_LOGE("server_browser_native: DETAILS COLUMN FAIL -- empty-state line Visible before "
                        "the pick: %d (expected 1); a row is picked: %d, the name line is Visible: %d, "
                        "it reads '%s' and the picked server is '%s' (expected equal).",
                        g_emptyShownAtStart ? 1 : 0, haveRow ? 1 : 0, nameShown ? 1 : 0,
                        nameReadOk ? nameUtf8.c_str() : "(unreadable)", haveRow ? pickedRow.name.c_str() : "(none)");
            // The click-moment shot, with the cursor not moved. The hold starts here; the next
            // phase waits it out.
            UE_LOGW("server_browser_native: ROW SKIN SHOT C -- the click has just landed on "
                    "row %d and the cursor has NOT moved. That card must read DARK AMBER (#4A2205) "
                    "and the others grey (#595959).", g_rowHovered);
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
            // The rows shown, not the panel's children: a list the fixture shrank keeps its
            // collapsed rows, and an aim counted against those lands in empty space.
            const int32_t rows = ui::server_browser_rows::ShownRows();
            if (!U::WidgetScreenRect(list, ltl, lsz, &scale) || scale <= 0.f ||
                lsz.Y < kRowPx * scale * 5.f || rows < 5) {
                UE_LOGE("server_browser_native: ROW SKIN SHOT SKIP -- the list is %.0f px "
                        "tall with %d row(s); these shots need five. Whether the selection "
                        "tint DRAWS is UNMEASURED -- not passing.", lsz.Y, rows);
                return Flow::SkipToClick;
            }
            PlaceCursorOnAbsolute(ltl.X + lsz.X * 0.5f,
                                ltl.Y + kRowPx * scale * (self ? 1.5f : 4.5f));
            // The needle the rig captures on; it names what the frame should show, so the shot is
            // falsifiable by looking.
            if (self)
                UE_LOGW("server_browser_native: ROW SKIN SHOT B -- the cursor is back on the "
                        "SELECTED row (lobby '%s'). It must still be DARK AMBER, as with the "
                        "cursor anywhere else: a card has no hover look.",
                        selId);
            else
                UE_LOGW("server_browser_native: ROW SKIN SHOT A -- the cursor is three rows "
                        "BELOW the selected one (lobby '%s'). The frame should show the "
                        "selected card DARK AMBER, the card under the cursor as grey as the "
                        "rest: a card has no hover look.",
                        selId);
            g_skinAimChecked = false;
            holdUntilMs = nowMs + kShotHoldMs;
            break;
        }
        case kSkinHoldOther:
        case kSkinHoldSelf:
            // The aim is checked here, not where it was made: the list's hover pass runs after this
            // self-check in the same tick, so at the aim HoveredRow still held the last pointer's
            // row. A miss means the capture shows another frame than the shot's line describes.
            if (!g_skinAimChecked) {
                g_skinAimChecked = true;
                const bool self = (step == kSkinHoldSelf);
                const int want = self ? 1 : 4;   // the aims above: one and a half, four and a half
                const int got = ui::server_browser_native::HoveredRow();
                if (got == want)
                    UE_LOGW("server_browser_native: ROW SKIN SHOT %s AIM PASS -- HoveredRow reads "
                            "%d, the row the shot is about", self ? "B" : "A", got);
                else
                    UE_LOGE("server_browser_native: ROW SKIN SHOT %s AIM MISSED -- HoveredRow "
                            "reads %d, not %d, so the capture holds another frame than the "
                            "shot's line describes", self ? "B" : "A", got, want);
            }
            if (nowMs < holdUntilMs) return Flow::Hold;   // HOLDING: give the capture poll a window
            break;

        default:
            break;
    }
    return Flow::Advance;
}

}  // namespace ui::server_browser_selftest::rows
