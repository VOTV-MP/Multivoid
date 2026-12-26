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
#include "ui/pause_players/pause_players_sizes.h"
#include "ui/skin_thumbs.h"
#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/umg_build.h"

#include <optional>
#include <string>
#include <vector>

namespace ui::pause_players::pool {
namespace {

namespace U  = ue_wrap::umg;
namespace P  = ue_wrap::profile;
namespace NS = ui::native_screen;
namespace M  = ui::pause_players::model;

using ue_wrap::FLinearColor;

constexpr float kPicturePx = sizes::kCardH - 2.f * sizes::kRingPx;

// What a card's widgets hold now, kept beside them: a bind writes a field only when its value moved, so a ping tick costs the
// ping text and no more. Unset until the first write.
struct Shown {
    void*                              tex = nullptr;
    int                                tint = -1;     // 0 plain, 1 black
    int                                painted = -1;  // hover * 2 + picked
    std::optional<std::wstring>        nick, you, host, link, mic, ping;
    std::optional<ue_wrap::FLinearColor> cNick, cLink, cMic;
};

// One card widget and the row it was last bound to.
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

std::vector<Card> g_cards;   // by the list's entry
ui::native_row_list::List g_list;
ClickHandler g_onClick = nullptr;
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

bool MakeCard(Card& c, void* btn) {
    void* const ovl = NS::AddFramedBox(btn, NS::RowBg(), sizes::kRingPx);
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
    c.btn = btn;
    c.edge = fp.edge;
    c.face = fp.face;
    c.image = image;
    return true;
}

const wchar_t* MicWord(const M::Entry& e, std::wstring& out, FLinearColor& col) {
    col = NS::Dim();
    // First: the server's mute covers the chat too, so a player with voice off is still muted.
    if (e.muted) { out = Wide(l10n::T("muted on this server")); return out.c_str(); }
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

// The row `rank` in the card. The card holds what it shows (Shown), so only a field whose value moved is written.
void Fill(Card& c, int rank) {
    const M::Entry* e = M::At(rank);
    if (!e) return;
    c.rank = rank;

    void* tex = e->synthetic ? nullptr : ui::skin_thumbs::TextureFor(e->shown, ui::skin_thumbs::Framing::Head);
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
    PutText(c.host, c.shown.host, e->isHost       ? Wide(l10n::T("Host"))
                                  : e->moderator ? Wide(l10n::T("Moderator"))
                                                 : std::wstring());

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
}

// What the list asks about the model's rows.
class Cards final : public ui::native_row_list::Owner {
    int Count() override { return M::Count(); }

    bool BuildEntry(int entry, void* btn) override {
        if (entry == 0) g_cards.clear();
        Card c;
        if (!MakeCard(c, btn)) return false;
        g_cards.push_back(c);
        return true;
    }

    void Bind(int entry, int rank) override { Fill(g_cards[static_cast<size_t>(entry)], rank); }

    void Paint(int entry, int rank, bool hovered) override {
        const M::Entry* e = M::At(rank);
        if (!e) return;
        Card& c = g_cards[static_cast<size_t>(entry)];
        const bool picked = e->playerNo == M::PickedNo();
        const int key = (hovered ? 2 : 0) + (picked ? 1 : 0);
        if (c.shown.painted == key) return;
        NS::ApplySelectableSkin(c.face, c.edge, hovered, picked);
        c.shown.painted = key;
    }

    std::string KeyOf(int rank) override {
        const M::Entry* e = M::At(rank);
        return e ? std::to_string(e->playerNo) : std::string();
    }

    void OnClick(int rank, bool /*doubled*/) override {
        if (g_onClick) g_onClick(rank);
    }
};
Cards g_owner;

}  // namespace

bool Build(void* column, void* barDonor, ClickHandler onClick, int cards) {
    g_onClick = onClick;
    ui::native_row_list::Spec spec;
    spec.rowH = sizes::kCardH;
    spec.listH = cards * sizes::kCardH;
    spec.owner = &g_owner;
    spec.unpooled = dev::Red("perf");   // the drill's red: a card per row
    return g_list.Build(column, barDonor, spec);
}

void Forget() {
    g_list.Forget();
    g_cards.clear();
    g_onClick = nullptr;
}

ui::native_row_list::List& RowList() { return g_list; }

void RebindSkinsReady() {
    for (Card& c : g_cards) {
        if (!c.onPfp || g_list.ButtonOfRank(c.rank) != c.btn) continue;
        const M::Entry* e = M::At(c.rank);
        if (e && !e->synthetic &&
            ui::skin_thumbs::StateOf(e->shown, ui::skin_thumbs::Framing::Head) == ui::skin_thumbs::State::Ready)
            g_list.RebindRank(c.rank);
    }
}

std::wstring MicTextOfRank(int rank) {
    std::wstring out;
    void* const btn = g_list.ButtonOfRank(rank);
    if (!btn) return out;
    for (const Card& c : g_cards)
        if (c.btn == btn) ui::mod_settings::calls::GetText(c.mic, L"TextBlock", L"GetText", out);
    return out;
}

std::wstring CardMarkNow(int rank) {
    std::wstring out;
    void* const btn = g_list.ButtonOfRank(rank);
    for (const Card& c : g_cards)
        if (btn && c.btn == btn) ui::mod_settings::calls::GetText(c.host, L"TextBlock", L"GetText", out);
    return out;
}

void* CardPictureNow(int rank) {
    void* const btn = g_list.ButtonOfRank(rank);
    for (const Card& c : g_cards)
        if (btn && c.btn == btn) return U::ImageBrushTexture(c.image);
    return nullptr;
}

}  // namespace ui::pause_players::pool
