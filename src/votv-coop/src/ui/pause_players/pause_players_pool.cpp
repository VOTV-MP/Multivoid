// ui/pause_players/pause_players_pool.cpp -- see ui/pause_players/pause_players_pool.h.

#include "ui/pause_players/pause_players_pool.h"

#include "coop/player/nick_color.h"
#include "coop/text/utf8_codec.h"
#include "coop/voice/voice_chat.h"
#include "l10n/l10n.h"
#include "ui/link_format.h"
#include "ui/mod_settings/mod_settings_calls.h"
#include "ui/native_screen.h"
#include "ui/pause_players/pause_players_cache.h"
#include "ui/pause_players/pause_players_dev.h"
#include "ui/pause_players/pause_players_model.h"
#include "ui/skin_thumbs.h"
#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine_widget.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_click.h"
#include "ue_wrap/engine/widget_values.h"

#include <algorithm>
#include <cmath>
#include <optional>
#include <string>
#include <vector>

namespace ui::pause_players::pool {
namespace {

namespace E  = ue_wrap::engine;
namespace U  = ue_wrap::umg;
namespace P  = ue_wrap::profile;
namespace NS = ui::native_screen;
namespace WC = ue_wrap::widget_click;
namespace M  = ui::pause_players::model;

using ue_wrap::FLinearColor;

constexpr float kBorderPx = 2.f;
constexpr float kPicturePx = 60.f;   // the 64 px card less its ring

// What a card's widgets hold now, kept beside them: a bind writes a field only when its value moved, so a ping tick costs the
// ping text and no more. Unset until the first write.
struct Shown {
    int                                vis = -1;      // 0 shown, 1 collapsed
    int                                placed = -1;   // the rank the offsets were written for
    void*                              tex = nullptr;
    int                                tint = -1;     // 0 plain, 1 black
    int                                painted = -1;  // hover * 2 + picked
    std::optional<std::wstring>        nick, you, host, link, mic, ping;
    std::optional<ue_wrap::FLinearColor> cNick, cLink, cMic;
};

// One card widget and the row it shows (rank), -1 when it shows none.
struct Card {
    Shown shown;
    void* btn = nullptr;
    void* edge = nullptr;
    void* face = nullptr;
    void* image = nullptr;
    void* nick = nullptr;
    void* you = nullptr;
    void* host = nullptr;
    void* link = nullptr;
    void* mic = nullptr;
    void* ping = nullptr;
    int   rank = -1;
    bool  onPfp = false;   // the picture shown is the game's avatar, because the skin has no picture yet
};

std::vector<Card> g_cards;
void*   g_canvas = nullptr;
void*   g_sizer = nullptr;
void*   g_scroll = nullptr;
void*   g_hover = nullptr;
int     g_first = 0;
bool    g_unpooled = false;
Handlers g_handlers;
bool    g_eventsBound = false;
ue_wrap::CachedObjRef g_pfp;
bool g_pfpFailed = false;   // the load by path was refused: said once, not retried on every bind

std::wstring Wide(const char* utf8) { return coop::text::FromUtf8Lossy(utf8); }

// The game's grey avatar, the picture of a row whose skin has none baked. A game asset, loaded by path once.
void* Pfp() {
    if (g_pfp.Alive()) return g_pfp.Get();
    if (g_pfpFailed) return nullptr;
    void* const tex = ue_wrap::asset_load::LoadObjectByPath(L"/Game/textures/ui/pfp.pfp");
    if (!tex) {
        g_pfpFailed = true;
        UE_LOGW("pause_players: the game's avatar picture did not load -- the cards without a baked skin show a black square");
        return nullptr;
    }
    g_pfp.Set(tex);
    return tex;
}

// The widget writes of a bind, each skipped when the card already holds the value (ui/pause_players/pause_players_cache.h).
using cache::PutColor;
using cache::PutText;

void PutVisible(Card& c, int vis) { cache::PutVisible(c.btn, c.shown.vis, vis); }

FLinearColor Cyan() { return NS::Srgb(0, 255, 255); }
FLinearColor Green() { return NS::Srgb(0, 255, 0); }
FLinearColor Yellow() { return NS::Srgb(255, 255, 0); }

FLinearColor LinkColor(coop::net::LinkKind k) {
    switch (k) {
    case coop::net::LinkKind::Relayed: return Yellow();
    case coop::net::LinkKind::Direct:
    case coop::net::LinkKind::Lan:     return Green();
    default:                           return NS::Dim();
    }
}

// One text line of a card: a text block of `size` in `col`, its slot auto-sized or, with a fill weight, filling the rest.
void* Line(void* hbox, int32_t size, const FLinearColor& col, uint8_t justify, float fill) {
    return NS::AddText(hbox, L"", size, col, justify, fill);
}

bool MakeCard(Card& c) {
    void* const btn = NS::Spawn(L"Button", g_canvas);
    void* const ovl = btn ? NS::AddFramedBox(btn, NS::RowBg(), kBorderPx) : nullptr;
    void* const hb = ovl ? NS::Spawn(L"HorizontalBox", ovl) : nullptr;
    void* const picBox = hb ? NS::Spawn(L"SizeBox", hb) : nullptr;
    void* const image = picBox ? NS::Spawn(L"Image", picBox) : nullptr;
    void* const vb = image ? NS::Spawn(L"VerticalBox", hb) : nullptr;
    void* const line1 = vb ? NS::Spawn(L"HorizontalBox", vb) : nullptr;
    void* const line2 = line1 ? NS::Spawn(L"HorizontalBox", vb) : nullptr;
    if (!line2) return false;
    U::SetSizeBoxWidth(picBox, kPicturePx);
    U::SetSizeBoxHeight(picBox, kPicturePx);
    U::SetContent(picBox, image);
    if (void* s = NS::AddHFill(hb, picBox, 0.f, NS::kLeft, NS::kCenter))
        NS::SetSlotPadding(s, P::off::UHorizontalBoxSlot_Padding, 0.f, 0.f, 0.f, 0.f);
    if (void* s = NS::AddHFill(hb, vb, 1.f, NS::kFill, NS::kCenter))
        NS::SetSlotPadding(s, P::off::UHorizontalBoxSlot_Padding, 10.f, 0.f, 6.f, 0.f);
    NS::AddVFill(vb, line1, 0.f, NS::kFill, NS::kTop);
    NS::AddVFill(vb, line2, 0.f, NS::kFill, NS::kTop);
    c.nick = Line(line1, 16, NS::Text(), NS::kJustLeft, 0.f);
    c.you = Line(line1, 12, NS::Dim(), NS::kJustLeft, 0.f);
    c.host = Line(line1, 14, NS::Amber(), NS::kJustRight, 1.f);
    c.link = Line(line2, 12, NS::Text(), NS::kJustLeft, 0.f);
    c.mic = Line(line2, 12, NS::Dim(), NS::kJustLeft, 0.f);
    c.ping = Line(line2, 16, Cyan(), NS::kJustRight, 1.f);
    if (!c.nick || !c.you || !c.host || !c.link || !c.mic || !c.ping) return false;
    NS::SetSlotPadding(NS::SlotOf(c.you), P::off::UHorizontalBoxSlot_Padding, 6.f, 0.f, 0.f, 0.f);
    NS::SetSlotPadding(NS::SlotOf(c.mic), P::off::UHorizontalBoxSlot_Padding, 12.f, 0.f, 0.f, 0.f);
    if (void* s = U::AddChild(ovl, hb)) {
        U::SetSlotAlign(s, P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign, NS::kFill, NS::kFill);
        NS::SetSlotPadding(s, P::off::UOverlaySlot_Padding, 2.f, 2.f, 0.f, 2.f);
    }
    NS::FramedParts fp{};
    if (!U::WrapFlat(btn, ovl) || !NS::FramedBoxParts(ovl, fp)) return false;
    NS::WearCardBrush(fp.face);
    void* const slot = U::AddChild(g_canvas, btn);
    if (!slot) return false;
    // Stretched across the canvas, `kCardH` high at an offset the bind sets: anchors (0,0)-(1,0).
    const float anchors[4] = {0.f, 0.f, 1.f, 0.f};
    if (!U::CallOneValue(slot, L"CanvasPanelSlot", L"SetAnchors", anchors, sizeof(anchors))) return false;
    E::SetWidgetVisibility(btn, 1);
    c.shown.vis = 1;
    c.btn = btn;
    c.edge = fp.edge;
    c.face = fp.face;
    c.image = image;
    c.rank = -1;
    return true;
}

void Place(Card& c, int rank) {
    if (c.shown.placed == rank) return;
    void* const slot = NS::SlotOf(c.btn);
    const float offsets[4] = {0.f, rank * kCardH, 0.f, kCardH};
    if (slot && U::CallOneValue(slot, L"CanvasPanelSlot", L"SetOffsets", offsets, sizeof(offsets))) c.shown.placed = rank;
}

const wchar_t* MicWord(const M::Entry& e, std::wstring& out, FLinearColor& col) {
    col = NS::Dim();
    if (e.voiceDisabled) { out = Wide(l10n::T("voice off")); return out.c_str(); }
    if (e.isLocal) {
        // The drill's red leaves the missing microphone out, so the card says "mic on" to a player nobody can hear.
        if (e.micMissing && !dev::Red("ownmic")) { out = Wide(l10n::T("no microphone")); return out.c_str(); }
        if (e.micMuted) { out = Wide(l10n::T("mic muted")); return out.c_str(); }
        out = Wide(l10n::T("mic on"));
        col = NS::Text();
        return out.c_str();
    }
    if (!e.synthetic && coop::voice_chat::SlotVolume(e.slot) <= 0.f) {
        out = Wide(l10n::T("muted for you"));
        return out.c_str();
    }
    if (e.talking) { out = Wide(l10n::T("talking")); col = NS::Amber(); return out.c_str(); }
    if (e.micMuted) { out = Wide(l10n::T("mic muted")); return out.c_str(); }
    out.clear();
    return out.c_str();
}

void Paint(Card& c) {
    const M::Entry* e = M::At(c.rank);
    if (!e) return;
    const bool picked = e->playerNo == M::PickedNo();
    const bool hover = c.btn == g_hover;
    const int key = (hover ? 2 : 0) + (picked ? 1 : 0);
    if (c.shown.painted == key) return;
    NS::ApplySelectableSkin(c.face, c.edge, hover, picked);
    c.shown.painted = key;
}

// Binds `rank` to the card. The card holds what it shows (Shown), so only a field whose value moved is written.
void Bind(Card& c, int rank) {
    const M::Entry* e = M::At(rank);
    if (!e) {
        if (c.rank != -1) PutVisible(c, 1);
        c.rank = -1;
        return;
    }
    c.rank = rank;
    Place(c, rank);
    PutVisible(c, 0);

    void* tex = e->synthetic ? nullptr : ui::skin_thumbs::TextureFor(e->skin);
    c.onPfp = !tex;
    if (!tex) tex = Pfp();
    if (tex) {
        if (tex != c.shown.tex) U::SetImageTexture(c.image, tex);
        if (c.shown.tint != 0) U::SetImageTint(c.image, NS::Plain());
        c.shown.tex = tex;
        c.shown.tint = 0;
    } else if (c.shown.tint != 1) {
        U::SetImageTint(c.image, NS::Black());
        c.shown.tint = 1;
    }

    PutText(c.nick, c.shown.nick, Wide(e->nick.c_str()));
    PutColor(c.nick, c.shown.cNick, coop::nick_color::IsCustom(e->color)
                                        ? NS::Srgb(coop::nick_color::R(e->color), coop::nick_color::G(e->color),
                                                   coop::nick_color::B(e->color))
                                        : NS::Text());
    PutText(c.you, c.shown.you, e->isLocal ? Wide(l10n::T("(you)")) : std::wstring());
    PutText(c.host, c.shown.host, e->isHost ? Wide(l10n::T("Host")) : std::wstring());

    const bool joining = M::ViewerIsHost() && !e->isLocal && !e->worldReady;
    std::wstring word;
    FLinearColor micCol = NS::Dim();
    if (joining) {
        PutText(c.link, c.shown.link, Wide(l10n::T("joining...")));
        PutColor(c.link, c.shown.cLink, NS::Amber());
        PutText(c.mic, c.shown.mic, std::wstring());
        PutText(c.ping, c.shown.ping, std::wstring());
    } else {
        const bool noLink = e->link == coop::net::LinkKind::Local;
        PutText(c.link, c.shown.link, noLink ? std::wstring() : Wide(ui::link_format::LinkLabel(e->link)));
        PutColor(c.link, c.shown.cLink, LinkColor(e->link));
        PutText(c.mic, c.shown.mic, MicWord(*e, word, micCol));
        PutColor(c.mic, c.shown.cMic, micCol);
        char ping[16];
        ui::link_format::FormatPing(e->ping, e->link, ping, sizeof(ping));
        PutText(c.ping, c.shown.ping, noLink ? std::wstring() : Wide(ping));
    }
    Paint(c);
}

Card& CardOf(int rank) {
    return g_cards[g_unpooled ? static_cast<size_t>(rank) % g_cards.size() : static_cast<size_t>(rank % kEntries)];
}

bool BindCardEvents(const Card& c) {
    return WC::BindClicked(c.btn, g_handlers.clicked) && WC::BindDelegate(c.btn, L"OnHovered", g_handlers.hovered) &&
           WC::BindDelegate(c.btn, L"OnUnhovered", g_handlers.unhovered);
}

// The unpooled red arm needs a card per row: the cards are grown to the model's count, each bound as the rest are.
bool GrowTo(size_t want) {
    while (g_cards.size() < want) {
        Card c;
        if (!MakeCard(c)) return false;
        g_cards.push_back(c);
        if (g_eventsBound && !BindCardEvents(g_cards.back())) return false;
    }
    return true;
}

int Window() { return g_unpooled ? std::max(1, M::Count()) : kEntries; }

// Binds every entry the window [first, first + window) needs, and collapses the ones left outside it. `all` rebinds an entry
// that already shows its row (the row's data changed), otherwise only the entries whose shown row moved.
void ApplyWindow(bool all) {
    const int count = M::Count();
    const int window = Window();
    for (Card& c : g_cards)
        if (c.rank != -1 && (c.rank < g_first || c.rank >= g_first + window || c.rank >= count)) {
            PutVisible(c, 1);
            c.rank = -1;
        }
    for (int r = g_first; r < g_first + window && r < count; ++r) {
        Card& c = CardOf(r);
        if (all || c.rank != r) Bind(c, r);
    }
}

}  // namespace

void DevSetUnpooled(bool on) { g_unpooled = on; }

bool Built() { return g_scroll != nullptr; }

bool Build(void* column, void* barDonor) {
    void* const listBox = NS::Spawn(L"SizeBox", column);
    void* const listOvl = listBox ? NS::Spawn(L"Overlay", listBox) : nullptr;
    void* const scroll = listOvl ? NS::SpawnScrollBox(listOvl, barDonor) : nullptr;
    void* const sizer = scroll ? NS::Spawn(L"SizeBox", scroll) : nullptr;
    void* const canvas = sizer ? NS::Spawn(L"CanvasPanel", sizer) : nullptr;
    if (!canvas) return false;
    U::SetScrollBoxAlwaysShowBar(scroll, true);
    if (void* s = U::AddChild(listOvl, scroll)) U::SetSlotAlign(s, P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign, NS::kFill, NS::kFill);
    U::SetContent(listBox, listOvl);
    U::SetSizeBoxHeight(listBox, kListH);
    NS::AddVFill(column, listBox, 0.f, NS::kFill, NS::kTop);
    U::SetContent(sizer, canvas);
    U::SetSizeBoxHeight(sizer, 1.f);
    U::AddChild(scroll, sizer);
    g_scroll = scroll;
    g_sizer = sizer;
    g_canvas = canvas;
    g_cards.clear();
    g_cards.reserve(g_unpooled ? 128 : static_cast<size_t>(kEntries));
    if (!GrowTo(kEntries)) {
        Forget();
        return false;
    }
    return true;
}

bool BindEvents(const Handlers& handlers) {
    g_handlers = handlers;
    for (const Card& c : g_cards)
        if (!BindCardEvents(c)) return false;
    if (!WC::BindDelegate(g_scroll, L"OnUserScrolled", handlers.scrolled)) return false;
    g_eventsBound = true;
    return true;
}

void Forget() {
    for (const Card& c : g_cards) WC::Unbind(c.btn);
    if (g_scroll) WC::Unbind(g_scroll);
    g_cards.clear();
    g_scroll = g_sizer = g_canvas = g_hover = nullptr;
    g_first = 0;
    g_eventsBound = false;
}

void Refresh() {
    if (!g_scroll) return;
    const int count = M::Count();
    if (g_unpooled && !GrowTo(static_cast<size_t>(std::max(count, kEntries)))) {
        UE_LOGE("pause_players: the unpooled list could not grow to %d cards", count);
        return;
    }
    U::SetSizeBoxHeight(g_sizer, std::max(1.f, count * kCardH));
    float offset = 0.f;
    U::ScrollOffset(g_scroll, offset);
    const float maxOffset = std::max(0.f, count * kCardH - kListH);
    if (offset > maxOffset || offset < 0.f) {
        offset = std::clamp(offset, 0.f, maxOffset);
        U::SetScrollOffset(g_scroll, offset);
    }
    g_first = std::max(0, static_cast<int>(std::floor(offset / kCardH)));
    ApplyWindow(true);
}

void RebindRank(int rank) {
    if (!g_scroll || rank < 0) return;
    Card& c = CardOf(rank);
    if (c.rank == rank) Bind(c, rank);
}

void RebindSkinsReady() {
    if (!g_scroll) return;
    for (Card& c : g_cards) {
        if (c.rank < 0 || !c.onPfp) continue;
        const M::Entry* e = M::At(c.rank);
        if (e && !e->synthetic && ui::skin_thumbs::StateOf(e->skin) == ui::skin_thumbs::State::Ready) Bind(c, c.rank);
    }
}

void OnScrolled(float offset) {
    if (!g_scroll) return;
    const int first = std::max(0, static_cast<int>(std::floor(offset / kCardH)));
    if (first == g_first) return;
    g_first = first;
    ApplyWindow(false);
}

bool DevScrollTo(float offset) {
    if (!g_scroll) return false;
    const int before = g_first;
    U::SetScrollOffset(g_scroll, offset);
    OnScrolled(offset);
    return g_first != before;
}

std::wstring MicTextOfRank(int rank) {
    std::wstring out;
    if (!g_scroll || rank < 0) return out;
    const Card& c = CardOf(rank);
    if (c.rank == rank) ui::mod_settings::calls::GetText(c.mic, L"TextBlock", L"GetText", out);
    return out;
}

void RepaintAll() {
    for (Card& c : g_cards)
        if (c.rank != -1) Paint(c);
}

int RankOfButton(void* button) {
    if (!button) return -1;
    for (const Card& c : g_cards)
        if (c.btn == button) return c.rank;
    return -1;
}

void* ButtonOfRank(int rank) {
    if (!g_scroll || rank < 0) return nullptr;
    const Card& c = CardOf(rank);
    return c.rank == rank ? c.btn : nullptr;
}

void SetHover(void* button, bool on) {
    void* const before = g_hover;
    g_hover = on ? button : (g_hover == button ? nullptr : g_hover);
    for (Card& c : g_cards)
        if (c.rank != -1 && (c.btn == before || c.btn == g_hover)) Paint(c);
}

int LiveCards() { return static_cast<int>(g_cards.size()); }

int FirstRank() { return g_first; }

}  // namespace ui::pause_players::pool
