// ue_wrap/core/reflection_props.cpp -- the FProperty / FField walk family: function params, struct
// fields, property and param offsets, and the calibrated FStructProperty::Struct and FBoolProperty
// payload slots. Self-contained: public reflection primitives plus profile offsets, with its
// calibration statics beside them and no shared private state.

#include "ue_wrap/core/reflection_props.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/safe_read.h"
#include "ue_wrap/core/sdk_profile.h"

#include <cwchar>
#include <string>
#include <vector>

namespace ue_wrap::reflection {

namespace P = profile;
namespace O = profile::off;

// FField (not UObject) carries its name at a different offset than UObject.
static const FName& FieldName(void* field) {
    return *reinterpret_cast<FName*>(reinterpret_cast<uint8_t*>(field) + O::FField_NamePrivate);
}

std::vector<ParamInfo> FunctionParams(void* function) {
    std::vector<ParamInfo> params;
    if (!function) return params;
    auto* field = *reinterpret_cast<uint8_t**>(reinterpret_cast<uint8_t*>(function) +
                                               O::UStruct_ChildProperties);
    while (field) {
        const uint64_t flags = *reinterpret_cast<uint64_t*>(field + O::FProperty_PropertyFlags);
        if (flags & profile::cpf::Parm) {
            ParamInfo p;
            p.name = ToString(FieldName(field));
            p.offset = *reinterpret_cast<int32_t*>(field + O::FProperty_Offset_Internal);
            p.size = *reinterpret_cast<int32_t*>(field + O::FProperty_ElementSize) *
                     *reinterpret_cast<int32_t*>(field + O::FProperty_ArrayDim);
            p.flags = flags;
            params.push_back(std::move(p));
        }
        field = *reinterpret_cast<uint8_t**>(field + O::FField_Next);
    }
    return params;
}

int32_t FunctionFrameSize(void* function) {
    if (!function) return 0;
    return *reinterpret_cast<int32_t*>(reinterpret_cast<uint8_t*>(function) +
                                       O::UStruct_PropertiesSize);
}

int32_t StructSize(void* structOrClass) {
    if (!structOrClass) return 0;
    return *reinterpret_cast<int32_t*>(reinterpret_cast<uint8_t*>(structOrClass) +
                                       O::UStruct_PropertiesSize);
}

std::vector<StructFieldInfo> EnumerateStructFields(void* structOrClass) {
    std::vector<StructFieldInfo> fields;
    if (!structOrClass) return fields;
    // Same FField chain FunctionParams walks, but every member (no CPF_Parm
    // filter) and no SuperStruct climb -- a UScriptStruct holds all its members
    // in its own ChildProperties.
    auto* field = *reinterpret_cast<uint8_t**>(reinterpret_cast<uint8_t*>(structOrClass) +
                                               O::UStruct_ChildProperties);
    while (field) {
        StructFieldInfo f;
        f.name = ToString(FieldName(field));
        f.offset = *reinterpret_cast<int32_t*>(field + O::FProperty_Offset_Internal);
        f.size = *reinterpret_cast<int32_t*>(field + O::FProperty_ElementSize) *
                 *reinterpret_cast<int32_t*>(field + O::FProperty_ArrayDim);
        f.flags = *reinterpret_cast<uint64_t*>(field + O::FProperty_PropertyFlags);
        fields.push_back(std::move(f));
        field = *reinterpret_cast<uint8_t**>(field + O::FField_Next);
    }
    return fields;
}

int32_t FindPropertyOffset(void* owningClass, const wchar_t* propName) {
    if (!owningClass || !propName) return -1;
    // Walk OWN ChildProperties, then climb SuperStruct on a miss. UE4 BP-generated classes inline
    // BP-added properties directly into the leaf class's chain, so a local-only scan happens to
    // work for every call site that targets a BP property -- but the moment an accessor targets an
    // inherited native UE4 UPROPERTY (APawn::bCanAffectNavigationGeneration queried with
    // `mainPlayer_C` as the owner, say), a local-only scan would silently return -1. The loop is
    // bounded at 32 hops to cap a pathological cycle.
    void* cls = owningClass;
    for (int hops = 0; hops < 32 && cls; ++hops) {
        auto* field = *reinterpret_cast<uint8_t**>(reinterpret_cast<uint8_t*>(cls) +
                                                   O::UStruct_ChildProperties);
        while (field) {
            // Case-insensitive (FName first-registration casing -- see NameEquals).
            if (::_wcsicmp(ToString(FieldName(field)).c_str(), propName) == 0) {
                return *reinterpret_cast<int32_t*>(field + O::FProperty_Offset_Internal);
            }
            field = *reinterpret_cast<uint8_t**>(field + O::FField_Next);
        }
        cls = *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(cls) + O::UStruct_SuperStruct);
    }
    return -1;
}

