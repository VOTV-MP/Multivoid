// ui/server_browser_panels.cpp -- see ui/server_browser_panels.h.

#include "ui/server_browser_panels.h"

#include "l10n/l10n.h"

#include "coop/dev/connwords_drill.h"   // RedPane: the drill's red arm
#include "coop/net/lobby_client.h"
#include "coop/game_build/game_build.h"
#include "coop/net/master_slots.h"      // the list the alarm names, and whether another exists
#include "coop/session/session_manager.h"
#include "coop/text/utf8_codec.h"         // the one owner of text encoding; names and status sentences arrive as UTF-8
#include "ui/native_screen.h"
#include "ui/server_browser_actions.h"    // LastOutcome -- the sentence a click reached
#include "ui/server_browser_rows.h"       // the selection, the count, the fetch clock
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/umg_build.h"

#include <windows.h>

#include <cstring>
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

const FLinearColor kText   = NS::Text();
const FLinearColor kValue  = NS::Value();
const FLinearColor kDim    = NS::Dim();
const FLinearColor kBad    = NS::Bad();
const FLinearColor kAmber  = NS::Amber();
const FLinearColor kPanel  = NS::Panel();
const FLinearColor kEmpty  = NS::Srgb(0x7C, 0x7C, 0x7C);   // the empty-state sentence
const FLinearColor kStatusText = NS::CardFrame();           // #BCBCBC, the count and the player's name

constexpr float kBorderPx = 2.f;
// The details column is the list window's size (the pick list's second 600-wide column, kDetailsW), and its text is the
// game's save slot facts: a header at 20, the lines at 15, the status lines in the band's last cell at 12. The empty-state
// sentence is 16, in the grey of a line with nothing to say.
constexpr float kColumnH = 700.f;
constexpr int32_t kHeaderPx = 20, kFactPx = 15, kStatusPx = 12, kEmptyPx = 16;
constexpr float kFactGapPx = 8.f;   // between a fact's label and its value
constexpr float kColumnInsetPx = 12.f;

// One line of either pane: the widget, and the string it last rendered. The cache is the
// whole performance story of this module (see the header); a value member rather than a
// pointer into a table, so the did-this-change question cannot be asked of a different line
// than the one being written.
struct Line {
    void*       w = nullptr;
    std::string last;
    // Written only on a change; the return says whether the engine was touched, which the
    // one-shot build log uses and nothing else does.
    bool Set(const std::string& utf8) {
        if (!w || utf8 == last) return false;
        const bool wasEmpty = last.empty();
        last = utf8;
        const std::wstring wide = coop::text::FromUtf8Lossy(utf8.data(), utf8.size());
        E::SetWidgetText(w, wide.c_str());
        // An empty line is collapsed, not blank: a text block with no text still reports its font's
        // line height as its desired size, so the status lines that are silent most of the time
        // each held a strip of nothing and the pane read as a box with holes. Written on the
        // emptiness edge only, so a line whose text merely changed costs no visibility dispatch.
        // The visibility enum: visible 0, collapsed 1.
        if (wasEmpty != utf8.empty()) E::SetWidgetVisibility(w, utf8.empty() ? 1 : 0);
        return true;
    }
    // The colour changes on some lines (the version line goes red on a mismatch), and it is
    // cached for the same reason the text is: the colour setter is a dispatch too.
    void SetColor(const FLinearColor& c) {
        if (!w) return;
        if (haveColor && c.R == color.R && c.G == color.G && c.B == color.B && c.A == color.A)
            return;
        color = c;
        haveColor = true;
        E::SetTextBlockColorDispatch(w, c);
    }
    FLinearColor color{};
    bool         haveColor = false;
};

// One fact of the details column: a white label and its value beside it. A fact with no value is collapsed whole, so a line
// the host did not report leaves no hole; the value is a Line, which is where the text and its colour are cached.
struct Fact {
    void* row = nullptr;
    Line  value;
    int   shown = -1;   // 1 visible, 0 collapsed, -1 not yet written
    void Set(const std::string& utf8) {
        value.Set(utf8);
        const int want = utf8.empty() ? 0 : 1;
        if (!row || want == shown) return;
        shown = want;
        E::SetWidgetVisibility(row, want ? 0 : 1);   // the visibility enum: visible 0, collapsed 1
    }
};

