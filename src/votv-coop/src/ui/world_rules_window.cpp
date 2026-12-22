// ui/world_rules_window.cpp -- see ui/world_rules_window.h. The dialogs' frame (ui/native_window_frame) with two panels, over
// the pause menu, on ui/native_surface as a modal: its Escape and its Back close it and the menu under it hears the keyboard
// again.

#include "ui/world_rules_window.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/config/setting_words.h"
#include "coop/text/utf8_codec.h"
#include "l10n/l10n.h"
#include "ui/mod_settings/mod_settings.h"
#include "ui/mod_settings/mod_settings_calls.h"   // CreateWidget
#include "ui/native_screen.h"
#include "ui/native_surface.h"
#include "ui/native_window_frame.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_widget.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_click.h"
#include "ue_wrap/engine/widget_pixels.h"
#include "ue_wrap/engine/widget_values.h"
#include "ue_wrap/world/game_mode.h"
#include "ue_wrap/world/game_rules.h"
#include "ue_wrap/world/game_rules_list.h"

#include <algorithm>
#include <string>
#include <vector>

namespace ui::world_rules_window {
namespace {

namespace CF = coop::config;
namespace CR = coop::config_registry;
namespace E  = ue_wrap::engine;
namespace GR = ue_wrap::game_rules;
namespace NS = ui::native_screen;
namespace P  = ue_wrap::profile;
namespace RL = ue_wrap::game_rules_list;
namespace SF = ui::native_surface;
namespace U  = ue_wrap::umg;
namespace WC = ue_wrap::widget_click;
namespace WF = ui::native_window_frame;

constexpr const char* kTag = "world_rules_window";

constexpr int   kWindowW = 1300;
constexpr float kLeftW = 520.f;         // the co-op panel; the game's panel takes the rest
constexpr float kBodyPadPx = 6.f;       // round the two panels
constexpr float kPanelGapPx = 8.f;
constexpr float kPanelPadPx = 10.f;     // inside a panel's ring
// The game's list scrolls inside its box: this high where the screen has the room, lower in a small game window, where the rest
// of the window (its title, lines and hanging button at their highest, and the strip) has to stand too.
constexpr float kListH = 420.f, kListMinH = 160.f, kRestH = 340.f;
// The strip under the list: as high as the longest description of either list, in the language of the moment, and a line more,
// since letters round to other widths at another screen scale. Its text wraps at the width the window leaves it.
constexpr float kStripPadPx = NS::kNativeRingPx + 6.f, kStripSpareH = 22.f;
constexpr float kStripTextW = kWindowW - 2.f * (NS::kNativeRingPx + kBodyPadPx) - kLeftW - kPanelGapPx -
                              2.f * (NS::kNativeRingPx + kPanelPadPx) - 2.f * kStripPadPx;
constexpr float kValueWrapPx = 200.f;   // a long value wraps here, beside its name
constexpr int32_t kHeadPx = 20;
// The changed line holds three lines of the game's panel: this many columns of names and values, a wide character two.
constexpr size_t kChangedColumns = 200;

constexpr int kZOrder = 1000;           // beside the other windows of ours
constexpr uint8_t kCollapsed = 1, kSelfHitTestInvisible = 4;

// The window's parts while it is open. The surface keeps them alive; closing forgets them.
struct Parts {
    void* back = nullptr;         // the Back button
    void* note = nullptr;         // who changes the co-op rules
    void* waiting = nullptr;      // a guest's line before the host's settings arrived
    void* coopBox = nullptr;      // the co-op lines' box, collapsed while waiting
    void* mode = nullptr;         // the mode and who changes the world rules
    void* changed = nullptr;      // which rules differ from the game's defaults
    void* description = nullptr;  // the text of the strip under the list
    void* strip = nullptr;        // the strip's box, as high as the longest of those texts
    void* listBox = nullptr;      // the list's box, whose height follows the screen's
    void* list = nullptr;         // the game's ui_gameRulesList_C
};

// One co-op line: the setting it shows and its widgets.
struct CoopLine {
    const CR::Row* row = nullptr;
    void* box = nullptr;     // the whole line; collapsed when the host sent no value for it
    void* button = nullptr;
    void* value = nullptr;
};

// ---- state (game thread) ----

SF::Handle              g_surface;
bool                    g_open = false;
Parts                   g_parts;
std::vector<CoopLine>   g_coop;
std::vector<void*>      g_ruleRows;       // the list's rows, for the hover
ue_wrap::CachedObjRef   g_root;

std::wstring Wide(const std::string& s) { return coop::text::FromUtf8Lossy(s.data(), s.size()); }

bool IsHost() { return CF::SessionLayerSide() == CF::SessionSide::Host; }

void SetText(void* textBlock, const std::string& utf8) {
    if (textBlock) E::SetWidgetText(textBlock, Wide(utf8).c_str());
}

// ---- the game's side of the lines ----

std::string ModeLine() {
    const wchar_t* const mode = ue_wrap::game_mode::Name(ue_wrap::game_mode::ReadLocal());
    if (!mode) {
        return IsHost() ? l10n::T("You change these in Start game, before the world is loaded.")
                        : l10n::T("The host changes these in Start game, before the world is loaded.");
    }
    const std::string name = coop::text::ToUtf8(mode);
    char line[256];
    const int n = l10n::Fmt(line, sizeof(line),
                            IsHost() ? l10n::T("Mode: %s. You change these in Start game, before the world is loaded.")
                                     : l10n::T("Mode: %s. The host changes these in Start game, before the world is loaded."),
                            name.c_str());
    return n >= 0 ? std::string(line) : std::string();
}

// The room `s` takes on a line: a character of the East Asian scripts is two columns, any other one.
size_t Columns(const std::wstring& s) {
    size_t n = 0;
    for (wchar_t c : s) n += c >= 0x2E80 ? 2 : 1;
    return n;
}

// One rule's name and value, as its row shows both.
std::string Pair(const RL::Row& row) {
    const std::string value = row.kind != GR::Kind::Bool ? coop::text::ToUtf8(row.value)
                              : row.checked              ? std::string(l10n::Tc("setting_value", "On"))
                                                         : std::string(l10n::Tc("setting_value", "Off"));
    char pair[192];
    const int n = l10n::Fmt(pair, sizeof(pair), l10n::T("%1$s: %2$s"), coop::text::ToUtf8(row.name).c_str(), value.c_str());
    return n >= 0 ? std::string(pair) : std::string();
}

// Which of the shown rules differ from the game's defaults, at most three lines of them and then how many more.
std::string ChangedLine(const std::vector<RL::Row>& rows) {
    GR::Snapshot running;
    std::vector<GR::RuleField> defaults;
    if (!GR::ReadLocal(running) || !GR::ReadDefaultSavedRules(defaults)) {
        UE_LOGW("%s: the running or the default rules did not read -- the changed line is empty", kTag);
        return {};
    }

    std::string list;
    size_t columns = 0;
    int more = 0;
    for (const RL::Row& row : rows) {
        if (row.hidden) continue;
        const GR::RuleField* const now = GR::NthOfKind(running.fields, row.kind, row.index);
        const GR::RuleField* const was = GR::NthOfKind(defaults, row.kind, row.index);
        if (!now || !was || GR::SerializeRuleValue(*now) == GR::SerializeRuleValue(*was)) continue;
        const std::string pair = Pair(row);
        const size_t wide = Columns(Wide(pair)) + 2;
        if (more || (!list.empty() && columns + wide > kChangedColumns)) {
            ++more;
            continue;
        }
        if (!list.empty()) list += l10n::Tc("list separator", ", ");
        list += pair;
        columns += wide;
    }
    if (list.empty()) return l10n::T("All of them are the game's defaults.");
    char line[1024];
    if (more) {
        char cut[1024];
        if (l10n::Fmt(cut, sizeof(cut), l10n::T("%1$s, and %2$d more"), list.c_str(), more) < 0) return {};
        list = cut;
    }
    const int n = l10n::Fmt(line, sizeof(line), l10n::T("Changed from the game's defaults: %s."), list.c_str());
    return n >= 0 ? std::string(line) : std::string();
}

// ---- the co-op side ----

// The host's values as the Settings rows word them. A guest reads that it waits until the first of them has arrived; they come
// together, and a setting the host's build does not know never comes, so its line stays away.
void FillCoop() {
    if (CF::SessionLayerSide() == CF::SessionSide::None) return;   // the session ended: the window is about to close
    const auto held = [](const CoopLine& c) { return IsHost() || CF::SessionLayerHolds(c.row); };
    const bool waiting = std::none_of(g_coop.begin(), g_coop.end(), held);
    if (g_parts.waiting) E::SetWidgetVisibility(g_parts.waiting, waiting ? kSelfHitTestInvisible : kCollapsed);
    if (g_parts.coopBox) E::SetWidgetVisibility(g_parts.coopBox, waiting ? kCollapsed : kSelfHitTestInvisible);
    if (waiting) return;
    for (const CoopLine& c : g_coop) {
        E::SetWidgetVisibility(c.box, held(c) ? kSelfHitTestInvisible : kCollapsed);
        SetText(c.value, CF::setting_words::Words(c.row, CF::ResolvedText(*c.row, CF::EffectiveText(*c.row))));
    }
}

// Always registered; acts only while the window is open.
void OnServerRows() {
    if (g_open && g_root.Alive()) FillCoop();
}

// ---- hover ----

void OnLineHovered(void* button, void*) {
    for (const CoopLine& c : g_coop) {
        if (c.button != button) continue;
        SetText(g_parts.description, l10n::T(c.row->desc));
        return;
    }
}

// The rows' hover event belongs to their class, so only a row of this window's list is answered.
void OnRuleHovered(void* row) {
    for (void* mine : g_ruleRows) {
        if (mine != row) continue;
        if (g_parts.description) E::SetWidgetText(g_parts.description, RL::Description(row).c_str());
        return;
    }
}

// ---- closing ----

// What every way down shares; safe when the widgets are gone.
void Forget() {
    RL::UnwatchHover();
    for (const CoopLine& c : g_coop) WC::Unbind(c.button);
    if (g_parts.back) WC::Unbind(g_parts.back);
    g_coop.clear();
    g_ruleRows.clear();
    g_parts = Parts{};
    g_root.Reset();
    g_open = false;
}

void OnKey(SF::Key key) {
    if (key == SF::Key::Back) Close("escape");
}

void OnBack(void*, void*) { Close("back"); }

// A level travel or the menu going took the surface, and our widgets with it.
void OnReleased() {
    g_surface = SF::Handle{};
    Forget();
}

// ---- the build ----

void Pad(void* widget, float l, float t, float r, float b) {
    NS::SetSlotPadding(NS::SlotOf(widget), P::off::UVerticalBoxSlot_Padding, l, t, r, b);
}

void* Line(void* column, const std::string& utf8, int32_t size, const ue_wrap::FLinearColor& colour) {
    void* const text = NS::AddText(column, Wide(utf8).c_str(), size, colour, NS::kJustLeft, 0.f);
    if (!text) return nullptr;
    WF::Face(text);
    U::SetAutoWrapText(text, true);
    return text;
}

// A thin rule across `column`.
void Divider(void* column) {
    void* const box = NS::Spawn(L"SizeBox", column);
    void* const image = box ? NS::Spawn(L"Image", box) : nullptr;
    if (!image) return;
    U::SetImageTintRaw(image, NS::Border());
    U::SetContent(box, image);
    U::SetSizeBoxHeight(box, 1.f);
    NS::AddVFill(column, box, 0.f, NS::kFill, NS::kTop);
    Pad(box, 0.f, 3.f, 0.f, 3.f);
}

// One panel of the body: a box ringed in the window's border, holding a column. `width` 0 takes what the other leaves.
void* Panel(void* body, const WF::Frame& frame, float width, const char* title) {
    void* const box = width > 0.f ? NS::Spawn(L"SizeBox", body) : nullptr;
    void* const ovl = NS::Spawn(L"Overlay", box ? box : body);
    if (!ovl) return nullptr;
    if (box) {
        U::SetSizeBoxWidth(box, width);
        U::SetContent(box, ovl);
        NS::AddHFill(body, box, 0.f, NS::kFill, NS::kFill);
        NS::SetSlotPadding(NS::SlotOf(box), P::off::UHorizontalBoxSlot_Padding, 0.f, 0.f, kPanelGapPx, 0.f);
    } else {
        NS::AddHFill(body, ovl, 1.f, NS::kFill, NS::kFill);
    }
    if (frame.haveArt) WF::FillImage(ovl, frame.art.border, NS::Border());
    void* const column = NS::Spawn(L"VerticalBox", ovl);
    if (!column) return nullptr;
    U::AddChild(ovl, column);
    WF::CenterSlot(column, NS::kFill, NS::kFill);
    const float pad = NS::kNativeRingPx + kPanelPadPx;
    NS::SetSlotPadding(NS::SlotOf(column), P::off::UOverlaySlot_Padding, pad, pad, pad, pad);
    if (!Line(column, title, kHeadPx, NS::Accent())) return nullptr;
    Divider(column);
    return column;
}

// One co-op line: a bare button, so the pointer over it is an event, holding the name and the value. Nothing is bound to its
// click.
bool BuildCoopLine(void* rows, const CR::Row* row) {
    void* const box = NS::Spawn(L"VerticalBox", rows);
    void* const button = box ? NS::Spawn(P::name::ButtonClass, box) : nullptr;
    void* const line = button ? NS::Spawn(L"HorizontalBox", button) : nullptr;
    if (!line) return false;
    void* const label = NS::AddText(line, Wide(l10n::T(CR::RowLabel(row))).c_str(), WF::kBodyPx, NS::Accent(), NS::kJustLeft, 0.f);
    void* const value = NS::AddText(line, L"", WF::kBodyPx, NS::Text(), NS::kJustRight, 0.f);
    if (!label || !value) return false;
    WF::Face(label);
    WF::Face(value);
    U::SetAutoWrapText(label, true);
    NS::SetHSlot(NS::SlotOf(label), 1.f, NS::kFill, NS::kCenter);
    U::SetTextWrapAt(value, kValueWrapPx);
    NS::SetHSlot(NS::SlotOf(value), 0.f, NS::kRight, NS::kCenter);
    NS::SetSlotPadding(NS::SlotOf(value), P::off::UHorizontalBoxSlot_Padding, 10.f, 0.f, 0.f, 0.f);
    if (!U::WrapFlat(button, line)) return false;
    NS::AddVFill(rows, box, 0.f, NS::kFill, NS::kTop);
    NS::AddVFill(box, button, 0.f, NS::kFill, NS::kTop);
    Pad(button, 0.f, 2.f, 0.f, 2.f);
    Divider(box);
    if (!WC::BindDelegate(button, L"OnHovered", &OnLineHovered))
        UE_LOGW("%s: a line's hover could not be bound -- its description does not show", kTag);
    g_coop.push_back(CoopLine{row, box, button, value});
    return true;
}

bool BuildLeft(void* body, const WF::Frame& frame) {
    void* const column = Panel(body, frame, kLeftW, l10n::T("Co-op rules"));
    if (!column) return false;
    g_parts.note = Line(column,
                        IsHost() ? l10n::T("You can change these in Settings at any time.")
                                 : l10n::T("The host can change these in Settings at any time."),
                        WF::kBodyPx, NS::Dim());
    g_parts.waiting = Line(column, l10n::T("Waiting for the host's settings."), WF::kBodyPx, NS::Text());
    g_parts.coopBox = NS::Spawn(L"VerticalBox", column);
    if (!g_parts.note || !g_parts.waiting || !g_parts.coopBox) return false;
    Pad(g_parts.note, 0.f, 0.f, 0.f, 8.f);
    NS::AddVFill(column, g_parts.coopBox, 0.f, NS::kFill, NS::kTop);
    for (const CR::Row* row : ui::mod_settings::ServerSectionRows())
        if (CR::IsReplicated(row) && CR::RowLabel(row) && !BuildCoopLine(g_parts.coopBox, row)) return false;
    return true;
}

// The list's height on this screen over a strip that high, in Slate units.
float ListHeight(float strip) {
    ue_wrap::FVector2D px{};
    float scale = 0.f;
    if (!E::GetViewportSize(px) || !U::ViewportScale(E::GetWorldContext(), scale) || scale <= 0.f) return kListH;
    return std::clamp(px.Y / scale - kRestH - strip, kListMinH, kListH);
}

bool BuildRight(void* body, const WF::Frame& frame) {
    void* const column = Panel(body, frame, 0.f, l10n::T("Game rules"));
    if (!column) return false;
    g_parts.mode = Line(column, ModeLine(), WF::kBodyPx, NS::Dim());
    g_parts.changed = Line(column, std::string(), WF::kBodyPx, NS::Text());
    void* const listBox = NS::Spawn(L"SizeBox", column);
    g_parts.list = listBox ? ui::mod_settings::detail::CreateWidget(frame.root, RL::kClassName) : nullptr;
    void* const stripBox = NS::Spawn(L"SizeBox", column);
    void* const stripOvl = stripBox ? NS::Spawn(L"Overlay", stripBox) : nullptr;
    void* const inner = stripOvl ? NS::Spawn(L"VerticalBox", stripOvl) : nullptr;
    if (!g_parts.mode || !g_parts.changed || !g_parts.list || !inner) return false;
    Pad(g_parts.changed, 0.f, 6.f, 0.f, 6.f);
    g_parts.listBox = listBox;
    U::SetContent(listBox, g_parts.list);
    NS::AddVFill(column, listBox, 0.f, NS::kFill, NS::kTop);
    g_parts.strip = stripBox;
    U::SetContent(stripBox, stripOvl);
    NS::AddVFill(column, stripBox, 0.f, NS::kFill, NS::kTop);
    Pad(stripBox, 0.f, 6.f, 0.f, 0.f);
    if (frame.haveArt) WF::FillImage(stripOvl, frame.art.border, NS::Border());
    U::AddChild(stripOvl, inner);
    WF::CenterSlot(inner, NS::kFill, NS::kFill);
    NS::SetSlotPadding(NS::SlotOf(inner), P::off::UOverlaySlot_Padding, kStripPadPx, kStripPadPx, kStripPadPx, kStripPadPx);
    g_parts.description = Line(inner, std::string(), WF::kBodyPx, NS::Text());
    return g_parts.description && U::SetTextWrapAt(g_parts.description, kStripTextW);
}

void* Build() {
    WF::Spec spec;
    spec.title = l10n::T("Rules of this world");
    spec.width = kWindowW;
    spec.tag = kTag;
    WF::Frame frame;
    if (!WF::Build(spec, frame)) return nullptr;
    void* const body = NS::Spawn(L"HorizontalBox", frame.column);
    if (!body) return nullptr;
    NS::AddVFill(frame.column, body, 0.f, NS::kFill, NS::kTop);
    Pad(body, kBodyPadPx, kBodyPadPx, kBodyPadPx, WF::kEndPx);
    if (!BuildLeft(body, frame) || !BuildRight(body, frame)) return nullptr;
    g_parts.back = WF::AddButton(frame, l10n::T("Back"), 0.f);
    if (!g_parts.back || !WC::BindClicked(g_parts.back, &OnBack)) return nullptr;
    return frame.root;
}

// Once per opening, with the window shown and the game's rows filled: every description is laid out in the strip's own text, and
// the tallest gives the strip its height, so nothing moves while the pointer goes from line to line. The list takes the rest.
void SizeStrip() {
    float tallest = 0.f;
    const auto measure = [&tallest] {
        ue_wrap::FVector2D size{};
        if (U::ForceLayoutPrepass(g_parts.description) && U::WidgetDesiredSize(g_parts.description, size))
            tallest = (std::max)(tallest, size.Y);
    };
    for (const CoopLine& c : g_coop) {
        SetText(g_parts.description, l10n::T(c.row->desc));
        measure();
    }
    for (void* row : g_ruleRows) {
        E::SetWidgetText(g_parts.description, RL::Description(row).c_str());
        measure();
    }
    SetText(g_parts.description, l10n::T("Point at a rule to read what it does."));
    const float strip = tallest + kStripSpareH + 2.f * kStripPadPx;
    U::SetSizeBoxHeight(g_parts.strip, strip);
    U::SetSizeBoxHeight(g_parts.listBox, ListHeight(strip));
}

// The list filled its rows when it was shown: the running world's rules go into them, then they are read and disabled.
void FillRules() {
    RL::ShowRunningRules(g_parts.list);
    g_ruleRows = RL::Rows(g_parts.list);
    RL::MakeReadOnly(g_parts.list, g_ruleRows);
    std::vector<RL::Row> rows;
    if (!RL::ReadRows(g_parts.list, rows)) {
        UE_LOGE("%s: the game's list showed no rows", kTag);
        return;
    }
    SetText(g_parts.changed, ChangedLine(rows));
    RL::WatchHover(g_ruleRows.front(), &OnRuleHovered);
}

}  // namespace

void Install() {
    static bool installed = false;
    if (installed) return;
    installed = true;
    CF::SubscribeServerRows(&OnServerRows);
}

void Open() {
    if (g_open) return;
    if (CF::SessionLayerSide() == CF::SessionSide::None) {
        UE_LOGW("%s: asked for with no session -- not opened", kTag);
        return;
    }
    if (!RL::LoadClass()) return;
    void* const root = Build();
    if (!root) {
        UE_LOGE("%s: the window did not build", kTag);
        Forget();
        return;
    }
    g_root.Set(root);
    SF::Callbacks callbacks;
    callbacks.onKey = &OnKey;
    callbacks.onReleased = &OnReleased;
    g_surface = SF::Show(root, kZOrder, SF::Input::Modal, callbacks);
    if (!SF::IsShown(g_surface)) {
        UE_LOGW("%s: the window could not be shown", kTag);
        SF::Hide(g_surface);
        g_surface = SF::Handle{};
        Forget();
        return;
    }
    g_open = true;
    FillCoop();
    FillRules();
    SizeStrip();
    UE_LOGI("%s: open (%zu co-op lines, %zu rules)", kTag, g_coop.size(), g_ruleRows.size());
}

void Close(const char* why) {
    if (!g_open) return;
    const SF::Handle surface = g_surface;
    g_surface = SF::Handle{};
    Forget();
    SF::Hide(surface);
    UE_LOGI("%s: closed (%s)", kTag, why);
}

}  // namespace ui::world_rules_window
