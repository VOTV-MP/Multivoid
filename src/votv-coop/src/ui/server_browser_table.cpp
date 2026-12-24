// ui/server_browser_table.cpp -- see ui/server_browser_table.h.

#include "ui/server_browser_table.h"

#include "l10n/l10n.h"

#include "coop/game_build/game_build.h"
#include "coop/session/session_manager.h"
#include "coop/text/utf8_codec.h"       // the one owner of text encoding
#include "ui/native_screen.h"
#include "ui/mod_settings/mod_settings_calls.h"
#include "ui/server_browser_rows.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/umg_build.h"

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

// Slate units, in 1080p. The row is the Settings strip: kRowH high, a 2 px divider, no gap.
constexpr float kHeaderH   = 32.f;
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
    void* label = nullptr;  // the column's word
    void* down = nullptr;   // the arrow's two glyphs, one visible at a time
    void* up   = nullptr;
    int   arrow = -1;       // 0 none, 1 up (ascending), 2 down (descending), -1 not yet drawn
};

// One entry of the list: its widgets, and what it was last drawn as, so a repaint costs a dispatch only where something
// changed.
struct RowW {
    void*       btn  = nullptr;
    void*       face = nullptr;
    void*       lock = nullptr;
    void*       name = nullptr;
    void*       cheats = nullptr;       // the cell of the cheats word, collapsed unless the host's cheats are on
    void*       cheatsText = nullptr;
    int         cheatsShown = -1;
    void*       players = nullptr;
    void*       version = nullptr;
    std::string lastName, lastPlayers, lastVersion;
    int         look  = -1;   // the bit set the colours and the fill were last written from
};

// ---- state (game thread only) ----
HeaderParts               g_server, g_players;
ui::native_row_list::List g_list;
std::vector<RowW>         g_rowsW;               // by the list's entry
uint64_t                  g_painted = 0;         // the model's stamp last painted
RowClickHandler           g_onRowClicked = nullptr;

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
    out.label = NS::AddText(hb, label, kHeaderPx, NS::Accent(), kJustLeft, 0.f);
    if (!out.label) return false;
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

// The cell between the name and the players: as wide as its word, born collapsed, so with cheats off or not said the name keeps
// the width.
bool AddCheatsCell(void* hb, RowW& w) {
    w.cheats = NS::Spawn(L"SizeBox", hb);
    if (!w.cheats) return false;
    w.cheatsText = NS::AddText(w.cheats, coop::text::FromUtf8Lossy(l10n::Tc("server_browser", "cheats")).c_str(), kCellPx,
                               NS::Dim(), kJustLeft, 0.f);
    if (!w.cheatsText) return false;
    if (void* s = NS::AddHFill(hb, w.cheats, 0.f, kFill, kCenter))
        NS::SetSlotPadding(s, P::off::UHorizontalBoxSlot_Padding, 0.f, 0.f, kCellInsetPx, 0.f);
    E::SetWidgetVisibility(w.cheats, 1);
    w.cheatsShown = 0;
    return true;
}

// One row in the list's flat button (the source of the row's hover and click events, drawing nothing of its own): a UOverlay
// of the face, the cells and the divider. The images are HitTestInvisible, so the whole strip is the button's.
bool BuildRow(void* btn, RowW& w) {
    void* ovl = NS::Spawn(L"Overlay", btn);
    void* face = ovl ? NS::Spawn(L"Image", ovl) : nullptr;
    void* hb   = ovl ? NS::Spawn(L"HorizontalBox", ovl) : nullptr;
    void* divBox = ovl ? NS::Spawn(L"SizeBox", ovl) : nullptr;
    void* div    = divBox ? NS::Spawn(L"Image", divBox) : nullptr;
    if (!div || !hb || !face) return false;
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
    if (!AddCheatsCell(hb, w)) return false;
    if (!AddCell(hb, kPlayersW, kCellPx, &w.players) || !AddCell(hb, kVersionW, kCellPx, &w.version)) return false;

    // The button takes the overlay as its one child, flat.
    if (!U::WrapFlat(btn, ovl)) return false;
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

bool Mismatch(const Row& r) {
    return sm::VersionMismatchTier(r.game, r.proto, r.gameBuild) != sm::VersionTier::Compatible;
}

// A row's words, each written only when it changed.
void WriteRow(RowW& w, const Row& r) {
    const bool own = !sm::OwnLobbyId().empty() && r.lobbyId == sm::OwnLobbyId();
    std::string nameText = r.name;
    // The tag is its own msgid: a name has no place in a translator's sentence, and a long name must never cut the tag off.
    if (own) { nameText += "   "; nameText += l10n::T("(your server)"); }
    SetText(w.name, w.lastName, nameText);
    const int cheats = r.cheats == 1 ? 1 : 0;
    if (cheats != w.cheatsShown) {
        w.cheatsShown = cheats;
        E::SetWidgetVisibility(w.cheats, cheats ? 0 : 1);
    }
    char players[64];
    l10n::Fmt(players, sizeof(players), r.Full() ? l10n::T("%1$d/%2$d full") : l10n::T("%1$d/%2$d"), r.playersCur,
              r.playersMax);
    SetText(w.players, w.lastPlayers, players);
    SetText(w.version, w.lastVersion, VersionText(r, Mismatch(r)));
}

// A row's colours, fill and lock, written when the look changed.
void PaintRow(RowW& w, const Row& r, bool picked, bool hovered) {
    const bool stale    = rows::AgeNowSec(r) > kStaleSec;
    const bool mismatch = Mismatch(r);
    const bool full     = r.Full();
    const bool lit = NS::PointerLit(hovered, picked);
    const int look = (picked ? 1 : 0) | (stale ? 2 : 0) | (mismatch ? 4 : 0) | (full ? 8 : 0) | (lit ? 16 : 0) |
                     (r.locked ? 32 : 0);
    if (look == w.look) return;
    w.look = look;
    // The dispatch variant, never the raw write: UMG bakes the property into the Slate widget at attach.
    E::SetTextBlockColorDispatch(w.name, Faded(lit ? NS::Hover() : (mismatch ? NS::Dim() : NS::Text()), stale));
    E::SetTextBlockColorDispatch(w.cheatsText, Faded(NS::Dim(), stale));
    E::SetTextBlockColorDispatch(w.players, Faded(full ? NS::Dim() : kGreen, stale));
    E::SetTextBlockColorDispatch(w.version, Faded(mismatch ? NS::Bad() : NS::Value(), stale));
    U::SetImageTint(w.face, picked ? NS::RowSel() : NS::RowBg());
    E::SetWidgetVisibility(w.lock, r.locked ? 3 : 2);   // Hidden keeps the cell's shape, so the name never shifts
}

// What the list asks about the model's rows. A rank is a row's place in what the model shows.
class Table final : public ui::native_row_list::Owner {
    int Count() override { return rows::ShownRows(); }

    bool BuildEntry(int entry, void* btn) override {
        if (entry == 0) g_rowsW.clear();
        RowW w;
        if (!BuildRow(btn, w)) return false;
        g_rowsW.push_back(w);
        return true;
    }

    void Bind(int entry, int rank) override { WriteRow(g_rowsW[static_cast<size_t>(entry)], rows::ShownAt(rank)); }

    void Paint(int entry, int rank, bool hovered) override {
        if (rank >= rows::ShownRows()) return;   // the model shrank and the list has not been told yet
        const Row& r = rows::ShownAt(rank);
        PaintRow(g_rowsW[static_cast<size_t>(entry)], r, r.lobbyId == rows::SelectedId(), hovered);
    }

    std::string KeyOf(int rank) override { return rows::RowId(rank); }

    void OnClick(int rank, bool doubled) override {
        if (g_onRowClicked) g_onRowClicked(rank, doubled);
    }
};
Table g_owner;

}  // namespace