int32_t InstanceOffset::Of(void* obj) {
    void* const cls = obj ? ClassOf(obj) : nullptr;
    if (!cls) return -1;
    if (cls != cls_ || !IsLiveByIndex(cls_, clsIdx_) || SlotSerial(clsIdx_) != clsSerial_) {
        cls_ = cls;
        clsIdx_ = InternalIndexOf(cls);
        clsSerial_ = AllocateSlotSerial(clsIdx_);
        off_ = FindPropertyOffset(cls, prop_);
        if (off_ < 0)
            UE_LOGW("reflection: the loaded %ls declares no '%ls'", ClassNameOf(obj).c_str(), prop_);
        else
            UE_LOGI("reflection: %ls.%ls @0x%04X", ClassNameOf(obj).c_str(), prop_, off_);
    }
    return off_;
}

bool BoolOffset::Of(void* obj, int32_t& byteOffset, uint8_t& mask) {
    void* const cls = obj ? ClassOf(obj) : nullptr;
    if (!cls) return false;
    if (cls != cls_ || !IsLiveByIndex(cls_, clsIdx_) || SlotSerial(clsIdx_) != clsSerial_) {
        cls_ = cls;
        clsIdx_ = InternalIndexOf(cls);
        clsSerial_ = AllocateSlotSerial(clsIdx_);
        off_ = -1;
        mask_ = 0;
        if (!FindBoolProperty(cls, prop_, off_, mask_) || off_ < 0) {
            off_ = -1;
            UE_LOGW("reflection: the loaded %ls declares no bool '%ls'", ClassNameOf(obj).c_str(), prop_);
        }
    }
    if (off_ < 0) return false;
    byteOffset = off_;
    mask = mask_;
    return true;
}

int32_t ParamOffset::Of(void* function) {
    if (!function) return -1;
    if (function != fn_ || !IsLiveByIndex(fn_, fnIdx_) || SlotSerial(fnIdx_) != fnSerial_) {
        fn_ = function;
        fnIdx_ = InternalIndexOf(function);
        fnSerial_ = AllocateSlotSerial(fnIdx_);
        off_ = FindParamOffset(function, param_);
    }
    return off_;
}

int32_t LocalOffset::Of(void* function) {
    if (!function) return -1;
    if (function != fn_ || !IsLiveByIndex(fn_, fnIdx_) || SlotSerial(fnIdx_) != fnSerial_) {
        fn_ = function;
        fnIdx_ = InternalIndexOf(function);
        fnSerial_ = AllocateSlotSerial(fnIdx_);
        off_ = -1;
        for (const StructFieldInfo& f : EnumerateStructFields(function)) {
            if (::_wcsicmp(f.name.c_str(), name_) == 0) {
                off_ = f.offset;
                break;
            }
        }
    }
    return off_;
}

int32_t FindParamOffset(void* function, const wchar_t* paramName) {
    if (!function || !paramName) return -1;
    for (const ParamInfo& p : FunctionParams(function)) {
        // Case-insensitive (FName first-registration casing -- see NameEquals).
        if (::_wcsicmp(p.name.c_str(), paramName) == 0) return p.offset;
    }
    return -1;
}

int32_t FindParamSize(void* function, const wchar_t* paramName) {
    if (!function || !paramName) return -1;
    for (const ParamInfo& p : FunctionParams(function)) {
        if (::_wcsicmp(p.name.c_str(), paramName) == 0) return p.size;  // as FindParamOffset
    }
    return -1;
}