// The details column: always on screen. While no row is picked it holds the empty-state sentence; once one is, the server's
// name over the scrolling facts, in the order the save browser reads: what it is, then whether you can join it, then how
// busy and how fresh.
void* g_dEmpty = nullptr;
int   g_emptyShown = -1;   // 1 visible, 0 collapsed, -1 not yet written
Line  g_dName;
Fact  g_dWorld, g_dVersion, g_dPlayers, g_dHosted, g_dIn, g_dSeen;

// The status lines in the button band's last cell. The nick line reads as a question answered (the player's own nick) rather
// than an activity claim: the player is looking at a list, not playing, and the value is
// their own configured nick, not a role the browser assigned.
Line g_sCount, g_sAlarm, g_sNotice, g_sUpdate, g_sNick;

// The list area's own line, shown over the empty list while the chosen slot has no master.
Line g_listNotice;

uint64_t g_noticeUntilMs = 0;
std::string g_notice;
std::string g_hint;   // a hover's explanation: shown on the notice line while no fresh notice holds it
uint64_t g_lastPaintMs = 0;
// A second, because the fastest thing on either pane is a whole-seconds counter. Anything
// faster would repaint identical text; anything slower would visibly lag the clock.
constexpr uint64_t kPaintEveryMs = 1000;
constexpr uint64_t kNoticeMs     = 6000;

// One text line, auto-sized in a vertical box, so no weight, and wrapping: a line longer than its box continues under
// itself rather than being cut, a cut line reads as a rendering fault. Born collapsed, because it is born empty and the
// setter only toggles visibility on the emptiness edge; a line that starts blank and stays blank would never reach that
// edge and would hold a line height of nothing forever.
void* WrapLine(void* col, int32_t size, const FLinearColor& c, uint8_t justify = NS::kJustLeft) {
    void* t = NS::AddText(col, L"", size, c, justify, 0.f);
    if (t) {
        U::SetAutoWrapText(t, true);
        E::SetWidgetVisibility(t, 1);   // ESlateVisibility::Collapsed
    }
    return t;
}

// A fact: a row of the label, white, and its value beside it, which takes the rest of the row and wraps. Born collapsed
// like a line. False when a widget did not spawn.
bool BuildFact(void* col, Fact& f, const char* label) {
    f = Fact{};
    void* row = NS::Spawn(L"HorizontalBox", col);
    if (!row) return false;
    if (void* s = NS::AddVFill(col, row, 0.f, NS::kFill, NS::kTop))
        NS::SetSlotPadding(s, P::off::UVerticalBoxSlot_Padding, 0.f, 0.f, 0.f, 4.f);
    void* name = NS::AddText(row, coop::text::FromUtf8Lossy(label).c_str(), kFactPx, kText, NS::kJustLeft, 0.f);
    void* val  = NS::AddText(row, L"", kFactPx, kValue, NS::kJustLeft, 1.f);
    if (!name || !val) return false;
    NS::SetSlotPadding(NS::SlotOf(name), P::off::UHorizontalBoxSlot_Padding, 0.f, 0.f, kFactGapPx, 0.f);
    NS::SetHSlot(NS::SlotOf(name), 0.f, NS::kLeft, NS::kTop);
    NS::SetHSlot(NS::SlotOf(val), 1.f, NS::kFill, NS::kTop);
    // AddText clips a filling text and leaves a right gutter; a fact's value wraps instead, and keeps its gutter.
    U::SetClipping(val, 0);
    U::SetAutoWrapText(val, true);
    E::SetWidgetVisibility(val, 1);
    E::SetWidgetVisibility(row, 1);
    f.row = row;
    f.value = Line{val, {}};
    f.shown = 0;
    return true;
}

