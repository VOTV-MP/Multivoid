// ui/server_browser_pane.cpp -- see ui/server_browser_pane.h.

#include "ui/server_browser_pane.h"

#include "l10n/l10n.h"

#include "coop/dev/connwords_drill.h"    // the red arm that takes the connection word from the counts
#include "coop/game_build/game_build.h"
#include "coop/net/lobby_client.h"
#include "coop/net/lobby_detail.h"
#include "coop/net/master_slots.h"
#include "coop/player/roster_ledger.h"  // BuildMark, the picked row's
#include "coop/session/session_manager.h"
#include "coop/text/utf8_codec.h"
#include "ui/native_screen.h"
#include "ui/profile_hint.h"
#include "ui/server_browser_rows.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_click.h"
#include "ue_wrap/world/game_mode.h"

#include <windows.h>

#include <algorithm>
#include <cstdio>
#include <string>

namespace ui::server_browser_pane {
namespace {

namespace E    = ue_wrap::engine;
namespace U    = ue_wrap::umg;
namespace P    = ue_wrap::profile;
namespace NS   = ui::native_screen;
namespace WC   = ue_wrap::widget_click;
namespace rows = ui::server_browser_rows;
namespace sm   = coop::session_manager;
namespace LD   = coop::net::lobby_detail;

using ue_wrap::FLinearColor;
using NS::kFill;
using NS::kJustLeft;
using NS::kJustRight;

// Slate units (1080p). About is the name block (3 lines of 16), the facts line, the day line, the version line and the
// description (3 lines of 14, 22 high each in Russian), inside an 8 px inset; the sections' headers are 28 high; a player's row
// is 28 and More info's rows are 22 at least, a label cell and a value that wraps. The open section's body takes what About and
// the headers leave.
constexpr float kInsetPx   = 8.f;
constexpr float kNameH     = 66.f;
constexpr float kLineH     = 22.f;
constexpr float kDescBoxH  = 66.f;
constexpr float kDescPadPx = 6.f;
constexpr float kDescH     = kDescPadPx + kDescBoxH;
constexpr float kAboutH    = kInsetPx + kNameH + kLineH + kLineH + kLineH + kDescH + kInsetPx;
constexpr float kHeaderH   = 28.f;
constexpr float kLabelW    = 172.f;   // "Custom content" at 14 px is about 150 wide, then a gap before its value
constexpr float kPlayerRowH = 28.f;
constexpr float kTimeW     = 52.f;
constexpr float kMarkW     = 48.f;   // "host" at 14 px
constexpr int32_t kNamePx  = 16, kLinePx = 15, kRowPx = 14, kHeaderPx = 14;
// The budgets below are in columns: a letter is one, a Chinese, Japanese or Korean character is two (Columns). A name longer
// than this is cut by About's three lines, so More info gives it whole (about 24 columns a line at 16).
constexpr size_t kNameCutCols = 60;
// The description at 14 (about 28 columns a line): past this About shows the start and an ellipsis. There is no engine
// call that measures a wrapped text, so the cut is a budget and the clipped box is the backstop for wide letters that wrap
// further. More info gives the whole description from two lines' worth on, so a clipped line is never the only copy.
constexpr size_t kDescCutCols   = 84;
constexpr size_t kDescWholeCols = 56;

const FLinearColor kHeaderFill{0.6f, 0.6f, 0.6f, 1.f};

// One text block and what it last drew.
struct Txt {
    void*       w = nullptr;
    std::string last;
    void Set(const std::string& utf8) {
        if (!w || utf8 == last) return;
        last = utf8;
        const std::wstring wide = coop::text::FromUtf8Lossy(utf8.data(), utf8.size());
        E::SetWidgetText(w, wide.c_str());
    }
    // A line that is empty takes no height: a text block with no text still reports its font's line height as its desired size.
    // Written on the emptiness edge only, so the line is built collapsed (it is born empty).
    void SetShown(const std::string& utf8) {
        const bool wasEmpty = last.empty();
        Set(utf8);
        if (w && wasEmpty != utf8.empty()) E::SetWidgetVisibility(w, utf8.empty() ? 1 : 0);
    }
};

// One More info row: its box, and its value. Both are the row's own; the rest of the file asks it to show, to say a text, and
// for the value's widget.
class Fact {
public:
    Fact() = default;
    Fact(void* box, void* valueWidget) : box_(box) { value_.w = valueWidget; }
    void Show(bool on) {
        const int s = on ? 1 : 0;
        if (box_ && s != shown_) { shown_ = s; E::SetWidgetVisibility(box_, on ? 0 : 1); }
    }
    void Set(const std::string& utf8) { value_.Set(utf8); }
    void* ValueWidget() const { return value_.w; }

private:
    void* box_   = nullptr;
    Txt   value_;
    int   shown_ = -1;
};

struct Header {
    void* btn = nullptr;
    Txt   label;
};

// One pooled row of the Players section: its box, the nick, the time in game and the host mark. Built once, shown or hidden.
struct PlayerRow {
    void* box = nullptr;
    Txt   nick, time, mark;
    int   shown = -1;
    void Show(bool on) {
        const int s = on ? 1 : 0;
        if (box && s != shown) { shown = s; E::SetWidgetVisibility(box, on ? 0 : 1); }
    }
};

Section g_open = Section::Players;
int     g_openApplied = -1;
Header  g_playersH, g_moreH;
void*   g_playersBody = nullptr;
void*   g_moreBody    = nullptr;
Txt     g_name, g_facts, g_day, g_version, g_desc, g_playersNote, g_playersFoot;
Txt     g_buildNote;   // More info, under "Multivoid": what "unsigned build" means, for an unsigned server alone
int     g_profileDue = -1;   // whether it stands: -1 until the screen first asks
Fact    g_fDesc, g_fName, g_fConnection, g_fIn, g_fGame, g_fMultivoid, g_fWorld, g_fMode, g_fCheats, g_fCustom, g_fKey,
        g_fListed;
PlayerRow g_players[LD::kMaxPlayers];
int     g_picked = -1;   // 1 a row is shown, 0 the empty state
bool    g_headersBound = false;

// A section header: a flat button over the game's button body at the header tint, its label in the section colour.
bool BuildHeader(void* col, const char* label, Header& out) {
    void* box = NS::Spawn(L"SizeBox", col);
    void* btn = box ? NS::Spawn(L"Button", box) : nullptr;
    void* ovl = btn ? NS::AddFramedBox(btn, kHeaderFill, 2.f) : nullptr;
    void* hb  = ovl ? NS::Spawn(L"HorizontalBox", ovl) : nullptr;
    if (!hb) return false;
    U::SetSizeBoxHeight(box, kHeaderH);
    NS::FramedParts fp;
    if (!NS::FramedBoxParts(ovl, fp)) return false;
    NS::WearCardBrush(fp.face);
    U::SetImageTintRaw(fp.face, kHeaderFill);
    if (void* s = U::AddChild(ovl, hb)) {
        U::SetSlotAlign(s, P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign, kFill, NS::kCenter);
        NS::SetSlotPadding(s, P::off::UOverlaySlot_Padding, 8.f, 0.f, 8.f, 0.f);
    }
    void* t = NS::AddText(hb, coop::text::FromUtf8Lossy(label).c_str(), kHeaderPx, NS::Accent(), kJustLeft, 0.f);
    if (!t || !U::WrapFlat(btn, ovl) || !U::SetContent(box, btn)) return false;
    NS::AddVFill(col, box, 0.f, kFill, NS::kTop);
    out.btn = btn;
    out.label.w = t;
    out.label.last = label;
    return true;
}

// A section's body: a SizeBox of `heightPx` holding a scroll box with the game's bar. Returns the scroll box; the SizeBox goes
// to `outBox` so a fold can collapse the whole.
void* BuildBody(void* col, void* barDonor, float heightPx, void** outBox) {
    void* box = NS::Spawn(L"SizeBox", col);
    void* scroll = box ? NS::SpawnScrollBox(box, barDonor) : nullptr;
    if (!scroll || !U::SetContent(box, scroll)) return nullptr;
    U::SetSizeBoxHeight(box, heightPx);
    NS::AddVFill(col, box, 0.f, kFill, NS::kTop);
    *outBox = box;
    return scroll;
}

// A wrapping text line in a scroll box or a vertical box.
void* WrapText(void* parent, int32_t px, const FLinearColor& c) {
    void* t = NS::AddText(parent, L"", px, c, kJustLeft, 0.f);
    if (t) U::SetAutoWrapText(t, true);
    return t;
}

// A More info row: the label cell at the left, the value taking the rest and wrapping.
bool BuildFact(void* scroll, const char* label, Fact& f) {
    void* row = NS::Spawn(L"HorizontalBox", scroll);
    void* cell = row ? NS::Spawn(L"SizeBox", row) : nullptr;
    if (!cell) return false;
    U::SetSizeBoxWidth(cell, kLabelW);
    void* name = NS::AddText(cell, coop::text::FromUtf8Lossy(label).c_str(), kRowPx, NS::Dim(), kJustLeft, 0.f);
    NS::AddHFill(row, cell, 0.f, NS::kLeft, NS::kTop);
    void* val = WrapText(row, kRowPx, NS::Value());
    if (!name || !val || !U::AddChild(scroll, row)) return false;
    NS::SetHSlot(NS::SlotOf(val), 1.f, kFill, NS::kTop);
    f = Fact(row, val);
    return true;
}

// A Players row: the nick filling the row and clipped at the time cell, then the time in game and the host mark, each in a cell
// of its own and right-aligned. Born hidden: ShowPlayers shows the rows a detail has players for.
bool BuildPlayerRow(void* scroll, PlayerRow& row) {
    void* box = NS::Spawn(L"SizeBox", scroll);
    void* hb  = box ? NS::Spawn(L"HorizontalBox", box) : nullptr;
    if (!hb) return false;
    U::SetSizeBoxHeight(box, kPlayerRowH);
    U::SetContent(box, hb);
    void* nick = NS::AddText(hb, L"", kRowPx, NS::Text(), kJustLeft, 1.f);
    void* timeCell = NS::Spawn(L"SizeBox", hb);
    void* markCell = NS::Spawn(L"SizeBox", hb);
    if (!nick || !timeCell || !markCell) return false;
    U::SetSizeBoxWidth(timeCell, kTimeW);
    U::SetSizeBoxWidth(markCell, kMarkW);
    void* time = NS::AddText(timeCell, L"", kRowPx, NS::Value(), kJustRight, 0.f);
    void* mark = NS::AddText(markCell, L"", kRowPx, NS::Amber(), kJustRight, 0.f);
    if (!time || !mark) return false;
    NS::SetHSlot(NS::SlotOf(nick), 1.f, kFill, NS::kCenter);
    NS::SetSlotPadding(NS::SlotOf(nick), P::off::UHorizontalBoxSlot_Padding, kInsetPx, 0.f, 0.f, 0.f);
    NS::AddHFill(hb, timeCell, 0.f, kFill, NS::kCenter);
    if (void* s = NS::AddHFill(hb, markCell, 0.f, kFill, NS::kCenter))
        NS::SetSlotPadding(s, P::off::UHorizontalBoxSlot_Padding, kInsetPx, 0.f, kInsetPx, 0.f);   // a gap after the time
    if (!U::AddChild(scroll, box)) return false;
    row.box = box;
    row.nick.w = nick;
    row.time.w = time;
    row.mark.w = mark;
    E::SetWidgetVisibility(box, 1);
    row.shown = 0;
    return true;
}

// The version line's words: which build the host runs, and when it is not ours, which side must update.
std::string VersionLine(const coop::net::lobby::LobbyRow& r, bool& bad) {
    const sm::VersionTier tier = sm::VersionMismatchTier(r.game, r.proto, r.gameBuild);
    bad = tier != sm::VersionTier::Compatible;
    const std::string which = r.game.empty() ? (r.version.empty() ? std::string(l10n::T("unknown")) : r.version) : r.game;
    const std::string build = r.proto > 0 ? " b" + std::to_string(r.proto) : std::string();
    char out[256];
    switch (tier) {
    case sm::VersionTier::GameTarget:
        l10n::Fmt(out, sizeof(out), l10n::T("%1$s%2$s  -- built for a different game version"), which.c_str(), build.c_str());
        break;
    case sm::VersionTier::GameBuild:
        l10n::Fmt(out, sizeof(out), l10n::T("%1$s%2$s  -- the host's game is VOTV %3$s"), which.c_str(), build.c_str(),
                  coop::game_build::VersionText(r.gameBuild).c_str());
        break;
    case sm::VersionTier::HostOlder:
        l10n::Fmt(out, sizeof(out), l10n::T("%1$s%2$s  -- the host must update"), which.c_str(), build.c_str());
        break;
    case sm::VersionTier::HostNewer:
        l10n::Fmt(out, sizeof(out), l10n::T("%1$s%2$s  -- you must update"), which.c_str(), build.c_str());
        break;
    default:
        l10n::Fmt(out, sizeof(out), l10n::T("%1$s%2$s  (yours)"), which.c_str(), build.c_str());
        break;
    }
    return out;
}

// How the players already in reach the host, counted by the link the host measures on each. Empty when the host reports no
// one, which says nothing about who is in. Each count is a phrase of its own; the ", " between them is punctuation.
std::string PlayersInList(const coop::net::lobby::LobbyRow& r) {
    std::string parts;
    char one[256];
    const auto join = [&parts](const char* piece) {
        if (!parts.empty()) parts += ", ";
        parts += piece;
    };
    if (r.links.direct > 0) { l10n::Fmt(one, sizeof(one), l10n::T("%d direct"), r.links.direct); join(one); }
    if (r.links.relayed > 0) { l10n::Fmt(one, sizeof(one), l10n::T("%d relayed"), r.links.relayed); join(one); }
    if (r.links.lan > 0) { l10n::Fmt(one, sizeof(one), l10n::T("%d on the host's network"), r.links.lan); join(one); }
    return parts;
}

// Which body shows: the open one Visible, the other Collapsed. Written on a change.
void ApplyOpen() {
    const int want = g_open == Section::Players ? 0 : 1;
    if (want == g_openApplied || !g_playersBody || !g_moreBody) return;
    g_openApplied = want;
    E::SetWidgetVisibility(g_playersBody, want == 0 ? 0 : 1);
    E::SetWidgetVisibility(g_moreBody, want == 1 ? 0 : 1);
}

// The "Listed Ns ago" value: the age the list gave the row plus the time this client has held it.
void PaintListed(const coop::net::lobby::LobbyRow& r) {
    char seen[64];
    l10n::Fmt(seen, sizeof(seen), l10n::T("%ds ago"), rows::AgeNowSec(r));
    g_fListed.Set(seen);
}

// How wide a UTF-8 text is drawn, in columns, and through `fits` how many of its bytes fit in `maxCols` (whole characters
// only). Bytes would give a Russian text half the room of an English one. A lead byte of E1 or more starts U+1000 and above,
// where the wide scripts are; the punctuation of U+2000 to U+2FFF (E2) is as narrow as a letter.
size_t Columns(const std::string& s, size_t maxCols = 0, size_t* fits = nullptr) {
    size_t cols = 0, fit = 0;
    for (size_t i = 0; i < s.size();) {
        const unsigned char lead = static_cast<unsigned char>(s[i]);
        size_t next = i + 1;
        while (next < s.size() && (static_cast<unsigned char>(s[next]) & 0xC0) == 0x80) ++next;
        cols += lead >= 0xE1 && lead != 0xE2 ? 2 : 1;
        if (cols <= maxCols) fit = next;
        i = next;
    }
    if (fits) *fits = fit;
    return cols;
}

// The text up to `maxCols`, given an ellipsis; whole when it fits.
std::string CutWithEllipsis(const std::string& s, size_t maxCols) {
    size_t cut = 0;
    if (Columns(s, maxCols, &cut) <= maxCols) return s;
    while (cut > 0 && s[cut - 1] == ' ') --cut;
    return s.substr(0, cut) + "...";
}

// A time in game as hours and minutes: 3725 s reads "1:02".
std::string HoursMinutes(int seconds) {
    const int s = (std::max)(0, seconds);
    char out[32];
    std::snprintf(out, sizeof(out), "%d:%02d", s / 3600, (s % 3600) / 60);
    return out;
}

// The game mode's name for More info: the two the browser names, and "Other" for the rest (the mode numbers are
// ue_wrap/world/game_mode's).
std::string ModeName(int mode) {
    if (mode == ue_wrap::game_mode::kStory) return l10n::T("Story");
    if (mode == ue_wrap::game_mode::kSandbox) return l10n::T("Sandbox");
    return l10n::T("Other");
}

// Every player row hidden, and both lines under the Players header empty: nothing is picked.
void ClearPlayers() {
    g_playersNote.SetShown(std::string());
    g_playersFoot.SetShown(std::string());
    for (PlayerRow& p : g_players) p.Show(false);
}

}  // namespace

bool Build(void* parent, void* barDonor, float heightPx, WC::Handler onHeaderClicked) {
    Forget();
    void* box = NS::Spawn(L"SizeBox", parent);
    void* col = box ? NS::Spawn(L"VerticalBox", box) : nullptr;
    if (!box || !col) return false;
    U::SetSizeBoxWidth(box, kWidthPx);
    U::SetSizeBoxHeight(box, heightPx);
    U::SetContent(box, col);
    if (void* s = NS::AddHFill(parent, box, 0.f, kFill, kFill))
        NS::SetSlotPadding(s, P::off::UHorizontalBoxSlot_Padding, 8.f, 0.f, 0.f, 0.f);

    // About: the name (three lines, then cut), the password, the day, the version, the description (three lines, then cut).
    void* about = NS::Spawn(L"VerticalBox", col);
    if (!about) return false;
    NS::AddVFill(col, about, 0.f, kFill, NS::kTop);
    void* nameBox = NS::Spawn(L"SizeBox", about);
    void* name = nameBox ? WrapText(nameBox, kNamePx, NS::Value()) : nullptr;
    if (!name) return false;
    U::SetSizeBoxHeight(nameBox, kNameH);
    U::SetClipping(nameBox, 1);
    if (void* s = NS::AddVFill(about, nameBox, 0.f, kFill, NS::kTop))
        NS::SetSlotPadding(s, P::off::UVerticalBoxSlot_Padding, kInsetPx, kInsetPx, kInsetPx, 0.f);
    void* facts = WrapText(about, kLinePx, NS::Text());
    void* day = WrapText(about, kLinePx, NS::Text());
    void* version = WrapText(about, kLinePx, NS::Value());
    if (!facts || !day || !version) return false;
    NS::SetSlotPadding(NS::SlotOf(facts), P::off::UVerticalBoxSlot_Padding, kInsetPx, 0.f, kInsetPx, 0.f);
    NS::SetSlotPadding(NS::SlotOf(day), P::off::UVerticalBoxSlot_Padding, kInsetPx, 0.f, kInsetPx, 0.f);
    NS::SetSlotPadding(NS::SlotOf(version), P::off::UVerticalBoxSlot_Padding, kInsetPx, 0.f, kInsetPx, 0.f);
    void* descBox = NS::Spawn(L"SizeBox", about);
    void* desc = descBox ? WrapText(descBox, kRowPx, NS::Text()) : nullptr;
    if (!desc) return false;
    U::SetSizeBoxHeight(descBox, kDescBoxH);
    U::SetClipping(descBox, 1);
    if (void* s = NS::AddVFill(about, descBox, 0.f, kFill, NS::kTop))
        NS::SetSlotPadding(s, P::off::UVerticalBoxSlot_Padding, kInsetPx, kDescPadPx, kInsetPx, 0.f);
    g_name.w = name;
    g_facts.w = facts;
    g_day.w = day;
    g_version.w = version;
    g_desc.w = desc;

    // The two folds. The open section's body takes the rest of the pane under About and the two headers.
    const float openH = heightPx - kAboutH - 2.f * kHeaderH;
    if (!BuildHeader(col, l10n::Tc("server_browser", "Players"), g_playersH)) return false;
    void* playersScroll = BuildBody(col, barDonor, openH, &g_playersBody);
    if (!playersScroll) return false;
    // The Players body: the one line that stands where the rows are not, the row pool, and the footnote under the rows.
    g_playersNote.w = WrapText(playersScroll, kRowPx, NS::Dim());
    if (!g_playersNote.w) return false;
    for (PlayerRow& p : g_players)
        if (!BuildPlayerRow(playersScroll, p)) return false;
    g_playersFoot.w = WrapText(playersScroll, kRowPx, NS::Dim());
    if (!g_playersFoot.w) return false;
    E::SetWidgetVisibility(g_playersNote.w, 1);   // both lines are born empty, so born collapsed (Txt::SetShown)
    E::SetWidgetVisibility(g_playersFoot.w, 1);
    if (!BuildHeader(col, l10n::Tc("server_browser", "More info"), g_moreH)) return false;
    void* moreScroll = BuildBody(col, barDonor, openH, &g_moreBody);
    if (!moreScroll) return false;
    if (!BuildFact(moreScroll, l10n::T("Name"), g_fName) ||
        !BuildFact(moreScroll, l10n::T("Connection"), g_fConnection) || !BuildFact(moreScroll, l10n::T("Already in"), g_fIn) ||
        !BuildFact(moreScroll, l10n::T("Game"), g_fGame) || !BuildFact(moreScroll, l10n::T("Multivoid"), g_fMultivoid))
        return false;
    g_buildNote.w = WrapText(moreScroll, kRowPx, NS::Dim());
    if (!g_buildNote.w) return false;
    E::SetWidgetVisibility(g_buildNote.w, 1);   // born empty, so born collapsed (Txt::SetShown)
    if (!BuildFact(moreScroll, l10n::T("World"), g_fWorld) || !BuildFact(moreScroll, l10n::T("Mode"), g_fMode) ||
        !BuildFact(moreScroll, l10n::T("Cheats"), g_fCheats) ||
        !BuildFact(moreScroll, l10n::T("Custom content"), g_fCustom) || !BuildFact(moreScroll, l10n::T("Host key"), g_fKey) ||
        !BuildFact(moreScroll, l10n::T("Listed"), g_fListed) || !BuildFact(moreScroll, l10n::T("Description"), g_fDesc))
        return false;

    g_open = Section::Players;
    ApplyOpen();
    if (onHeaderClicked) {
        if (!WC::BindClicked(g_playersH.btn, onHeaderClicked) || !WC::BindClicked(g_moreH.btn, onHeaderClicked)) {
            Forget();
            return false;
        }
        g_headersBound = true;
    }
    Sync();
    return true;
}

void Forget() {
    g_profileDue = -1;
    if (g_headersBound) {
        WC::Unbind(g_playersH.btn);
        WC::Unbind(g_moreH.btn);
    }
    g_headersBound = false;
    g_playersH = g_moreH = Header{};
    g_playersBody = g_moreBody = nullptr;
    g_name = g_facts = g_day = g_version = g_desc = g_playersNote = g_playersFoot = g_buildNote = Txt{};
    g_fDesc = g_fName = g_fConnection = g_fIn = g_fGame = g_fMultivoid = g_fWorld = g_fMode = g_fCheats = g_fCustom = g_fKey =
        g_fListed = Fact{};
    for (PlayerRow& p : g_players) p = PlayerRow{};
    g_open = Section::Players;
    g_openApplied = -1;
    g_picked = -1;
}

void SyncAge() {
    static uint64_t sLastMs = 0;
    const uint64_t now = ::GetTickCount64();
    if (g_picked != 1 || now - sLastMs < 1000) return;
    sLastMs = now;
    coop::net::lobby::LobbyRow r;
    if (rows::Selected(r)) PaintListed(r);
}

void ShowPlayers(const LD::Detail& d, const std::string& lobbyName) {
    if (!g_playersNote.w) return;
    // One line says why there are no rows, or the rows are shown under the header and the footnote under them. A host that
    // never said whether it lists names, and a master that predates the detail, leave the line the host's update would fill.
    std::string note;
    bool list = false;
    switch (d.state) {
    case LD::State::None:
    case LD::State::Loading:   note = l10n::T("Loading players..."); break;
    case LD::State::Gone:      note = l10n::T("This server has left the list"); break;
    case LD::State::TooMany:   note = l10n::T("Too many requests; try again in a minute"); break;
    case LD::State::OldMaster: note = l10n::T("Names show when the host updates Multivoid"); break;
    case LD::State::Failed:    note = l10n::T("Could not load the players"); break;
    case LD::State::Ready:
        if (d.namesHidden) note = l10n::T("Player names are hidden by this server");
        else if (!d.namesKnown) note = l10n::T("Names show when the host updates Multivoid");
        else if (d.players.empty()) note = l10n::T("No players listed");
        else list = true;
        break;
    }
    g_playersNote.SetShown(note);
    const size_t n = list ? (std::min)(d.players.size(), LD::kMaxPlayers) : 0;
    for (size_t i = 0; i < LD::kMaxPlayers; ++i) {
        PlayerRow& row = g_players[i];
        row.Show(i < n);
        if (i >= n) continue;
        const LD::Player& p = d.players[i];
        row.nick.Set(p.nick.empty() ? lobbyName : p.nick);
        row.time.Set(HoursMinutes(p.seconds));
        row.mark.Set(p.host ? std::string(l10n::T("host")) : std::string());
    }
    g_playersFoot.SetShown(n > 0 ? std::string(l10n::T("Names as announced by the host")) : std::string());
}

bool PlayerAt(int index, PlayerWidgets& out) {
    if (index < 0 || static_cast<size_t>(index) >= LD::kMaxPlayers || !g_players[index].box) return false;
    const PlayerRow& p = g_players[index];
    out = PlayerWidgets{p.box, p.nick.w, p.time.w, p.mark.w};
    return true;
}

// Where the player's own name and skin are set. With no server picked it stands in the description's box, which is empty then
// and holds its three lines: a line of its own would push the two headers out of the pane. Whether it is due is read from the
// settings file once per screen: a list repaints this pane every few seconds.
std::string ProfileHint() {
    if (g_profileDue < 0) g_profileDue = ui::profile_hint::Due() ? 1 : 0;
    return g_profileDue ? std::string(l10n::T(ui::profile_hint::Text())) : std::string();
}

void* PlayersNoteLine() { return g_playersNote.w; }
void* PlayersFootnote() { return g_playersFoot.w; }

void Sync() {
    if (!g_name.w) return;
    coop::net::lobby::LobbyRow r;
    const bool picked = rows::Selected(r);
    if (!picked) {
        g_name.Set(l10n::Tc("server_browser", "Pick a server to see its details."));
        g_facts.Set(std::string());
        g_day.Set(std::string());
        g_version.Set(std::string());
        g_desc.Set(ProfileHint());
        g_playersH.label.Set(l10n::Tc("server_browser", "Players"));
        ClearPlayers();
        for (Fact* f : {&g_fDesc, &g_fName, &g_fConnection, &g_fIn, &g_fGame, &g_fMultivoid, &g_fWorld, &g_fMode, &g_fCheats,
                        &g_fCustom, &g_fKey, &g_fListed})
            f->Show(false);
        g_buildNote.SetShown(std::string());
        g_picked = 0;
        ApplyOpen();
        return;
    }
    g_picked = 1;
    g_name.Set(r.name);
    g_facts.Set(r.locked ? l10n::T("Needs a password") : l10n::T("No password"));
    // The day is as the host's game shows it (the host sends it so); a host that sent none, or a row of a master that predates
    // the field, shows no line.
    char dayLine[64] = {};
    if (r.day > 0) l10n::Fmt(dayLine, sizeof(dayLine), l10n::T("Day %d"), r.day);
    g_day.Set(dayLine);
    bool bad = false;
    g_version.Set(VersionLine(r, bad));
    E::SetTextBlockColorDispatch(g_version.w, bad ? NS::Bad() : NS::Value());

    char head[96];
    l10n::Fmt(head, sizeof(head), l10n::T("Players (%1$d/%2$d)"), r.playersCur, r.playersMax);
    g_playersH.label.Set(head);

    // What the picked lobby's master holds of it: the description and the players. Asked for here; one in flight, or a held
    // answer under 30 s old, sends nothing more. The answer lands on a worker, and the menu tick calls Sync again when it does.
    const std::string master = coop::net::master_slots::Selected().url;
    if (master.empty()) coop::net::master_slots::SayIfOff("lobby detail");   // RequestDetail stops on it
    LD::RequestDetail(master, r.lobbyId);
    const LD::Detail detail = LD::CopyDetail(master, r.lobbyId);
    ShowPlayers(detail, r.name);
    // About shows the start in its three-line clipped box; when that is or may be a cut, More info gives the whole text as
    // its last row (a copy of a short description About shows whole only pushes the facts below the fold).
    g_desc.Set(CutWithEllipsis(detail.desc, kDescCutCols));
    g_fDesc.Show(Columns(detail.desc) > kDescWholeCols);
    g_fDesc.Set(detail.desc);

    // The full name, when About cut it.
    g_fName.Show(Columns(r.name) > kNameCutCols);
    g_fName.Set(r.name);
    // The connection drill's red arm takes the word from the counts, the contradiction this line once had (a port forwarding game
    // with nobody in read NAT traversal / relay).
    const bool openPort = coop::dev::connwords_drill::RedPane() ? r.links.direct > 0 : r.direct;
    g_fConnection.Show(true);
    g_fConnection.Set(openPort ? l10n::T("Port forwarding (UDP)") : l10n::T("NAT traversal / relay"));
    const std::string in = PlayersInList(r);
    g_fIn.Show(!in.empty());
    g_fIn.Set(in);
    g_fGame.Show(true);
    g_fGame.Set(r.gameBuild.empty() ? r.game : coop::game_build::VersionText(r.gameBuild));
    g_fMultivoid.Show(true);
    const std::string build = r.proto > 0 ? "b" + std::to_string(r.proto) : r.version;
    const bool unsignedBuild = r.build == coop::roster_ledger::BuildMark::Unsigned;
    char buildLine[256];
    const bool worded =
        unsignedBuild && l10n::Fmt(buildLine, sizeof(buildLine), l10n::T("%s, unsigned build"), build.c_str()) >= 0;
    g_fMultivoid.Set(worded ? std::string(buildLine) : build);
    g_buildNote.SetShown(unsignedBuild ? std::string(l10n::T("This server's copy of the mod carries no signature of a "
                                                             "Multivoid release. A build someone compiled themselves "
                                                             "looks the same."))
                                       : std::string());
    g_fWorld.Show(true);
    g_fWorld.Set(r.world.empty() ? l10n::T("(unnamed)") : r.world);
    g_fMode.Show(r.mode >= 0);
    g_fMode.Set(r.mode >= 0 ? ModeName(r.mode) : std::string());
    // Always a line: a host that said nothing of cheats reads "Not said", never "Off".
    g_fCheats.Show(true);
    g_fCheats.Set(r.cheats < 0 ? l10n::T("Not said")
                               : r.cheats == 1 ? l10n::Tc("setting_value", "On") : l10n::Tc("setting_value", "Off"));
    g_fCustom.Show(r.custom >= 0);
    g_fCustom.Set(r.custom == 1 ? l10n::T("Yes") : l10n::T("No"));
    g_fKey.Show(true);
    g_fKey.Set(r.proved ? l10n::T("verified") : l10n::T("new"));
    g_fListed.Show(true);
    PaintListed(r);
    ApplyOpen();
}

bool OnHeaderClicked(void* button) {
    if (!button) return false;
    if (button == g_playersH.btn) g_open = Section::Players;
    else if (button == g_moreH.btn) g_open = Section::MoreInfo;
    else return false;
    ApplyOpen();
    return true;
}

Section Open() { return g_open; }
void*   PlayersHeader() { return g_playersH.btn; }
void*   MoreInfoHeader() { return g_moreH.btn; }
void*   PlayersBody() { return g_playersBody; }
void*   MoreInfoBody() { return g_moreBody; }
void*   ConnectionLine() { return g_fConnection.ValueWidget(); }
void*   AlreadyInLine() { return g_fIn.ValueWidget(); }
void*   MultivoidLine() { return g_fMultivoid.ValueWidget(); }
void*   BuildNoteLine() { return g_buildNote.w; }
void*   ProfileLine() { return g_desc.w; }

}  // namespace ui::server_browser_pane
