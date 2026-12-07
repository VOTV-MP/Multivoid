// ue_wrap/actors/prop_use.cpp -- see ue_wrap/actors/prop_use.h.

#include "ue_wrap/actors/prop_use.h"

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/field_io.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/engine/hit_result.h"

#include <cmath>
#include <cstring>
#include <cwctype>
#include <string>
#include <unordered_map>
#include <utility>

namespace ue_wrap::prop_use {
namespace {

namespace R = ue_wrap::reflection;

// A bitfield bool read from the class of the instance it is asked with: the class is held by its slot and serial, so a
// class a world reload re-created at the same address is asked again, and a class that does not declare the field
// stays unreadable without a second walk.
struct BoolField {
    const wchar_t*      name;
    ue_wrap::CachedObjRef cls;
    int32_t             off = -1;
    uint8_t             mask = 0;
    bool                ok = false;
};

bool ReadBool(BoolField& f, void* obj, bool& out) {
    void* cls = R::ClassOf(obj);
    if (!cls) return false;
    if (!f.cls.Is(cls)) {
        f.cls.Set(cls);
        f.ok = R::FindBoolProperty(cls, f.name, f.off, f.mask);
    }
    if (!f.ok) return false;
    out = (*(reinterpret_cast<const uint8_t*>(obj) + f.off) & f.mask) != 0;
    return true;
}

template <class T>
bool ReadAt(R::InstanceOffset& off, void* obj, T& out) {
    const int32_t o = off.Of(obj);
    if (o < 0) return false;
    std::memcpy(&out, reinterpret_cast<const uint8_t*>(obj) + o, sizeof(T));
    return true;
}

// The value of the field `field` (an FField class `type`: "FloatProperty", "IntProperty") on the default object of the
// Blueprint class named `className`, as the bytes of a T. The default object is found once, by walking the object array;
// the answer is kept per class and field, a failed read too: a loaded class's default object does not change, and the
// callers pass a class they found loaded. False when the class has no default object, or no such field of that type.
bool ReadClassDefaultRaw(const wchar_t* className, const wchar_t* field, const wchar_t* type, void* out, size_t size) {
    struct Known {
        bool          ok;
        unsigned char bytes[8];
    };
    static std::unordered_map<std::wstring, Known> sKnown;
    if (!className || !*className || size > sizeof(Known::bytes)) return false;
    std::wstring key = className;
    for (wchar_t& c : key) c = static_cast<wchar_t>(std::towlower(c));
    key += L'|';
    key += field;
    if (const auto it = sKnown.find(key); it != sKnown.end()) {
        if (it->second.ok) std::memcpy(out, it->second.bytes, size);
        return it->second.ok;
    }
    Known k{};
    void* const cdo = R::FindClassDefaultObject(className);
    int32_t off = -1;
    std::wstring found;
    if (cdo && R::PropertyOffsetAndClass(R::ClassOf(cdo), field, off, found) && off >= 0 && found == type) {
        k.ok = true;
        std::memcpy(k.bytes, static_cast<const uint8_t*>(cdo) + off, size);
    }
    sKnown.emplace(std::move(key), k);
    if (k.ok) std::memcpy(out, k.bytes, size);
    return k.ok;
}

template <class T>
bool ReadClassDefault(const wchar_t* className, const wchar_t* field, const wchar_t* type, T& out) {
    return ReadClassDefaultRaw(className, field, type, &out, sizeof(T));
}

}  // namespace

bool CallActionOptionIndex(void* prop, void* player, void* hitComponent, const FVector& hitLocation, uint8_t action,
                           void* lookAtComponent) {
    if (!prop || !R::IsLive(prop) || !player) return false;
    void* fn = R::FindDispatchFunctionCached(R::ClassOf(prop), L"actionOptionIndex");
    if (!fn) return false;
    ParamFrame f(fn);
    return f.valid() && f.Set<void*>(L"player", player) && hit_result::Write(f, L"hit", prop, hitComponent, hitLocation) &&
           f.Set<uint8_t>(L"action", action) && f.Set<void*>(L"lookAtComponent", lookAtComponent) && Call(prop, f);
}

bool CallPlayerUsedOn(void* prop, void* player, void* hitComponent, const FVector& hitLocation, void* lookAtComponent,
                      void* holdObject, R::FName holdPropName) {
    if (!prop || !R::IsLive(prop) || !player) return false;
    void* fn = R::FindDispatchFunctionCached(R::ClassOf(prop), L"playerUsedOn");
    if (!fn) return false;
    ParamFrame f(fn);
    return f.valid() && f.Set<void*>(L"player", player) && hit_result::Write(f, L"hit", prop, hitComponent, hitLocation) &&
           f.Set<void*>(L"lookAtComponent", lookAtComponent) && f.Set<void*>(L"holdObject", holdObject) &&
           f.SetRaw(L"holdPropName", &holdPropName, static_cast<int32_t>(sizeof(holdPropName))) && Call(prop, f);
}

bool CallUnpackSpawn(void* prop) {
    if (!prop || !R::IsLive(prop)) return false;
    void* fn = R::FindDispatchFunctionCached(R::ClassOf(prop), L"spawn");
    if (!fn) return false;
    ParamFrame f(fn);
    return f.valid() && Call(prop, f);
}

bool ReadUnpackDropCount(void* prop, int32_t& num) {
    static R::InstanceOffset sDrop{L"drop"};
    if (!prop || !R::IsLive(prop)) return false;
    const int32_t o = sDrop.Of(prop);
    if (o < 0) return false;
    num = reinterpret_cast<const field_io::TArrayView*>(static_cast<const uint8_t*>(prop) + o)->num;
    return true;
}

bool ReadFoodUse(void* prop, int32_t& uses, bool& notEdible) {
    static R::InstanceOffset sUses{L"uses"};
    static BoolField sNotEdible{L"notEdible", {}};
    if (!prop || !R::IsLive(prop)) return false;
    int32_t u = 0;
    bool n = false;
    if (!ReadAt(sUses, prop, u) || !ReadBool(sNotEdible, prop, n)) return false;
    uses = u;
    notEdible = n;
    return true;
}

bool ReadSoapAmount(void* soap, int32_t& amount) {
    static R::InstanceOffset sAmount{L"soapAmount"};
    return soap && R::IsLive(soap) && ReadAt(sAmount, soap, amount);
}

bool ReadSpongeSoap(void* sponge, float& amount) {
    static R::InstanceOffset sAmount{L"soapAmount"};
    return sponge && R::IsLive(sponge) && ReadAt(sAmount, sponge, amount);
}

bool ReadSpongeClassStrength(void* spongeClass, float& strength) {
    if (!spongeClass) return false;
    float v = 0.f;
    if (!ReadClassDefault(R::ToString(R::NameOf(spongeClass)).c_str(), L"strength", L"FloatProperty", v) || !std::isfinite(v) ||
        v < 0.f)
        return false;
    strength = v;
    return true;
}

bool ReadClassFixes(const wchar_t* className, int32_t& fixes) {
    return ReadClassDefault(className, L"fixes", L"IntProperty", fixes);
}

}  // namespace ue_wrap::prop_use
