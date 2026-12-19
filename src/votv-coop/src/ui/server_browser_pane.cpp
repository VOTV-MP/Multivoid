// ui/server_browser_pane.cpp -- see ui/server_browser_pane.h.

#include "ui/server_browser_pane.h"

#include "l10n/l10n.h"

#include "coop/dev/connwords_drill.h"    // the red arm that takes the connection word from the counts
#include "coop/game_build/game_build.h"
#include "coop/net/lobby_client.h"
#include "coop/session/session_manager.h"
#include "coop/text/utf8_codec.h"
#include "ui/native_screen.h"
#include "ui/server_browser_rows.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_click.h"

#include <windows.h>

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

using ue_wrap::FLinearColor;
using NS::kFill;
using NS::kJustLeft;

// Slate units (1080p). About is the name block (3 lines of 16), the facts line and the version line, inside an 8 px inset;
// the sections' headers are 28 high; More info's rows are 22 at least, a label cell and a value that wraps.
constexpr float kInsetPx   = 8.f;
constexpr float kNameH     = 66.f;
constexpr float kLineH     = 22.f;
constexpr float kAboutH    = kInsetPx + kNameH + kLineH + kLineH + kInsetPx;
constexpr float kHeaderH   = 28.f;
constexpr float kLabelW    = 118.f;
constexpr int32_t kNamePx  = 16, kLinePx = 15, kRowPx = 14, kHeaderPx = 14;
// A name longer than this is cut by About's three lines, so More info gives it whole (about 24 characters a line at 16).
constexpr size_t kNameCutBytes = 60;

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

Section g_open = Section::Players;
int     g_openApplied = -1;
Header  g_playersH, g_moreH;
void*   g_playersBody = nullptr;
void*   g_moreBody    = nullptr;
Txt     g_name, g_facts, g_version, g_playersNote;
Fact    g_fName, g_fConnection, g_fIn, g_fGame, g_fMultivoid, g_fWorld, g_fKey, g_fListed;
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

    // About: the name (three lines, then cut), the password, the version.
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
    void* version = WrapText(about, kLinePx, NS::Value());
    if (!facts || !version) return false;
    NS::SetSlotPadding(NS::SlotOf(facts), P::off::UVerticalBoxSlot_Padding, kInsetPx, 0.f, kInsetPx, 0.f);
    NS::SetSlotPadding(NS::SlotOf(version), P::off::UVerticalBoxSlot_Padding, kInsetPx, 0.f, kInsetPx, 0.f);
    g_name.w = name;
    g_facts.w = facts;
    g_version.w = version;

    // The two folds. The open section's body takes the rest of the pane under About and the two headers.
    const float openH = heightPx - kAboutH - 2.f * kHeaderH;
    if (!BuildHeader(col, l10n::Tc("server_browser", "Players"), g_playersH)) return false;
    void* playersScroll = BuildBody(col, barDonor, openH, &g_playersBody);
    if (!playersScroll) return false;
    g_playersNote.w = WrapText(playersScroll, kRowPx, NS::Dim());
    if (!g_playersNote.w) return false;
    if (!BuildHeader(col, l10n::Tc("server_browser", "More info"), g_moreH)) return false;
    void* moreScroll = BuildBody(col, barDonor, openH, &g_moreBody);
    if (!moreScroll) return false;
    if (!BuildFact(moreScroll, l10n::T("Name"), g_fName) || !BuildFact(moreScroll, l10n::T("Connection"), g_fConnection) ||
        !BuildFact(moreScroll, l10n::T("Already in"), g_fIn) || !BuildFact(moreScroll, l10n::T("Game"), g_fGame) ||
        !BuildFact(moreScroll, l10n::T("Multivoid"), g_fMultivoid) || !BuildFact(moreScroll, l10n::T("World"), g_fWorld) ||
        !BuildFact(moreScroll, l10n::T("Host key"), g_fKey) || !BuildFact(moreScroll, l10n::T("Listed"), g_fListed))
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
    if (g_headersBound) {
        WC::Unbind(g_playersH.btn);
        WC::Unbind(g_moreH.btn);
    }
    g_headersBound = false;
    g_playersH = g_moreH = Header{};
    g_playersBody = g_moreBody = nullptr;
    g_name = g_facts = g_version = g_playersNote = Txt{};
    g_fName = g_fConnection = g_fIn = g_fGame = g_fMultivoid = g_fWorld = g_fKey = g_fListed = Fact{};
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

void Sync() {
    if (!g_name.w) return;
    coop::net::lobby::LobbyRow r;
    const bool picked = rows::Selected(r);
    if (!picked) {
        g_name.Set(l10n::Tc("server_browser", "Pick a server to see its details."));
        g_facts.Set(std::string());
        g_version.Set(std::string());
        g_playersH.label.Set(l10n::Tc("server_browser", "Players"));
        g_playersNote.Set(std::string());
        for (Fact* f : {&g_fName, &g_fConnection, &g_fIn, &g_fGame, &g_fMultivoid, &g_fWorld, &g_fKey, &g_fListed}) f->Show(false);
        g_picked = 0;
        ApplyOpen();
        return;
    }
    g_picked = 1;
    g_name.Set(r.name);
    g_facts.Set(r.locked ? l10n::T("Needs a password") : l10n::T("No password"));
    bool bad = false;
    g_version.Set(VersionLine(r, bad));
    E::SetTextBlockColorDispatch(g_version.w, bad ? NS::Bad() : NS::Value());

    char head[96];
    l10n::Fmt(head, sizeof(head), l10n::T("Players (%1$d/%2$d)"), r.playersCur, r.playersMax);
    g_playersH.label.Set(head);
    g_playersNote.Set(l10n::T("Names show when the host updates Multivoid"));

    // The full name, when About cut it.
    g_fName.Show(r.name.size() > kNameCutBytes);
    g_fName.Set(r.name);
    // The connection drill's red arm takes the word from the counts, the contradiction this line once had (an open-port game
    // with nobody in read Automatic).
    const bool openPort = coop::dev::connwords_drill::RedPane() ? r.links.direct > 0 : r.direct;
    g_fConnection.Show(true);
    g_fConnection.Set(openPort ? l10n::T("Open port") : l10n::T("Automatic"));
    const std::string in = PlayersInList(r);
    g_fIn.Show(!in.empty());
    g_fIn.Set(in);
    g_fGame.Show(true);
    g_fGame.Set(r.gameBuild.empty() ? r.game : coop::game_build::VersionText(r.gameBuild));
    g_fMultivoid.Show(true);
    g_fMultivoid.Set(r.proto > 0 ? "b" + std::to_string(r.proto) : r.version);
    g_fWorld.Show(true);
    g_fWorld.Set(r.world.empty() ? l10n::T("(unnamed)") : r.world);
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
void*   MoreInfoHeader() { return g_moreH.btn; }
void*   PlayersBody() { return g_playersBody; }
void*   MoreInfoBody() { return g_moreBody; }
void*   ConnectionLine() { return g_fConnection.ValueWidget(); }
void*   AlreadyInLine() { return g_fIn.ValueWidget(); }

}  // namespace ui::server_browser_pane