namespace {

// The FField* of an instance property by (case-insensitive) name -- the same
// SuperStruct-climbing walk as FindPropertyOffset, returning the field itself
// so callers can read property-subclass payloads (FStructProperty::Struct).
uint8_t* FindPropertyField(void* owningClass, const wchar_t* propName) {
    if (!owningClass || !propName) return nullptr;
    void* cls = owningClass;
    for (int hops = 0; hops < 32 && cls; ++hops) {
        auto* field = *reinterpret_cast<uint8_t**>(reinterpret_cast<uint8_t*>(cls) +
                                                   O::UStruct_ChildProperties);
        while (field) {
            if (::_wcsicmp(ToString(FieldName(field)).c_str(), propName) == 0)
                return field;
            field = *reinterpret_cast<uint8_t**>(field + O::FField_Next);
        }
        cls = *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(cls) + O::UStruct_SuperStruct);
    }
    return nullptr;
}

bool PlausibleHeapPtr(void* p) {
    const auto v = reinterpret_cast<uintptr_t>(p);
    return v > 0x10000 && v < 0x0000800000000000ull && (v & 7) == 0;
}

// True iff `p` is a live UObject whose class is a script-struct meta-class.
// Used to VALIDATE a candidate FStructProperty::Struct slot read: the wrong
// slot holds an FField* (PostConstructLinkNext), which is not in GUObjectArray
// and can never pass IsLive's slot back-pointer check.
bool LooksLikeScriptStruct(void* p) {
    if (!PlausibleHeapPtr(p) || !IsLive(p)) return false;
    void* cls = ClassOf(p);
    if (!cls) return false;
    const FName& cn = NameOf(cls);
    return NameEquals(cn, L"UserDefinedStruct") || NameEquals(cn, L"ScriptStruct");
}

// FStructProperty::Struct slot offset, calibrated once per process (build-
// dependent: 0x70 on stock UE4.27 FProperty, 0x78 on padded builds).
int32_t g_structPropSlot = -1;

}  // namespace

void* PropertyInnerStruct(void* owningClass, const wchar_t* propName) {
    uint8_t* field = FindPropertyField(owningClass, propName);
    if (!field) return nullptr;
    if (g_structPropSlot >= 0) {
        void* p = *reinterpret_cast<void**>(field + g_structPropSlot);
        return LooksLikeScriptStruct(p) ? p : nullptr;
    }
    for (int32_t cand : { 0x70, 0x78 }) {
        void* p = *reinterpret_cast<void**>(field + cand);
        if (LooksLikeScriptStruct(p)) {
            g_structPropSlot = cand;
            UE_LOGI("reflection: FStructProperty::Struct slot calibrated to +0x%X "
                    "(property '%ls' -> struct '%ls')",
                    cand, propName, ToString(NameOf(p)).c_str());
            return p;
        }
    }
    return nullptr;
}

void* PropertyArrayInnerStruct(void* owningClass, const wchar_t* propName) {
    uint8_t* field = FindPropertyField(owningClass, propName);
    if (!field) return nullptr;
    // FArrayProperty::Inner is the first member after the FProperty base, the same boundary as FStructProperty::Struct, and
    // the inner FStructProperty carries its Struct at that boundary too: so one candidate slot serves both reads, and a
    // candidate passes only when the second read lands on a live script struct.
    for (int32_t cand : { 0x70, 0x78 }) {
        if (g_structPropSlot >= 0 && cand != g_structPropSlot) continue;
        void* inner = nullptr;
        if (!SafeReadBytes(field + cand, &inner, sizeof(inner)) || !PlausibleHeapPtr(inner)) continue;
        void* st = nullptr;
        if (!SafeReadBytes(static_cast<uint8_t*>(inner) + cand, &st, sizeof(st)) || !LooksLikeScriptStruct(st)) continue;
        return st;
    }
    return nullptr;
}

