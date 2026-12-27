// ui/native_text_field.cpp -- see ui/native_text_field.h.

#include "ui/native_text_field.h"

#include "ui/native_keys.h"
#include "ui/native_screen.h"

#include "coop/dev/text_field_drill.h"
#include "coop/input/input_owner.h"
#include "coop/text/utf8_codec.h"

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/ftext_utils.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/text_box_style.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_click.h"
#include "ue_wrap/engine/widget_focus.h"

#include <windows.h>

#include <cstdint>
#include <vector>

namespace ui::native_text_field {

namespace NS = ui::native_screen;
namespace E  = ue_wrap::engine;
namespace U  = ue_wrap::umg;
namespace T  = coop::text;
namespace R  = ue_wrap::reflection;
namespace FT = ue_wrap::ftext_utils;
namespace GT = ue_wrap::game_thread;
namespace WC = ue_wrap::widget_click;
namespace TS = ue_wrap::text_box_style;

struct Field {
    uint64_t    id     = 0;           // never reused: a posted callback finds its field by it, or finds none
    ue_wrap::CachedObjRef sizer;      // the SizeBox: what attaches, and what a caller removes
    ue_wrap::CachedObjRef edit;       // the EditableTextBox or MultiLineEditableTextBox: a field outlives it when its tree
                                      // dies with a menu
    int32_t     maxLen = 64;
    int32_t     textOff = -1;         // the box class's Text property
    bool        multiLine = false;
    std::wstring typed;               // a box of several lines: its text as its last change event said it
    bool        ourBlur = false;      // set around our own focus clear, whose commit is not an Escape
    Callback    onSubmit = nullptr;
    void*       submitCtx = nullptr;
    Callback    onFocusMoved = nullptr;
    void*       focusCtx = nullptr;
    Callback    onChange = nullptr;
    void*       changeCtx = nullptr;
    bool        digits = false;     // a number field, its value held to [min, max]
    int32_t     min = 0;
    int32_t     max = 0;
    std::string utf8;               // cache so Text() can return a reference
};

namespace {

// ETextCommit, the commit method byte of OnTextCommitted.
constexpr uint8_t kCommitOnEnter   = 1;
constexpr uint8_t kCommitOnCleared = 3;

// The box a style is copied from, and the screen it sits in.
constexpr wchar_t kDonorBox[]    = L"textbox_search";
constexpr wchar_t kDonorScreen[] = L"ui_settings_C";

std::vector<Field*> g_live;
uint64_t g_nextId = 1;
uint32_t g_tookPress = 0;   // the last Escape press a focused box took (ui/native_keys' id), 0 for none

// The field's box while it lives, null once it is gone: every engine call on a field goes through this, so none reaches a
// destroyed widget.
void* Edit(const Field* f) { return f ? f->edit.Get() : nullptr; }

// A box built at a gone one's address is another widget, so it is matched by identity, not by the pointer alone.
Field* ByEdit(void* widget) {
    for (Field* f : g_live)
        if (f->edit.Is(widget)) return f;
    return nullptr;
}

Field* ById(uint64_t id) {
    for (Field* f : g_live)
        if (f->id == id) return f;
    return nullptr;
}

// Whether any field holds the keyboard: coop/input/input_owner's BoxHoldsKeyboard asks it.
bool AnyFocused() {
    for (const Field* f : g_live)
        if (Focused(f)) return true;
    return false;
}

// ---- the engine's box, called by name ------------------------------------------------------------------------------

// SetText and SetHintText each take one FText, whose name differs between the two box classes: the function's own.
bool CallText(void* edit, const wchar_t* fn, const std::wstring& value) {
    if (!edit) return false;
    void* f = R::FindDispatchFunctionCached(R::ClassOf(edit), fn);
    unsigned char text[FT::kFTextSize]{};
    if (!f || !FT::MintFText(value.c_str(), text)) return false;
    const std::vector<R::ParamInfo> params = R::FunctionParams(f);
    if (params.size() != 1) return false;
    ue_wrap::ParamFrame frame(f);
    if (!frame.SetRaw(params.front().name.c_str(), text, static_cast<int32_t>(sizeof(text)))) return false;
    return ue_wrap::Call(edit, frame);
}

// The one-line box's Text property, which UMG keeps current on every edit: read in place, so no FText is copied. The box of
// several lines does not write an edit back into its Text; its text is the one its change event carried.
std::wstring ReadText(const Field* f) {
    void* const edit = Edit(f);
    if (!edit) return std::wstring();
    if (f->multiLine) return f->typed;
    if (f->textOff < 0) return std::wstring();
    return FT::FTextToString(reinterpret_cast<const uint8_t*>(edit) + f->textOff);
}

// A bool UPROPERTY written in place (a real bool and a bitfield alike), before the box joins a live tree.
bool WriteBool(void* edit, const wchar_t* name, bool value) {
    int32_t off = -1;
    uint8_t mask = 0;
    if (!R::FindBoolProperty(R::ClassOf(edit), name, off, mask) || off < 0) {
        UE_LOGE("[native_text_field] a text box has no bool property %ls", name);
        return false;
    }
    uint8_t* b = static_cast<uint8_t*>(edit) + off;
    *b = value ? static_cast<uint8_t>(*b | mask) : static_cast<uint8_t>(*b & ~mask);
    return true;
}

// ---- the look -----------------------------------------------------------------------------------------------------

// The game's settings box, found in the Blueprint class's widget tree (the template box, whose style every live
// ui_settings_C copies): outer WidgetTree, whose outer is the ui_settings_C class. Held once found. While it is missing
// (the class may not be loaded yet, or the box died) the lookup, a pass over every edit box, is retried by a Create at
// most once a second, and the first miss is logged; a box built meanwhile keeps the engine's default look.
void* StyleDonor() {
    static ue_wrap::CachedObjRef sDonor;
    static uint64_t sNextTryMs = 0;
    static bool sMissSaid = false;
    if (void* const held = sDonor.Get()) return held;
    sDonor.Reset();
    const uint64_t now = ::GetTickCount64();
    if (now < sNextTryMs) return nullptr;
    sNextTryMs = now + 1000;
    for (void* o : R::FindObjectsByClass(L"EditableTextBox")) {
        if (!o || !R::IsLive(o) || !R::NameEquals(R::NameOf(o), kDonorBox)) continue;
        void* tree = R::OuterOf(o);
        void* owner = tree ? R::OuterOf(tree) : nullptr;
        if (owner && R::NameEquals(R::NameOf(owner), kDonorScreen)) { sDonor.Set(o); break; }
    }
    if (!sDonor.Raw() && !sMissSaid) {
        sMissSaid = true;
        UE_LOGE("[native_text_field] %ls of %ls not found -- the text boxes keep the engine's look until it is",
                kDonorBox, kDonorScreen);
    }
    return sDonor.Get();
}

// ---- the number field ---------------------------------------------------------------------------------------------

std::wstring DigitsOf(const std::wstring& s) {
    std::wstring out;
    for (const wchar_t c : s)
        if (c >= L'0' && c <= L'9') out.push_back(c);
    return out;
}

// The digits of `text` as a number held to the field's bounds. The sum stops at the first step past the maximum, so no run
// of digits wraps it.
int32_t HeldNumber(const Field& f, const std::wstring& text) {
    int64_t v = 0;
    for (const wchar_t c : DigitsOf(text)) {
        v = v * 10 + (c - L'0');
        if (v > f.max) return f.max;
    }
    return v < f.min ? f.min : static_cast<int32_t>(v);
}

// The box of a number field rewritten to its held number, when it holds anything else.
void HoldToBounds(Field& f) {
    if (!f.digits) return;
    const std::wstring now = ReadText(&f);
    const std::wstring held = std::to_wstring(HeldNumber(f, now));
    if (now != held) CallText(Edit(&f), L"SetText", held);
}

// ---- the box's events ---------------------------------------------------------------------------------------------

// Runs the owner's submit on the game thread outside the delegate's dispatch. The field is looked up again by id when
// it runs: a screen that released it meanwhile has nothing to hear.
void PostSubmit(const Field* f) {
    const uint64_t id = f->id;
    GT::Post([id] {
        Field* g = ById(id);
        if (g && g->onSubmit) g->onSubmit(g->submitCtx);
    });
}

// The owner's focus-moved, posted as the submit is.
void PostFocusMoved(const Field* f) {
    const uint64_t id = f->id;
    GT::Post([id] {
        Field* g = ById(id);
        if (g && g->onFocusMoved) g->onFocusMoved(g->focusCtx);
    });
}

// OnTextChanged, caught: a number field's other characters are taken out, the text over the cap is cut back to it, in
// code points, and the owner hears the change. The owner's callback is a plain call inside the delegate's dispatch: it
// reads Text() and never releases the field.
void OnChanged(void* widget, void* params) {
    Field* f = ByEdit(widget);
    if (!f || !params) return;
    std::wstring now = FT::FTextToString(params);
    if (f->multiLine) std::erase(now, L'\r');   // the engine ends a line with CR LF: one line break is one character of the cap
    std::wstring kept = f->digits ? DigitsOf(now) : now;
    if (static_cast<int32_t>(T::CountCodepoints(kept)) > f->maxLen)
        kept = T::CapCodepoints(kept, static_cast<size_t>(f->maxLen));
    if (f->multiLine) f->typed = kept;   // before the cut is shown: that call may raise this event again
    if (kept != now) CallText(widget, L"SetText", kept);
    if (f->onChange) f->onChange(f->changeCtx);
}

// OnTextCommitted, caught: the method byte follows the FText. Enter is a submit. A commit that cleared the focus while
// Escape is down (or its release has not been read yet: the engine handles a key after the window procedure has seen the
// whole press) is that press taken by this box, unless the clear was ours; the id is recorded here, inside the commit, so
// the screen reading the press's release finds it. A commit that moved the focus (the user clicked or tabbed away) is
// the focus-moved callback; our own Blur's commit is neither. A number field is held to its bounds at every commit, before
// anything reads it.
void OnCommitted(void* widget, void* params) {
    Field* f = ByEdit(widget);
    if (!f || !params) return;
    const uint8_t method = static_cast<const uint8_t*>(params)[FT::kFTextSize];
    HoldToBounds(*f);
    if (method == kCommitOnEnter) {
        PostSubmit(f);
        return;
    }
    if (f->ourBlur) return;
    if (method != kCommitOnCleared) {
        PostFocusMoved(f);
        return;
    }
    uint32_t press = 0;
    if (!ui::native_keys::EscapeDown(press)) return;
    // The drill's red arm leaves the press unrecorded: the screen then reads the release as its own Escape and closes.
    if (!coop::dev::text_field_drill::EscapeTakeOff()) g_tookPress = press;
    // The box keeps the keyboard after its Escape commit (ClearKeyboardFocusOnCommit is off, so Enter commits once), so
    // Escape leaving the box is ours to do: the focus is cleared outside the delegate's dispatch, the field looked up
    // again by id when it runs.
    const uint64_t id = f->id;
    GT::Post([id] {
        if (Field* g = ById(id)) Blur(g);
    });
}

// A SizeBox under `parent` and the box of `cls` to go inside it, neither attached yet. The size is the SizeBox's: writing a
// size-box width onto another widget lands a float at a property offset it does not have, and the fault surfaces frames
// later in unrelated spawns. A height of 0 leaves the box its own.
bool SpawnBox(void* parent, const wchar_t* cls, float widthPx, float heightPx, void*& sizer, void*& edit) {
    sizer = NS::Spawn(L"SizeBox", parent);
    if (!sizer) return false;
    if (widthPx > 0.f) U::SetSizeBoxWidth(sizer, widthPx);
    if (heightPx > 0.f) U::SetSizeBoxHeight(sizer, heightPx);
    edit = NS::Spawn(cls, sizer);
    return edit != nullptr;
}

// Attaches the box, binds its events and puts it in the table. Null, with nothing left in `parent`, when any of it fails.
Field* Finish(void* parent, void* sizer, void* edit, int32_t maxLen, bool multiLine) {
    // Attach, and attach at birth: an unattached widget tree is GC food, rendering until the next collection and then
    // vanishing.
    U::SetContent(sizer, edit);
    if (!U::AddChild(parent, sizer)) return nullptr;
    E::SetWidgetVisibility(edit, 0);   // ESlateVisibility::Visible -- hit-testable

    auto* f = new Field();
    f->id        = g_nextId++;
    f->sizer.Set(sizer);
    f->edit.Set(edit);
    f->maxLen    = maxLen > 0 ? maxLen : 64;
    f->textOff   = R::FindPropertyOffset(R::ClassOf(edit), L"Text");
    f->multiLine = multiLine;
    coop::input::input_owner::SetBoxProbe(&AnyFocused);
    g_live.push_back(f);
    const bool changed = WC::BindDelegate(edit, L"OnTextChanged", &OnChanged);
    // The text-field drill's red arm leaves the commit unbound: a dev probe's switch on the production path, as the
    // Join a game button's click bind has.
    const bool committed = coop::dev::text_field_drill::CommitOff() ||
                           WC::BindDelegate(edit, L"OnTextCommitted", &OnCommitted);
    if (!changed || !committed || f->textOff < 0) {
        // Never a half-built field: one whose Enter, Escape or cap nobody hears would type and confirm nothing, and one
        // whose Text does not resolve would read as empty. It is unbound, dropped from the table and taken out of its
        // parent, and the screen's retry builds it again.
        UE_LOGE("[native_text_field] a text box could not be set up (changed=%d committed=%d text offset=%d) -- the box "
                "is not built", changed ? 1 : 0, committed ? 1 : 0, f->textOff);
        Release(f);
        U::RemoveChild(parent, sizer);
        return nullptr;
    }
    return f;
}

}  // namespace

Field* Create(void* parent, const wchar_t* hint, int32_t maxLen, float widthPx, bool password,
              const ue_wrap::FLinearColor* foreground, bool selectAllOnFocus) {
    if (!parent) return nullptr;
    void* sizer = nullptr;
    void* edit = nullptr;
    if (!SpawnBox(parent, L"EditableTextBox", widthPx, 0.f, sizer, edit)) return nullptr;

    // The style and the behaviour flags are written before the box is attached: UMG bakes them into the Slate widget
    // when the tree goes live. Enter then commits once and leaves the focus where it is, so a commit that clears the
    // focus is an Escape; `selectAllOnFocus` says whether the box selects its text when it is focused.
    if (void* donor = StyleDonor()) TS::CopyTextBoxStyle(edit, donor);
    if (foreground) TS::SetForeground(edit, *foreground);
    WriteBool(edit, L"ClearKeyboardFocusOnCommit", false);
    WriteBool(edit, L"RevertTextOnEscape", false);
    WriteBool(edit, L"SelectAllTextWhenFocused", selectAllOnFocus);
    // A password box that cannot mask what is typed is not built: nothing is attached yet, so the two widgets are
    // unreferenced and the engine collects them.
    if (password && !WriteBool(edit, L"IsPassword", true)) return nullptr;
    CallText(edit, L"SetHintText", hint ? hint : L"");
    return Finish(parent, sizer, edit, maxLen, false);
}

Field* CreateMultiLine(void* parent, const wchar_t* hint, int32_t maxLen, float widthPx, float heightPx) {
    if (!parent) return nullptr;
    void* sizer = nullptr;
    void* edit = nullptr;
    if (!SpawnBox(parent, L"MultiLineEditableTextBox", widthPx, heightPx, sizer, edit)) return nullptr;
    // Before the box is attached, as Create's. It draws its frame by WidgetStyle and its text by TextStyle.
    if (void* donor = StyleDonor()) {
        TS::CopyTextBoxStyle(edit, donor);
        TS::CopyTextStyle(edit, donor);
    }
    WriteBool(edit, L"AutoWrapText", true);
    CallText(edit, L"SetHintText", hint ? hint : L"");
    return Finish(parent, sizer, edit, maxLen, true);
}

void Release(Field* f) {
    if (!f) return;
    // A gone box's rows are swept by the catcher, and its address may be another widget's by now, so only a living box is
    // unbound.
    if (void* const edit = Edit(f)) {
        WC::UnbindDelegate(edit, L"OnTextChanged");
        WC::UnbindDelegate(edit, L"OnTextCommitted");
    }
    for (size_t i = 0; i < g_live.size(); ++i)
        if (g_live[i] == f) { g_live.erase(g_live.begin() + static_cast<long>(i)); break; }
    delete f;
}

void SetHint(Field* f, const std::string& utf8) {
    CallText(Edit(f), L"SetHintText", T::FromUtf8Lossy(utf8.data(), utf8.size()));
}

bool SetMasked(Field* f, bool masked) {
    void* const edit = Edit(f);
    if (!edit || f->multiLine) return false;
    void* const fn = R::FindDispatchFunctionCached(R::ClassOf(edit), L"SetIsPassword");
    if (fn) {
        ue_wrap::ParamFrame frame(fn);
        if (frame.Set<bool>(L"bIsPassword", masked) && ue_wrap::Call(edit, frame)) return true;
    }
    UE_LOGE("[native_text_field] SetIsPassword did not run -- a text box keeps its mask as it was");
    return false;
}

void SetOnSubmit(Field* f, Callback cb, void* ctx) {
    if (!f) return;
    if (f->multiLine) {
        UE_LOGE("[native_text_field] a box of several lines submits nothing (Enter writes a line): the submit is refused");
        return;
    }
    f->onSubmit = cb;
    f->submitCtx = ctx;
}

void SetOnFocusMoved(Field* f, Callback cb, void* ctx) {
    if (!f) return;
    f->onFocusMoved = cb;
    f->focusCtx = ctx;
}

void SetOnChange(Field* f, Callback cb, void* ctx) {
    if (!f) return;
    f->onChange = cb;
    f->changeCtx = ctx;
}

void SetDigits(Field* f, int32_t min, int32_t max) {
    if (!f) return;
    f->digits = true;
    f->min = min;
    f->max = max;
}

int32_t Number(const Field* f) {
    return Edit(f) && f->digits ? HeldNumber(*f, ReadText(f)) : 0;
}

bool TookEscapePress(uint32_t pressId) { return pressId != 0 && pressId == g_tookPress; }

// Only a box without the keyboard asks for it: the engine hands the focus to the text inside the box, so a second ask takes it
// from that text and gives it back, and the text commits as moved. An owner that answers the move with Focus would then never
// leave the drain that runs its answer.
void Focus(Field* f) {
    void* const edit = Edit(f);
    if (edit && !Focused(f)) U::SetUserFocus(edit);
}

bool Focused(const Field* f) {
    bool focused = false;
    void* const edit = Edit(f);
    return edit && U::HasKeyboardFocus(edit, focused) && focused;
}

void Blur(Field* f) {
    if (!f || !Focused(f)) return;
    void* cdo = R::FindClassDefaultObject(L"WidgetBlueprintLibrary");
    void* fn  = cdo ? R::FindDispatchFunctionCached(R::ClassOf(cdo), L"SetFocusToGameViewport") : nullptr;
    if (!fn) {
        UE_LOGE("[native_text_field] Blur: SetFocusToGameViewport does not resolve -- the box keeps the keyboard");
        return;
    }
    f->ourBlur = true;
    ue_wrap::ParamFrame frame(fn);
    ue_wrap::Call(cdo, frame);
    f->ourBlur = false;
}

bool LeaveFocused() {
    for (Field* f : g_live) {
        if (!Focused(f)) continue;
        Blur(f);
        return true;
    }
    return false;
}

void* Box(const Field* f) { return f ? f->sizer.Get() : nullptr; }

const std::string& Text(const Field* f) {
    static const std::string kEmpty;
    if (!f) return kEmpty;
    auto* m = const_cast<Field*>(f);
    if (f->multiLine) {
        // The engine ends a line with CR LF; ToUtf8 would drop both and join the lines.
        m->utf8 = T::ToUtf8Exact(ReadText(f));
        std::erase_if(m->utf8, [](char c) { return static_cast<unsigned char>(c) < 0x20 && c != '\n' && c != '\t'; });
    } else {
        m->utf8 = T::ToUtf8(ReadText(f));
    }
    return m->utf8;
}

void SetText(Field* f, const std::string& utf8) {
    if (!f) return;
    // Lossy on the way in is right: a local string from the player or our ini, and refusing it whole would leave the
    // field mysteriously empty. The strict boundary is the wire.
    const std::wstring text = T::CapCodepoints(T::FromUtf8Lossy(utf8.data(), utf8.size()), static_cast<size_t>(f->maxLen));
    if (f->multiLine) f->typed = text;   // a box not on screen yet raises no change event
    CallText(Edit(f), L"SetText", text);
}

}  // namespace ui::native_text_field
