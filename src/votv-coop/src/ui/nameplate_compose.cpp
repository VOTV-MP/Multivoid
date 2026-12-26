// ui/nameplate_compose.cpp -- see ui/nameplate_compose.h.

#include "ui/nameplate_compose.h"

#include "coop/text/utf8_codec.h"
#include "ui/game_icons.h"
#include "ui/link_format.h"
#include "ui/nameplate_heart.h"
#include "ui/native_screen.h"
#include "ui/voice_icons.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine_widget.h"
#include "ue_wrap/engine/slate_brush.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_values.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cwchar>

namespace ui::nameplate_compose {
namespace {

namespace E  = ue_wrap::engine;
namespace U  = ue_wrap::umg;
namespace P  = ue_wrap::profile;
namespace NS = ui::native_screen;
namespace GI = ui::game_icons;
namespace VI = ui::voice_icons;
namespace PS = coop::plate_style;
using ue_wrap::FLinearColor;

// ESlateVisibility: Collapsed takes no room and draws nothing; HitTestInvisible draws and never takes a click.
constexpr uint8_t kCollapsed = 1, kShown = 3;

// Sizes in Slate units at scale 1; every one is multiplied by the plate's scale (the viewport's DPI scale supplies the
// resolution). The text is the game's 16 in both faces: FSEX300 is drawn at its native size.
constexpr float kFontPx = 16.f;
constexpr float kIconPx = 12.f;      // the hunger and sleep icons
constexpr float kVoicePx = 22.f;     // the voice icon, a little over the text's height, so its waves are seen
constexpr float kAwayPx = 16.f;      // the away mark, as high as the text
constexpr float kBarW = 80.f, kBarH = 8.f, kBarFramePx = 1.f;
constexpr float kBoxPadX = 6.f, kBoxPadY = 2.f;
constexpr float kShadowPx = 1.5f;    // the HUD's text shadow
constexpr float kGapPx = 4.f;        // between the parts of a row
constexpr int   kSticks = 10;

constexpr uint32_t kFlashRgb = 0xFF3030, kOccludedRgb = 0x9E9EA4;

FLinearColor FromRgb(uint32_t rgb, float a = 1.f) {
    return NS::Srgb(static_cast<int>((rgb >> 16) & 0xFF), static_cast<int>((rgb >> 8) & 0xFF), static_cast<int>(rgb & 0xFF), a);
}

// A third of a colour's light: the unlit sticks and the bar's back.
FLinearColor Third(uint32_t rgb) {
    const FLinearColor c = FromRgb(rgb);
    return FLinearColor{c.R / 3.f, c.G / 3.f, c.B / 3.f, 1.f};
}

// ---- the build ----------------------------------------------------------------------------------------------------------
int Px(float units, float scale) { return std::max(1, static_cast<int>(std::lround(units * scale))); }

// A text block of `face` at the plate's size, white, in `row`; the name's kind has the black outline the plate always had, the
// stats' the HUD's shadow.
void* AddText(void* tree, void* row, U::FontFace face, float scale, bool outlined, uint8_t justify) {
    void* const tb = NS::Spawn(P::name::TextBlockClass, tree);
    if (!tb) return nullptr;
    U::StyleTextBlock(tb, Px(kFontPx, scale), NS::Text(), justify, face);
    if (outlined) U::SetTextOutline(tb, 1, FLinearColor{0.f, 0.f, 0.f, 1.f});
    E::SetWidgetText(tb, L"");
    return U::AddChild(row, tb) ? tb : nullptr;
}

// A square image of `px` in a size box added to `row`, centred on the row's height: a filled slot would stretch it to the text's.
// The image is returned and the box handed out in `outBox`.
void* AddIcon(void* tree, void* row, float px, const FLinearColor& tint, void** outBox) {
    void* const box = NS::Spawn(L"SizeBox", tree);
    void* const image = box ? NS::Spawn(L"Image", tree) : nullptr;
    if (!image) return nullptr;
    U::SetSizeBoxWidth(box, px);
    U::SetSizeBoxHeight(box, px);
    U::SetImageTintRaw(image, tint);
    void* const slot = U::SetContent(box, image) ? U::AddChild(row, box) : nullptr;
    if (!slot) return nullptr;
    NS::SetHSlot(slot, 0.f, NS::kFill, NS::kCenter);
    if (outBox) *outBox = box;
    return image;
}

// The away mark in `row`: the computer's cell of the game's emoji sheet, in its own colours. A sheet that does not load or
// a brush the engine refuses leaves the image clear, never a white square.
bool AddAwayMark(Composed& c, void* tree, void* row, float scale) {
    c.away = AddIcon(tree, row, kAwayPx * scale, FLinearColor{1.f, 1.f, 1.f, 1.f}, &c.awayBox);
    if (!c.away) return false;
    NS::SetSlotPadding(NS::SlotOf(c.awayBox), P::off::UHorizontalBoxSlot_Padding, 0.f, 0.f, 3.f * scale, 0.f);
    void* const sheet = GI::Texture(GI::Icon::EmojiSheet);
    if (!sheet || !ue_wrap::slate_brush::SetImageCell(c.away, sheet, kAwayU0, kAwayV0, kAwayU1, kAwayV1, kAwayPx * scale)) {
        static bool s_said = false;
        if (!s_said) {
            s_said = true;
            UE_LOGW("nameplate: the away mark's picture could not be drawn -- it stays blank");
        }
        U::SetImageTintRaw(c.away, FLinearColor{1.f, 1.f, 1.f, 0.f});
    }
    return true;
}

// One item of the stats row: an icon (when `icon`; a null `texture` leaves it blank) and a number, in a row added to `stats`, with the HUD's shadow
// and the terminal face. The icon and the number are drawn in `tint`; `gapLeft` and `gapRight` are the spaces to the neighbours
// (the item's own, so a collapsed item takes its gap with it). The row, the image and the number are handed out.
struct StatItem {
    void* row = nullptr;
    void* image = nullptr;
    void* text = nullptr;
};

bool AddStatItem(void* tree, void* stats, bool icon, void* texture, const FLinearColor& tint, float scale, bool gapLeft, bool gapRight,
                 StatItem& out) {
    out = StatItem{};
    void* const row = NS::Spawn(L"HorizontalBox", tree);
    if (!row) return false;
    void* image = nullptr;
    if (icon) {
        image = AddIcon(tree, row, kIconPx * scale, tint, nullptr);
        if (!image) return false;
        if (texture) U::SetImageTexture(image, texture);
    }
    void* const text = AddText(tree, row, U::FontFace::Terminal, scale, false, NS::kJustLeft);
    if (!text) return false;
    U::SetTextShadow(text, kShadowPx * scale, kShadowPx * scale, FLinearColor{0.f, 0.f, 0.f, 1.f});
    E::SetTextBlockColorDispatch(text, tint);
    if (image)
        if (void* const slot = NS::SlotOf(text)) NS::SetSlotPadding(slot, P::off::UHorizontalBoxSlot_Padding, 2.f * scale, 0.f, 0.f, 0.f);
    void* const slot = U::AddChild(stats, row);
    if (!slot) return false;
    if (gapLeft || gapRight)
        NS::SetSlotPadding(slot, P::off::UHorizontalBoxSlot_Padding, gapLeft ? kGapPx * scale * 2.f : 0.f, 0.f,
                           gapRight ? kGapPx * scale * 2.f : 0.f, 0.f);
    out = StatItem{row, image, text};
    return true;
}

// One stat: its icon and number, in a row of `stats`. The number's colour is the stat's tint.
void* AddStat(void* tree, void* stats, GI::Icon icon, PS::Stat stat, float scale, bool gapLeft) {
    StatItem item;
    const bool ok = AddStatItem(tree, stats, true, GI::Texture(icon), FromRgb(PS::StatRgb(stat)), scale, gapLeft, false, item);
    return ok ? item.text : nullptr;
}

// The health element: its container, and in it a number, the sticks (two blocks, lit and unlit) or the framed bar. In a column
// of the plate, or (`inRow`) as the first item of the stats row: a heart and the number, with `gapAfter` between it and the next.
bool BuildHealth(Composed& c, void* tree, void* vbox, const PS::PlateSpec& spec, float scale, U::FontFace face, bool inRow,
                 bool gapAfter) {
    if (spec.health == PS::Health::Off) return true;
    if (inRow) {
        void* const heart = ui::nameplate_heart::Texture();   // without it the item is the bare number
        StatItem item;
        if (!AddStatItem(tree, vbox, heart != nullptr, heart, FromRgb(0xFFFFFF), scale, false, gapAfter, item)) return false;
        c.healthBox = item.row;
        c.healthText = item.text;
        c.healthHeart = item.image;
        return true;
    }
    if (spec.health == PS::Health::Bar) {
        void* const border = NS::Spawn(L"Border", tree);
        void* const overlay = border ? NS::Spawn(L"Overlay", tree) : nullptr;
        void* const backBox = overlay ? NS::Spawn(L"SizeBox", tree) : nullptr;
        void* const backImage = backBox ? NS::Spawn(L"Image", tree) : nullptr;
        void* const fillBox = backImage ? NS::Spawn(L"SizeBox", tree) : nullptr;
        void* const fillImage = fillBox ? NS::Spawn(L"Image", tree) : nullptr;
        if (!fillImage) return false;
        const FLinearColor black{0.f, 0.f, 0.f, 1.f};
        if (!U::CallOneValue(border, L"Border", L"SetBrushColor", &black, sizeof(black))) return false;
        U::SetSizeBoxWidth(backBox, kBarW * scale);
        U::SetSizeBoxHeight(backBox, kBarH * scale);
        U::SetSizeBoxWidth(fillBox, kBarW * scale);
        U::SetSizeBoxHeight(fillBox, kBarH * scale);
        U::SetImageTintRaw(backImage, Third(0xFFFFFF));
        U::SetImageTintRaw(fillImage, NS::Text());
        void* fillSlot = nullptr;
        if (!U::SetContent(backBox, backImage) || !U::SetContent(fillBox, fillImage) || !U::SetContent(border, overlay) ||
            !U::AddChild(overlay, backBox) || !(fillSlot = U::AddChild(overlay, fillBox)))
            return false;
        U::SetSlotAlign(fillSlot, P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign, NS::kLeft, NS::kFill);
        U::SetSlotPaddingLive(NS::SlotOf(overlay), kBarFramePx * scale, kBarFramePx * scale, kBarFramePx * scale, kBarFramePx * scale);
        if (!NS::AddVFill(vbox, border, 0.f, NS::kCenter, NS::kFill)) return false;
        c.healthBox = border;
        c.barFill = fillBox;
        c.barFillImage = fillImage;
        c.barBack = backImage;
        return true;
    }
    void* const box = NS::Spawn(L"HorizontalBox", tree);
    if (!box || !NS::AddVFill(vbox, box, 0.f, NS::kCenter, NS::kFill)) return false;
    c.healthBox = box;
    c.healthText = AddText(tree, box, face, scale, true, NS::kJustCenter);
    if (spec.health != PS::Health::Sticks) return c.healthText != nullptr;
    // The sticks are three blocks in a row: the opening bracket with the lit sticks, the unlit sticks in a third of the colour,
    // and the closing bracket, which never dims.
    c.healthDim = AddText(tree, box, face, scale, true, NS::kJustCenter);
    c.healthClose = AddText(tree, box, face, scale, true, NS::kJustCenter);
    if (!c.healthText || !c.healthDim || !c.healthClose) return false;
    E::SetWidgetText(c.healthClose, L"]");
    return true;
}

}  // namespace

bool Build(Composed& c, void* tree, void* parent, const PS::PlateSpec& spec, float scale) {
    c = Composed{};
    c.spec = spec;
    c.scale = scale;
    const U::FontFace face = spec.nameFace == PS::Face::Terminal ? U::FontFace::Terminal : U::FontFace::Ui;

    void* const outer = NS::Spawn(P::name::VerticalBoxClass, tree);
    void* const border = spec.backdrop ? NS::Spawn(L"Border", tree) : nullptr;
    void* const vbox = NS::Spawn(P::name::VerticalBoxClass, tree);
    if (!outer || !vbox || (spec.backdrop && !border)) return false;
    if (border) {
        const FLinearColor box{0.f, 0.f, 0.f, 0.25f};   // the game's own floating label's box
        if (!U::CallOneValue(border, L"Border", L"SetBrushColor", &box, sizeof(box)) || !U::SetContent(border, vbox)) return false;
        U::SetSlotPaddingLive(NS::SlotOf(vbox), kBoxPadX * scale, kBoxPadY * scale, kBoxPadX * scale, kBoxPadY * scale);
        c.backdrop = border;
    }
    c.body = border ? border : vbox;
    c.root = outer;

    // The chat bubble is the outer box's first child, so it grows upward from the plate's bottom-centre pivot and the box never
    // surrounds it; the body, under it, holds every other line and keeps its own width.
    if (spec.bubble && !ui::nameplate_bubble::Attach(c.bubble, tree, outer, scale)) return false;
    if (!NS::AddVFill(outer, c.body, 0.f, NS::kCenter, NS::kFill)) return false;

    const PS::Place place = PS::EffectivePlace(spec);
    const bool inRow = place == PS::Place::Stats;
    if (place == PS::Place::Above && !BuildHealth(c, tree, vbox, spec, scale, face, false, false)) return false;

    void* const nameRow = NS::Spawn(L"HorizontalBox", tree);
    if (!nameRow || !NS::AddVFill(vbox, nameRow, 0.f, NS::kCenter, NS::kFill)) return false;
    c.nameRow = nameRow;
    if (spec.away && !AddAwayMark(c, tree, nameRow, scale)) return false;
    c.name = AddText(tree, nameRow, face, scale, true, NS::kJustCenter);
    if (spec.ping) c.ping = AddText(tree, nameRow, face, scale, true, NS::kJustCenter);
    if (spec.voice) {
        // The pictures are made now, with the build, so none is made in the frame a peer first speaks.
        for (int i = 0; i < static_cast<int>(VI::Icon::Count); ++i) VI::Texture(static_cast<VI::Icon>(i));
        c.voice = AddIcon(tree, nameRow, kVoicePx * scale, NS::Text(), &c.voiceBox);
        if (c.voiceBox) NS::SetSlotPadding(NS::SlotOf(c.voiceBox), P::off::UHorizontalBoxSlot_Padding, 3.f * scale, 0.f, 0.f, 0.f);
    }
    if (!c.name || (spec.ping && !c.ping) || (spec.voice && !c.voice)) return false;

    if (place == PS::Place::Below && !BuildHealth(c, tree, vbox, spec, scale, face, false, false)) return false;

    // The row of the stats; the health stands first in it when placed with them, and its gap to the next item is its own.
    const bool otherStats = spec.hunger || spec.sleep;
    if (otherStats || inRow) {
        void* const stats = NS::Spawn(L"HorizontalBox", tree);
        if (!stats || !NS::AddVFill(vbox, stats, 0.f, NS::kCenter, NS::kFill)) return false;
        c.stats = stats;
        if (inRow && !BuildHealth(c, tree, stats, spec, scale, face, true, otherStats)) return false;
        if (spec.hunger && !(c.foodText = AddStat(tree, stats, GI::Icon::Hunger, PS::Stat::Hunger, scale, false))) return false;
        if (spec.sleep && !(c.sleepText = AddStat(tree, stats, GI::Icon::Sleep, PS::Stat::Sleep, scale, spec.hunger))) return false;
    }
    if (place == PS::Place::UnderStats && !BuildHealth(c, tree, vbox, spec, scale, face, false, false)) return false;
    return parent ? U::AddChild(parent, c.root) != nullptr : true;
}

namespace {

// The colour of the name, the ping or the health: the hurt flash wins, then occlusion, then the chosen colour.
uint32_t Pick(const PlateData& d, uint32_t chosen) { return d.flash ? kFlashRgb : d.occluded ? kOccludedRgb : chosen; }

void Visible(void* widget, uint8_t& last, uint8_t want, bool& resized) {
    if (!widget || last == want) return;
    last = want;
    E::SetWidgetVisibility(widget, want);
    resized = true;
}

// A number written only when it moved.
void PutNumber(void* text, int& last, int value) {
    if (!text || last == value) return;
    last = value;
    wchar_t buf[16];
    std::swprintf(buf, sizeof(buf) / sizeof(buf[0]), L"%d", value);
    E::SetWidgetText(text, buf);
}

void UpdateSticks(Composed& c, const PlateData& d, int pct, uint32_t rgb, bool& resized) {
    const int lit = PS::Sticks(pct, d.alive);
    if (lit != c.sticksW) {
        c.sticksW = lit;
        wchar_t litText[kSticks + 4], dimText[kSticks + 4];
        int n = 0;
        litText[n++] = L'[';
        for (int i = 0; i < lit; ++i) litText[n++] = L'|';
        litText[n] = L'\0';
        n = 0;
        for (int i = lit; i < kSticks; ++i) dimText[n++] = L'|';
        dimText[n] = L'\0';
        E::SetWidgetText(c.healthText, litText);
        E::SetWidgetText(c.healthDim, dimText);
        resized = true;
    }
    if (static_cast<int32_t>(rgb) != c.healthRgb) {
        c.healthRgb = static_cast<int32_t>(rgb);
        E::SetTextBlockColorDispatch(c.healthText, FromRgb(rgb));
        E::SetTextBlockColorDispatch(c.healthClose, FromRgb(rgb));
        E::SetTextBlockColorDispatch(c.healthDim, Third(rgb));
    }
}

void UpdateHealth(Composed& c, const PlateData& d, bool& resized) {
    const PS::PlateSpec& s = c.spec;
    const int pct = std::clamp(d.healthPct, 0, 100);
    c.healthApplied = pct;
    if (s.health == PS::Health::Off) return;
    const uint32_t rgb = Pick(d, PS::HealthRgb(s.colours, pct));
    // "Hurt" shows nothing at full health: the element takes no room.
    Visible(c.healthBox, c.healthVis, s.health == PS::Health::Hurt && pct >= 100 ? kCollapsed : kShown, resized);
    switch (s.health) {
        case PS::Health::Number:
        case PS::Health::Hurt:
            if (pct != c.healthPctW) resized = true;
            PutNumber(c.healthText, c.healthPctW, pct);
            if (static_cast<int32_t>(rgb) != c.healthRgb) {
                c.healthRgb = static_cast<int32_t>(rgb);
                E::SetTextBlockColorDispatch(c.healthText, FromRgb(rgb));
                if (c.healthHeart) U::SetImageTint(c.healthHeart, FromRgb(rgb));
            }
            break;
        case PS::Health::Sticks:
            UpdateSticks(c, d, pct, rgb, resized);
            break;
        case PS::Health::Bar:
            if (pct != c.healthPctW) {
                c.healthPctW = pct;
                U::SetSizeBoxWidth(c.barFill, static_cast<float>(pct) * 0.01f * kBarW * c.scale);
            }
            if (static_cast<int32_t>(rgb) != c.healthRgb) {
                c.healthRgb = static_cast<int32_t>(rgb);
                U::SetImageTint(c.barFillImage, FromRgb(rgb));
                U::SetImageTint(c.barBack, Third(rgb));
            }
            break;
        case PS::Health::Off:
            break;
    }
}

VI::Icon VoiceIcon(Voice voice) {
    return voice == Voice::Radio ? VI::Icon::Radio : voice == Voice::Muted ? VI::Icon::Muted : VI::Icon::Talking;
}

void UpdateVoice(Composed& c, const PlateData& d, bool& resized) {
    if (!c.voice) return;
    const int draw = static_cast<int>(d.voice);
    if (draw == c.voiceDraw) return;
    c.voiceDraw = draw;
    void* const picture = d.voice == Voice::Idle ? nullptr : VI::Texture(VoiceIcon(d.voice));
    if (picture) U::SetImageTexture(c.voice, picture);
    Visible(c.voiceBox, c.voiceVis, picture ? kShown : kCollapsed, resized);   // an image with no texture draws a white square
}

bool g_devNeverCollapse = false;   // [dev] the away drill's seam (DevNeverCollapse)

void UpdateAway(Composed& c, const PlateData& d, bool& resized) {
    Visible(c.awayBox, c.awayVis, d.away || g_devNeverCollapse ? kShown : kCollapsed, resized);
}

}  // namespace

void DevNeverCollapse(bool on) { g_devNeverCollapse = on; }

bool Update(Composed& c, const PlateData& d) {
    bool resized = false;
    if (std::strcmp(c.nickText, d.nick) != 0) {
        std::snprintf(c.nickText, sizeof(c.nickText), "%s", d.nick);
        E::SetWidgetText(c.name, coop::text::FromUtf8Lossy(c.nickText).c_str());
        resized = true;
    }
    const int32_t nameRgb = static_cast<int32_t>(Pick(d, c.spec.nameOwnColour ? d.nickRgb : 0xFFFFFF));
    if (nameRgb != c.nameRgb) {
        c.nameRgb = nameRgb;
        E::SetTextBlockColorDispatch(c.name, FromRgb(static_cast<uint32_t>(nameRgb)));
    }

    if (c.ping) {
        const int ms = d.pingMs < 0 ? -1 : d.pingMs;
        if (ms != c.pingMsW) {
            c.pingMsW = ms;
            char text[24] = {};
            if (ms >= 0) {
                char pb[16];
                ui::link_format::FormatPing(ms, coop::net::LinkKind::Unknown, pb, sizeof(pb));
                std::snprintf(text, sizeof(text), " %s", pb);
            }
            E::SetWidgetText(c.ping, coop::text::FromUtf8Lossy(text).c_str());
            resized = true;
        }
        const int32_t pingRgb = static_cast<int32_t>(Pick(d, PS::StatRgb(PS::Stat::Ping)));
        if (pingRgb != c.pingRgb) {
            c.pingRgb = pingRgb;
            E::SetTextBlockColorDispatch(c.ping, FromRgb(static_cast<uint32_t>(pingRgb)));
        }
    }

    UpdateHealth(c, d, resized);

    const int food = std::clamp(d.foodPct, 0, 100), sleep = std::clamp(d.sleepPct, 0, 100);
    if (c.foodText && food != c.foodW) resized = true;
    if (c.sleepText && sleep != c.sleepW) resized = true;
    PutNumber(c.foodText, c.foodW, food);
    PutNumber(c.sleepText, c.sleepW, sleep);

    UpdateVoice(c, d, resized);
    UpdateAway(c, d, resized);
    return resized;
}

}  // namespace ui::nameplate_compose
