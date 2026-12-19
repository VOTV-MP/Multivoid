// ui/native_text_field.cpp -- see ui/native_text_field.h.

#include "ui/native_text_field.h"

#include "ui/native_keys.h"
#include "ui/native_screen.h"

#include "coop/dev/text_field_drill.h"
#include "coop/text/utf8_codec.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/ftext_utils.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/text_box_style.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_click.h"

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
    void*       sizer  = nullptr;     // the SizeBox: what attaches, and what a caller removes
    void*       edit   = nullptr;     // the EditableTextBox
    int32_t     maxLen = 64;
    bool        ourBlur = false;      // set around our own focus clear, whose commit is not an Escape
    Callback    onSubmit = nullptr;
    void*       submitCtx = nullptr;
    Callback    onChange = nullptr;
    void*       changeCtx = nullptr;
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

Field* ByEdit(void* widget) {
    for (Field* f : g_live)
        if (f->edit == widget) return f;
    return nullptr;
}

Field* ById(uint64_t id) {
    for (Field* f : g_live)
        if (f->id == id) return f;
    return nullptr;
}

// ---- the engine's box, called by name ------------------------------------------------------------------------------

// SetText and SetHintText both take one FText named InText.
bool CallText(void* edit, const wchar_t* fn, const std::wstring& value) {
    void* f = R::FindDispatchFunctionCached(R::ClassOf(edit), fn);
    unsigned char text[FT::kFTextSize]{};
    if (!f || !FT::MintFText(value.c_str(), text)) return false;
    ue_wrap::ParamFrame frame(f);
    if (!frame.SetRaw(L"InText", text, static_cast<int32_t>(sizeof(text)))) return false;
    return ue_wrap::Call(edit, frame);
}

// The box's Text property, which UMG keeps current on every edit: read in place, so no FText is copied.
std::wstring ReadText(void* edit) {
    static int32_t sOff = -2;
    if (sOff < 0) sOff = R::FindPropertyOffset(R::ClassOf(edit), L"Text");
    if (sOff < 0) return std::wstring();
    return FT::FTextToString(reinterpret_cast<const uint8_t*>(edit) + sOff);
}

// A bool UPROPERTY written in place (a real bool and a bitfield alike), before the box joins a live tree.
bool WriteBool(void* edit, const wchar_t* name, bool value) {
    int32_t off = -1;
    uint8_t mask = 0;
    if (!R::FindBoolProperty(R::ClassOf(edit), name, off, mask) || off < 0) {
        UE_LOGE("[native_text_field] EditableTextBox has no bool property %ls", name);
        return false;
    }
    uint8_t* b = static_cast<uint8_t*>(edit) + off;
    *b = value ? static_cast<uint8_t>(*b | mask) : static_cast<uint8_t>(*b & ~mask);
    return true;
}

// GameplayStatics::GetPlayerController(0): the local controller, which exists at the menu.
void* LocalController(void* worldFallback) {
    void* cdo = R::FindClassDefaultObject(L"GameplayStatics");
    void* cls = cdo ? R::ClassOf(cdo) : nullptr;
    void* fn  = cls ? R::FindFunction(cls, L"GetPlayerController") : nullptr;
    if (!fn) return nullptr;
    void* ctx = E::GetWorldContext();
    if (!ctx) ctx = worldFallback;
    ue_wrap::ParamFrame frame(fn);
    if (!frame.Set<void*>(L"WorldContextObject", ctx) || !frame.Set<int32_t>(L"PlayerIndex", 0)) return nullptr;
    return ue_wrap::Call(cdo, frame) ? frame.Get<void*>(L"ReturnValue") : nullptr;
}

// ---- the look -----------------------------------------------------------------------------------------------------