bool Build(void* column, void* donorBtn, void* barDonor, float listH, RowClickHandler onRowClicked,
           WC::Handler onHeaderClicked, bool ignoreScroll) {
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

    // The list, in an overlay over which the master-less sentence sits. The header strip keeps the bar's width clear, which
    // the list's always-shown bar matches: the columns do not move when the list outgrows a screen.
    ui::native_row_list::Spec spec;
    spec.rowH = kRowH;
    spec.listH = listH;
    spec.owner = &g_owner;
    spec.ignoreScroll = ignoreScroll;
    if (!g_list.Build(column, barDonor, spec)) return false;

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
    g_list.Forget();
    WC::Unbind(g_server.btn);
    WC::Unbind(g_players.btn);
    g_rowsW.clear();
    g_server = HeaderParts{};
    g_players = HeaderParts{};
    g_painted = 0;
    g_onRowClicked = nullptr;
}

ui::native_row_list::List& RowList() { return g_list; }

std::wstring ShownName(int rank) {
    std::wstring out;
    void* const btn = g_list.ButtonOfRank(rank);
    for (const RowW& w : g_rowsW)
        if (btn && w.btn == btn) ui::mod_settings::calls::GetText(w.name, L"TextBlock", L"GetText", out);
    return out;
}

void* ListOverlay() { return g_list.Overlay(); }

void* Panel() { return g_list.Scroll(); }

void OnShown() {
    g_list.OnShown();
    Sync(true);
}

void Sync(bool force) {
    if (!g_list.Built()) return;
    const uint64_t stamp = rows::ViewStamp();
    if (!force && stamp == g_painted) return;
    g_painted = stamp;
    PaintHeader();
    g_list.Refresh();
}

Click Pick(int rank, bool doubled) {
    const std::string id = rows::RowId(rank);
    if (id.empty()) return Click::None;
    const bool changed = rows::Choose(id);
    if (changed) RepaintPick();
    return doubled ? Click::Double : (changed ? Click::Picked : Click::None);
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

void RepaintPick() { g_list.RepaintAll(); }

void ScrollPickIntoView() {
    const std::string pick = rows::SelectedId();
    if (pick.empty()) return;
    for (int i = 0; i < rows::ShownRows(); ++i)
        if (pick == rows::RowId(i)) { g_list.ScrollToRank(i); return; }
}

void* ServerHeader() { return g_server.btn; }
void* ServerLabel() { return g_server.label; }

int ServerArrow() { return g_server.arrow < 0 ? 0 : g_server.arrow; }

void LogRowHitDiagnostics(int rank) {
    void* const btn = g_list.ButtonOfRank(rank);
    auto dump = [](const char* what, void* p) {
        if (!p) { UE_LOGW("server_browser_table:   %s is NULL", what); return; }
        ue_wrap::FVector2D tl{}, sz{};
        const bool haveRect = U::WidgetScreenRect(p, tl, sz);
        UE_LOGW("server_browser_table:   %s rect %s(%.0f,%.0f) %.0fx%.0f", what, haveRect ? "" : "UNREAD ", tl.X, tl.Y, sz.X, sz.Y);
        U::LogVisibilityChain(what, p);
    };
    for (const RowW& w : g_rowsW) {
        if (!btn || w.btn != btn) continue;
        dump("row.btn", w.btn);
        dump("row.face", w.face);
        dump("row.name", w.name);
        return;
    }
    UE_LOGW("server_browser_table: row %d is not shown -- it has no parts to dump", rank);
}

}  // namespace ui::server_browser_table
