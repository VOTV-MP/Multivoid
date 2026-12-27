// ui/server_browser_panels.cpp -- see ui/server_browser_panels.h.

#include "ui/server_browser_panels.h"

#include "l10n/l10n.h"

#include "coop/net/master_slots.h"      // the list the alarm names, and whether another exists
#include "coop/session/session_manager.h"
#include "coop/text/utf8_codec.h"         // the one owner of text encoding; status sentences arrive as UTF-8
#include "ui/native_screen.h"
#include "ui/server_browser_rows.h"       // the count, the cut, the fetch clock
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/umg_build.h"

#include <windows.h>

#include <string>

namespace ui::server_browser_panels {
namespace {

namespace E  = ue_wrap::engine;
namespace U  = ue_wrap::umg;
namespace P  = ue_wrap::profile;
namespace NS = ui::native_screen;
namespace sm = coop::session_manager;
namespace rows = ui::server_browser_rows;

using ue_wrap::FLinearColor;

const FLinearColor kBad    = NS::Bad();
const FLinearColor kDim    = NS::Dim();
const FLinearColor kAmber  = NS::Amber();

constexpr int32_t kStatusPx = 12;   // the footer's line and the list summary

// One line: the widget, and the string it last rendered. The cache is the whole performance story of this module; a value
// member rather than a pointer into a table, so the did-this-change question cannot be asked of a different line than the one
// being written.
struct Line {
    void*       w = nullptr;
    std::string last;
    // Written only on a change.
    bool Set(const std::string& utf8) {
        if (!w || utf8 == last) return false;
        const bool wasEmpty = last.empty();
        last = utf8;
        const std::wstring wide = coop::text::FromUtf8Lossy(utf8.data(), utf8.size());
        E::SetWidgetText(w, wide.c_str());
        // An empty line is collapsed, not blank: a text block with no text still reports its font's line height as its desired
        // size. Written on the emptiness edge only. The visibility enum: visible 0, collapsed 1.
        if (wasEmpty != utf8.empty()) E::SetWidgetVisibility(w, utf8.empty() ? 1 : 0);
        return true;
    }
    // The colour changes on some lines (an alarm is red), and it is cached for the same reason the text is.
    void SetColor(const FLinearColor& c) {
        if (!w) return;
        if (haveColor && c.R == color.R && c.G == color.G && c.B == color.B && c.A == color.A) return;
        color = c;
        haveColor = true;
        E::SetTextBlockColorDispatch(w, c);
    }
    FLinearColor color{};
    bool         haveColor = false;
};

// Two lines, each in its own place. The summary is what the list is (count, how fresh, the cut), one line under the table. The
// note is what the player can do or is told (an alarm, a click's answer or hover, the pick hint, the update line, in that order),
// in the footer. The list area's own line is shown over the empty list.
Line g_sCount, g_sNote;
Line g_listNotice;

uint64_t g_noticeUntilMs = 0;
std::string g_notice;
std::string g_hint;   // a hover's explanation: shown on the note line while no fresh notice holds it
uint64_t g_lastPaintMs = 0;
// A second, because the fastest thing on the cell is a whole-seconds counter.
constexpr uint64_t kPaintEveryMs = 1000;
constexpr uint64_t kNoticeMs     = 6000;

// One text line, auto-sized in a vertical box and wrapping: a line longer than its box continues under itself rather than being
// cut, a cut line reads as a rendering fault. Born collapsed, because it is born empty and the setter only toggles visibility on
// the emptiness edge.
void* WrapLine(void* col, int32_t size, const FLinearColor& c, uint8_t justify = NS::kJustLeft) {
    void* t = NS::AddText(col, L"", size, c, justify, 0.f);
    if (t) {
        U::SetAutoWrapText(t, true);
        E::SetWidgetVisibility(t, 1);   // ESlateVisibility::Collapsed
    }
    return t;
}

}  // namespace

bool BuildStatus(void* parent) {
    g_sNote = Line{WrapLine(parent, kStatusPx, kAmber, NS::kJustLeft), {}};
    if (!g_sNote.w) {
        UE_LOGE("server_browser_panels: the status line could not be built");
        return false;
    }
    return true;
}

bool BuildSummary(void* summaryRow) {
    // One line, left-aligned across the whole row, clipped at its right edge: AddText gives a weighted slot its clipping. Born
    // collapsed, as every line here.
    void* t = NS::AddText(summaryRow, L"", kStatusPx, kDim, NS::kJustLeft, 1.f);
    if (!t) {
        UE_LOGE("server_browser_panels: the list summary could not be built");
        return false;
    }
    E::SetWidgetVisibility(t, 1);   // ESlateVisibility::Collapsed
    g_sCount = Line{t, {}};
    return true;
}

bool BuildListNotice(void* listOverlay) {
    // In the list's own overlay, above the (then empty) list, centred: the list area is where the eye is when a tab shows
    // nothing. Collapsed until Sync has something to say.
    void* t = NS::AddText(listOverlay, L"", 18, kDim, NS::kJustCenter, 0.f);
    if (!t) {
        UE_LOGE("server_browser_panels: the list notice could not be built -- a Custom tab with no "
                "address would show an empty list with no reason");
        return false;
    }
    U::SetAutoWrapText(t, true);
    if (void* s = NS::SlotOf(t)) {
        U::SetSlotAlign(s, P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign, NS::kFill, NS::kCenter);
        NS::SetSlotPadding(s, P::off::UOverlaySlot_Padding, 24.f, 0.f, 24.f, 0.f);
    }
    E::SetWidgetVisibility(t, 1);   // ESlateVisibility::Collapsed
    g_listNotice = Line{t, {}};
    return true;
}

void* ListNotice() { return g_listNotice.w; }
const std::string& CountLine() { return g_sCount.last; }

void Forget() {
    g_listNotice = Line{};
    g_sCount = g_sNote = Line{};
    g_notice.clear();
    g_hint.clear();
    g_noticeUntilMs = 0;
    g_lastPaintMs = 0;
    OnHidden();
}

void SetNotice(const char* utf8) {
    if (!utf8) return;
    g_notice = utf8;
    g_noticeUntilMs = ::GetTickCount64() + kNoticeMs;
    Sync(true);
}

void SetHint(const char* utf8) {
    g_hint = utf8 ? utf8 : "";
    Sync(true);
}

// Whether the online-services-off notice is on the list now, so its log line comes on the edge it appears and not per paint.
namespace {
bool g_servicesOffShown = false;

void NoteServicesOffNotice(bool shown) {
    if (shown == g_servicesOffShown) return;
    g_servicesOffShown = shown;
    if (shown)
        UE_LOGI("server_browser: online services off, notice shown (%s)",
                coop::net::master_slots::Selected().label.c_str());
}
}  // namespace

void OnHidden() { g_servicesOffShown = false; }

bool ServicesOffNoticeShown() { return g_servicesOffShown; }

void Sync(bool force) {
    const uint64_t now = ::GetTickCount64();
    if (!force && now - g_lastPaintMs < kPaintEveryMs) return;
    g_lastPaintMs = now;

    namespace slots = coop::net::master_slots;
    // The Custom tab with no address: nothing is fetched, so the list area says why instead of standing empty, and the status
    // cell has neither a count nor a wait to state.
    const bool noMaster = slots::Selected().url.empty();
    if (noMaster) {
        // A set address the client cannot dial is not "none set": the notice says which. The Public slot with its
        // online services off says so, and never in Custom's words.
        char none[320];
        none[0] = '\0';
        const slots::OffReason why = slots::Reason(slots::SelectedIndex());
        NoteServicesOffNotice(why == slots::OffReason::OnlineServicesOff);
        std::string off;
        if (why == slots::OffReason::OnlineServicesOff)
            off = l10n::T("Master server and relay are off, so Multivoid does not contact its server. If you turn them "
                          "on, you get the game list, join codes and joining without port forwarding; the mod also "
                          "checks for updates, and the games you host are listed unless you hide them. While they are "
                          "off, Join by IP works, and so does hosting with Port forwarding (UDP) with Show in the "
                          "server browser unticked. You can turn them off again in Settings > Multiplayer: Connection.");
        else if (why == slots::OffReason::Rejected)
            l10n::Fmt(none, sizeof(none), l10n::T("%s master server address is not valid"),
                      l10n::Tc("master tab", slots::Selected().label.c_str()));
        else if (why == slots::OffReason::Empty)
            l10n::Fmt(none, sizeof(none), l10n::T("No custom master server set. Set its address in %s."),
                      l10n::T(slots::kCustomMasterPlace));
        g_listNotice.Set(off.empty() ? std::string(none) : off);
        g_sCount.Set(std::string());
    } else {
        NoteServicesOffNotice(false);
        // The list's own sentence for a table with no rows: a master out of reach, nothing listed, a search that matches
        // nothing, or every server left out by the include boxes. Empty when the table has rows.
        std::string empty;
        if (sm::FetchFailures() >= kUnreachableAlarmFailures && rows::Count() == 0)
            empty = l10n::T("The server list is out of reach. Refresh to try again");
        else if (sm::RowsHaveData() && rows::Count() == 0)
            empty = l10n::T("No servers right now");
        else if (sm::RowsHaveData() && rows::ShownRows() == 0)
            empty = rows::Search().empty() ? l10n::T("Every server is left out by your filters") : l10n::T("No server matches");
        g_listNotice.Set(empty);
    }
    if (noMaster) {
        // Said above.
    } else if (!sm::RowsHaveData()) {
        // Nothing has answered for this list yet -- the browser just opened, or another master was chosen -- so there is
        // neither a count nor an age to state, and dating the empty list would claim a fetch that never happened. The alarm
        // below speaks if it stays silent.
        char waiting[256];
        l10n::Fmt(waiting, sizeof(waiting), l10n::T("Waiting for the %s list..."),
                  l10n::Tc("master tab", slots::Selected().label.c_str()));
        g_sCount.Set(waiting);
    } else {
        const int count = rows::Count();
        const uint64_t sinceMs = rows::MsSinceFetch();
        char countLine[256];
        l10n::Fmt(countLine, sizeof(countLine), l10n::Tn("%llu server", "%llu servers",
                  static_cast<unsigned long long>(count)), static_cast<unsigned long long>(count));
        std::string status = countLine;
        // The table shows at most kMaxRows of what matches: say so, or the player has no way to learn that the server they
        // want is among the cut ones. The cut line is the whole summary: one line, and the age adds nothing to it.
        const bool tableCut = rows::Matching() > rows::ShownRows();
        if (tableCut) {
            char cut[256];
            l10n::Fmt(cut, sizeof(cut), l10n::T("Showing %1$d of %2$d; refine the search"), rows::ShownRows(), rows::Matching());
            status = cut;
        } else if (rows::HiddenRows() > 0) {
            // Beside the count, so a list the boxes emptied never reads as a master with no games.
            char withHidden[256];
            l10n::Fmt(withHidden, sizeof(withHidden), l10n::T("%1$s, %2$d hidden by your filters"), countLine, rows::HiddenRows());
            status = withHidden;
        }
        // The client keeps a bounded part of a very long list: the summary stays one line, so the fact goes to the log, once per
        // change of the two numbers.
        static size_t sLoggedListed = 0;
        static int sLoggedKept = -1;
        const size_t listed = sm::RowsListed();
        if (listed > static_cast<size_t>(count) && (listed != sLoggedListed || count != sLoggedKept)) {
            sLoggedListed = listed;
            sLoggedKept = count;
            UE_LOGI("server_browser_panels: the master listed %zu servers and the client keeps the first %d", listed, count);
        }
        // The master's find returned its first 20 hits and had more: the table shows those, not all.
        if (rows::FindState() == coop::net::lobby_find::State::Ready && rows::FindMore()) {
            status += ", ";
            status += l10n::T("first 20 matches");
        }
        // Otherwise always say when, and say just now for the sub-second case rather than dropping the clause. The ", " is
        // punctuation.
        if (!tableCut) {
            status += ", ";
            if (sinceMs < 1000) {
                status += l10n::T("updated just now");
            } else {
                char fresh[256];
                l10n::Fmt(fresh, sizeof(fresh), l10n::T("updated %ds ago"), static_cast<int>(sinceMs / 1000u));
                status += fresh;
            }
        }
        // A player search in flight says so in place of the count: the table is about to change under it.
        if (rows::FindState() == coop::net::lobby_find::State::Searching) status = l10n::T("Searching players...");
        g_sCount.Set(status);
    }

    // The alarm keys on consecutive failures, never on a clock: two failed attempts means the master did not answer either of
    // the last two tries, whereas a long time since a success is also true of a player who alt-tabbed, and telling them the
    // master is down would be a claim the UI invented. It names the list and points at the other tab.
    const int fails = sm::FetchFailures();
    std::string note;
    bool alarm = false;
    if (fails >= kUnreachableAlarmFailures) {
        char buf[320];
        l10n::Fmt(buf, sizeof(buf),
                  l10n::T("Cannot reach the %s server list. Try another list above, or check your connection."),
                  l10n::Tc("master tab", slots::Selected().label.c_str()));
        note = buf;
        alarm = true;
    }
    if (now >= g_noticeUntilMs) g_notice.clear();
    if (note.empty()) note = g_notice.empty() ? g_hint : g_notice;
    // A player search the master refused or could not answer: the sentence stays until the text it was asked for changes.
    if (note.empty()) {
        switch (rows::FindState()) {
        case coop::net::lobby_find::State::TooMany: note = l10n::T("Too many searches; wait a minute and press Enter again"); break;
        case coop::net::lobby_find::State::OldMaster: note = l10n::T("This list cannot search players"); break;
        case coop::net::lobby_find::State::BadQuery:
        case coop::net::lobby_find::State::Failed: note = l10n::T("Could not search players"); break;
        default: break;
        }
    }
    // A disabled Join always says why: with a master to join through and no row picked, the line is its reason.
    if (note.empty() && !noMaster && rows::SelectedId()[0] == '\0') note = l10n::T("Pick a server to join");

    // The update line, composed here from the note in the player's language, shows when nothing else wants the line. One msgid
    // per kind: a newer build for this game, the release made for the game this player runs, or the newest release.
    if (note.empty()) {
        const sm::LatestNote latest = sm::GetLatestNote();
        char line[256];
        const std::string shown = sm::DisplayVersion();
        int n = -1;
        switch (latest.kind) {
        case sm::LatestNote::Kind::Update:
            n = l10n::Fmt(line, sizeof(line), l10n::T("%1$s -- UPDATE AVAILABLE: %2$s"), shown.c_str(), latest.mod.c_str());
            break;
        case sm::LatestNote::Kind::ForYourGame:
            n = l10n::Fmt(line, sizeof(line), l10n::T("%1$s -- a build for your game: %2$s"), shown.c_str(), latest.mod.c_str());
            break;
        case sm::LatestNote::Kind::Newest:
            n = l10n::Fmt(line, sizeof(line), l10n::T("%1$s -- newest: %2$s, for VOTV %3$s"), shown.c_str(), latest.mod.c_str(),
                          latest.game.c_str());
            break;
        case sm::LatestNote::Kind::None:
            break;
        }
        if (n >= 0) note = line;
    }
    g_sNote.SetColor(alarm ? kBad : kAmber);
    g_sNote.Set(note);
}

}  // namespace ui::server_browser_panels