// The game's settings box, found in the Blueprint class's widget tree (the template box, whose style every live
// ui_settings_C copies): outer WidgetTree, whose outer is the ui_settings_C class. Held once found. While it is missing
// (the class may not be loaded yet, or the box died) the lookup, a walk of the object array, is retried by a Create at
// most once a second, and the first miss is logged; a box built meanwhile keeps the engine's default look.
void* StyleDonor() {
    static void* sDonor = nullptr;
    static uint64_t sNextTryMs = 0;
    static bool sMissSaid = false;
    if (sDonor && R::IsLive(sDonor)) return sDonor;
    sDonor = nullptr;
    const uint64_t now = ::GetTickCount64();
    if (now < sNextTryMs) return nullptr;
    sNextTryMs = now + 1000;
    for (void* o : R::FindObjectsByClass(L"EditableTextBox")) {
        if (!o || !R::IsLive(o) || !R::NameEquals(R::NameOf(o), kDonorBox)) continue;
        void* tree = R::OuterOf(o);
        void* owner = tree ? R::OuterOf(tree) : nullptr;
        if (owner && R::NameEquals(R::NameOf(owner), kDonorScreen)) { sDonor = o; break; }
    }
    if (!sDonor && !sMissSaid) {
        sMissSaid = true;
        UE_LOGE("[native_text_field] %ls of %ls not found -- the text boxes keep the engine's look until it is",
                kDonorBox, kDonorScreen);
    }
    return sDonor;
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

// OnTextChanged, caught: the text over the cap is cut back to it, in code points, and the owner hears the change. The
// owner's callback is a plain call inside the delegate's dispatch: it reads Text() and never releases the field.
void OnChanged(void* widget, void* params) {
    Field* f = ByEdit(widget);
    if (!f || !params) return;
    const std::wstring now = FT::FTextToString(params);
    if (static_cast<int32_t>(T::CountCodepoints(now)) > f->maxLen)
        CallText(f->edit, L"SetText", T::CapCodepoints(now, static_cast<size_t>(f->maxLen)));
    if (f->onChange) f->onChange(f->changeCtx);
}

// OnTextCommitted, caught: the method byte follows the FText. Enter is a submit. A commit that cleared the focus while
// Escape is down (or its release has not been read yet: the engine handles a key after the window procedure has seen the
// whole press) is that press taken by this box, unless the clear was ours; the id is recorded here, inside the commit, so
// the screen reading the press's release finds it. A commit that moved the focus (the user clicked or tabbed away) is
// nothing.
void OnCommitted(void* widget, void* params) {
    Field* f = ByEdit(widget);
    if (!f || !params) return;
    const uint8_t method = static_cast<const uint8_t*>(params)[FT::kFTextSize];
    if (method == kCommitOnEnter) {
        PostSubmit(f);
        return;
    }
    uint32_t press = 0;
    if (method != kCommitOnCleared || f->ourBlur || !ui::native_keys::EscapeDown(press)) return;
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

}  // namespace

Field* Create(void* parent, const wchar_t* hint, int32_t maxLen, float widthPx, bool password,
              const ue_wrap::FLinearColor* foreground) {
    if (!parent) return nullptr;

    // A real SizeBox carries the width and the box goes inside it. Writing a size-box width onto another widget lands a
    // float at a property offset it does not have, and the fault surfaces frames later in unrelated spawns.
    void* sizer = NS::Spawn(L"SizeBox", parent);
    if (!sizer) return nullptr;
    if (widthPx > 0.f) U::SetSizeBoxWidth(sizer, widthPx);

    void* edit = NS::Spawn(L"EditableTextBox", sizer);
    if (!edit) return nullptr;

    // The style and the behaviour flags are written before the box is attached: UMG bakes them into the Slate widget
    // when the tree goes live. Enter then commits once and leaves the focus where it is, so a commit that clears the
    // focus is an Escape; the box selects its text when a click or Tab focuses it.
    if (void* donor = StyleDonor()) TS::CopyTextBoxStyle(edit, donor);
    if (foreground) TS::SetForeground(edit, *foreground);
    WriteBool(edit, L"ClearKeyboardFocusOnCommit", false);
    WriteBool(edit, L"RevertTextOnEscape", false);
    WriteBool(edit, L"SelectAllTextWhenFocused", true);
    // A password box that cannot mask what is typed is not built: nothing is attached yet, so the two widgets are
    // unreferenced and the engine collects them.
    if (password && !WriteBool(edit, L"IsPassword", true)) return nullptr;
    CallText(edit, L"SetHintText", hint ? hint : L"");

    // Attach, and attach at birth: an unattached widget tree is GC food, rendering until the next collection and then
    // vanishing.
    U::SetContent(sizer, edit);
    if (!U::AddChild(parent, sizer)) return nullptr;
    E::SetWidgetVisibility(edit, 0);   // ESlateVisibility::Visible -- hit-testable

    auto* f = new Field();
    f->id     = g_nextId++;
    f->sizer  = sizer;
    f->edit   = edit;
    f->maxLen = maxLen > 0 ? maxLen : 64;
    g_live.push_back(f);
    const bool changed = WC::BindDelegate(edit, L"OnTextChanged", &OnChanged);
    // The text-field drill's red arm leaves the commit unbound: a dev probe's switch on the production path, as the
    // Join a game button's click bind has.
    const bool committed = coop::dev::text_field_drill::CommitOff() ||
                           WC::BindDelegate(edit, L"OnTextCommitted", &OnCommitted);
    if (!changed || !committed) {
        // Never a half-built field: one whose Enter, Escape or cap nobody hears would type and confirm nothing. It is
        // unbound, dropped from the table and taken out of its parent, and the screen's retry builds it again.
        UE_LOGE("[native_text_field] a text box's events could not be bound (changed=%d committed=%d) -- the box is "
                "not built", changed ? 1 : 0, committed ? 1 : 0);
        Release(f);
        U::RemoveChild(parent, sizer);
        return nullptr;
    }
    return f;
}

void Release(Field* f) {
    if (!f) return;
    WC::UnbindDelegate(f->edit, L"OnTextChanged");
    WC::UnbindDelegate(f->edit, L"OnTextCommitted");
    for (size_t i = 0; i < g_live.size(); ++i)
        if (g_live[i] == f) { g_live.erase(g_live.begin() + static_cast<long>(i)); break; }
    delete f;
}

void SetOnSubmit(Field* f, Callback cb, void* ctx) {
    if (!f) return;
    f->onSubmit = cb;
    f->submitCtx = ctx;
}

void SetOnChange(Field* f, Callback cb, void* ctx) {
    if (!f) return;
    f->onChange = cb;
    f->changeCtx = ctx;
}

bool TookEscapePress(uint32_t pressId) { return pressId != 0 && pressId == g_tookPress; }

void Focus(Field* f) {
    if (!f) return;
    void* fn = R::FindDispatchFunctionCached(R::ClassOf(f->edit), L"SetUserFocus");
    void* pc = LocalController(f->edit);
    if (!fn || !pc) {
        UE_LOGE("[native_text_field] Focus: SetUserFocus=%d controller=%d -- the box is not focused", fn ? 1 : 0,
                pc ? 1 : 0);
        return;
    }
    ue_wrap::ParamFrame frame(fn);
    if (frame.Set<void*>(L"PlayerController", pc)) ue_wrap::Call(f->edit, frame);
}

bool Focused(const Field* f) {
    if (!f) return false;
    void* fn = R::FindDispatchFunctionCached(R::ClassOf(f->edit), L"HasKeyboardFocus");
    if (!fn) return false;
    ue_wrap::ParamFrame frame(fn);
    return ue_wrap::Call(f->edit, frame) && frame.Get<bool>(L"ReturnValue");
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

void* Box(const Field* f) { return f ? f->sizer : nullptr; }

const std::string& Text(const Field* f) {
    static const std::string kEmpty;
    if (!f) return kEmpty;
    auto* m = const_cast<Field*>(f);
    m->utf8 = T::ToUtf8(ReadText(f->edit));
    return m->utf8;
}

void SetText(Field* f, const std::string& utf8) {
    if (!f) return;
    // Lossy on the way in is right: a local string from the player or our ini, and refusing it whole would leave the
    // field mysteriously empty. The strict boundary is the wire.
    CallText(f->edit, L"SetText",
             T::CapCodepoints(T::FromUtf8Lossy(utf8.data(), utf8.size()), static_cast<size_t>(f->maxLen)));
}

}  // namespace ui::native_text_field