bool PropertyOffsetAndClass(void* owningStruct, const wchar_t* propName, int32_t& outOffset,
                            std::wstring& outClassName) {
    outOffset = -1;
    outClassName.clear();
    const uint8_t* field = FindPropertyField(owningStruct, propName);
    if (!field) return false;
    outOffset = *reinterpret_cast<const int32_t*>(field + O::FProperty_Offset_Internal);
    // FField::ClassPrivate (an FFieldClass*, its Name first): RE-UE4SS MemberVariableLayout_4_27_Template.ini
    // [FField] [FFieldClass], the read script_fingerprint makes for a property's type.
    const uint8_t* const fieldClass = *reinterpret_cast<const uint8_t* const*>(field + O::FField_ClassPrivate);
    if (fieldClass) outClassName = ToString(*reinterpret_cast<const FName*>(fieldClass + O::FFieldClass_Name));
    return true;
}

bool ArrayElementType(void* owningStruct, const wchar_t* propName, std::wstring& elementClass, std::wstring& structName) {
    elementClass.clear();
    structName.clear();
    uint8_t* const field = FindPropertyField(owningStruct, propName);
    if (!field || g_structPropSlot < 0) return false;
    uint8_t* inner = nullptr;
    uint8_t* fieldClass = nullptr;
    FName className{};
    if (!SafeReadBytes(field + g_structPropSlot, &inner, sizeof(inner)) || !PlausibleHeapPtr(inner) ||
        !SafeReadBytes(inner + O::FField_ClassPrivate, &fieldClass, sizeof(fieldClass)) || !PlausibleHeapPtr(fieldClass) ||
        !SafeReadBytes(fieldClass + O::FFieldClass_Name, &className, sizeof(className)))
        return false;
    elementClass = ToString(className);
    if (elementClass.size() < 8 || elementClass.compare(elementClass.size() - 8, 8, L"Property") != 0) {
        elementClass.clear();   // the slot did not hold a field
        return false;
    }
    void* st = nullptr;
    if (elementClass == L"StructProperty" && SafeReadBytes(inner + g_structPropSlot, &st, sizeof(st)) && LooksLikeScriptStruct(st))
        structName = ToString(NameOf(st));
    return true;
}

void* PropertySignature(void* owningClass, const wchar_t* propName) {
    uint8_t* const field = FindPropertyField(owningClass, propName);
    if (!field) return nullptr;
    // FDelegateProperty and FMulticastDelegateProperty carry SignatureFunction first after the FProperty base, the same
    // boundary as FStructProperty::Struct: a candidate passes only when it lands on a live function object.
    for (int32_t cand : { 0x70, 0x78 }) {
        if (g_structPropSlot >= 0 && cand != g_structPropSlot) continue;
        void* fn = nullptr;
        if (!SafeReadBytes(field + cand, &fn, sizeof(fn)) || !PlausibleHeapPtr(fn) || !IsLive(fn)) continue;
        void* const cls = ClassOf(fn);
        if (!cls) continue;
        const FName& cn = NameOf(cls);
        if (NameEquals(cn, L"Function") || NameEquals(cn, L"DelegateFunction")) return fn;
    }
    return nullptr;
}

void* PropertyEnum(void* owningStruct, const wchar_t* propName) {
    uint8_t* field = FindPropertyField(owningStruct, propName);
    if (!field) return nullptr;
    for (int32_t cand : { 0x70, 0x78 }) {
        if (g_structPropSlot >= 0 && cand != g_structPropSlot) continue;  // one boundary per build
        void* p = *reinterpret_cast<void**>(field + cand);
        if (!PlausibleHeapPtr(p) || !IsLive(p)) continue;
        void* cls = ClassOf(p);
        if (!cls) continue;
        const FName& cn = NameOf(cls);
        if (NameEquals(cn, L"UserDefinedEnum") || NameEquals(cn, L"Enum")) return p;
    }
    return nullptr;
}