// How the players already in reach the host, counted by the link the host measures on each. Empty when
// the host reports no one, which says nothing about who is in: a host or master older than the counts
// reports no one either. Each count is a phrase of its own; the ", " between them is punctuation.
std::string PlayersInList(const coop::net::lobby::LobbyRow& r) {
    std::string parts;
    char one[256];
    const auto join = [&parts](const char* piece) {
        if (!parts.empty()) parts += ", ";
        parts += piece;
    };
    if (r.links.direct > 0) {
        l10n::Fmt(one, sizeof(one), l10n::T("%d direct"), r.links.direct);
        join(one);
    }
    if (r.links.relayed > 0) {
        l10n::Fmt(one, sizeof(one), l10n::T("%d relayed"), r.links.relayed);
        join(one);
    }
    if (r.links.lan > 0) {
        l10n::Fmt(one, sizeof(one), l10n::T("%d on the host's network"), r.links.lan);
        join(one);
    }
    return parts;
}

}  // namespace

bool BuildDetails(void* holder, void* barDonor) {
    // The pick list's second column: a framed box the list window's size, its left edge on the window's right edge, on
    // screen from the start. Inside it, the server's name over a scroll box of facts, and over them the sentence that
    // stands in until a row is picked.
    void* box    = NS::Spawn(L"SizeBox", holder);
    void* framed = box ? NS::AddFramedBox(box, kPanel, kBorderPx) : nullptr;
    void* col    = framed ? NS::Spawn(L"VerticalBox", framed) : nullptr;
    if (!box || !framed || !col) return false;
    U::SetSizeBoxWidth(box, kDetailsW);
    U::SetSizeBoxHeight(box, kColumnH);
    if (void* s = U::AddChild(framed, col)) {
        U::SetSlotAlign(s, P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign, NS::kFill, NS::kFill);
        NS::SetSlotPadding(s, P::off::UOverlaySlot_Padding, kColumnInsetPx, kColumnInsetPx, kColumnInsetPx, kColumnInsetPx);
    }
    U::SetContent(box, framed);
    void* empty = NS::AddText(framed, coop::text::FromUtf8Lossy(l10n::Tc("server_browser", "Pick a server to see its details.")).c_str(),
                              kEmptyPx, kEmpty, NS::kJustCenter, 0.f);
    if (!empty) return false;
    U::SetAutoWrapText(empty, true);
    E::SetWidgetVisibility(empty, 0);   // ESlateVisibility::Visible, the state Sync keeps it in until a row is picked
    if (void* s = NS::SlotOf(empty)) {
        U::SetSlotAlign(s, P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign, NS::kFill, NS::kCenter);
        NS::SetSlotPadding(s, P::off::UOverlaySlot_Padding, kColumnInsetPx, 0.f, kColumnInsetPx, 0.f);
    }
    // The name is the column's own subject: its header, wrapping over two or three lines.
    g_dName = Line{WrapLine(col, kHeaderPx, kText), {}};
    if (g_dName.w) NS::SetSlotPadding(NS::SlotOf(g_dName.w), P::off::UVerticalBoxSlot_Padding, 0.f, 0.f, 0.f, 12.f);
    // The facts scroll, and every line of them wraps: a long world name moves the lines under it, which is fine in a box
    // that scrolls.
    void* scroll = NS::SpawnScrollBox(col, barDonor);
    void* facts  = scroll ? NS::Spawn(L"VerticalBox", scroll) : nullptr;
    if (!facts || !U::AddChild(scroll, facts)) return false;
    NS::AddVFill(col, scroll, 1.f, NS::kFill, NS::kFill);
    if (!BuildFact(facts, g_dWorld, l10n::T("World:")) || !BuildFact(facts, g_dVersion, l10n::T("Version:")) ||
        !BuildFact(facts, g_dPlayers, l10n::T("Players:")) || !BuildFact(facts, g_dHosted, l10n::T("Hosted with:")) ||
        !BuildFact(facts, g_dIn, l10n::T("Players already in:")) || !BuildFact(facts, g_dSeen, l10n::T("Last seen:")) || !g_dName.w) {
        UE_LOGE("server_browser_panels: the details column could not be built -- the screen "
                "would ship with a hole where the chosen server's facts go");
        return false;
    }
    // Attached last, beside the window, at the column's own size.
    NS::AddHFill(holder, box, 0.f, NS::kLeft, NS::kCenter);
    E::SetWidgetVisibility(box, 0);   // ESlateVisibility::Visible: nothing opens or closes it
    g_dEmpty = empty;
    g_emptyShown = 1;
    return true;
}

