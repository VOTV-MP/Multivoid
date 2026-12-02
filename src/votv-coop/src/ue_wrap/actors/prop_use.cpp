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
    // Per class name, a failed read too: a class's default object does not change while the class is loaded, and the caller
    // passes a class it found loaded.
    struct Known {
        float v;
        bool  ok;
    };
    static std::unordered_map<std::wstring, Known> sKnown;
    if (!spongeClass) return false;
    const std::wstring name = R::ToString(R::NameOf(spongeClass));
    if (const auto it = sKnown.find(name); it != sKnown.end()) {
        if (it->second.ok) strength = it->second.v;
        return it->second.ok;
    }
    Known k{0.f, false};
    int32_t off = -1;
    std::wstring type;
    if (R::PropertyOffsetAndClass(spongeClass, L"strength", off, type) && off >= 0 && type == L"FloatProperty") {
        if (void* const cdo = R::FindClassDefaultObject(name.c_str())) {
            const float v = *reinterpret_cast<const float*>(static_cast<const uint8_t*>(cdo) + off);
            if (std::isfinite(v) && v >= 0.f) k = {v, true};
        }
    }
    sKnown.emplace(name, k);
    if (k.ok) strength = k.v;
    return k.ok;
bool ReadClassFixes(const wchar_t* className, int32_t& fixes) {
    // Kept per class, by its lowercased name, a miss as well as a read: a Blueprint's default does not change, a class the
    // caller asks about is loaded (the hand's class matched under a loaded base) and stays so, and the object array is walked
    // once to find the default object.
    struct Known { bool ok; int32_t value; };
    static std::unordered_map<std::wstring, Known> sKnown;
    if (!className || !*className) return false;
    std::wstring key = className;
    for (wchar_t& c : key) c = static_cast<wchar_t>(std::towlower(c));
    if (const auto it = sKnown.find(key); it != sKnown.end()) {
        if (it->second.ok) fixes = it->second.value;
        return it->second.ok;
    }
    Known k{false, 0};
    void* const cdo = R::FindClassDefaultObject(className);
    int32_t off = -1;
    std::wstring type;
    if (cdo && R::PropertyOffsetAndClass(R::ClassOf(cdo), L"fixes", off, type) && off >= 0 && type == L"IntProperty") {
        k.ok = true;
        std::memcpy(&k.value, static_cast<const uint8_t*>(cdo) + off, sizeof(k.value));
    }
    sKnown.emplace(std::move(key), k);
    if (k.ok) fixes = k.value;
    return k.ok;
}

}  // namespace ue_wrap::prop_use
