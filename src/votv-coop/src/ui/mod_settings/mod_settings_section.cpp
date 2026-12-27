// ui/mod_settings/mod_settings_section.cpp -- the sections and their rows: the game's own settings slots in expandable areas of
// ours in the list of our page (mod_settings_page), each row filled from its config row. See ui/mod_settings/mod_settings.h.

#include "ui/mod_settings/mod_settings.h"

#include "mod_settings_combo_width.h"
#include "mod_settings_host_rows.h"
#include "mod_settings_page.h"
#include "mod_settings_part.h"
#include "mod_settings_place.h"
#include "mod_settings_profile.h"

#include "coop/text/utf8_codec.h"
#include "l10n/l10n.h"
#include "ui/mod_settings/mod_settings_calls.h"
#include "ui/native_screen.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/field_io.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine_widget.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_click.h"
#include "ue_wrap/engine/widget_state.h"
#include "ue_wrap/engine/widget_values.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <optional>
#include <string>
#include <vector>

namespace ui::mod_settings {
namespace detail {
namespace {

namespace R  = ue_wrap::reflection;
namespace U  = ue_wrap::umg;
namespace E  = ue_wrap::engine;
namespace NS = ui::native_screen;
namespace P  = ue_wrap::profile;
namespace FIO = ue_wrap::field_io;

constexpr uint8_t kCollapsed = 1, kHitTestInvisible = 3;   // ESlateVisibility

// What a kind is in the slot: its variableType (the page of the slot's widget switcher), the field of the slot that holds the
// control a player presses, and that control's class.
struct Spec {
    int32_t        type;
    const wchar_t* control;
    const wchar_t* controlClass;
};
Spec SpecOf(Kind k) {
    switch (k) {
    case Kind::Check:       return {1, L"CheckBox_vres",    L"CheckBox"};  // deslop: allow raw-string -- a reflected name of the game's own widget, never shown
    case Kind::FloatSlider:
    case Kind::Meter:       return {2, L"slider_v_flo",     L"Slider"};  // deslop: allow raw-string -- a reflected name of the game's own widget, never shown
    case Kind::Combo:       return {5, L"comboBox_dropbox", L"ComboBoxString"};  // deslop: allow raw-string -- a reflected name of the game's own widget, never shown
    case Kind::Text:        return {4, L"textbox",          L"EditableTextBox"};  // deslop: allow raw-string -- a reflected name of the game's own widget, never shown
    case Kind::Picture:
    case Kind::Action:
    case Kind::Info:
    case Kind::Place:       return {3, L"Button_button",    L"Button"};  // deslop: allow raw-string -- a reflected name of the game's own widget, never shown
    }
    return {};
}

// The choices each combo was filled with, so the word its widget holds maps back to the row's token.
std::vector<Option> g_options[kEntryCount];

std::wstring Wide(const char* utf8) { return coop::text::FromUtf8Lossy(utf8); }

// The fields the game's own begin() and set() would fill from its tree. The row's parent is the real screen, so its hover text
// (the description) and its handlers' calls into the screen find an object. A slider's clamp is the game's own, on the integers
// around the range; the stage clamps to the exact range.
bool Configure(const Entry& e, void* row, void* settings) {
    const Spec sp = SpecOf(e.kind);
    bool ok = FIO::WriteIntProperty(row, L"variableIndex", kFreeIndex) && FIO::WriteIntProperty(row, L"variableType", sp.type) &&
              FIO::WriteNameProperty(row, L"specialCase", kSpecialCase) && FIO::WriteObjectProperty(row, L"parent", settings) &&
              FIO::WriteTextProperty(row, L"name", LabelOf(e).c_str()) &&
              FIO::WriteTextProperty(row, L"description", Wide(l10n::T(e.desc)).c_str());
    if (sp.type == SpecOf(Kind::FloatSlider).type)
        ok = ok && FIO::WriteIntProperty(row, L"min", static_cast<int32_t>(std::floor(e.lo))) &&
             FIO::WriteIntProperty(row, L"max", static_cast<int32_t>(std::ceil(e.hi))) &&
             FIO::WriteIntProperty(row, L"decimals", e.decimals);
    return ok;
}

// A section header made the game's own: a section of the screen the area goes into is the donor (`donorMember` of `owner`). The
// header text takes its font, colour, shadow and justification, and the area its arrow brushes and border, so the two cannot be
// told apart. Raw writes: before the area is attached, since UMG bakes them into its Slate widget at attach.
bool CloneSectionHeader(void* owner, const wchar_t* donorMember, void* area, void* header, const char** why) {
    void* donorArea = NS::DonorField(owner, donorMember);
    if (!ExpectClass(donorArea, L"ExpandableArea", donorMember, why)) return false;
    void* donorHeader = NS::DonorField(donorArea, L"HeaderContent");
    if (!donorHeader || R::ClassNameOf(donorHeader) != L"TextBlock") {
        *why = "the game's Misc section has no text block for a header to clone the style from";
        return false;
    }
    bool ok = CloneProp(header, donorHeader, L"Font") && CloneProp(header, donorHeader, L"ColorAndOpacity") &&
              CloneProp(header, donorHeader, L"ShadowOffset") && CloneProp(header, donorHeader, L"ShadowColorAndOpacity");
    const int32_t just = R::FindPropertyOffset(R::ClassOf(header), L"Justification");
    ok = ok && just >= 0 &&
         U::CloneStyle(header, static_cast<size_t>(just), donorHeader, static_cast<size_t>(just), 1, nullptr, 0);
    ok = ok && CloneProp(area, donorArea, L"Style") && CloneProp(area, donorArea, L"BorderBrush");
    if (!ok) {
        *why = "the game's section header style could not be copied (a property missing from the class)";
        return false;
    }
    return true;
}

bool g_actsStage = false;   // the dev red arm: a press stages a value for the act

// An act's button was pressed: the entry whose control it is runs its act.
void OnActionClick(void* widget, void* /*params*/) {
    size_t n = 0;
    const Entry* entries = Entries(n);
    for (size_t i = 0; i < n; ++i)
        if ((entries[i].kind == Kind::Action || entries[i].kind == Kind::Place) && Sec().ctl[i].Is(widget)) {
            if (g_actsStage) PutStaged(i, "1");
            entries[i].press();
            return;
        }
}

// A fact row's value and description, read now; a row with nothing to show is left for the state pass to hide.
void FillInfo(size_t i, const Entry& e, void* row) {
    std::wstring value, description = Wide(l10n::T(e.desc));
    bool& shown = Sec().infoShown[i];
    shown = e.info(value, description);
    if (shown && !(FIO::WriteTextProperty(row, L"buttonText", value.c_str()) &&
                   FIO::WriteTextProperty(row, L"description", description.c_str()) && calls::Void(row, nullptr, L"beginCalc")))
        UE_LOGW("%s: the row %s could not be written", kTag, e.ident);
}

// Where an EditableTextBox's WidgetStyle keeps its font and its foreground colour, as offsets from the box; -1 when not found.
struct BoxStyleAt {
    int32_t font = -1, fore = -1, foreSize = 0;
};
BoxStyleAt StyleOf(void* box) {
    BoxStyleAt at;
    const int32_t style = R::FindPropertyOffset(R::ClassOf(box), L"WidgetStyle");
    if (style < 0) return at;
    for (const auto& f : R::EnumerateStructFields(R::PropertyInnerStruct(R::ClassOf(box), L"WidgetStyle"))) {
        if (::_wcsicmp(f.name.c_str(), L"Font") == 0) at.font = style + f.offset;
        if (::_wcsicmp(f.name.c_str(), L"ForegroundColor") == 0) {
            at.fore = style + f.offset;
            at.foreSize = f.size;
        }
    }
    return at;
}

// A font's size copied from the FSlateFontInfo at `srcOff` of `src` onto the one at `dstOff` of `dst`, and with `face` its face
// too (the font object and the typeface's name). Member by member: the struct also holds a shared pointer, left alone.
bool CloneFont(void* dst, size_t dstOff, void* src, size_t srcOff, bool face) {
    constexpr size_t kNameBytes = 8;   // an FName
    const size_t size = P::off::FSlateFontInfo_Size, name = P::off::FSlateFontInfo_TypefaceFontName;
    bool ok = U::CloneStyle(dst, dstOff + size, src, srcOff + size, sizeof(int32_t), nullptr, 0);
    if (face)
        ok = ok && U::CloneStyle(dst, dstOff, src, srcOff, sizeof(void*), nullptr, 0) &&
             U::CloneStyle(dst, dstOff + name, src, srcOff + name, kNameBytes, nullptr, 0);
    return ok;
}

// The slot's own text box is drawn in a tiny font. It takes the face and size of the field the game itself gives a player to type
// in on this screen (textbox_search), for the typed text and the hint alike, but no size above the row's own label's, which is
// known to fit the row. Its frame stays. Before the row is attached.
bool StyleTextBox(void* settings, void* row, void* box) {
    void* const search = NS::DonorField(settings, L"textbox_search");
    void* const label = NS::DonorField(row, L"textv");
    if (!search || R::ClassNameOf(search) != L"EditableTextBox" || !label || R::ClassNameOf(label) != L"TextBlock") return false;
    const BoxStyleAt from = StyleOf(search), to = StyleOf(box);
    if (from.font < 0 || to.font < 0) return false;
    int32_t searchPx = 0, labelPx = 0;
    std::memcpy(&searchPx, static_cast<uint8_t*>(search) + from.font + P::off::FSlateFontInfo_Size, sizeof(searchPx));
    std::memcpy(&labelPx, static_cast<uint8_t*>(label) + P::off::UTextBlock_Font + P::off::FSlateFontInfo_Size, sizeof(labelPx));
    if (searchPx <= 0 || labelPx <= 0 || !CloneFont(box, to.font, search, from.font, true)) return false;
    if (labelPx < searchPx && !CloneFont(box, to.font, label, P::off::UTextBlock_Font, false)) return false;
    static bool said = false;
    if (!said) {
        said = true;
        UE_LOGI("%s: a text row takes the search field's face at size %d (the search field's %d, the row label's %d)", kTag,
                std::min(searchPx, labelPx), searchPx, labelPx);
    }
    return true;
}

// The box takes the right half of its row, as far left as a drop-down reaches: a description or an address is longer than the
// slot's own box. Only a box that lies on a canvas is moved.
bool WidenTextBox(void* box) {
    void* const canvas = U::WidgetParent(box);
    void* const slot = canvas && R::ClassNameOf(canvas) == L"CanvasPanel" ? NS::SlotOf(box) : nullptr;  // deslop: allow raw-string -- a reflected class name, never shown
    const float anchors[4] = {0.5f, 0.f, 1.f, 0.f};
    const float place[4] = {0.f, 0.f, 0.f, 32.f};   // no inset; the drop-down's own height
    const float align[2] = {0.f, 0.f};
    const bool autoSize = false;
    return slot && U::CallOneValue(slot, L"CanvasPanelSlot", L"SetAnchors", anchors, sizeof(anchors)) &&
           U::CallOneValue(slot, L"CanvasPanelSlot", L"SetOffsets", place, sizeof(place)) &&
           U::CallOneValue(slot, L"CanvasPanelSlot", L"SetAlignment", align, sizeof(align)) &&
           U::CallOneValue(slot, L"CanvasPanelSlot", L"SetAutoSize", &autoSize, sizeof(autoSize));
}

// A text row's grey words while its box is empty, in the language in use.
bool SetHint(const Entry& e, void* box) {
    // deslop: allow raw-string -- a reflected name of the game's own widget, never shown
    return !e.hint || calls::SetText(box, L"EditableTextBox", L"SetHintText", L"InText",
                                     Wide(l10n::Tc(kHintCtx, e.hint)).c_str());
}

// A text row made readable. A part that cannot be done is warned once, and that part of the row stays as the game made it.
void ShapeTextRow(const Entry& e, void* settings, void* row, void* box) {
    const bool font = StyleTextBox(settings, row, box);
    const bool wide = WidenTextBox(box);
    const bool hinted = SetHint(e, box);
    static bool said = false;
    if ((!font || !wide || !hinted) && !said) {
        said = true;
        UE_LOGW("%s: the row %s's box could not take %s%s%s", kTag, NameOf(e), font ? "" : "the search field's font ",
                wide ? "" : "its width ", hinted ? "" : "its hint");
    }
}

// What only an act, a fact or a meter needs once its row stands: an act's button answers a press, a fact's is bare text (the
// button drawn clear), and a meter is only looked at.
bool BuildValueless(const Entry& e, void* row, void* ctl, const char** why) {
    if ((e.kind == Kind::Action || e.kind == Kind::Place) && !ue_wrap::widget_click::BindClicked(ctl, &OnActionClick)) {
        *why = "an act row's click could not be bound";
        return false;
    }
    if (e.kind == Kind::Info && !U::SetButtonBackground(ctl, ue_wrap::FLinearColor{0.f, 0.f, 0.f, 0.f})) {
        *why = "a fact row's button could not be drawn clear";
        return false;
    }
    // Neither the handle nor the value box, which can be typed into, takes the pointer; the slot does, for its description.
    if (e.kind == Kind::Meter && !(E::SetWidgetVisibility(ctl, kHitTestInvisible) &&
                                   E::SetWidgetVisibility(NS::DonorField(row, L"textbox_value"), kHitTestInvisible))) {
        *why = "a meter row's slider could not be closed to the pointer";
        return false;
    }
    return true;
}

// One row of the table, made, configured, given its range and attached to its section's body.
bool MakeRow(size_t i, const Entry& e, void* settings, void* body, ChangedFn changed, const char** why) {
    Section& sec = Sec();
    const Spec sp = SpecOf(e.kind);
    void* row = CreateWidget(settings, L"uicomp_settingsSlot_C");
    if (!ExpectClass(row, L"uicomp_settingsSlot_C", L"new settings row", why)) return false;
    void* ctl = NS::DonorField(row, sp.control);
    if (!ExpectClass(ctl, sp.controlClass, sp.control, why)) return false;
    if (e.kind == Kind::Combo && !combo_width::Reshape(ctl, why)) return false;
    bool ok = Configure(e, row, settings);
    if (sp.type == SpecOf(Kind::FloatSlider).type)
        ok = ok && calls::SetFloat(ctl, L"Slider", L"SetMinValue", L"InValue", static_cast<float>(e.lo)) &&
             calls::SetFloat(ctl, L"Slider", L"SetMaxValue", L"InValue", static_cast<float>(e.hi));
    if (e.button) ok = ok && FIO::WriteTextProperty(row, L"buttonText", Wide(l10n::T(e.button)).c_str());
    if (e.kind == Kind::Info && !StyleValueText(row, NS::DonorField(row, L"text_button"), why)) return false;
    if (e.kind == Kind::Text) ShapeTextRow(e, settings, row, ctl);
    // beginCalc is the row's own Construct step: the label, the switcher's page, the value box's visibility.
    if (!ok || !calls::Void(row, nullptr, L"beginCalc") ||
        !(e.kind == Kind::Picture ? profile::AttachPicture(body, row) : U::AddChild(body, row) != nullptr)) {
        *why = "a row's fields could not be set or the row could not be attached";
        return false;
    }
    sec.row[i].Set(row);
    sec.ctl[i].Set(ctl);
    sec.why[i] = nullptr;   // a new widget holds the row's own text
    sec.about[i].clear();
    if (e.kind == Kind::Place) {
        void* const value = place::MakeValue(row);
        if (value && !StyleValueText(row, value, why)) return false;
        if (!value || !place::AttachValue(i, row, value)) {
            *why = "a folder row's value could not be made or placed beside its button";
            return false;
        }
    }
    if (!HasValue(e)) return BuildValueless(e, row, ctl, why);
    return e.kind != Kind::Picture || profile::BuildPicture(i, e, row, ctl, changed, why);
}

// The line of words at the head of a section's body: made empty, collapsed and wrapping; the state pass shows it with its text.
bool MakeHead(int s, void* body, const char** why) {
    void* const text = NS::Spawn(L"TextBlock", body);
    if (!text || !U::StyleTextBlock(text, 14, NS::Text(), 0, U::FontFace::Ui) || !U::SetAutoWrapText(text, true) ||
        !E::SetWidgetVisibility(text, kCollapsed) || !U::AddChild(body, text)) {
        *why = "a section's head line could not be made";
        return false;
    }
    Sec().head[s].Set(text);
    return true;
}

// One section: the area, its header and body spawned, styled like the game's, filled with its rows and attached to the scroll box.
bool MakeSection(int s, void* settings, void* scroll, ChangedFn changed, const char** why) {
    Section& sec = Sec();
    size_t n = 0, nSections = 0;
    const Entry* entries = Entries(n);
    const SectionInfo* sections = Sections(nSections);
    Area a;
    if (!BeginArea(settings, L"EA_misc", scroll, Wide(l10n::Tc(kSectionCtx, sections[s].header)), a, why)) return false;
    if (sections[s].head && !MakeHead(s, a.body, why)) return false;
    for (size_t i = 0; i < n; ++i) {
        if (entries[i].section != s) continue;
        if (!MakeRow(i, entries[i], settings, a.body, changed, why)) return false;
        if (!part::AfterRow(i, settings, a.body, why)) return false;   // the Copy to Custom row follows the style row
    }
    if (!part::EndSection(s, settings, a.body, why)) return false;   // the preview closes the Nameplates section
    if (!EndArea(scroll, a, why)) return false;
    sec.area[s].Set(a.area);
    return true;
}

// A build that failed leaves nothing behind: the areas already attached to the scroll box come off it, our page's list and button
// with them, and the section forgets its objects, so the next press builds all of it again. A section that failed before its own
// attach was never in the tree, and its widgets are the engine's to collect.
void Unmake(void* scroll) {
    Section& sec = Sec();
    for (int s = 0; s < kSectionCount; ++s)
        if (void* area = sec.area[s].Get()) U::RemoveChild(scroll, area);
    page::Remove();
    sec = Section();
    profile::OnUnmade();
    part::Unmade();
}

// The widget's range for a slider, and its value box in step with the value: the slot's own upd() rounds the slider to its decimals
// and writes the value box, and writes the game's settingsCopy only for an index no row of ours has.
void FillSlider(const Entry& e, void* row, void* ctl, double v) {
    calls::SetFloat(ctl, L"Slider", L"SetValue", L"InValue", static_cast<float>(std::clamp(v, e.lo, e.hi)));
    calls::Void(row, nullptr, L"upd");
}

// A combo cleared and given its choices again, the current one selected. A value the list does not name (a device that is gone, a
// locale file removed) is added as a choice of its own, so the widget never shows something the row does not hold.
void FillCombo(size_t i, const Entry& e, void* ctl, const std::string& token) {
    std::vector<Option>& opts = g_options[i];
    opts.clear();
    e.options(opts);
    const bool known = std::any_of(opts.begin(), opts.end(), [&](const Option& o) { return o.token == token; });
    if (!known && !token.empty()) opts.push_back({token, Wide(token.c_str())});
    combo_width::Fit(ctl, opts);
    calls::Void(ctl, L"ComboBoxString", L"ClearOptions");
    std::wstring current;
    for (const Option& o : opts) {
        calls::SetString(ctl, L"ComboBoxString", L"AddOption", L"Option", o.label.c_str());
        if (o.token == token) current = o.label;
    }
    if (known || !token.empty()) calls::SetString(ctl, L"ComboBoxString", L"SetSelectedOption", L"Option", current.c_str());
    DescribeShown(i, token);
}

void FillPlace(size_t i, const Entry& e) {
    std::wstring value;
    Sec().about[i].clear();
    e.info(value, Sec().about[i]);
    DescribeRow(i, e);
    if (void* const text = place::ValueOf(i)) E::SetWidgetText(text, value.c_str());
}

// One standing row's words written again: its name and description, an act's button, a combo's choices, a fact's value and the
// skin's label. What the widget holds stays.
void RelabelEntry(size_t i, const Entry& e) {
    Section& sec = Sec();
    void* const row = sec.row[i].Get();
    void* const ctl = sec.ctl[i].Get();
    if (!row || !ctl) return;
    std::string token;   // a combo's selection, read while its choices still read as they were filled
    const bool combo = e.kind == Kind::Combo && WidgetToken(i, token);
    sec.about[i].clear();   // the combo's refill below says it again in the new language
    bool ok = FIO::WriteTextProperty(row, L"name", LabelOf(e).c_str()) && DescribeRow(i, e);
    if (e.button) ok = ok && FIO::WriteTextProperty(row, L"buttonText", Wide(l10n::T(e.button)).c_str());
    if (!ok || !calls::Void(row, nullptr, L"beginCalc")) UE_LOGW("%s: the row %s could not be relabelled", kTag, NameOf(e));
    // beginCalc shows a slider row's value box again, which a meter keeps closed to the pointer.
    if (e.kind == Kind::Meter) E::SetWidgetVisibility(NS::DonorField(row, L"textbox_value"), kHitTestInvisible);
    if (combo) FillCombo(i, e, ctl, token);
    if (e.kind == Kind::Info) FillInfo(i, e, row);
    if (e.kind == Kind::Text) SetHint(e, ctl);
    // beginCalc wrote over the skin's label.
    if (e.kind == Kind::Picture) profile::FillPicture(i, profile::PictureToken(i));
    if (e.kind == Kind::Place) FillPlace(i, e);
}

}  // namespace

// A value written as text (a fact's, a folder's) takes the size and the colour of the value a slider row shows, read off this
// row's own value box (the slot holds one on every page, collapsed on this one). Raw copies: before the text is attached.
bool StyleValueText(void* row, void* text, const char** why) {
    void* const box = NS::DonorField(row, L"textbox_value");
    if (!ExpectClass(text, L"TextBlock", L"text_button", why) || !ExpectClass(box, L"EditableTextBox", L"textbox_value", why))
        return false;
    const BoxStyleAt from = StyleOf(box);
    const int32_t colour = R::FindPropertyOffset(R::ClassOf(text), L"ColorAndOpacity");
    const int32_t colourSize = R::StructSize(R::PropertyInnerStruct(R::ClassOf(text), L"ColorAndOpacity"));
    if (colour < 0 || from.font < 0 || from.fore < 0 || colourSize <= 0 || colourSize != from.foreSize ||
        !CloneFont(text, P::off::UTextBlock_Font, box, from.font, false) ||
        !U::CloneStyle(text, colour, box, from.fore, from.foreSize, nullptr, 0)) {
        *why = "a row's value could not take the size and colour of a slider's value";
        return false;
    }
    return true;
}

size_t EntryNamed(const char* ident) {
    size_t n = 0;
    const Entry* entries = Entries(n);
    size_t i = 0;
    while (i < n && (!entries[i].ident || std::strcmp(entries[i].ident, ident) != 0)) ++i;
    return i;
}

void DescribeShown(size_t i, const std::string& token) {
    size_t n = 0;
    const Entry* entries = Entries(n);
    if (i >= n || !Sec().row[i].Get()) return;
    for (const Option& o : g_options[i]) {
        if (o.token != token) continue;
        if (o.about == Sec().about[i]) return;
        Sec().about[i] = o.about;
        if (!DescribeRow(i, entries[i])) UE_LOGW("%s: the row %s's description could not be written", kTag, NameOf(entries[i]));
        return;
    }
}

std::wstring LabelOf(const Entry& e) {
    size_t n = 0;
    const size_t i = static_cast<size_t>(&e - Entries(n));
    std::wstring label = Wide(e.labelCtx ? l10n::Tc(e.labelCtx, e.label) : l10n::T(e.label));
    if (i >= n) return label;
    const Section& sec = Sec();
    if (sec.everyone[i]) label += L" " + Wide(l10n::T(host_rows::ForEveryoneWords()));
    if (!sec.nowShown[i].empty()) {
        char now[160];
        if (l10n::Fmt(now, sizeof(now), l10n::T(host_rows::NowWords()), sec.nowShown[i].c_str()) >= 0) label += L" " + Wide(now);
    }
    return label;
}

void RelabelRow(size_t i) {
    size_t n = 0;
    const Entry* entries = Entries(n);
    if (i < n) RelabelEntry(i, entries[i]);
}

// A widget of a Blueprint class made the way the game's own tree makes one; null when it was not.
void* CreateWidget(void* owner, const wchar_t* className) {
    void* cls = R::FindClass(className);
    void* wbl = R::FindClassDefaultObject(L"WidgetBlueprintLibrary");
    void* fn = wbl ? R::FindFunction(R::ClassOf(wbl), L"Create") : nullptr;
    if (!cls || !fn) return nullptr;
    ue_wrap::ParamFrame f(fn);
    void* noPlayer = nullptr;
    if (!f.valid() || !f.Set(L"WorldContextObject", owner) || !f.Set(L"WidgetType", cls) ||
        !f.Set(L"OwningPlayer", noPlayer) || !ue_wrap::Call(wbl, f))
        return nullptr;
    return f.Get<void*>(L"ReturnValue");
}

bool BeginArea(void* donorOwner, const wchar_t* donorMember, void* scroll, const std::wstring& title, Area& out, const char** why) {
    out.area = NS::Spawn(L"ExpandableArea", scroll);
    out.header = out.area ? NS::Spawn(L"TextBlock", out.area) : nullptr;
    out.body = out.area ? NS::Spawn(L"VerticalBox", out.area) : nullptr;
    if (!out.area || !out.header || !out.body) {
        *why = "the expandable area, its header or its body could not be made";
        return false;
    }
    if (!CloneSectionHeader(donorOwner, donorMember, out.area, out.header, why)) return false;
    E::SetWidgetText(out.header, title.c_str());
    return true;
}

bool EndArea(void* scroll, const Area& a, const char** why) {
    // The area builds its Slate from these two fields when it is attached, so they are set first.
    if (!FIO::WriteObjectProperty(a.area, L"HeaderContent", a.header) || !FIO::WriteObjectProperty(a.area, L"BodyContent", a.body) ||
        !U::AddChild(scroll, a.area)) {
        *why = "an area's header and body could not be set or the area attached";
        return false;
    }
    calls::SetBool(a.area, L"ExpandableArea", L"SetIsExpanded", L"IsExpanded", true);
    return true;
}

bool Make(void* settings, ChangedFn changed, void (*shown)(), const char** why) {
    Section& sec = Sec();
    void* const scroll = page::MakeList(settings, why);
    if (!scroll) return false;
    for (int s = 0; s < kSectionCount; ++s)
        if (!MakeSection(s, settings, scroll, changed, why)) {
            Unmake(scroll);
            return false;
        }
    if (!page::AddButton(settings, shown, why)) {
        Unmake(scroll);
        return false;
    }
    sec.settings.Set(settings);
    sec.built = true;
    UE_LOGI("%s: BUILT %d sections, %zu rows in %p", kTag, static_cast<int>(kSectionCount), static_cast<size_t>(kEntryCount),
            settings);
    return true;
}

void Relabel() {
    Section& sec = Sec();
    if (!sec.built || !sec.settings.Get()) return;
    size_t n = 0, nSections = 0;
    const Entry* entries = Entries(n);
    const SectionInfo* sections = Sections(nSections);
    for (int s = 0; s < kSectionCount; ++s)
        if (void* const header = AreaHeader(sec.area[s].Get()))
            E::SetWidgetText(header, Wide(l10n::Tc(kSectionCtx, sections[s].header)).c_str());
    for (size_t i = 0; i < n; ++i) RelabelEntry(i, entries[i]);
    part::Relabel();
    page::Relabel();
    std::fill(std::begin(sec.filterKnown), std::end(sec.filterKnown), false);   // the search matches on the labels
}

void Fill(size_t i) {
    size_t n = 0;
    const Entry* entries = Entries(n);
    if (i >= n) return;
    const Entry& e = entries[i];
    if (HasValue(e)) FillToken(i, e.read());
    else if (e.kind == Kind::Meter) FillMeter(i, true);
    else if (e.kind == Kind::Place) FillPlace(i, e);
    else if (void* const row = e.kind == Kind::Info ? Sec().row[i].Get() : nullptr) FillInfo(i, e, row);
}

void FillToken(size_t i, const std::string& token) {
    size_t n = 0;
    const Entry* entries = Entries(n);
    Section& sec = Sec();
    void* row = i < n ? sec.row[i].Get() : nullptr;
    void* ctl = i < n ? sec.ctl[i].Get() : nullptr;
    if (!row || !ctl) return;
    const Entry& e = entries[i];
    switch (e.kind) {
    case Kind::Check:
        calls::SetBool(ctl, L"CheckBox", L"SetIsChecked", L"InIsChecked", token == "1");
        break;
    case Kind::FloatSlider:
        FillSlider(e, row, ctl, std::strtod(token.c_str(), nullptr));
        break;
    case Kind::Combo:
        FillCombo(i, e, ctl, token);
        break;
    case Kind::Text:
        calls::SetText(ctl, L"EditableTextBox", L"SetText", L"InText", Wide(token.c_str()).c_str());  // deslop: allow raw-string -- a reflected name of the game's own widget, never shown
        sec.textFilled[i] = token;
        sec.textSeen[i] = true;
        break;
    case Kind::Picture:
        profile::FillPicture(i, token);
        break;
    case Kind::Action:
    case Kind::Info:
    case Kind::Place:
    case Kind::Meter:
        break;   // no value to put there
    }
}

void FillMeter(size_t i, bool always) {
    size_t n = 0;
    const Entry* entries = Entries(n);
    Section& sec = Sec();
    void* const row = i < n ? sec.row[i].Get() : nullptr;
    void* const ctl = i < n ? sec.ctl[i].Get() : nullptr;
    if (!row || !ctl) return;
    const Entry& e = entries[i];
    const float v = std::clamp(e.level(), static_cast<float>(e.lo), static_cast<float>(e.hi));
    if (!always && std::fabs(v - sec.meterAt[i]) < 0.5f) return;
    sec.meterAt[i] = v;
    FillSlider(e, row, ctl, v);
}

void FillAll() {
    for (size_t i = 0; i < kEntryCount; ++i) Fill(i);
    part::Filled();   // the Copy button and the preview follow what the rows now hold
}

bool WidgetToken(size_t i, std::string& out) {
    size_t n = 0;
    const Entry* entries = Entries(n);
    void* ctl = i < n ? Sec().ctl[i].Get() : nullptr;
    if (!ctl) return false;
    const Entry& e = entries[i];
    char buf[48];
    switch (e.kind) {
    case Kind::Check: {
        bool v = false;
        if (!calls::GetBool(ctl, L"CheckBox", L"IsChecked", v)) return false;
        out = v ? "1" : "0";
        return true;
    }
    case Kind::FloatSlider: {
        float v = 0.f;
        if (!calls::GetFloat(ctl, L"Slider", L"GetValue", v)) return false;
        const double c = std::clamp(static_cast<double>(v), e.lo, e.hi);
        std::snprintf(buf, sizeof(buf), "%.*f", e.decimals, c);
        out = buf;
        return true;
    }
    case Kind::Combo: {
        std::wstring label;
        if (!calls::GetString(ctl, L"ComboBoxString", L"GetSelectedOption", label)) return false;
        for (const Option& o : g_options[i])
            if (o.label == label) {
                out = o.token;
                return true;
            }
        return false;
    }
    case Kind::Text: {
        std::wstring text;
        if (!calls::GetText(ctl, L"EditableTextBox", L"GetText", text)) return false;
        out = coop::text::ToUtf8(text);
        return true;
    }
    case Kind::Picture:
        out = profile::PictureToken(i);
        return !out.empty();
    case Kind::Action:
    case Kind::Info:
    case Kind::Place:
    case Kind::Meter:
        return false;
    }
    return false;
}

int RowOfSlot(void* slot) {
    const Section& sec = Sec();
    for (size_t i = 0; i < kEntryCount; ++i)
        if (sec.row[i].Is(slot)) return static_cast<int>(i);
    return -1;
}

}  // namespace detail

void* Screen() { return Built() ? detail::Sec().settings.Get() : nullptr; }
void* Scroll() { return Built() ? detail::Sec().scroll.Get() : nullptr; }

void* Control(const coop::config_registry::Row* row, size_t nth) {
    size_t n = 0;
    const detail::Entry* entries = detail::Entries(n);
    for (size_t i = 0; i < n; ++i)
        if (detail::HasValue(entries[i]) && entries[i].row == row && nth-- == 0) return detail::Sec().ctl[i].Get();
    return nullptr;
}

void* RowWidget(const coop::config_registry::Row* row, size_t nth) {
    size_t n = 0;
    const detail::Entry* entries = detail::Entries(n);
    for (size_t i = 0; i < n; ++i)
        if (detail::HasValue(entries[i]) && entries[i].row == row && nth-- == 0) return detail::Sec().row[i].Get();
    return nullptr;
}

void* NamedControl(const char* ident) {
    const size_t i = detail::EntryNamed(ident);
    return i < detail::kEntryCount ? detail::Sec().ctl[i].Get() : nullptr;
}

void* NamedRow(const char* ident) {
    const size_t i = detail::EntryNamed(ident);
    return i < detail::kEntryCount ? detail::Sec().row[i].Get() : nullptr;
}

bool NamedStaged(const char* ident) {
    const size_t i = detail::EntryNamed(ident);
    return i < detail::kEntryCount && detail::HasStaged(i);
}

void DevActsStage(bool on) { detail::g_actsStage = on; }

bool ExpandAreaOf(const coop::config_registry::Row* row) {
    size_t n = 0;
    const detail::Entry* entries = detail::Entries(n);
    for (size_t i = 0; i < n; ++i)
        if (detail::HasValue(entries[i]) && entries[i].row == row) {
            void* const area = detail::Sec().area[entries[i].section].Get();
            return area && calls::SetBool(area, L"ExpandableArea", L"SetIsExpanded", L"IsExpanded", true);
        }
    return false;
}

bool WidgetValue(const coop::config_registry::Row* row, std::string& token, size_t nth) {
    size_t n = 0;
    const detail::Entry* entries = detail::Entries(n);
    for (size_t i = 0; i < n; ++i)
        if (detail::HasValue(entries[i]) && entries[i].row == row && nth-- == 0) return detail::WidgetToken(i, token);
    return false;
}

size_t SectionCount() { return static_cast<size_t>(detail::kSectionCount); }

std::string SectionTitle(size_t section) {
    size_t n = 0;
    const detail::SectionInfo* sections = detail::Sections(n);
    return section < n ? std::string(l10n::Tc(detail::kSectionCtx, sections[section].header)) : std::string();
}

void* SectionHeader(size_t section) {
    return section < SectionCount() ? detail::AreaHeader(detail::Sec().area[section].Get()) : nullptr;
}

void* SectionArea(size_t section) { return section < SectionCount() ? detail::Sec().area[section].Get() : nullptr; }

const char* SectionEnglish(size_t section) {
    size_t n = 0;
    const detail::SectionInfo* sections = detail::Sections(n);
    return section < n ? sections[section].header : "";
}

bool SectionAreaShown(size_t section) {
    if (section >= SectionCount()) return false;
    const std::optional<uint8_t> v = ue_wrap::umg::WidgetVisibility(detail::Sec().area[section].Get());
    return v && *v != 1 && *v != 2;   // ESlateVisibility Collapsed, Hidden
}

int SectionOf(const coop::config_registry::Row* row) {
    size_t n = 0;
    const detail::Entry* entries = detail::Entries(n);
    for (size_t i = 0; i < n; ++i)
        if (detail::HasValue(entries[i]) && entries[i].row == row) return entries[i].section;
    return -1;
}

void* SectionHead(size_t section) { return section < SectionCount() ? detail::Sec().head[section].Get() : nullptr; }

std::vector<LiveRow> DevRows() {
    size_t n = 0;
    const detail::Entry* entries = detail::Entries(n);
    std::vector<LiveRow> out;
    out.reserve(n);
    for (size_t i = 0; i < n; ++i) {
        void* const slot = detail::Sec().row[i].Get();
        if (!slot || !entries[i].row) continue;   // DevRows' judges are of the config rows' values
        const std::optional<uint8_t> vis = ue_wrap::umg::WidgetVisibility(slot);
        const std::optional<bool> enabled = ue_wrap::umg::WidgetIsEnabled(detail::Sec().ctl[i].Get());
        out.push_back({entries[i].row, i, vis && *vis != 1 && *vis != 2, enabled && *enabled});   // ESlateVisibility Collapsed, Hidden
    }
    return out;
}

std::vector<Placed> DevTableOrder() {
    size_t n = 0;
    const detail::Entry* entries = detail::Entries(n);
    std::vector<Placed> out;
    out.reserve(n);
    for (int s = 0; s < detail::kSectionCount; ++s)
        for (size_t i = 0; i < n; ++i)
            if (entries[i].section == s) out.push_back({s, detail::NameOf(entries[i])});
    return out;
}

std::vector<Placed> DevScreenOrder() {
    size_t n = 0;
    const detail::Entry* entries = detail::Entries(n);
    detail::Section& sec = detail::Sec();
    std::vector<Placed> out;
    void* const scroll = sec.scroll.Get();
    if (!sec.built || !scroll) return out;
    // The widget that stands in a body for each entry: a picture row stands in a size box of its own.
    std::vector<void*> node(n, nullptr);
    for (size_t i = 0; i < n; ++i) {
        void* const row = sec.row[i].Get();
        node[i] = row && entries[i].kind == detail::Kind::Picture ? ue_wrap::umg::WidgetParent(row) : row;
    }
    const int32_t areas = ue_wrap::umg::ChildCount(scroll);
    for (int32_t a = 0; a < areas; ++a) {
        void* const area = ue_wrap::umg::ChildAt(scroll, a);
        int s = 0;
        while (s < detail::kSectionCount && !sec.area[s].Is(area)) ++s;
        if (s == detail::kSectionCount) continue;   // a section of the game's own
        void* const body = ui::native_screen::DonorField(area, L"BodyContent");
        const int32_t children = body ? ue_wrap::umg::ChildCount(body) : 0;
        for (int32_t k = 0; k < children; ++k) {
            void* const child = ue_wrap::umg::ChildAt(body, k);
            for (size_t i = 0; i < n; ++i)
                if (node[i] && node[i] == child) out.push_back({s, detail::NameOf(entries[i])});
        }
    }
    return out;
}

bool SectionAreaExpanded(size_t section) {
    return section < SectionCount() && detail::AreaExpanded(detail::Sec().area[section].Get());
}

}  // namespace ui::mod_settings