bool BuildStatus(void* parent) {
    // Small text right-aligned in the band's last cell: the count and its age, the alarm, the notice, the update line and
    // the player's own name, each wrapping. The count and the name are the two lines that are there at rest.
    g_sCount  = Line{WrapLine(parent, kStatusPx, kStatusText, NS::kJustRight), {}};
    g_sAlarm  = Line{WrapLine(parent, kStatusPx, kBad, NS::kJustRight), {}};
    g_sNotice = Line{WrapLine(parent, kStatusPx, kAmber, NS::kJustRight), {}};
    g_sUpdate = Line{WrapLine(parent, kStatusPx, kAmber, NS::kJustRight), {}};
    g_sNick   = Line{WrapLine(parent, kStatusPx, kStatusText, NS::kJustRight), {}};
    if (!g_sCount.w || !g_sAlarm.w || !g_sNotice.w || !g_sUpdate.w || !g_sNick.w) {
        UE_LOGE("server_browser_panels: the status lines could not be built");
        return false;
    }
    return true;
}

bool BuildListNotice(void* listOverlay) {
    // In the list's own overlay, above the (then empty) list, centred: the list area is where the
    // eye is when a tab shows nothing. Collapsed until Sync has something to say.
    void* t = NS::AddText(listOverlay, L"", 18, kDim, NS::kJustCenter, 0.f);
    if (!t) {
        UE_LOGE("server_browser_panels: the list notice could not be built -- a Custom tab with no "
                "address would show an empty list with no reason");
        return false;
    }
    U::SetAutoWrapText(t, true);
    if (void* s = NS::SlotOf(t)) {
        U::SetSlotAlign(s, P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign,
                        NS::kFill, NS::kCenter);
        NS::SetSlotPadding(s, P::off::UOverlaySlot_Padding, 24.f, 0.f, 24.f, 0.f);
    }
    E::SetWidgetVisibility(t, 1);   // ESlateVisibility::Collapsed
    g_listNotice = Line{t, {}};
    return true;
}

void* ListNotice() { return g_listNotice.w; }

