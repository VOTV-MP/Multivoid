// ue_wrap/desk/sat_console.cpp -- see ue_wrap/desk/sat_console.h.

#include "ue_wrap/desk/sat_console.h"

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/class_ready.h"
#include "ue_wrap/core/field_io.h"
#include "ue_wrap/core/ftext_utils.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/desk/console_desk.h"  // Instance, AtlasWidget

namespace ue_wrap::sat_console {
namespace {

namespace R = reflection;
using field_io::FStringView;
using field_io::ReadFStringAt;
using field_io::TArrayView;
using field_io::WriteFStringField;

// The terminal class, found again in a world that loaded it anew; its Blueprint functions are asked
// through the memoised dispatch lookup at each call for the same reason. The offsets are the class
// layout's and outlive a reload.
CachedObjRef g_termCls;
int32_t g_offProcessing = -1;
uint8_t g_maskProcessing = 0;
int32_t g_offPanel = -1, g_offUsed = -1, g_offActiveDish = -1;
int32_t g_offName = -1, g_offCommand = -1, g_offTextBox = -1, g_offLog = -1;
int32_t g_offEnterC = -1;  // enterCommand's c
int32_t g_offWriteB = -1, g_offWriteType = -1;  // writeToLog's B and bracketsType

int32_t g_offAtlasTerm = -1;  // ui_consolesAtlas_C.umg_console
int32_t g_offDeskPanels = -1;  // analogDScreenTest_C.consoles
int32_t g_offDeskRoot = -1;    // analogDScreenTest_C.rootConsole

void*   g_fnSetText = nullptr;  // EditableTextBox.SetText
void*   g_wblCls = nullptr;
void*   g_wblCdo = nullptr;  // WidgetBlueprintLibrary's default object, read by the first CreateTerminal that needs it
void*   g_fnCreate = nullptr;  // WidgetBlueprintLibrary.Create

bool     g_haveInit = false;  // the terminal's init verb takes the name and the dish

bool Complete() {
    return g_offProcessing >= 0 && g_maskProcessing && g_offPanel >= 0 && g_offUsed >= 0 &&
           g_offActiveDish >= 0 && g_offName >= 0 && g_offCommand >= 0 && g_offTextBox >= 0 && g_offLog >= 0 &&
           g_offEnterC >= 0 && g_offWriteB >= 0 &&
           g_offWriteType >= 0 && g_offAtlasTerm >= 0 && g_offDeskPanels >= 0 && g_fnSetText &&
           g_fnCreate;
}

template <class T>
T* At(void* base, int32_t off) {
    return reinterpret_cast<T*>(static_cast<uint8_t*>(base) + off);
}

void* ReadObject(void* base, int32_t off) {
    if (!base || off < 0) return nullptr;
    void* o = *At<void*>(base, off);
    return (o && R::IsLive(o)) ? o : nullptr;
}

bool WriteObject(void* base, int32_t off, void* value) {
    if (!base || off < 0) return false;
    *At<void*>(base, off) = value;
    return true;
}

class_ready::Group* g_group = nullptr;

// The terminal class the group announced; none while it is not ready.
void* TerminalClass() { return class_ready::IsReady(g_group) ? g_termCls.Raw() : nullptr; }

bool IsTerminal(void* obj) {
    void* const cls = TerminalClass();
    return cls && obj && R::IsLive(obj) && R::ClassOf(obj) == cls;
}

void* TerminalFn(void* term, const wchar_t* name) { return R::FindDispatchFunctionCached(R::ClassOf(term), name); }

// findServer and findDish share a shape: the name in B, the answer in return.
bool Finds(void* term, const wchar_t* lookup, const std::wstring& name) {
    if (!class_ready::IsReady(g_group) || !IsTerminal(term)) return false;
    if (name.find(L'\0') != std::wstring::npos) return false;  // the game compares up to a zero alone, and no name holds one
    ParamFrame f(TerminalFn(term, lookup));
    if (!f.valid()) return false;
    // The frame's string may point at our buffer for the call: a lookup only compares it.
    FStringView v{const_cast<wchar_t*>(name.c_str()), static_cast<int32_t>(name.size() + 1),
                  static_cast<int32_t>(name.size() + 1)};
    return f.SetRaw(L"B", &v, sizeof(v)) && Call(term, f) && f.Get<bool>(L"return");
}

// The terminal, the atlas, the desk and the engine's text box and widget library are loaded, and again each time any is
// listed anew (class_ready). The widget library's default object comes from the index. Refused, with the missing parts
// named, when the terminal class lacks a member: no offset fallbacks, since a guessed offset would write into whatever lives
// there now.
bool OnReady(void*, void* const* classes) {
    void* const term = classes[0];
    void* const atlas = classes[1];
    void* const desk = classes[2];
    void* const box = classes[3];
    void* const wbl = classes[4];
    g_termCls.Set(term);
    g_offProcessing = -1;
    g_maskProcessing = 0;
    R::FindBoolProperty(term, L"processing", g_offProcessing, g_maskProcessing);
    g_offPanel      = R::FindPropertyOffset(term, L"panel");
    g_offUsed       = R::FindPropertyOffset(term, L"used");
    g_offActiveDish = R::FindPropertyOffset(term, L"activeDish");
    g_offName       = R::FindPropertyOffset(term, L"name");
    g_offCommand    = R::FindPropertyOffset(term, L"command");
    g_offTextBox    = R::FindPropertyOffset(term, L"EditableTextBox");
    g_offLog        = R::FindPropertyOffset(term, L"consoleLine");
    void* fnEnter = R::FindFunction(term, kEnterCommand);
    void* fnWrite = R::FindFunction(term, kWriteToLog);
    void* fnInit  = R::FindFunction(term, kInit);
    g_offEnterC = fnEnter ? R::FindParamOffset(fnEnter, L"c") : -1;
    g_offWriteB = g_offWriteType = -1;
    if (fnWrite) {
        g_offWriteB    = R::FindParamOffset(fnWrite, L"B");
        g_offWriteType = R::FindParamOffset(fnWrite, L"bracketsType");
    }
    g_haveInit = fnInit && R::FindParamOffset(fnInit, L"name") >= 0 && R::FindParamOffset(fnInit, L"dish") >= 0;
    g_fnSetText = R::FindFunction(box, L"SetText");
    g_wblCls = wbl;
    g_fnCreate = R::FindFunction(wbl, L"Create");
    g_offAtlasTerm = R::FindPropertyOffset(atlas, L"umg_console");
    g_offDeskPanels = R::FindPropertyOffset(desk, L"consoles");
    g_offDeskRoot   = R::FindPropertyOffset(desk, L"rootConsole");  // optional: RootPanel answers null without it

    if (!Complete() || !g_haveInit) {
        UE_LOGW("sat_console: incomplete (processing=%d panel=%d used=%d "
                "activeDish=%d name=%d command=%d textBox=%d init=%d c=%d B=%d "
                "type=%d setText=%p create=%p atlasTerm=%d deskPanels=%d) -- the terminal stays off for this listing; game "
                "version mismatch?",
                g_offProcessing, g_offPanel, g_offUsed, g_offActiveDish, g_offName, g_offCommand, g_offTextBox,
                g_haveInit ? 1 : 0, g_offEnterC, g_offWriteB, g_offWriteType, g_fnSetText, g_fnCreate,
                g_offAtlasTerm, g_offDeskPanels);
        return false;
    }
    UE_LOGI("sat_console: resolved (processing=0x%X/%02X command=0x%X c=0x%X B=0x%X)", g_offProcessing,
            g_maskProcessing, g_offCommand, g_offEnterC, g_offWriteB);
    return true;
}

// Drops the class held and every offset, verb and default object the listing gave.
void OnGone(void*) {
    g_termCls.Reset();
    g_offProcessing = -1;
    g_maskProcessing = 0;
    g_offPanel = g_offUsed = g_offActiveDish = g_offName = g_offCommand = g_offTextBox = g_offLog = -1;
    g_offEnterC = g_offWriteB = g_offWriteType = -1;
    g_offAtlasTerm = g_offDeskPanels = g_offDeskRoot = -1;
    g_fnSetText = g_fnCreate = nullptr;
    g_wblCls = g_wblCdo = nullptr;
    g_haveInit = false;
}

}  // namespace

bool EnsureResolved() {
    if (!g_group) {
        static const wchar_t* const kNames[] = {kTerminalClass, L"ui_consolesAtlas_C", L"analogDScreenTest_C",
                                                L"EditableTextBox", L"WidgetBlueprintLibrary"};
        g_group = class_ready::Watch(kNames, 5, &OnReady, &OnGone, nullptr);
    }
    return class_ready::IsReady(g_group);
}

void* LocalTerminal() {
    if (!EnsureResolved()) return nullptr;
    void* atlas = console_desk::AtlasWidget();
    void* term = ReadObject(atlas, g_offAtlasTerm);
    return IsTerminal(term) ? term : nullptr;
}

void* CreateTerminal(void* worldContext) {
    if (!worldContext || !EnsureResolved()) return nullptr;
    if (!g_wblCdo) g_wblCdo = R::DefaultObjectOf(g_wblCls);   // read on first use, dropped with the class
    if (!g_wblCdo) return nullptr;
    ParamFrame f(g_fnCreate);
    void* cls = TerminalClass();
    if (!cls || !f.valid() || !f.Set(L"WorldContextObject", worldContext) || !f.Set(L"WidgetType", cls))
        return nullptr;
    void* noPlayer = nullptr;  // the game instance owns it: no world object is its outer
    if (!f.Set(L"OwningPlayer", noPlayer) || !Call(g_wblCdo, f)) return nullptr;
    void* made = f.Get<void*>(L"ReturnValue");
    return IsTerminal(made) ? made : nullptr;
}

void DiscardTerminal(void* term) {
    if (IsTerminal(term)) R::MarkPendingKill(term);
}

bool ReadEnterCommandLine(const uint8_t* locals, std::wstring& out) {
    if (!locals || !class_ready::IsReady(g_group)) return false;
    out = ReadFStringAt(locals, g_offEnterC);
    return true;
}

bool ReadWriteToLogArgs(const uint8_t* locals, std::wstring& text, uint8_t& bracketsType) {
    if (!locals || !class_ready::IsReady(g_group)) return false;
    text = ReadFStringAt(locals, g_offWriteB);
    bracketsType = locals[g_offWriteType];
    return true;
}

bool ReadProcessing(void* term, bool& out) {
    if (!class_ready::IsReady(g_group) || !IsTerminal(term)) return false;
    out = (*At<uint8_t>(term, g_offProcessing) & g_maskProcessing) != 0;
    return true;
}

bool WriteProcessing(void* term, bool busy) {
    if (!class_ready::IsReady(g_group) || !IsTerminal(term)) return false;
    uint8_t& b = *At<uint8_t>(term, g_offProcessing);
    b = busy ? static_cast<uint8_t>(b | g_maskProcessing) : static_cast<uint8_t>(b & ~g_maskProcessing);
    return true;
}

bool WritePanel(void* term, void* desk) { return class_ready::IsReady(g_group) && IsTerminal(term) && WriteObject(term, g_offPanel, desk); }
void* ReadUsed(void* term) { return (class_ready::IsReady(g_group) && IsTerminal(term)) ? ReadObject(term, g_offUsed) : nullptr; }
bool WriteUsed(void* term, void* panel) { return class_ready::IsReady(g_group) && IsTerminal(term) && WriteObject(term, g_offUsed, panel); }

void* ReadActiveDish(void* term) {
    return (class_ready::IsReady(g_group) && IsTerminal(term)) ? ReadObject(term, g_offActiveDish) : nullptr;
}

bool ReadName(void* term, std::wstring& out) {
    if (!class_ready::IsReady(g_group) || !IsTerminal(term)) return false;
    out = ReadFStringAt(term, g_offName);
    return true;
}

bool ReadLog(void* term, std::wstring& out) {
    if (!class_ready::IsReady(g_group) || !IsTerminal(term)) return false;
    out = ReadFStringAt(term, g_offLog);
    return true;
}

bool WriteLog(void* term, const std::wstring& text) {
    if (!class_ready::IsReady(g_group) || !IsTerminal(term)) return false;
    if (!WriteFStringField(term, g_offLog, text)) return false;
    ParamFrame f(TerminalFn(term, L"fixLog"));
    return f.valid() && Call(term, f);
}

bool CallInit(void* term, const std::wstring& name, bool hide, void* dish) {
    if (!class_ready::IsReady(g_group) || !IsTerminal(term)) return false;
    ParamFrame f(TerminalFn(term, kInit));
    if (!f.valid()) return false;
    // The frame's string may point at our buffer for the call: init copies it (ToLower) before it
    // keeps anything.
    FStringView v{const_cast<wchar_t*>(name.c_str()), static_cast<int32_t>(name.size() + 1),
                  static_cast<int32_t>(name.size() + 1)};
    const uint8_t h = hide ? 1 : 0;
    if (!f.SetRaw(L"name", &v, sizeof(v)) || !f.SetRaw(L"hide", &h, sizeof(h)) || !f.Set(L"dish", dish))
        return false;
    return Call(term, f);
}

bool RunCommand(void* term, const std::wstring& line) {
    if (!class_ready::IsReady(g_group) || !IsTerminal(term)) return false;
    if (!WriteFStringField(term, g_offCommand, line)) return false;
    ParamFrame f(TerminalFn(term, kEnterCommand));
    if (!f.valid()) return false;
    // enterCommand copies c into its locals and the ubergraph frame before it keeps anything.
    FStringView v{const_cast<wchar_t*>(line.c_str()), static_cast<int32_t>(line.size() + 1),
                  static_cast<int32_t>(line.size() + 1)};
    if (!f.SetRaw(L"c", &v, sizeof(v))) return false;
    return Call(term, f);
}

bool CallWriteToLog(void* term, const std::wstring& text, uint8_t bracketsType) {
    if (!class_ready::IsReady(g_group) || !IsTerminal(term)) return false;
    ParamFrame f(TerminalFn(term, kWriteToLog));
    if (!f.valid()) return false;
    // writeToLog concatenates B into a new string before it keeps anything.
    FStringView v{const_cast<wchar_t*>(text.c_str()), static_cast<int32_t>(text.size() + 1),
                  static_cast<int32_t>(text.size() + 1)};
    if (!f.SetRaw(L"B", &v, sizeof(v)) || !f.SetRaw(L"bracketsType", &bracketsType, sizeof(bracketsType)))
        return false;
    return Call(term, f);
}

bool CallEnter(void* term) {
    if (!class_ready::IsReady(g_group) || !IsTerminal(term)) return false;
    ParamFrame f(TerminalFn(term, L"Enter"));
    return f.valid() && Call(term, f);
}

bool FindsServer(void* term, const std::wstring& name) { return Finds(term, L"findServer", name); }
bool FindsDish(void* term, const std::wstring& name) { return Finds(term, L"findDish", name); }

bool ConsumeInput(void* term) {
    if (!class_ready::IsReady(g_group) || !IsTerminal(term)) return false;
    if (!WriteFStringField(term, g_offCommand, std::wstring())) return false;
    void* box = ReadObject(term, g_offTextBox);
    if (!box) return true;  // no text box: the input was the command alone
    uint8_t empty[ftext_utils::kFTextSize];
    if (!ftext_utils::EmptyFText(empty)) return false;
    ParamFrame f(g_fnSetText);
    if (!f.valid() || !f.SetRaw(L"InText", empty, sizeof(empty))) return false;
    return Call(box, f);
}

std::wstring PanelName(void* panel) {
    if (!panel || !R::IsLive(panel)) return {};
    return R::ToString(R::NameOf(panel));
}

void* FindPanelByName(const std::wstring& name) {
    if (name.empty() || !EnsureResolved()) return nullptr;
    void* desk = console_desk::Instance();
    if (!desk) return nullptr;
    const auto* arr = At<TArrayView>(desk, g_offDeskPanels);
    void* const* elems = arr->data && arr->num > 0 ? reinterpret_cast<void* const*>(arr->data) : nullptr;
    for (int32_t i = 0; elems && i < arr->num; ++i) {
        void* p = elems[i];
        if (p && R::IsLive(p) && R::ToString(R::NameOf(p)) == name) return p;
    }
    void* root = g_offDeskRoot >= 0 ? ReadObject(desk, g_offDeskRoot) : nullptr;
    return root && R::ToString(R::NameOf(root)) == name ? root : nullptr;
}

size_t Panels(void** out, size_t cap) {
    if (!out || !cap || !EnsureResolved()) return 0;
    void* desk = console_desk::Instance();
    if (!desk) return 0;
    const auto* arr = At<TArrayView>(desk, g_offDeskPanels);
    void* const* elems = arr->data && arr->num > 0 ? reinterpret_cast<void* const*>(arr->data) : nullptr;
    size_t n = 0;
    for (int32_t i = 0; elems && i < arr->num && n < cap; ++i)
        if (elems[i] && R::IsLive(elems[i])) out[n++] = elems[i];
    return n;
}

void* RootPanel() {
    if (!EnsureResolved() || g_offDeskRoot < 0) return nullptr;
    return ReadObject(console_desk::Instance(), g_offDeskRoot);
}

void* PanelDish(void* panel) {
    if (!panel || !R::IsLive(panel)) return nullptr;
    const int32_t off = R::FindPropertyOffset(R::ClassOf(panel), L"control_asDish");
    return ReadObject(panel, off);
}

}  // namespace ue_wrap::sat_console
