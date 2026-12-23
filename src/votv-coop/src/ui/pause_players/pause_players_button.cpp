// ui/pause_players/pause_players_button.cpp -- the Players button in the pause menu's column, and the highlight it wears. See ui/pause_players/pause_players.h.
//
// The button is a clone of the game's Settings button, injected below it once per menu instance. It is highlighted on purpose, in
// Help & Info's own colours, while players learn the new entry; that goes in a later release, by a product decision. The tint is
// copied at the inject. The label's colour is copied at the inject and then follows the game's own blink: the pause menu's ticker
// actor (ticker_paused_C) writes tex_btnhelp's colour at its tick while the menu is visible, and FollowHelpBlink, called from the
// post of a script-gate watch on that tick, carries each write over.

#include "ui/pause_players/pause_players.h"

#include "coop/text/utf8_codec.h"
#include "l10n/l10n.h"
#include "ui/native_screen.h"
#include "ui/pause_players/pause_players_dev.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine_widget.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_click.h"
#include "ue_wrap/engine/widget_state.h"
#include "ue_wrap/engine/widget_values.h"

#include <optional>
#include <string>

namespace ui::pause_players {
namespace {

namespace E  = ue_wrap::engine;
namespace U  = ue_wrap::umg;
namespace P  = ue_wrap::profile;
namespace NS = ui::native_screen;
namespace WC = ue_wrap::widget_click;

using ue_wrap::FLinearColor;

constexpr const char* kTag = "pause_players";

ue_wrap::CachedObjRef g_button;          // the injected Players button
ue_wrap::CachedObjRef g_helpLabel;       // Help & Info's label (tex_btnhelp), the colour the Players label follows
ue_wrap::CachedObjRef g_ourLabel;        // the Players button's label
void*                 g_buttonIn = nullptr;   // the menu it was injected into (compared, never dereferenced)
bool                  g_buttonBound = false;
bool                  g_buttonOn = false;     // the Players button is shown (the drill reads it at the session end)

std::wstring Wide(const char* utf8) { return coop::text::FromUtf8Lossy(utf8); }

std::wstring ButtonWords() { return Wide(l10n::T("Players")); }

// Help & Info's label (tex_btnhelp) and the Players label, the two TextBlocks whose colours multiply under the button tint.
struct LabelColor {
    FLinearColor color{};
    uint8_t      rule = 0;
    bool         read = false;
};

LabelColor ReadLabelColor(void* textBlock) {
    LabelColor out;
    if (!textBlock) return out;
    const auto* base = reinterpret_cast<const uint8_t*>(textBlock) + P::off::UTextBlock_ColorAndOpacity;
    out.color = *reinterpret_cast<const FLinearColor*>(base);
    out.rule = base[P::off::FSlateColor_ColorUseRule];
    out.read = true;
    return out;
}

bool SameLabelColor(const LabelColor& a, const LabelColor& b) {
    return a.read && b.read && a.rule == b.rule && a.color.R == b.color.R && a.color.G == b.color.G && a.color.B == b.color.B &&
           a.color.A == b.color.A;
}

// What the Players label holds after the last write of ours: the follow writes only when Help's colour differs from it.
LabelColor g_labelWritten;
dev::BlinkObserver g_blinkObserver = nullptr;

// Copies Help & Info's live tint onto the Players button and reads it back; logs whether the two are equal.
void CopyHelpTint(void* menu, void* btn) {
    void* const help = NS::DonorField(menu, L"button_Help");
    if (!help) {
        UE_LOGW("%s: the menu holds no button_Help -- the Players button keeps the tint it cloned", kTag);
        return;
    }
    const FLinearColor tint = *reinterpret_cast<const FLinearColor*>(reinterpret_cast<const uint8_t*>(help) +
                                                                      P::off::UButton_ColorAndOpacity);
    if (!dev::Red("highlight")) U::CallOneValue(btn, L"Button", L"SetColorAndOpacity", &tint, sizeof(tint));
    // The tint multiplies the button's content: a red label under Help's yellow tint reads red, so the label takes Help's own
    // colour and use rule, read live here after the menu's own setup.
    void* const helpLabel = NS::DonorField(menu, L"tex_btnhelp");
    void* const ourLabel = U::ChildAt(btn, 0);
    const LabelColor want = ReadLabelColor(helpLabel);
    if (!want.read || !ourLabel) {
        UE_LOGW("%s: Help's label (tex_btnhelp=%p) or the Players label (%p) could not be read -- the label keeps its colour", kTag,
                helpLabel, ourLabel);
    } else if (!dev::Red("highlight")) {
        E::SetTextBlockColorDispatch(ourLabel, want.color, want.rule);
    }
    const LabelColor have = ReadLabelColor(ourLabel);
    g_helpLabel.Set(helpLabel);
    g_ourLabel.Set(ourLabel);
    g_labelWritten = have;
    UE_LOGI("%s: Players label colour (%.2f %.2f %.2f %.2f rule %u) %s Help's (%.2f %.2f %.2f %.2f rule %u)", kTag,
            double(have.color.R), double(have.color.G), double(have.color.B), double(have.color.A), unsigned(have.rule),
            SameLabelColor(have, want) ? "equals" : "DIFFERS from", double(want.color.R), double(want.color.G),
            double(want.color.B), double(want.color.A), unsigned(want.rule));
    const FLinearColor got = *reinterpret_cast<const FLinearColor*>(reinterpret_cast<const uint8_t*>(btn) +
                                                                     P::off::UButton_ColorAndOpacity);
    const bool same = got.R == tint.R && got.G == tint.G && got.B == tint.B && got.A == tint.A;
    UE_LOGI("%s: Players button tint (%.2f %.2f %.2f %.2f) %s Help's (%.2f %.2f %.2f %.2f)", kTag, double(got.R),
            double(got.G), double(got.B), double(got.A), same ? "equals" : "DIFFERS from", double(tint.R), double(tint.G),
            double(tint.B), double(tint.A));
}

}  // namespace

namespace detail {

void DropButton() {
    if (void* old = g_button.Get()) WC::UnbindClicked(old);
    g_button.Reset();
    g_helpLabel.Reset();
    g_ourLabel.Reset();
    g_buttonIn = nullptr;
    g_buttonBound = false;
}

// Injects the button once per menu identity, below Settings, and binds its press. A bind that is refused leaves it
// collapsed; the next enterPause tries again.
bool EnsureButton(void* menu, ue_wrap::widget_click::Handler onPressed) {
    if (g_button.Alive() && g_buttonIn == menu && g_buttonBound) return true;
    void* const settings = NS::DonorField(menu, L"button_Settings");
    if (!settings) return false;
    void* btn = (g_buttonIn == menu) ? g_button.Get() : nullptr;
    if (!btn) {
        DropButton();
        void* const parent = NS::ReadPtr(NS::ReadPtr(settings, static_cast<int32_t>(P::off::UWidget_Slot)),
                                         static_cast<int32_t>(P::off::UPanelSlot_Parent));
        const int index = parent ? U::IndexOfChild(parent, settings) + 1 : 0;
        if (!E::InjectCanvasButton(settings, ButtonWords().c_str(), &btn, index)) return false;
        g_button.Set(btn);
        g_buttonIn = menu;
        CopyHelpTint(menu, btn);
    }
    if (!WC::BindClicked(btn, onPressed)) {
        UE_LOGE("%s: the Players button's click could not be bound -- the button stays collapsed", kTag);
        E::SetWidgetVisibility(btn, 1);
        return false;
    }
    g_buttonBound = true;
    UE_LOGI("%s: Players button injected into menu=%p (button=%p)", kTag, menu, btn);
    return true;
}

void ShowButton(bool on) {
    g_buttonOn = on;
    if (void* btn = g_button.Get()) E::SetWidgetVisibility(btn, on ? 0 : 1);
}

bool ButtonShown() { return g_buttonOn; }

void* ButtonNow() { return g_button.Get(); }

void RelabelButton() {
    void* const btn = g_button.Get();
    if (void* const text = btn ? U::ChildAt(btn, 0) : nullptr) E::SetWidgetText(text, ButtonWords().c_str());
}

// The Players label follows the game's own Help & Info blink at the game's own write: ticker_paused_C's tick sets tex_btnhelp's
// colour while the pause menu is visible (about four times a second), and the post of the watch on that tick calls this, so the
// label takes the new colour in the same frame. It writes only when Help's colour differs from what it last wrote, so no clock
// of ours runs and a frame with no change costs a few index checks and one 20-byte read. `menu` is the live pause menu or null.
void FollowHelpBlink(void* menu) {
    void* const help = g_helpLabel.Get();
    void* const ours = g_ourLabel.Get();
    if (!g_button.Alive() || !help || !ours) return;
    const LabelColor now = ReadLabelColor(help);
    if (!now.read || SameLabelColor(now, g_labelWritten)) return;
    const auto vis = menu ? U::WidgetVisibility(menu) : std::nullopt;
    if (!vis || *vis == 1 || *vis == 2) return;   // Collapsed or Hidden: the game's tick writes nothing then
    if (!dev::Red("highlight")) {                 // the drill's red: the write is skipped
        E::SetTextBlockColorDispatch(ours, now.color, now.rule);
        g_labelWritten = now;
    }
    if (g_blinkObserver) {
        dev::HighlightView v;
        HighlightRead(menu, v);
        g_blinkObserver(v);
    }
}

void HighlightRead(void* menu, dev::HighlightView& out) {
    void* const btn = g_button.Get();
    void* const help = menu ? NS::DonorField(menu, L"button_Help") : nullptr;
    out.read = false;
    if (!btn || !help) return;
    auto tint = [](void* button, float* to) {
        const auto* c = reinterpret_cast<const FLinearColor*>(reinterpret_cast<const uint8_t*>(button) + P::off::UButton_ColorAndOpacity);
        to[0] = c->R; to[1] = c->G; to[2] = c->B; to[3] = c->A;
    };
    auto label = [](const LabelColor& l, float* to, uint8_t& rule) {
        to[0] = l.color.R; to[1] = l.color.G; to[2] = l.color.B; to[3] = l.color.A;
        rule = l.rule;
    };
    tint(btn, out.ourTint);
    tint(help, out.helpTint);
    const LabelColor ours = ReadLabelColor(U::ChildAt(btn, 0));
    const LabelColor theirs = ReadLabelColor(NS::DonorField(menu, L"tex_btnhelp"));
    label(ours, out.ourLabel, out.ourRule);
    label(theirs, out.helpLabel, out.helpRule);
    out.read = ours.read && theirs.read;
}

}  // namespace detail

namespace dev {

void SetBlinkObserver(BlinkObserver observer) { g_blinkObserver = observer; }

}  // namespace dev

}  // namespace ui::pause_players