namespace {

// FBoolProperty payload slot (= sizeof(FProperty), same boundary as
// FStructProperty::Struct above). -1 until calibrated.
int32_t g_boolPropSlot = -1;

// Payload shape check on {FieldSize, ByteOffset, ByteMask, FieldMask}:
// FieldSize must be 1 (uint8-backed UPROPERTY bool) and ByteMask a single set
// bit. The wrong candidate slot reads bytes out of a pointer, which
// practically never passes both.
bool BoolPayloadShapeOk(const uint8_t* payload) {
    return payload[0] == 1 && payload[1] <= 3 && payload[2] != 0 &&
           (payload[2] & (payload[2] - 1)) == 0;
}

// Calibrate g_boolPropSlot against an engine invariant: USceneComponent's CDO
// has bVisible SET (components are visible by default). A candidate slot must
// both look like a payload AND read that bit as 1 off the CDO.
void CalibrateBoolPropSlot() {
    if (g_boolPropSlot >= 0) return;
    void* cls = FindClass(L"SceneComponent");
    void* cdo = FindClassDefaultObject(L"SceneComponent");
    uint8_t* field = cls ? FindPropertyField(cls, L"bVisible") : nullptr;
    if (field && cdo) {
        const int32_t base = *reinterpret_cast<int32_t*>(field + O::FProperty_Offset_Internal);
        for (int32_t cand : { 0x70, 0x78 }) {
            const uint8_t* payload = field + cand;
            if (!BoolPayloadShapeOk(payload)) continue;
            const uint8_t byte = *(reinterpret_cast<const uint8_t*>(cdo) + base + payload[1]);
            if (byte & payload[2]) {
                g_boolPropSlot = cand;
                UE_LOGI("reflection: FBoolProperty payload slot calibrated to +0x%X "
                        "(SceneComponent CDO bVisible mask %02X)", cand, payload[2]);
                return;
            }
        }
    }
    UE_LOGW("reflection: FBoolProperty slot calibration failed (SceneComponent "
            "bVisible anchor unavailable) -- bitfield reads fall back to shape-only");
}

}  // namespace

bool FindBoolProperty(void* owningStruct, const wchar_t* propName,
                      int32_t& outByteOffset, uint8_t& outMask) {
    uint8_t* field = FindPropertyField(owningStruct, propName);
    if (!field) return false;
    const int32_t base = *reinterpret_cast<int32_t*>(field + O::FProperty_Offset_Internal);
    CalibrateBoolPropSlot();
    if (g_boolPropSlot >= 0) {
        const uint8_t* payload = field + g_boolPropSlot;
        if (!BoolPayloadShapeOk(payload)) return false;  // not a bool property
        outByteOffset = base + payload[1];
        outMask = payload[2];
        return true;
    }
    // Calibration anchor unavailable: accept the first shape-valid candidate.
    for (int32_t cand : { 0x70, 0x78 }) {
        const uint8_t* payload = field + cand;
        if (BoolPayloadShapeOk(payload)) {
            outByteOffset = base + payload[1];
            outMask = payload[2];
            return true;
        }
    }
    return false;
}

void ClassFunctions(void* cls, std::vector<void*>& out) {
    if (!cls) return;
    constexpr int kMaxChildren = 65536;  // a link that loops cannot hold the caller
    void* f = *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(cls) + O::UStruct_Children);
    for (int hops = 0; f && hops < kMaxChildren; ++hops) {
        void* const meta = ClassOf(f);
        if (meta && NameEquals(NameOf(meta), L"Function")) out.push_back(f);
        f = *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(f) + O::UField_Next);
    }
}

namespace {

// The live objects a TArray of object pointers at `header` holds, appended to `out`. False, `out` untouched, when the
// header does not read as an array.
bool AppendObjectArray(const void* header, std::vector<void*>& out) {
    struct Array {
        void** data;
        int32_t num;
        int32_t max;
    } a{};
    constexpr int32_t kMaxReferences = 65536;
    if (!SafeReadBytes(header, &a, sizeof(a))) return false;
    if (a.num < 0 || a.num > a.max || a.max > kMaxReferences || (a.num > 0 && !a.data)) return false;
    std::vector<void*> read;
    read.reserve(static_cast<size_t>(a.num));
    for (int32_t i = 0; i < a.num; ++i) {
        void* o = nullptr;
        if (!SafeReadBytes(a.data + i, &o, sizeof(o))) return false;
        if (o && IsLive(o)) read.push_back(o);
    }
    out.insert(out.end(), read.begin(), read.end());
    return true;
}

}  // namespace

