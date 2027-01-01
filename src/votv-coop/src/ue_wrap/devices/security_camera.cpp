// ue_wrap/devices/security_camera.cpp -- see ue_wrap/devices/security_camera.h. The class, the two bits'
// offsets and masks are resolved from the live class by name; a name that does not resolve leaves the
// camera out, said once, since a guessed offset would write whatever a newer build keeps there.

#include "ue_wrap/devices/security_camera.h"

#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/component_calls.h"
#include "ue_wrap/core/field_io.h"
#include "ue_wrap/core/ftext_utils.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"

#include <cstdint>

namespace ue_wrap::security_camera {
namespace {

namespace R = reflection;

constexpr const wchar_t* kBaseClass   = L"prop_camera_bad_C";
constexpr const wchar_t* kCursedClass = L"prop_camera_cursed_C";
constexpr const wchar_t* kWidgetClass = L"ui_laptop_C";

// A BP bool: its byte and the mask of its bit. The class layout, the same in every world, so it is read once.
struct Bit { int32_t off = -1; uint8_t mask = 0; };

CachedObjRef g_base;     // the base class as this world holds it
CachedObjRef g_cursed;
Bit  g_active, g_light;
bool g_bitsResolved = false;
Bit  g_spec;  // resolved apart from the two bits: the laptop's camera lane alone needs it
bool g_specUnusable = false;
bool g_bitsUnusable = false;  // the class loaded and a bit did not resolve: said once, left out

// A class kept only while its slot and serial still hold it (a Blueprint class can get a new object in a
// new world), looked up by name again otherwise: one object-index lookup, no walk.
void* ClassFor(CachedObjRef& ref, const wchar_t* name) {
    if (void* c = ref.Get()) return c;
    void* c = object_index::ClassByName(name);
    if (c) ref.Set(c);
    return c;
}

bool ReadBit(void* obj, const Bit& b) {
    return (*(reinterpret_cast<const uint8_t*>(obj) + b.off) & b.mask) != 0;
}

void WriteBit(void* obj, const Bit& b, bool on) {
    uint8_t& byte = *(reinterpret_cast<uint8_t*>(obj) + b.off);
    byte = on ? static_cast<uint8_t>(byte | b.mask) : static_cast<uint8_t>(byte & ~b.mask);
}

bool SpecResolved() {
    if (g_spec.off >= 0) return true;
    if (g_specUnusable) return false;
    void* cls = ClassFor(g_base, kBaseClass);
    if (!cls) return false;
    Bit spec;
    if (!R::FindBoolProperty(cls, L"spec", spec.off, spec.mask) || spec.off < 0) {
        g_specUnusable = true;
        UE_LOGE("security_camera: %ls.spec did not resolve by name -- the watched light is left out of the sync",
                kBaseClass);
        return false;
    }
    g_spec = spec;
    return true;
}

// The three aim targets' offsets, resolved apart from the bits, once from the base class.
int32_t g_rotX = -1, g_rotY = -1, g_zoom = -1;
bool g_aimResolved = false;
bool g_aimUnusable = false;

bool AimResolved() {
    if (g_aimResolved) return true;
    if (g_aimUnusable) return false;
    void* cls = ClassFor(g_base, kBaseClass);
    if (!cls) return false;
    const int32_t x = R::FindPropertyOffset(cls, L"rot_X");
    const int32_t y = R::FindPropertyOffset(cls, L"rot_Y");
    const int32_t zoom = R::FindPropertyOffset(cls, L"zoom");
    if (x < 0 || y < 0 || zoom < 0) {
        g_aimUnusable = true;
        UE_LOGE("security_camera: %ls.rot_X / .rot_Y / .zoom did not resolve by name (%d %d %d) -- where a camera "
                "looks is left out of the sync", kBaseClass, x, y, zoom);
        return false;
    }
    g_rotX = x;
    g_rotY = y;
    g_zoom = zoom;
    g_aimResolved = true;
    return true;
}

float& FloatAt(void* obj, int32_t off) { return *reinterpret_cast<float*>(reinterpret_cast<uint8_t*>(obj) + off); }

R::InstanceOffset g_sliderX{L"Slider_camX"};
R::InstanceOffset g_sliderY{L"Slider_camY"};
R::InstanceOffset g_sliderZ{L"Slider_camZ"};

bool SetSlider(void* widget, R::InstanceOffset& member, float value) {
    const int32_t off = member.Of(widget);
    if (off < 0) return false;
    void* slider = *reinterpret_cast<void* const*>(reinterpret_cast<const uint8_t*>(widget) + off);
    if (!slider || !R::IsLive(slider)) return false;
    void* fn = R::FindDispatchFunctionCached(R::ClassOf(slider), L"SetValue");
    if (!fn) return false;
    ParamFrame f(fn);
    return f.Set<float>(L"InValue", value) && Call(slider, f);
}

int32_t g_nameOff = -1;  // cameraName, resolved apart from the rest
bool g_nameUnusable = false;

bool NameResolved() {
    if (g_nameOff >= 0) return true;
    if (g_nameUnusable) return false;
    void* cls = ClassFor(g_base, kBaseClass);
    if (!cls) return false;
    const int32_t off = R::FindPropertyOffset(cls, L"cameraName");
    if (off < 0) {
        g_nameUnusable = true;
        UE_LOGE("security_camera: %ls.cameraName did not resolve by name -- camera names are left out of the sync",
                kBaseClass);
        return false;
    }
    g_nameOff = off;
    return true;
}

R::InstanceOffset g_widgetSlots{L"camSlots"};  // ui_laptop_C::camSlots
R::InstanceOffset g_slotCam{L"cam"};           // uicomp_camSlot_C::cam
R::InstanceOffset g_slotBox{L"EditableTextBox_342"};

void* ObjectAt(const void* obj, R::InstanceOffset& member, void* instance) {
    const int32_t off = member.Of(instance);
    if (off < 0) return nullptr;
    void* held = *reinterpret_cast<void* const*>(reinterpret_cast<const uint8_t*>(obj) + off);
    return (held && R::IsLive(held)) ? held : nullptr;
}

// A slot's name box told to show `text`, a minted FText.
bool SetSlotBoxText(void* slot, const uint8_t (&text)[ftext_utils::kFTextSize]) {
    void* box = ObjectAt(slot, g_slotBox, slot);
    void* fn = box ? R::FindDispatchFunctionCached(R::ClassOf(box), L"SetText") : nullptr;
    if (!fn) return false;
    ParamFrame f(fn);
    return f.SetRaw(L"InText", text, sizeof(text)) && Call(box, f);
}

// The widget events the game binds to the camera panel's controls.
constexpr const wchar_t* kSlotPress =
    L"BndEvt__Button_33_K2Node_ComponentBoundEvent_0_OnButtonClickedEvent__DelegateSignature";
constexpr const wchar_t* kNameCommit =
    L"BndEvt__umg_camSlot_EditableTextBox_342_K2Node_ComponentBoundEvent_2_OnEditableTextBoxCommittedEvent__DelegateSignature";
constexpr const wchar_t* kListRefresh =
    L"BndEvt__Button_camUpd_K2Node_ComponentBoundEvent_11_OnButtonClickedEvent__DelegateSignature";
constexpr const wchar_t* kAimChanged[3] = {
    L"BndEvt__Slider_camX_K2Node_ComponentBoundEvent_14_OnFloatValueChangedEvent__DelegateSignature",
    L"BndEvt__Slider_camY_K2Node_ComponentBoundEvent_13_OnFloatValueChangedEvent__DelegateSignature",
    L"BndEvt__Slider_camZ_K2Node_ComponentBoundEvent_15_OnFloatValueChangedEvent__DelegateSignature",
};

// The key each camera class carries by default, read from its default object once per class object.
struct DefaultKey { CachedObjRef cls; std::wstring key; };
constexpr int kMaxDefaults = 4;
DefaultKey g_defaults[kMaxDefaults];
int g_defaultCount = 0;  // entries filled, up to kMaxDefaults
int g_defaultNext = 0;   // the entry the next class takes

std::wstring DefaultKeyOf(void* cam) {
    void* cls = R::ClassOf(cam);
    for (int i = 0; i < g_defaultCount; ++i)
        if (g_defaults[i].cls.Is(cls)) return g_defaults[i].key;
    // The class's default object is among its listed instances: found there, with no walk of the object array. The
    // camera's own class by design: a subclass has a default object (and a default key) of its own.
    void* cdo = nullptr;
    object_index::ForEachInstance(cls,
        [](void* ctx, void* obj, int32_t) {
            auto* out = static_cast<void**>(ctx);
            if (!*out && R::NameStartsWith(R::NameOf(obj), L"Default__")) *out = obj;
        },
        &cdo);
    if (!cdo) return std::wstring();  // not listed (yet): asked again, never cached as an empty default
    std::wstring key = prop::GetKeyString(cdo);
    // Four camera classes are the most a cook holds; a full table, or an entry a world reload killed, is
    // overwritten round-robin.
    DefaultKey& slot = g_defaults[g_defaultNext];
    g_defaultNext = (g_defaultNext + 1) % kMaxDefaults;
    if (g_defaultCount < kMaxDefaults) ++g_defaultCount;
    slot.cls.Set(cls);
    slot.key = key;
    return key;
}

R::InstanceOffset g_widgetCam{L"cam"};  // ui_laptop_C::cam

}  // namespace

bool EnsureResolved() {
    if (g_bitsResolved) return true;
    if (g_bitsUnusable) return false;
    void* cls = ClassFor(g_base, kBaseClass);
    if (!cls) return false;
    Bit active, light;
    if (!R::FindBoolProperty(cls, L"active", active.off, active.mask) ||
        !R::FindBoolProperty(cls, L"isLight", light.off, light.mask) || active.off < 0 || light.off < 0) {
        g_bitsUnusable = true;
        UE_LOGE("security_camera: %ls.active / .isLight did not resolve by name (active@%d isLight@%d) -- the "
                "cameras are left out of the sync", kBaseClass, active.off, light.off);
        return false;
    }
    g_active = active;
    g_light = light;
    g_bitsResolved = true;
    UE_LOGI("security_camera: resolved %ls active@0x%04X/0x%02X isLight@0x%04X/0x%02X", kBaseClass,
            static_cast<unsigned>(active.off), static_cast<unsigned>(active.mask),
            static_cast<unsigned>(light.off), static_cast<unsigned>(light.mask));
    return true;
}

bool IsCameraClass(void* obj) {
    if (!obj) return false;
    void* base = ClassFor(g_base, kBaseClass);
    void* cls = base ? R::ClassOf(obj) : nullptr;
    return cls && R::IsDescendantOfAny(cls, &base, 1);
}

bool IsCursed(void* obj) {
    if (!obj) return false;
    void* cursed = ClassFor(g_cursed, kCursedClass);
    void* cls = cursed ? R::ClassOf(obj) : nullptr;
    return cls && R::IsDescendantOfAny(cls, &cursed, 1);
}

std::wstring KeyOf(void* cam) {
    if (!IsCameraClass(cam)) return std::wstring();
    std::wstring key = prop::GetKeyString(cam);
    if (key.empty() || key == L"None") return std::wstring();
    if (key == DefaultKeyOf(cam)) return std::wstring();
    return key;
}

bool IsCamera(void* obj) { return IsCameraClass(obj) && !KeyOf(obj).empty(); }

bool ReadActive(void* cam, bool& on) {
    if (!cam || !EnsureResolved() || !IsCameraClass(cam)) return false;
    on = ReadBit(cam, g_active);
    return true;
}

bool ReadLight(void* cam, bool& on) {
    if (!cam || !EnsureResolved() || !IsCameraClass(cam)) return false;
    on = ReadBit(cam, g_light);
    return true;
}

bool WriteActive(void* cam, bool on) {
    if (!cam || !EnsureResolved() || !IsCameraClass(cam)) return false;
    WriteBit(cam, g_active, on);
    return true;
}

bool WriteLight(void* cam, bool on) {
    if (!cam || !EnsureResolved() || !IsCameraClass(cam)) return false;
    WriteBit(cam, g_light, on);
    return true;
}

bool ReadSpec(void* cam, bool& on) {
    if (!cam || !SpecResolved() || !IsCameraClass(cam)) return false;
    on = ReadBit(cam, g_spec);
    return true;
}

bool WriteSpec(void* cam, bool on) {
    if (!cam || !SpecResolved() || !IsCameraClass(cam)) return false;
    WriteBit(cam, g_spec, on);
    return true;
}

bool ReadAim(void* cam, float& x, float& y, float& zoom) {
    if (!cam || !AimResolved() || !IsCameraClass(cam)) return false;
    x = FloatAt(cam, g_rotX);
    y = FloatAt(cam, g_rotY);
    zoom = FloatAt(cam, g_zoom);
    return true;
}

bool CallAddAngle(void* cam, float x, float y, float zoom) {
    if (!IsCameraClass(cam)) return false;
    void* fn = R::FindDispatchFunctionCached(R::ClassOf(cam), L"addAngle");
    if (!fn) return false;
    ParamFrame f(fn);
    return f.Set<float>(L"rot_X", x) && f.Set<float>(L"rot_Y", y) && f.Set<float>(L"zoom", zoom) && Call(cam, f);
}

bool SetLaptopAimSliders(void* widget, float x, float y, float zoom) {
    if (!widget) return false;
    const bool sx = SetSlider(widget, g_sliderX, x);
    const bool sy = SetSlider(widget, g_sliderY, y);
    const bool sz = SetSlider(widget, g_sliderZ, zoom);
    return sx && sy && sz;
}

bool ReadName(void* cam, std::wstring& name) {
    if (!cam || !NameResolved() || !IsCameraClass(cam)) return false;
    name = field_io::ReadFStringAt(cam, g_nameOff);
    return true;
}

bool WriteName(void* cam, const std::wstring& name) {
    if (!cam || !NameResolved() || !IsCameraClass(cam)) return false;
    return field_io::WriteFStringField(cam, g_nameOff, name);
}

void* SlotCamOf(void* slot) { return slot ? ObjectAt(slot, g_slotCam, slot) : nullptr; }

int SetLaptopSlotNames(void* widget, void* cam, const std::wstring& name) {
    if (!widget || !cam) return 0;
    const int32_t off = g_widgetSlots.Of(widget);
    if (off < 0) return 0;
    const auto& slots = *reinterpret_cast<const field_io::TArrayView*>(reinterpret_cast<const uint8_t*>(widget) + off);
    uint8_t text[ftext_utils::kFTextSize];
    if (!slots.data || !ftext_utils::MintFText(name.c_str(), text)) return 0;
    int written = 0;
    for (int32_t i = 0; i < slots.num; ++i) {
        void* slot = reinterpret_cast<void* const*>(slots.data)[i];
        if (!slot || !R::IsLive(slot) || SlotCamOf(slot) != cam) continue;
        if (SetSlotBoxText(slot, text)) ++written;
    }
    return written;
}

void LaptopSlots(void* widget, std::vector<void*>& slots) {
    if (!widget) return;
    const int32_t off = g_widgetSlots.Of(widget);
    if (off < 0) return;
    const auto& list = *reinterpret_cast<const field_io::TArrayView*>(reinterpret_cast<const uint8_t*>(widget) + off);
    for (int32_t i = 0; list.data && i < list.num; ++i) {
        void* slot = reinterpret_cast<void* const*>(list.data)[i];
        if (slot && R::IsLive(slot)) slots.push_back(slot);
    }
}

bool CallSlotPress(void* slot) { return slot && component_calls::CallParamlessNamed(slot, kSlotPress); }

bool CallLaptopCamRefresh(void* widget) { return widget && component_calls::CallParamlessNamed(widget, kListRefresh); }

bool CallLaptopAimChanged(void* widget, int axis, float value) {
    if (!widget || axis < 0 || axis > 2) return false;
    void* fn = R::FindDispatchFunctionCached(R::ClassOf(widget), kAimChanged[axis]);
    if (!fn) return false;
    ParamFrame f(fn);
    return f.Set<float>(L"Value", value) && Call(widget, f);
}

bool CommitSlotName(void* slot, const std::wstring& name) {
    if (!slot) return false;
    uint8_t text[ftext_utils::kFTextSize];
    if (!ftext_utils::MintFText(name.c_str(), text) || !SetSlotBoxText(slot, text)) return false;
    void* fn = R::FindDispatchFunctionCached(R::ClassOf(slot), kNameCommit);
    if (!fn) return false;
    ParamFrame f(fn);
    constexpr uint8_t kOnEnter = 1;  // ETextCommit::OnEnter
    return f.SetRaw(L"Text", text, sizeof(text)) && f.Set<uint8_t>(L"CommitMethod", kOnEnter) && Call(slot, f);
}

bool CallUpd(void* cam) { return cam && component_calls::CallParamlessNamed(cam, L"upd"); }

bool CallUpdState(void* cam) { return cam && component_calls::CallParamlessNamed(cam, L"updState"); }

void* LaptopCamOf(void* widget) {
    if (!widget) return nullptr;
    const int32_t off = g_widgetCam.Of(widget);
    if (off < 0) return nullptr;
    void* cam = *reinterpret_cast<void* const*>(reinterpret_cast<const uint8_t*>(widget) + off);
    return (cam && R::IsLive(cam)) ? cam : nullptr;
}

bool CallUpdCam(void* widget) { return widget && component_calls::CallParamlessNamed(widget, L"updCam"); }

int RefreshLaptopsShowing(void* cam) {
    if (!cam) return 0;
    void* cls = object_index::ClassByName(kWidgetClass);
    if (!cls) return 0;
    // The widgets are collected first and called after: the walk's callback must not create objects, and a
    // repaint is a UFunction.
    struct Found { void* widgets[4]; int n = 0; void* cam; } found{};
    found.cam = cam;
    object_index::ForEachInstance(cls,
        [](void* ctx, void* widget, int32_t) {
            auto* f = static_cast<Found*>(ctx);
            if (f->n < 4 && LaptopCamOf(widget) == f->cam) f->widgets[f->n++] = widget;
        },
        &found);
    int repainted = 0;
    for (int i = 0; i < found.n; ++i)
        if (CallUpdCam(found.widgets[i])) ++repainted;
    return repainted;
}

void* LaptopWidget() {
    void* cls = object_index::ClassByName(kWidgetClass);
    if (!cls) return nullptr;
    void* found = nullptr;
    object_index::ForEachInstance(cls,
        [](void* ctx, void* widget, int32_t) {
            auto* out = static_cast<void**>(ctx);
            if (!*out && !R::NameStartsWith(R::NameOf(widget), L"Default__")) *out = widget;
        },
        &found);
    return found;
}

bool SetLaptopCam(void* widget, void* cam) {
    if (!widget) return false;
    const int32_t off = g_widgetCam.Of(widget);
    if (off < 0) return false;
    *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(widget) + off) = cam;
    return true;
}

bool CallLaptopLightClick(void* widget) {
    return widget && component_calls::CallParamlessNamed(
        widget, L"BndEvt__umg_laptop_Button_camFl_K2Node_ComponentBoundEvent_31_OnButtonClickedEvent__DelegateSignature");
}

}  // namespace ue_wrap::security_camera
