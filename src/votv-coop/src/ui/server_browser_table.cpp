// ui/server_browser_table.cpp -- see ui/server_browser_table.h.

#include "ui/server_browser_table.h"

#include "l10n/l10n.h"

#include "coop/game_build/game_build.h"
#include "coop/session/session_manager.h"
#include "coop/text/utf8_codec.h"       // the one owner of text encoding
#include "ui/native_screen.h"
#include "ui/server_browser_rows.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/umg_build.h"

#include <windows.h>

#include <algorithm>
#include <string>
#include <vector>

namespace ui::server_browser_table {
namespace {

namespace E    = ue_wrap::engine;
namespace U    = ue_wrap::umg;
namespace P    = ue_wrap::profile;
namespace sm   = coop::session_manager;
namespace NS   = ui::native_screen;
namespace WC   = ue_wrap::widget_click;
namespace rows = ui::server_browser_rows;

using ue_wrap::FLinearColor;
using Row = coop::net::lobby::LobbyRow;
using NS::kFill;
using NS::kCenter;
using NS::kLeft;
using NS::kJustLeft;

// Slate units, in 1080p. The row is the Settings strip: 32 high, a 2 px divider, no gap.
constexpr float kHeaderH   = 32.f;
constexpr float kRowH      = 32.f;
constexpr float kDividerPx = 2.f;
constexpr float kLockCellW = 28.f;
constexpr float kLockGlyph = 18.f;
constexpr float kPlayersW  = 96.f;
constexpr float kVersionW  = 136.f;
constexpr int32_t kNamePx = 16, kCellPx = 15, kHeaderPx = 16;
constexpr float kCellInsetPx = 6.f;
// A row goes dim when its host has stopped checking in: the master reaps a silent host at a measured 111-116 s (three 30 s
// heartbeats plus slack), so one missed cycle means a server that is probably gone. Dimmed, not removed (MTA's
// CServerListItem does the same): removing rows under a reading hand is worse.
constexpr int kStaleSec = 65;

// The header's fill: the game's section header is inst_uiButtonDown at tint 0.6 (docs/votv-ui-style.md, Settings). The kit has
// the button brush as its card body, so the header wears that at the same tint.
const FLinearColor kHeaderFill{0.6f, 0.6f, 0.6f, 1.f};
// The game's day-number green, for the players (docs/votv-ui-style.md: a fact's colour inside a row).
const FLinearColor kGreen = NS::Srgb(0x00, 0xFF, 0x00);

// A stale row is the same colours at 40% alpha, never a different hue (MTA's bMaybeOffline dims rather than recolours): a
// confidence, not a category.
FLinearColor Faded(const FLinearColor& c, bool stale) { return stale ? FLinearColor{c.R, c.G, c.B, 0.40f} : c; }

struct HeaderParts {
    void* btn  = nullptr;
    void* down = nullptr;   // the arrow's two glyphs, one visible at a time
    void* up   = nullptr;
    int   arrow = -1;       // 0 none, 1 up (ascending), 2 down (descending), -1 not yet drawn
};

// One shown row: its widgets, and what it was last drawn as, so a repaint costs a dispatch only where something changed.
struct RowW {
    void*       box  = nullptr;
    void*       btn  = nullptr;
    void*       face = nullptr;
    void*       lock = nullptr;
    void*       name = nullptr;
    void*       players = nullptr;
    void*       version = nullptr;
    std::string lastName, lastPlayers, lastVersion;
    int         look  = -1;   // the bit set the colours and the fill were last written from
    int         shown = -1;   // 1 visible, 0 collapsed
};

// ---- state (game thread only) ----
void*             g_listOvl = nullptr;
void*             g_list    = nullptr;   // the UScrollBox holding the rows
HeaderParts       g_server, g_players;
std::vector<RowW> g_rowsW;               // grown, never shrunk: rows beyond the shown count are collapsed
int               g_visible = 0;         // rows actually SHOWN, not the pool's size
int               g_hoverRow = -1;
uint64_t          g_painted  = 0;        // the model's stamp last painted
WC::Handler       g_onRowClicked = nullptr;
// A double click: the second click on one row within the system's double-click time.
std::string       g_lastClickId;
uint64_t          g_lastClickMs = 0;

// ---- the header ----

// A 13x7 triangle from seven 1 px bars (no glyph, no asset): `down` points down.
void* AddArrow(void* hb, bool down) {
    constexpr int kW = 13, kH = 7;
    void* box = NS::Spawn(L"SizeBox", hb);
    void* ovl = box ? NS::Spawn(L"Overlay", box) : nullptr;
    if (!box || !ovl) return nullptr;
    U::SetSizeBoxWidth(box, static_cast<float>(kW));
    U::SetSizeBoxHeight(box, static_cast<float>(kH));
    for (int k = 0; k < kH; ++k) {
        void* img = NS::Spawn(L"Image", ovl);
        if (!img) return nullptr;
        U::SetImageTintRaw(img, NS::Accent());
        E::SetWidgetVisibility(img, 3);
        const int w = down ? kW - 2 * k : 1 + 2 * k;
        const float side = static_cast<float>((kW - w) / 2);
        if (void* s = U::AddChild(ovl, img)) {
            U::SetSlotAlign(s, P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign, kFill, kFill);
            NS::SetSlotPadding(s, P::off::UOverlaySlot_Padding, side, static_cast<float>(k), side,
                               static_cast<float>(kH - 1 - k));
        }
    }
    U::SetContent(box, ovl);
    if (void* s = NS::AddHFill(hb, box, 0.f, kLeft, kCenter))
        NS::SetSlotPadding(s, P::off::UHorizontalBoxSlot_Padding, 6.f, 0.f, 0.f, 0.f);
    E::SetWidgetVisibility(box, 1);   // Collapsed until the sort names this column
    return box;
}

// A header cell: a SizeBox, the game's button body at the header tint under a label and, when the column sorts, the arrow's
// two glyphs. `widthPx` 0 fills the row. `textInsetPx` is how far the label sits from the cell's left edge: a column that sits over
// fixed row cells takes the row cells' own inset (kCellInsetPx), so the label starts where the value under it does.
bool BuildHeaderCell(void* strip, const wchar_t* label, float widthPx, float textInsetPx, bool sorts, HeaderParts& out) {
    void* box = NS::Spawn(L"SizeBox", strip);
    void* btn = box ? NS::Spawn(L"Button", box) : nullptr;
    void* ovl = btn ? NS::AddFramedBox(btn, kHeaderFill, 2.f) : nullptr;
    void* hb  = ovl ? NS::Spawn(L"HorizontalBox", ovl) : nullptr;
    if (!hb) return false;
    U::SetSizeBoxHeight(box, kHeaderH);
    if (widthPx > 0.f) U::SetSizeBoxWidth(box, widthPx);
    NS::FramedParts fp;
    if (!NS::FramedBoxParts(ovl, fp)) return false;
    NS::WearCardBrush(fp.face);
    U::SetImageTintRaw(fp.face, kHeaderFill);
    if (void* s = U::AddChild(ovl, hb)) {
        U::SetSlotAlign(s, P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign, kFill, kCenter);
        NS::SetSlotPadding(s, P::off::UOverlaySlot_Padding, textInsetPx, 0.f, textInsetPx, 0.f);
    }
    if (!NS::AddText(hb, label, kHeaderPx, NS::Accent(), kJustLeft, 0.f)) return false;
    if (sorts) {
        out.up   = AddArrow(hb, false);
        out.down = AddArrow(hb, true);
        if (!out.up || !out.down) return false;
    }
    if (!U::WrapFlat(btn, ovl) || !U::SetContent(box, btn)) return false;
    NS::AddHFill(strip, box, widthPx > 0.f ? 0.f : 1.f, kFill, kFill);
    out.btn = btn;
    return true;
}

void PaintArrow(HeaderParts& h, bool active, bool descending) {
    const int state = !active ? 0 : (descending ? 2 : 1);
    if (!h.btn || state == h.arrow) return;
    h.arrow = state;
    if (h.up)   E::SetWidgetVisibility(h.up, state == 1 ? 3 : 1);
    if (h.down) E::SetWidgetVisibility(h.down, state == 2 ? 3 : 1);
}

void PaintHeader() {
    const rows::Sort& s = rows::CurrentSort();
    PaintArrow(g_server, s.key == rows::SortKey::Server, s.descending);
    PaintArrow(g_players, s.key == rows::SortKey::Players, s.descending);
}

// ---- a row ----

// A padlock drawn from four tinted rects: the game's font_ui is a pixel monospace face with no lock glyph, and the tree has no
// lock texture. A UImage with a tint and no ResourceObject is a solid rect, and an Overlay slot with Fill alignment plus
// asymmetric padding positions it. The returned box is the glyph, centred in `parent`.
void* AddLockGlyph(void* parent) {
    void* box = NS::Spawn(L"SizeBox", parent);
    void* ovl = box ? NS::Spawn(L"Overlay", box) : nullptr;
    if (!box || !ovl) return nullptr;
    U::SetSizeBoxWidth(box, kLockGlyph);
    U::SetSizeBoxHeight(box, kLockGlyph);
    // {left, top, right, bottom} insets inside the 18x18 cell: shackle left, shackle right, shackle top, body.
    const float kBars[4][4] = {
        { 5.f,  4.f, 11.f,  8.f},
        {11.f,  4.f,  5.f,  8.f},
        { 5.f,  3.f,  5.f, 13.f},
        { 3.f,  9.f,  3.f,  2.f},
    };
    for (const auto& b : kBars) {
        void* img = NS::Spawn(L"Image", ovl);
        if (!img) return nullptr;
        U::SetImageTintRaw(img, NS::Dim());
        E::SetWidgetVisibility(img, 3);   // HitTestInvisible: it draws, never eats a click
        if (void* s = U::AddChild(ovl, img)) {
            U::SetSlotAlign(s, P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign, kFill, kFill);
            NS::SetSlotPadding(s, P::off::UOverlaySlot_Padding, b[0], b[1], b[2], b[3]);
        }
    }
    U::SetContent(box, ovl);
    if (void* s = U::AddChild(parent, box))
        U::SetSlotAlign(s, P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign, kCenter, kCenter);
    return box;
}

// A fixed-width cell holding one text block, in the row's HorizontalBox.
void* AddCell(void* hb, float widthPx, int32_t px, void** outText) {
    void* box = NS::Spawn(L"SizeBox", hb);
    if (!box) return nullptr;
    U::SetSizeBoxWidth(box, widthPx);
    void* t = NS::AddText(box, L"", px, NS::Text(), kJustLeft, 0.f);
    if (!t) return nullptr;
    U::SetClipping(t, 1);   // EWidgetClipping::ClipToBounds: a long cell stops at its edge
    if (void* s = NS::AddHFill(hb, box, 0.f, kFill, kCenter))
        NS::SetSlotPadding(s, P::off::UHorizontalBoxSlot_Padding, kCellInsetPx, 0.f, 0.f, 0.f);
    *outText = t;
    return box;
}

// One row: SizeBox(32) -> a flat UButton (the source of the row's hover and click events, drawing nothing of its own) ->
// UOverlay of the face, the cells and the divider. The images are HitTestInvisible, so the whole strip is the button's.
bool BuildRow(void* parent, RowW& w) {
    w = RowW{};
    void* box = NS::Spawn(L"SizeBox", parent);
    void* btn = box ? NS::Spawn(L"Button", box) : nullptr;
    void* ovl = btn ? NS::Spawn(L"Overlay", btn) : nullptr;
    void* face = ovl ? NS::Spawn(L"Image", ovl) : nullptr;
    void* hb   = ovl ? NS::Spawn(L"HorizontalBox", ovl) : nullptr;
    void* divBox = ovl ? NS::Spawn(L"SizeBox", ovl) : nullptr;
    void* div    = divBox ? NS::Spawn(L"Image", divBox) : nullptr;
    if (!div || !hb || !face) return false;
    U::SetSizeBoxHeight(box, kRowH);
    U::SetImageTintRaw(face, NS::RowBg());
    E::SetWidgetVisibility(face, 3);
    if (void* s = U::AddChild(ovl, face))
        U::SetSlotAlign(s, P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign, kFill, kFill);
    if (void* s = U::AddChild(ovl, hb))
        U::SetSlotAlign(s, P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign, kFill, kFill);
    U::SetImageTintRaw(div, NS::Srgb(0x7C, 0x7C, 0x7C));
    E::SetWidgetVisibility(div, 3);
    U::SetSizeBoxHeight(divBox, kDividerPx);
    U::SetContent(divBox, div);
    if (void* s = U::AddChild(ovl, divBox))
        U::SetSlotAlign(s, P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign, kFill, NS::kBottom);
    E::SetWidgetVisibility(divBox, 3);

    void* lockCell = NS::Spawn(L"SizeBox", hb);
    void* lockOvl  = lockCell ? NS::Spawn(L"Overlay", lockCell) : nullptr;
    if (!lockOvl) return false;
    U::SetSizeBoxWidth(lockCell, kLockCellW);
    w.lock = AddLockGlyph(lockOvl);
    if (!w.lock) return false;
    U::SetContent(lockCell, lockOvl);
    NS::AddHFill(hb, lockCell, 0.f, kFill, kFill);

    w.name = NS::AddText(hb, L"", kNamePx, NS::Text(), kJustLeft, 1.f);
    if (!w.name) return false;
    if (void* s = NS::SlotOf(w.name))
        NS::SetSlotPadding(s, P::off::UHorizontalBoxSlot_Padding, 0.f, 0.f, kCellInsetPx, 0.f);
    if (!AddCell(hb, kPlayersW, kCellPx, &w.players) || !AddCell(hb, kVersionW, kCellPx, &w.version)) return false;

    // The button takes the overlay as its one child, flat, and the SizeBox takes the button.
    if (!U::WrapFlat(btn, ovl) || !U::SetContent(box, btn)) return false;
    w.box = box;
    w.btn = btn;
    w.face = face;
    return true;
}

// What the join gate would say of this server, in the shortest true words: the version, or that it is another one.
std::string VersionText(const Row& r, bool mismatch) {
    if (mismatch) return std::string("! ") + l10n::T("other version");
    const std::string which = r.game.empty() ? (r.version.empty() ? std::string(l10n::T("unknown")) : r.version) : r.game;
    return which + (r.proto > 0 ? " b" + std::to_string(r.proto) : std::string());
}

void SetText(void* block, std::string& last, const std::string& utf8) {
    if (!block || utf8 == last) return;
    last = utf8;
    const std::wstring w = coop::text::FromUtf8Lossy(utf8.data(), utf8.size());
    E::SetWidgetText(block, w.c_str());
}

// Draws one row from its lobby. Text is written when it changed, colours and the fill when the look changed.
void PaintRow(RowW& w, const Row& r, bool picked, bool hovered) {
    const bool stale    = rows::AgeNowSec(r) > kStaleSec;
    const bool mismatch = sm::VersionMismatchTier(r.game, r.proto, r.gameBuild) != sm::VersionTier::Compatible;
    const bool full     = r.Full();
    const bool own      = !sm::OwnLobbyId().empty() && r.lobbyId == sm::OwnLobbyId();
    std::string nameText = r.name;
    // The tag is its own msgid: a name has no place in a translator's sentence, and a long name must never cut the tag off.
    if (own) { nameText += "   "; nameText += l10n::T("(your server)"); }
    SetText(w.name, w.lastName, nameText);
    char players[64];
    l10n::Fmt(players, sizeof(players), full ? l10n::T("%1$d/%2$d full") : l10n::T("%1$d/%2$d"), r.playersCur, r.playersMax);
    SetText(w.players, w.lastPlayers, players);
    SetText(w.version, w.lastVersion, VersionText(r, mismatch));

    const bool lit = NS::PointerLit(hovered, picked);
    const int look = (picked ? 1 : 0) | (stale ? 2 : 0) | (mismatch ? 4 : 0) | (full ? 8 : 0) | (lit ? 16 : 0) |
                     (r.locked ? 32 : 0);
    if (look == w.look) return;
    w.look = look;
    // The dispatch variant, never the raw write: UMG bakes the property into the Slate widget at attach.
    E::SetTextBlockColorDispatch(w.name, Faded(lit ? NS::Hover() : (mismatch ? NS::Dim() : NS::Text()), stale));
    E::SetTextBlockColorDispatch(w.players, Faded(full ? NS::Dim() : kGreen, stale));
    E::SetTextBlockColorDispatch(w.version, Faded(mismatch ? NS::Bad() : NS::Value(), stale));
    U::SetImageTint(w.face, picked ? NS::RowSel() : NS::RowBg());
    E::SetWidgetVisibility(w.lock, r.locked ? 3 : 2);   // Hidden keeps the cell's shape, so the name never shifts
}

void PaintRowAt(int i) {
    if (i < 0 || i >= g_visible || i >= static_cast<int>(g_rowsW.size())) return;
    const Row& r = rows::ShownAt(i);
    PaintRow(g_rowsW[static_cast<size_t>(i)], r, r.lobbyId == rows::SelectedId(), i == g_hoverRow);
}

// ---- the pointer's events ----

// The row whose button is `widget`, or -1. Only the shown rows answer: a collapsed row's event is stale.
int RowOfButton(void* widget) {
    if (!widget) return -1;
    const int n = (std::min)(g_visible, static_cast<int>(g_rowsW.size()));
    for (int i = 0; i < n; ++i)
        if (g_rowsW[static_cast<size_t>(i)].btn == widget) return i;
    return -1;
}

void OnRowHovered(void* widget, void* /*params*/) {
    const int i = RowOfButton(widget);
    if (i < 0 || i == g_hoverRow) return;
    const int was = g_hoverRow;
    g_hoverRow = i;
    PaintRowAt(was);
    PaintRowAt(i);
}

// A row's unhover clears the hover only while it is still that row's: the next row's hover may have come first.
void OnRowUnhovered(void* widget, void* /*params*/) {
    const int i = RowOfButton(widget);
    if (i < 0 || i != g_hoverRow) return;
    g_hoverRow = -1;
    PaintRowAt(i);
}

// A freshly built row's events: its hover and unhover always, its click unless the screen asked for rows that catch none.
// Nothing stays bound on a refusal.
bool BindRow(void* btn) {
    if (WC::BindDelegate(btn, L"OnHovered", &OnRowHovered) && WC::BindDelegate(btn, L"OnUnhovered", &OnRowUnhovered) &&
        (!g_onRowClicked || WC::BindClicked(btn, g_onRowClicked)))
        return true;
    WC::Unbind(btn);
    UE_LOGE("server_browser_table: a row's events could not be bound -- the list stops growing at this row");
    return false;
}

}  // namespace

bool Build(void* column, void* donorBtn, void* barDonor, float listH, WC::Handler onRowClicked,
           WC::Handler onHeaderClicked) {
    Forget();
    (void)donorBtn;   // the header wears the card body brush the screen set from the same donor
    g_onRowClicked = onRowClicked;
    // The header strip: Server fills, Players and Version are fixed cells; the scroll bar's width is kept clear so the columns
    // line up with the rows under them.
    void* stripBox = NS::Spawn(L"SizeBox", column);
    void* strip    = stripBox ? NS::Spawn(L"HorizontalBox", stripBox) : nullptr;
    if (!stripBox || !strip) return false;
    U::SetSizeBoxHeight(stripBox, kHeaderH);
    U::SetContent(stripBox, strip);
    NS::AddVFill(column, stripBox, 0.f, kFill, NS::kTop);
    HeaderParts version;
    if (!BuildHeaderCell(strip, coop::text::FromUtf8Lossy(l10n::Tc("server_browser", "Server")).c_str(), 0.f, 8.f, true, g_server) ||
        !BuildHeaderCell(strip, coop::text::FromUtf8Lossy(l10n::Tc("server_browser", "Players")).c_str(), kPlayersW + kCellInsetPx,
                         kCellInsetPx, true, g_players) ||
        !BuildHeaderCell(strip, coop::text::FromUtf8Lossy(l10n::Tc("server_browser", "Version")).c_str(), kVersionW + kCellInsetPx + 16.f,
                         kCellInsetPx, false, version))
        return false;
    // The Version header sorts nothing: it draws and takes no pointer.
    E::SetWidgetVisibility(version.btn, 3);

    // The list: a ScrollBox with the game's bar, in an overlay over which the master-less sentence sits.
    void* listBox = NS::Spawn(L"SizeBox", column);
    void* listOvl = listBox ? NS::Spawn(L"Overlay", listBox) : nullptr;
    void* list    = listOvl ? NS::SpawnScrollBox(listOvl, barDonor) : nullptr;
    if (!list) return false;
    // The header strip keeps the bar's width clear, so the bar is always there: the columns do not move when the list outgrows a screen.
    U::SetScrollBoxAlwaysShowBar(list, true);
    if (void* s = U::AddChild(listOvl, list))
        U::SetSlotAlign(s, P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign, kFill, kFill);
    U::SetContent(listBox, listOvl);
    U::SetSizeBoxHeight(listBox, listH);
    NS::AddVFill(column, listBox, 0.f, kFill, NS::kTop);
    g_listOvl = listOvl;
    g_list    = list;

    if (onHeaderClicked) {
        if (!WC::BindClicked(g_server.btn, onHeaderClicked) || !WC::BindClicked(g_players.btn, onHeaderClicked)) {
            Forget();
            return false;
        }
    }
    return true;
}

void Forget() {
    // The event rows go with the pointers: a row left in the table would keep answering for a widget that died with its menu.
    for (const RowW& w : g_rowsW) WC::Unbind(w.btn);
    WC::Unbind(g_server.btn);
    WC::Unbind(g_players.btn);
    g_rowsW.clear();
    g_server = HeaderParts{};
    g_players = HeaderParts{};
    g_listOvl = g_list = nullptr;
    g_visible = 0;
    g_hoverRow = -1;
    g_painted = 0;
    g_onRowClicked = nullptr;
    g_lastClickId.clear();
    g_lastClickMs = 0;
}

void* ListOverlay() { return g_listOvl; }

void* Panel() { return g_list; }

void OnShown() {
    g_hoverRow = -1;   // a stale one would read as a pointer that is no longer there
    g_lastClickId.clear();
    Sync(true);
}

void Sync(bool force) {
    if (!g_list) return;
    const uint64_t stamp = rows::ViewStamp();
    if (!force && stamp == g_painted) return;
    g_painted = stamp;
    PaintHeader();

    const int want = rows::ShownRows();
    // The scroll position survives a structural change: a lobby appearing or vanishing while the player is scrolled down
    // would move the rows they were reading. Saved before, restored after, only when the shown count changes.
    const int  hadRows    = g_visible;
    const bool structural = (want != hadRows);
    float keepOffset = 0.f;
    const bool haveOffset = structural && hadRows > 0 && U::ScrollOffset(g_list, keepOffset);

    // Grow by building, shrink by collapsing, never by detaching: nothing roots a detached row (the panel's Slots is the only
    // reference), so a detached free-list would be a use-after-free at the next GC.
    while (static_cast<int>(g_rowsW.size()) < want) {
        RowW w;
        if (!BuildRow(g_list, w) || !BindRow(w.btn)) break;
        if (!U::AddChild(g_list, w.box)) {
            WC::Unbind(w.btn);
            UE_LOGE("server_browser_table: row %d could not be added to the list -- it stops growing here",
                    static_cast<int>(g_rowsW.size()));
            break;
        }
        g_rowsW.push_back(w);
    }
    g_visible = (std::min)(want, static_cast<int>(g_rowsW.size()));
    for (int i = 0; i < static_cast<int>(g_rowsW.size()); ++i) {
        RowW& w = g_rowsW[static_cast<size_t>(i)];
        const int shown = i < g_visible ? 1 : 0;
        if (w.shown != shown) {
            w.shown = shown;
            E::SetWidgetVisibility(w.box, shown ? 0 : 1);   // Visible, or Collapsed
        }
        if (shown) PaintRowAt(i);
    }
    // A row that fell out of the shown range took its hover with it.
    if (g_hoverRow >= g_visible) g_hoverRow = -1;

    if (!haveOffset || keepOffset <= 0.f) return;
    // Put the view back where the player left it, clamped: the offset getter echoes the last request with no clamp of its
    // own (measured), so an offset the shorter list cannot honour would be stored as a position.
    ue_wrap::FVector2D lsz{};
    float target = keepOffset;
    if (U::WidgetLocalSize(g_list, lsz) && lsz.Y > 0.f) {
        const float content = static_cast<float>(g_visible) * kRowH;
        const float maxOff  = content > lsz.Y ? content - lsz.Y : 0.f;
        if (target > maxOff) target = maxOff;
    }
    U::SetScrollOffset(g_list, target > 0.f ? target : 0.f);
}

Click OnRowClicked(void* button) {
    const int i = RowOfButton(button);
    if (i < 0) return Click::None;
    const std::string id = rows::RowId(i);
    if (id.empty()) return Click::None;
    const bool changed = rows::Choose(id);
    if (changed) RepaintPick();
    const uint64_t now = ::GetTickCount64();
    const bool dbl = id == g_lastClickId && now - g_lastClickMs <= ::GetDoubleClickTime();
    g_lastClickId = dbl ? std::string() : id;
    g_lastClickMs = now;
    return dbl ? Click::Double : (changed ? Click::Picked : Click::None);
}

bool OnHeaderClicked(void* button) {
    if (!button) return false;
    if (button == g_server.btn) rows::ToggleSort(rows::SortKey::Server);
    else if (button == g_players.btn) rows::ToggleSort(rows::SortKey::Players);
    else return false;
    Sync(true);
    ScrollPickIntoView();   // a re-sort keeps the pick and shows it
    return true;
}

void RepaintPick() {
    for (int i = 0; i < g_visible; ++i) PaintRowAt(i);
}

void ScrollPickIntoView() {
    const std::string pick = rows::SelectedId();
    if (pick.empty() || !g_list) return;
    for (int i = 0; i < g_visible; ++i)
        if (pick == rows::RowId(i)) { U::ScrollWidgetIntoView(g_list, g_rowsW[static_cast<size_t>(i)].box, false); return; }
}

void* Button(int i) {
    return (i >= 0 && i < g_visible && i < static_cast<int>(g_rowsW.size())) ? g_rowsW[static_cast<size_t>(i)].btn : nullptr;
}

int HoveredRow() { return g_hoverRow; }

void* ServerHeader() { return g_server.btn; }

int ServerArrow() { return g_server.arrow < 0 ? 0 : g_server.arrow; }

void LogRowHitDiagnostics(int i) {
    if (i < 0 || i >= g_visible || i >= static_cast<int>(g_rowsW.size())) {
        UE_LOGW("server_browser_table: row %d is not shown -- it has no parts to dump", i);
        return;
    }
    const RowW& w = g_rowsW[static_cast<size_t>(i)];
    auto dump = [](const char* what, void* p) {
        if (!p) { UE_LOGW("server_browser_table:   %s is NULL", what); return; }
        ue_wrap::FVector2D tl{}, sz{};
        const bool haveRect = U::WidgetScreenRect(p, tl, sz);
        UE_LOGW("server_browser_table:   %s rect %s(%.0f,%.0f) %.0fx%.0f", what, haveRect ? "" : "UNREAD ", tl.X, tl.Y, sz.X, sz.Y);
        U::LogVisibilityChain(what, p);
    };
    dump("row.box", w.box);
    dump("row.face", w.face);
    dump("row.name", w.name);
}

}  // namespace ui::server_browser_table
