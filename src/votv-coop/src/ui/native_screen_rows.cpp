// ui/native_screen_rows.cpp -- see ui/native_screen_rows.h.

#include "ui/native_screen_rows.h"

#include "ui/native_screen.h"
#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine_widget.h"
#include "ue_wrap/engine/save_slots_screen.h"
#include "ue_wrap/engine/umg_build.h"

#include <cstring>

namespace ui::native_screen_rows {
namespace {

namespace NS  = ui::native_screen;
namespace R   = ue_wrap::reflection;
namespace SSS = ue_wrap::save_slots_screen;
namespace U   = ue_wrap::umg;
namespace P   = ue_wrap::profile;

// A SizeBox of one fixed height holding `content`, in `column` (a VerticalBox), full width. Null when it did not spawn.
void* FixedHeight(void* column, void* content, float heightPx) {
    void* const box = NS::Spawn(L"SizeBox", column);
    if (!box || !content) return nullptr;
    U::SetSizeBoxHeight(box, heightPx);
    U::SetContent(box, content);
    NS::AddVFill(column, box, 0.f, NS::kFill, NS::kTop);
    return box;
}

// The flat frame's width when the game's border brush is not there (the kit's fallback, as the other windows' sections).
constexpr float kFlatBorderPx = 2.f;

// The value button's box: the light grey of the game's combo (the scrollbar thumb's #D4D4D4, the palette's one light grey)
// with the answer centred in dark text.
constexpr int32_t kComboTextPx = 14;

constexpr const wchar_t* kCheckedPath   = L"/Game/textures/ui/ui_checkbox_check.ui_checkbox_check";
constexpr const wchar_t* kUncheckedPath = L"/Game/textures/ui/ui_checkbox_uncheck.ui_checkbox_uncheck";

// The drop-down of the game's Start game screen (ui_saveSlots): the look ours takes.
constexpr const wchar_t* kDonorCombo = L"cbox_sboxLevel";

// Where the Slate brushes and sounds of the struct `type` stand, from `base`, walked down through its struct members by the
// engine's own field list: what a whole-value copy of a style has to clean, since their unreflected handles are not the copy's.
bool FindSlateParts(void* type, size_t base, std::vector<size_t>& brushes, std::vector<size_t>& sounds) {
    for (const R::StructFieldInfo& f : R::EnumerateStructFields(type)) {
        int32_t at = -1;
        std::wstring kind;
        if (!R::PropertyOffsetAndClass(type, f.name.c_str(), at, kind)) return false;
        if (kind != L"StructProperty") continue;
        void* const inner = R::PropertyInnerStruct(type, f.name.c_str());
        if (!inner) return false;
        const std::wstring name = R::ToString(R::NameOf(inner));
        const size_t here = base + static_cast<size_t>(f.offset);
        if (name == L"SlateBrush") brushes.push_back(here);
        else if (name == L"SlateSound") sounds.push_back(here);
        else if (!FindSlateParts(inner, here, brushes, sounds)) return false;
    }
    return true;
}

// The struct property `prop` of `donor` copied whole onto the same property of `combo`, brush handles and sound caches zeroed.
bool CopyStyle(void* combo, void* donor, const wchar_t* prop) {
    void* const cls = R::ClassOf(combo);
    const int32_t off = R::FindPropertyOffset(cls, prop);
    void* const type = R::PropertyInnerStruct(cls, prop);
    const int32_t size = type ? R::StructSize(type) : 0;
    if (off < 0 || size <= 0 || R::FindPropertyOffset(R::ClassOf(donor), prop) != off) return false;
    std::vector<size_t> brushes, sounds;
    if (!FindSlateParts(type, 0, brushes, sounds)) return false;
    if (!U::CloneStyle(combo, static_cast<size_t>(off), donor, static_cast<size_t>(off), static_cast<size_t>(size),
                       brushes.data(), static_cast<int>(brushes.size())))
        return false;
    for (const size_t s : sounds)
        std::memset(static_cast<uint8_t*>(combo) + off + s + P::off::FSlateSound_CacheStart, 0,
                    P::off::FSlateSound_Size - P::off::FSlateSound_CacheStart);
    return true;
}

// The font copied member by member: the struct also holds a shared pointer of its own, left as the new widget has it.
bool CopyFont(void* combo, void* donor) {
    void* const cls = R::ClassOf(combo);
    const int32_t off = R::FindPropertyOffset(cls, L"Font");
    void* const type = R::PropertyInnerStruct(cls, L"Font");
    if (off < 0 || !type || R::FindPropertyOffset(R::ClassOf(donor), L"Font") != off) return false;
    bool ok = true;
    for (const R::StructFieldInfo& f : R::EnumerateStructFields(type))
        ok = U::CloneStyle(combo, static_cast<size_t>(off + f.offset), donor, static_cast<size_t>(off + f.offset),
                           static_cast<size_t>(f.size), nullptr, 0) && ok;
    return ok;
}

// Gives `combo` the look of the game's own drop-down. A donor that is not there leaves the engine's default look.
void CopyGameLook(void* combo) {
    void* const screen = SSS::MainMenuScreen();
    void* const donor = screen ? NS::DonorField(screen, kDonorCombo) : nullptr;
    // deslop: allow raw-string -- a class name the reflection compares, never shown
    bool ok = donor && R::ClassNameOf(donor) == L"ComboBoxString";
    if (ok) {
        for (const wchar_t* prop : {L"WidgetStyle", L"ItemStyle", L"ForegroundColor", L"ContentPadding"})
            ok = CopyStyle(combo, donor, prop) && ok;
        ok = CopyFont(combo, donor) && ok;
    }
    if (!ok) UE_LOGW("native_screen_rows: the game's drop-down %ls could not be copied -- the default look is drawn", kDonorCombo);
}

// A ComboBoxString function by name; null, logged, when it did not resolve.
void* ComboFn(const wchar_t* name) {
    void* const cls = R::FindClass(L"ComboBoxString");
    void* const fn = cls ? R::FindFunction(cls, name) : nullptr;
    if (!fn) UE_LOGW("native_screen_rows: ComboBoxString::%ls did not resolve", name);
    return fn;
}

bool AddOption(void* combo, const std::wstring& label) {
    void* const fn = ComboFn(L"AddOption");
    if (!fn) return false;
    ue_wrap::ParamFrame f(fn);
    // The function copies the string it reads, so it stands in our buffer for the call (ue_wrap/core/fstring_utils.h).
    std::wstring text = label;
    const int32_t num = static_cast<int32_t>(text.size()) + 1;
    const R::FString s{text.data(), num, num};
    return f.SetRaw(L"Option", &s, static_cast<int32_t>(sizeof(s))) && ue_wrap::Call(combo, f);
}

}  // namespace

// #7C7C7C, the game's divider (docs/votv-ui-style.md, Settings).
void* AddDivider(void* column) {
    void* const line = NS::Spawn(L"Image", column);
    if (!line) return nullptr;
    U::SetImageTintRaw(line, NS::Srgb(0x7C, 0x7C, 0x7C));
    return FixedHeight(column, line, kDividerPx);
}

void* BuildSection(void* parent, const wchar_t* title) {
    void* const box = NS::AddFramedBox(parent, NS::Panel(), kFlatBorderPx);
    void* const col = box ? NS::Spawn(L"VerticalBox", box) : nullptr;
    if (!box || !col) return nullptr;
    if (void* s = U::AddChild(box, col)) {
        U::SetSlotAlign(s, P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign, NS::kFill, NS::kTop);
        NS::SetSlotPadding(s, P::off::UOverlaySlot_Padding, 10.f, 8.f, 10.f, 8.f);
    }
    if (title) NS::AddText(col, title, 18, NS::Accent(), NS::kJustLeft, 0.f);
    NS::AddVFill(parent, box, 0.f, NS::kFill, NS::kTop);
    return col;
}

bool BuildRow(void* section, const wchar_t* label, Row& out) {
    void* const hbox = NS::Spawn(L"HorizontalBox", section);
    if (!hbox || !FixedHeight(section, hbox, kRowPx)) return false;
    // The label takes the slack, so the control sits at the right edge.
    out.label = NS::AddText(hbox, label, 16, NS::Accent(), NS::kJustLeft, 1.f);
    out.controls = hbox;
    AddDivider(section);
    return out.label != nullptr;
}

void* BuildValueButton(const Row& row, const wchar_t* text, float width) {
    if (!row.controls) return nullptr;
    void* const box = NS::Spawn(L"SizeBox", row.controls);
    void* const btn = box ? NS::Spawn(P::name::ButtonClass, box) : nullptr;
    void* const face = btn ? NS::AddFramedBox(btn, NS::Srgb(0xD4, 0xD4, 0xD4), kFlatBorderPx) : nullptr;
    void* const line = face ? NS::Spawn(L"HorizontalBox", face) : nullptr;
    // No arrow: a click flips to the next answer, and an arrow would promise a list. The menu font has no U+25BE either (rig hsB5).
    void* const answer = line ? NS::AddText(line, text, kComboTextPx, NS::Black(), NS::kJustCenter, 1.f) : nullptr;
    if (!answer) return nullptr;
    if (void* s = U::AddChild(face, line)) {
        U::SetSlotAlign(s, P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign, NS::kFill, NS::kCenter);
        NS::SetSlotPadding(s, P::off::UOverlaySlot_Padding, 6.f, 0.f, 6.f, 0.f);
    }
    if (!U::WrapFlat(btn, face)) return nullptr;
    U::SetSizeBoxWidth(box, width);
    U::SetSizeBoxHeight(box, kComboH);
    U::SetContent(box, btn);
    NS::AddHFill(row.controls, box, 0.f, NS::kRight, NS::kCenter);
    return btn;
}

void* ValueTextBlock(void* valueButton) {
    // The button's one child is the framed box, whose content is the line holding the answer.
    NS::FramedParts parts;
    if (!NS::FramedBoxParts(U::ChildAt(valueButton, 0), parts) || !parts.content) return nullptr;
    return U::ChildAt(parts.content, 0);
}

void SetValueText(void* valueButton, const wchar_t* text) {
    if (void* const answer = ValueTextBlock(valueButton)) ue_wrap::engine::SetWidgetText(answer, text);
}

void* BuildCombo(const Row& row, const std::vector<std::wstring>& labels, int selected, float width) {
    void* const box = row.controls ? NS::Spawn(L"SizeBox", row.controls) : nullptr;
    void* const combo = box ? NS::Spawn(L"ComboBoxString", box) : nullptr;
    if (!combo) return nullptr;
    CopyGameLook(combo);   // the raw writes go in before the widget is attached
    for (const std::wstring& label : labels)
        if (!AddOption(combo, label)) return nullptr;
    void* const pick = ComboFn(L"SetSelectedIndex");
    if (!pick) return nullptr;
    ue_wrap::ParamFrame f(pick);
    if (!f.Set<int32_t>(L"Index", selected) || !ue_wrap::Call(combo, f)) return nullptr;
    U::SetSizeBoxWidth(box, width);
    U::SetContent(box, combo);
    NS::AddHFill(row.controls, box, 0.f, NS::kRight, NS::kCenter);
    return combo;
}

int ComboChoice(void* combo) {
    void* const fn = combo ? ComboFn(L"GetSelectedIndex") : nullptr;
    if (!fn) return -1;
    ue_wrap::ParamFrame f(fn);
    return ue_wrap::Call(combo, f) ? f.Get<int32_t>(L"ReturnValue") : -1;
}

bool ComboOpen(void* combo) {
    void* const fn = combo ? ComboFn(L"IsOpen") : nullptr;
    if (!fn) return false;
    ue_wrap::ParamFrame f(fn);
    return ue_wrap::Call(combo, f) && f.Get<bool>(L"ReturnValue");
}

void* BuildCheckButton(const Row& row, void** outImage) {
    if (outImage) *outImage = nullptr;
    void* const box = row.controls ? NS::Spawn(L"SizeBox", row.controls) : nullptr;
    void* const btn = box ? NS::Spawn(L"Button", box) : nullptr;
    void* const image = btn ? NS::Spawn(L"Image", btn) : nullptr;
    if (!image || !U::WrapFlat(btn, image)) return nullptr;
    U::SetSizeBoxWidth(box, kCheckPx);
    U::SetSizeBoxHeight(box, kCheckPx);
    U::SetContent(box, btn);
    NS::AddHFill(row.controls, box, 0.f, NS::kRight, NS::kCenter);
    if (outImage) *outImage = image;
    return btn;
}

bool CheckShowsOn(void* image) {
    void* const shown = image ? U::ImageBrushTexture(image) : nullptr;
    return shown && shown == ue_wrap::asset_load::LoadObjectByPath(kCheckedPath);
}

void SetCheck(void* image, bool on) {
    static ue_wrap::CachedObjRef sOn, sOff;
    static bool sOnFailed = false, sOffFailed = false;   // a path that did not load is said once and not asked again per call
    if (!image) return;
    auto load = [](ue_wrap::CachedObjRef& held, bool& failed, const wchar_t* path) {
        if (held.Alive() || failed) return;
        held.Set(ue_wrap::asset_load::LoadObjectByPath(path));
        if (!held.Alive()) {
            failed = true;
            UE_LOGW("native_screen_rows: the check picture %ls did not load -- the check is drawn as a tinted square", path);
        }
    };
    load(sOn, sOnFailed, kCheckedPath);
    load(sOff, sOffFailed, kUncheckedPath);
    if (void* const tex = (on ? sOn : sOff).Get()) {
        U::SetImageTexture(image, tex);
        U::SetImageTint(image, NS::Plain());
    } else {
        // Without the game's pictures the box is a flat amber square when ticked, a dark one when not: still readable.
        U::SetImageTint(image, on ? NS::Value() : NS::Black());
    }
}

}  // namespace ui::native_screen_rows
