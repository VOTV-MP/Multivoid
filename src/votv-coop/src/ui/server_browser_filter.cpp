// ui/server_browser_filter.cpp -- see ui/server_browser_filter.h.

#include "ui/server_browser_filter.h"

#include "l10n/l10n.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/lobby_client.h"
#include "coop/session/session_manager.h"    // VersionMismatchTier, the Join gate's own test
#include "coop/text/utf8_codec.h"
#include "ui/native_screen.h"
#include "ui/server_browser_panels.h"   // the status pane shows a box's explanation while the pointer is on it
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_click.h"

#include <atomic>
#include <iterator>
#include <string>

namespace ui::server_browser_filter {
namespace {

namespace E  = ue_wrap::engine;
namespace U  = ue_wrap::umg;
namespace P  = ue_wrap::profile;
namespace NS = ui::native_screen;
namespace WC = ue_wrap::widget_click;

constexpr float kBoxPx     = 32.f;   // the game's checkbox
constexpr float kBoxBorder  = 2.f;
constexpr float kTickInset  = 8.f;   // the fill keeps clear of the frame
constexpr float kLeftGapPx  = 12.f;  // from the tabs, and from the box before
constexpr float kLabelGapPx = 6.f;
constexpr int   kLabelPx    = 14;   // body text; both labels share the strip's width with the tabs

struct Control {
    const coop::config_registry::FlagRow& row;
    const char* label;
    const char* what;   // for the log
    std::atomic<int> on{-1};   // -1 until the row is first read
    void* box  = nullptr;   // the hit target: a flat UButton round the box and its label, the source of its click and hover
    void* edge = nullptr;
    void* face = nullptr;
    void* tick = nullptr;
    void* text = nullptr;
    bool  hovered = false;
};

Control g_controls[] = {
    {coop::config_registry::rows::browser_include_no_guests, L10N_MARK_C("server_browser", "No guests yet"), "servers with no guests"},
    {coop::config_registry::rows::browser_include_full, L10N_MARK_C("server_browser", "Full"), "full servers"},
    {coop::config_registry::rows::browser_include_locked, L10N_MARK_C("server_browser", "Locked"), "locked servers"},
    {coop::config_registry::rows::browser_include_cheats, L10N_MARK_C("server_browser", "With cheats"), "servers with cheats on"},
    {coop::config_registry::rows::browser_include_other_versions, L10N_MARK_C("server_browser", "Other versions"), "servers of other versions"},
};

int  g_hinted = -1;   // the control whose explanation the status pane shows, or -1

Control& Of(Include f) { return g_controls[static_cast<int>(f)]; }

bool Read(Control& c) {
    int v = c.on.load(std::memory_order_relaxed);
    if (v < 0) {
        v = coop::config::ResolveFlag(c.row) ? 1 : 0;
        c.on.store(v, std::memory_order_relaxed);
    }
    return v != 0;
}

void Paint(Control& c) {
    if (!c.box) return;
    NS::ApplySelectableSkin(c.face, c.edge, c.hovered, false);
    // ESlateVisibility: HitTestInvisible=3 draws and never eats a click, Hidden=2 keeps the box's shape.
    if (c.tick) E::SetWidgetVisibility(c.tick, Read(c) ? 3 : 2);
    if (c.text) E::SetTextBlockColorDispatch(c.text, c.hovered ? NS::Hover() : NS::Text());
}

// The control whose button is `widget`, or -1.
int IndexOf(void* widget) {
    if (!widget) return -1;
    for (int i = 0; i < static_cast<int>(std::size(g_controls)); ++i)
        if (g_controls[i].box == widget) return i;
    return -1;
}

// What a box does, in a sentence: the status cell shows it while the pointer is on the box.
const char* Explain(Include f) {
    switch (f) {
    case Include::NoGuests: return l10n::T("Shows servers with nobody in them but the host.");
    case Include::Full: return l10n::T("Shows servers that have no seat left.");
    case Include::Locked: return l10n::T("Shows servers that ask for a password.");
    case Include::Cheats: return l10n::T("Shows servers where cheats are on.");
    case Include::OtherVersions:
        return l10n::T("Shows servers that run a different game version or mod build than yours, which the Join button "
                       "would refuse.");
    }
    return "";
}

// Hover lights the box and its label, and the status pane explains the box until the pointer leaves it. A box's unhover
// clears the pane only while the pane still shows that box's explanation: the next box's hover may have come first.
void OnFilterHovered(void* widget, void* /*params*/) {
    const int i = IndexOf(widget);
    if (i < 0) return;
    Control& c = g_controls[i];
    if (!c.hovered) {
        c.hovered = true;
        Paint(c);
    }
    if (g_hinted == i) return;
    g_hinted = i;
    ui::server_browser_panels::SetHint(Explain(static_cast<Include>(i)));
}

void OnFilterUnhovered(void* widget, void* /*params*/) {
    const int i = IndexOf(widget);
    if (i < 0) return;
    Control& c = g_controls[i];
    if (c.hovered) {
        c.hovered = false;
        Paint(c);
    }
    if (g_hinted != i) return;
    g_hinted = -1;
    ui::server_browser_panels::SetHint(nullptr);
}

// A control is a flat UButton round its row, attached to `parent` once the row is built so a refused build leaves nothing
// half-placed.
bool BuildOne(void* parent, Control& c) {
    void* btn = NS::Spawn(L"Button", parent);
    void* row = btn ? NS::Spawn(L"HorizontalBox", btn) : nullptr;
    if (!row) return false;

    void* box = NS::Spawn(L"SizeBox", row);
    void* ovl = box ? NS::AddFramedBox(box, NS::RowBg(), kBoxBorder) : nullptr;
    void* tick = ovl ? NS::Spawn(L"Image", ovl) : nullptr;
    if (!box || !ovl || !tick) return false;
    U::SetSizeBoxWidth(box, kBoxPx);
    U::SetSizeBoxHeight(box, kBoxPx);
    U::SetImageTintRaw(tick, NS::Accent());
    if (void* s = U::AddChild(ovl, tick)) {
        U::SetSlotAlign(s, P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign, NS::kFill, NS::kFill);
        NS::SetSlotPadding(s, P::off::UOverlaySlot_Padding, kTickInset, kTickInset, kTickInset, kTickInset);
    }
    U::SetContent(box, ovl);
    if (void* s = NS::AddHFill(row, box, 0.f, NS::kLeft, NS::kCenter))
        NS::SetSlotPadding(s, P::off::UHorizontalBoxSlot_Padding, 0.f, 0.f, kLabelGapPx, 0.f);

    NS::FramedParts parts;
    if (!NS::FramedBoxParts(ovl, parts)) return false;
    const std::wstring label = coop::text::FromUtf8Lossy(l10n::Tc("server_browser", c.label));
    void* text = NS::AddText(row, label.c_str(), kLabelPx, NS::Text(), NS::kJustLeft, 0.f);
    if (!text) return false;
    NS::SetHSlot(NS::SlotOf(text), 0.f, NS::kLeft, NS::kCenter);   // else it stands above the middle of its box

    if (!U::WrapFlat(btn, row)) return false;
    if (void* s = NS::AddHFill(parent, btn, 0.f, NS::kLeft, NS::kCenter))
        NS::SetSlotPadding(s, P::off::UHorizontalBoxSlot_Padding, kLeftGapPx, 0.f, 0.f, 0.f);

    c.box = btn;
    c.edge = parts.edge;
    c.face = parts.face;
    c.tick = tick;
    c.text = text;
    Paint(c);
    return true;
}

}  // namespace

bool Includes(Include f) { return Read(Of(f)); }

bool Leaves(const coop::net::lobby::LobbyRow& r) {
    // The Join gate's own test, not a second copy of it: what Join would refuse is what "Other versions" stands for.
    return (r.playersCur <= 1 && !Includes(Include::NoGuests)) || (r.Full() && !Includes(Include::Full)) ||
           (r.locked && !Includes(Include::Locked)) || (r.cheats == 1 && !Includes(Include::Cheats)) ||
           (!Includes(Include::OtherVersions) &&
            coop::session_manager::VersionMismatchTier(r.game, r.proto, r.gameBuild) !=
                coop::session_manager::VersionTier::Compatible);
}

bool Build(void* parent) {
    Forget();
    if (!parent) return false;
    for (Control& c : g_controls)
        if (!BuildOne(parent, c)) return false;
    return true;
}

void Forget() {
    // The event rows go with the pointers: a row left in the table would keep answering for a widget that died with its menu.
    for (Control& c : g_controls) {
        WC::Unbind(c.box);
        c.box = c.edge = c.face = c.tick = c.text = nullptr;
        c.hovered = false;
    }
    g_hinted = -1;
}

void Sync() {
    // A screen just shown: nothing is hovered until the pointer's next event, and the pane carries no hint.
    for (Control& c : g_controls) {
        c.hovered = false;
        Paint(c);
    }
    if (g_hinted >= 0) ui::server_browser_panels::SetHint(nullptr);
    g_hinted = -1;
}

bool BindHover() {
    for (Control& c : g_controls)
        if (!c.box || !WC::BindDelegate(c.box, L"OnHovered", &OnFilterHovered) ||
            !WC::BindDelegate(c.box, L"OnUnhovered", &OnFilterUnhovered))
            return false;
    return true;
}

bool BindClicked(ue_wrap::widget_click::Handler onClicked) {
    for (Control& c : g_controls)
        if (!c.box || !WC::BindClicked(c.box, onClicked)) return false;
    return true;
}

bool Toggle(void* widget) {
    const int i = IndexOf(widget);
    if (i < 0) return false;
    Control& c = g_controls[i];
    const bool on = !Read(c);
    c.on.store(on ? 1 : 0, std::memory_order_relaxed);
    if (coop::config::SetValue(c.row, on ? "1" : "0") == coop::config::SetResult::Saved)
        UE_LOGI("server_browser_filter: %s %s (remembered)", c.what, on ? "shown" : "left out");
    else
        UE_LOGW("server_browser_filter: %s %s, but multivoid.ini could not remember it", c.what, on ? "shown" : "left out");
    Paint(c);
    return true;
}


void* Box(Include f) { return Of(f).box; }

}  // namespace ui::server_browser_filter