bool ScriptObjectReferences(void* ustruct, std::vector<void*>& out) {
    return ustruct && AppendObjectArray(static_cast<const uint8_t*>(ustruct) + O::UStruct_ScriptObjectRefs, out);
}

std::vector<ObjectPropertyInfo> ObjectProperties(void* ustruct) {
    std::vector<ObjectPropertyInfo> found;
    if (!ustruct) return found;
    auto* field = *reinterpret_cast<uint8_t**>(reinterpret_cast<uint8_t*>(ustruct) + O::UStruct_ChildProperties);
    while (field) {
        const uint8_t* const kind = *reinterpret_cast<const uint8_t* const*>(field + O::FField_ClassPrivate);
        if (kind && NameEquals(*reinterpret_cast<const FName*>(kind + O::FFieldClass_Name), L"ObjectProperty")) {
            void* const typed = *reinterpret_cast<void**>(field + O::FProperty_TypeObject);
            if (typed && IsLive(typed))
                found.push_back({ToString(FieldName(field)), *reinterpret_cast<int32_t*>(field + O::FProperty_Offset_Internal),
                                 typed});
        }
        field = *reinterpret_cast<uint8_t**>(field + O::FField_Next);
    }
    return found;
}

void ObjectArrayValues(void* ustruct, const void* instance, std::vector<void*>& out) {
    if (!ustruct || !instance) return;
    auto* field = *reinterpret_cast<uint8_t**>(reinterpret_cast<uint8_t*>(ustruct) + O::UStruct_ChildProperties);
    for (; field; field = *reinterpret_cast<uint8_t**>(field + O::FField_Next)) {
        const uint8_t* const kind = *reinterpret_cast<const uint8_t* const*>(field + O::FField_ClassPrivate);
        if (!kind || !NameEquals(*reinterpret_cast<const FName*>(kind + O::FFieldClass_Name), L"ArrayProperty"))
            continue;
        // FArrayProperty::Inner sits where every property's type object does. The place is the profile's, not the one
        // another read may not have calibrated yet: a list built without it would differ from the other machine's.
        uint8_t* inner = nullptr;
        uint8_t* innerKind = nullptr;
        FName innerName{};
        if (!SafeReadBytes(field + O::FProperty_TypeObject, &inner, sizeof(inner)) || !PlausibleHeapPtr(inner) ||
            !SafeReadBytes(inner + O::FField_ClassPrivate, &innerKind, sizeof(innerKind)) ||
            !PlausibleHeapPtr(innerKind) ||
            !SafeReadBytes(innerKind + O::FFieldClass_Name, &innerName, sizeof(innerName)) ||
            !NameEquals(innerName, L"ObjectProperty"))
            continue;
        const int32_t offset = *reinterpret_cast<int32_t*>(field + O::FProperty_Offset_Internal);
        AppendObjectArray(static_cast<const uint8_t*>(instance) + offset, out);
    }
}

int32_t FindPropertyOffsetByPrefix(void* owningStruct, const wchar_t* prefix) {
    if (!owningStruct || !prefix) return -1;
    // BP UserDefinedStruct members carry GUID-mangled names
    // ("decoded_5_A9CAC26F..."): the human prefix is stable across recooks,
    // the GUID suffix is not -- so struct-member access resolves by prefix.
    // Same walk as FindPropertyOffset (UScriptStruct and UClass share the
    // UStruct ChildProperties layout); NameStartsWith is the zero-alloc
    // case-insensitive compare (FName first-registration casing).
    void* s = owningStruct;
    for (int hops = 0; hops < 32 && s; ++hops) {
        auto* field = *reinterpret_cast<uint8_t**>(reinterpret_cast<uint8_t*>(s) +
                                                   O::UStruct_ChildProperties);
        while (field) {
            if (NameStartsWith(FieldName(field), prefix)) {
                return *reinterpret_cast<int32_t*>(field + O::FProperty_Offset_Internal);
            }
            field = *reinterpret_cast<uint8_t**>(field + O::FField_Next);
        }
        s = *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(s) + O::UStruct_SuperStruct);
    }
    return -1;
}


}  // namespace ue_wrap::reflection