void Forget() {
    g_listNotice = Line{};
    g_dEmpty = nullptr;
    g_emptyShown = -1;
    g_dName = Line{};
    g_dWorld = g_dVersion = g_dPlayers = g_dHosted = g_dIn = g_dSeen = Fact{};
    g_sCount = g_sAlarm = g_sNotice = g_sUpdate = g_sNick = Line{};
    g_notice.clear();
    g_hint.clear();
    g_noticeUntilMs = 0;
    g_lastPaintMs = 0;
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

const char* Hint() { return g_hint.c_str(); }

void* DetailsEmptyLine() { return g_dEmpty; }
void* DetailsName() { return g_dName.w; }
void* HostedLine() { return g_dHosted.value.w; }
void* PlayersInLine() { return g_dIn.value.w; }

void Sync(bool force) {
    const uint64_t now = ::GetTickCount64();
    if (!force && now - g_lastPaintMs < kPaintEveryMs) return;
    g_lastPaintMs = now;

    // The details.
    coop::net::lobby::LobbyRow r;
    const bool picked = rows::Selected(r);
    // The column is always there: the sentence that stands in for a server shows while none is picked. Written on a change
    // only.
    if (g_dEmpty && g_emptyShown != (picked ? 0 : 1)) {
        g_emptyShown = picked ? 0 : 1;
        E::SetWidgetVisibility(g_dEmpty, picked ? 1 : 0);
    }
    if (!picked) {
        // A server that is no longer picked leaves no facts behind (each write is a no-op once the line is empty).
        g_dName.Set(std::string());
        g_dWorld.Set(std::string());
        g_dVersion.Set(std::string());
        g_dPlayers.Set(std::string());
        g_dHosted.Set(std::string());
        g_dIn.Set(std::string());
        g_dSeen.Set(std::string());
    } else {
        g_dName.Set(r.name);
        g_dWorld.value.SetColor(kValue);
        g_dWorld.Set(r.world.empty() ? l10n::T("(unnamed)") : r.world);

        // The version line says which side must update, because a bare mismatch leaves the player
        // with nothing to do. The pair is compared exactly (the join gate is byte equality per
        // lobby), so there are three distinct answers: a different game cook cannot be ordered
        // (neither side is behind; they target different game builds and one has the wrong mod
        // release); a lower build number on the host means the host is behind; a higher one means
        // we are.
        const sm::VersionTier tier = sm::VersionMismatchTier(r.game, r.proto, r.gameBuild);
        // The game target, build number and master's version are identifiers; the word "unknown" is not.
        const std::string which =
            r.game.empty() ? (r.version.empty() ? std::string(l10n::T("unknown")) : r.version)
                           : r.game;
        const std::string build = r.proto > 0 ? " b" + std::to_string(r.proto) : std::string();
        // One msgid per verdict: the clause is a sentence's end and moves with the language.
        char ver[256];
        if (tier == sm::VersionTier::GameTarget) {
            l10n::Fmt(ver, sizeof(ver),
                      l10n::T("%1$s%2$s  -- built for a different game version"),
                      which.c_str(), build.c_str());
        } else if (tier == sm::VersionTier::GameBuild) {
            l10n::Fmt(ver, sizeof(ver), l10n::T("%1$s%2$s  -- the host's game is VOTV %3$s"),
                      which.c_str(), build.c_str(), coop::game_build::VersionText(r.gameBuild).c_str());
        } else if (tier == sm::VersionTier::HostOlder) {
            l10n::Fmt(ver, sizeof(ver), l10n::T("%1$s%2$s  -- the host must update"),
                      which.c_str(), build.c_str());
        } else if (tier == sm::VersionTier::HostNewer) {
            l10n::Fmt(ver, sizeof(ver), l10n::T("%1$s%2$s  -- you must update"),
                      which.c_str(), build.c_str());
        } else {
            l10n::Fmt(ver, sizeof(ver), l10n::T("%1$s%2$s"), which.c_str(),
                      build.c_str());
        }
        // A mismatch keeps its red: the join gate refuses this server, and the value says which side must update.
        g_dVersion.value.SetColor(tier != sm::VersionTier::Compatible ? kBad : kValue);
        g_dVersion.Set(ver);

        char players[256];
        l10n::Fmt(players, sizeof(players), l10n::T("%1$d/%2$d"), r.playersCur, r.playersMax);
        std::string playersText = players;
        if (r.locked) { playersText += "   "; playersText += l10n::T("(locked)"); }
        g_dPlayers.Set(playersText);
        // The host's mode, the same field the row's cell reads, so the two cannot disagree. The
        // second line is the host's own count of the players already in, apart from the mode: it
        // is empty for a new game and for a host or master older than the counts.
        // The connection words drill's red arm takes the word from the counts instead, the contradiction this line
        // once had (an open-port game with nobody in read Automatic).
        const bool openPort = coop::dev::connwords_drill::RedPane() ? r.links.direct > 0 : r.direct;
        g_dHosted.Set(openPort ? l10n::T("Open port") : l10n::T("Automatic"));
        g_dIn.Set(PlayersInList(r));
        char seen[256];
        l10n::Fmt(seen, sizeof(seen), l10n::T("%ds ago"), rows::AgeNowSec(r));
        g_dSeen.Set(seen);
    }

    // The status.
    namespace slots = coop::net::master_slots;
    // The Custom tab with no address: nothing is fetched, so the list area says why instead of
    // standing empty, and the status pane has neither a count nor a wait to state.
    const bool noMaster = slots::Selected().url.empty();
    if (noMaster) {
        // A set address the client cannot dial is not "none set": the notice says which.
        char none[320];
        if (slots::AddressRejected(slots::SelectedIndex()))
            l10n::Fmt(none, sizeof(none), l10n::T("%s server list address is not valid"),
                      l10n::Tc("master tab", slots::Selected().label.c_str()));
        else
            l10n::Fmt(none, sizeof(none),
                      l10n::T("No custom server list set. Set its address in %s."),
                      l10n::T(slots::kCustomMasterPlace));
        g_listNotice.Set(none);
        g_sCount.Set(std::string());
    } else {
        g_listNotice.Set(std::string());
    }
    if (noMaster) {
        // Said above.
    } else if (!sm::RowsHaveData()) {
        // Nothing has answered for this list yet -- the browser just opened, or another master
        // was chosen -- so there is neither a count nor an age to state, and dating the empty
        // list would claim a fetch that never happened. The alarm below speaks if it stays silent.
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
        // Beside the count, so a list the checkbox emptied never reads as a master with no games.
        const int hiddenCount = rows::HiddenRows();
        std::string status = countLine;
        if (hiddenCount > 0) {
            char withHidden[256];
            l10n::Fmt(withHidden, sizeof(withHidden), l10n::T("%1$s (%2$d hidden)"), countLine, hiddenCount);
            status = withHidden;
        }
        // Always say when, and say just now for the sub-second case rather than dropping the
        // clause: written only for a positive elapsed time, the line vanished on a capture taken
        // in the same millisecond as a fetch, and a clause that appears and disappears is a
        // worse instrument than one that is always there. The ", " between the two is punctuation.
        status += ", ";
        if (sinceMs < 1000) {
            status += l10n::T("updated just now");
        } else {
            char fresh[256];
            l10n::Fmt(fresh, sizeof(fresh), l10n::T("updated %ds ago"),
                      static_cast<int>(sinceMs / 1000u));
            status += fresh;
        }
        g_sCount.Set(status);
    }

    // The alarm keys on consecutive failures, never on a clock: two failed attempts means the
    // master did not answer either of the last two tries, whereas a long time since a success is
    // also true of a player who alt-tabbed, and telling them the master is down would be a claim
    // the UI invented. See the lobby client's consecutive-failure count.
    // It names the list and points at the other tab: the tabs above the list are
    // the answer when one master is unreachable from where the player sits, and they are the one
    // control on this screen a player in that state would not think to try.
    const int fails = sm::FetchFailures();
    char alarm[320];
    alarm[0] = '\0';
    if (fails >= kUnreachableAlarmFailures) {
        l10n::Fmt(alarm, sizeof(alarm),
                  l10n::T("Cannot reach the %s server list. Try another list above, or check "
                          "your connection."),
                  l10n::Tc("master tab", slots::Selected().label.c_str()));
    }
    g_sAlarm.Set(alarm);

    if (now >= g_noticeUntilMs) g_notice.clear();
    g_sNotice.Set(g_notice.empty() ? g_hint : g_notice);

    // The pane shows the update line only when the check found something to say, composed here from the note in
    // the player's language. The stored line (the main menu's label) is composed in that language too, by
    // session_manager, with its own wordings; the log carries the note's data, never a line. One msgid per kind:
    // a newer build for this game, the release made for the game this player runs, or the newest release.
    const sm::LatestNote note = sm::GetLatestNote();
    std::string update;
    char line[256];
    const std::string shown = sm::DisplayVersion();
    int n = -1;
    switch (note.kind) {
    case sm::LatestNote::Kind::Update:
        n = l10n::Fmt(line, sizeof(line), l10n::T("%1$s -- UPDATE AVAILABLE: %2$s"), shown.c_str(), note.mod.c_str());
        break;
    case sm::LatestNote::Kind::ForYourGame:
        n = l10n::Fmt(line, sizeof(line), l10n::T("%1$s -- a build for your game: %2$s"), shown.c_str(),
                      note.mod.c_str());
        break;
    case sm::LatestNote::Kind::Newest:
        n = l10n::Fmt(line, sizeof(line), l10n::T("%1$s -- newest: %2$s, for VOTV %3$s"), shown.c_str(),
                      note.mod.c_str(), note.game.c_str());
        break;
    case sm::LatestNote::Kind::None:
        break;
    }
    if (n >= 0) update = line;
    g_sUpdate.Set(update);

    // The name everyone else will see, phrased as an answer rather than as a claim about what
    // the player is doing (see the status pane's note), with where to change it: the Profile
    // section of Settings edits exactly this value.
    char nick[256];
    l10n::Fmt(nick, sizeof(nick), l10n::T("Your name: %s (change it in Settings > Profile)"), sm::Nickname().c_str());
    g_sNick.Set(nick);
}

}  // namespace ui::server_browser_panels
