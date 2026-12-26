// ue_wrap/devices/photography_plus.cpp -- see ue_wrap/devices/photography_plus.h.

#include "ue_wrap/devices/photography_plus.h"

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/field_io.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/world/world_singleton.h"

#include <chrono>
#include <cstring>
#include <cwchar>

namespace ue_wrap::photography_plus {
namespace {

namespace R = ue_wrap::reflection;
using Clock = std::chrono::steady_clock;

constexpr const wchar_t* kHandlerClass = L"pplus_SaveData_Handler_C";
constexpr const wchar_t* kModClass = L"ModActor_C";
constexpr const wchar_t* kModField = L"photoIndexesEntitySpooky";  // no other mod's actor declares it
constexpr int32_t kSaneValues = 4096;

CachedObjRef      g_handler;
CachedObjRef      g_mod;
Clock::time_point g_nextLook{};

R::InstanceOffset g_offValues{L"SaveVariables"};
R::InstanceOffset g_offLast{L"lastLargestPhotoIndex"};
R::InstanceOffset g_offCurrent{L"currentLargestPhotoIndex"};
R::InstanceOffset g_offInDrone{L"mundaneClassesInDrone"};

// Where each member of the mod's customSaveVariable lies. The members carry a tail the editor mints, so they are found by
// the start of their names.
struct Layout {
    void*   strct = nullptr;
    int32_t size = 0;
    int32_t id = -1, flag = -1, number = -1, real = -1, text = -1, vec = -1, xform = -1;
    uint8_t flagMask = 0;
    bool    ok = false;
};
Layout g_layout;

bool ResolveLayout(void* handler) {
    void* const s = R::PropertyArrayInnerStruct(R::ClassOf(handler), L"SaveVariables");
    if (!s) return false;
    if (g_layout.strct == s) return g_layout.ok;
    Layout l;
    l.strct = s;
    l.size = R::StructSize(s);
    int32_t vecSize = 0, xformSize = 0;
    for (const R::StructFieldInfo& f : R::EnumerateStructFields(s)) {
        const auto starts = [&](const wchar_t* p) { return f.name.compare(0, std::wcslen(p), p) == 0; };
        if (starts(L"VariableID_")) l.id = f.offset;
        else if (starts(L"BoolVal_")) R::FindBoolProperty(s, f.name.c_str(), l.flag, l.flagMask);
        else if (starts(L"IntVal_")) l.number = f.offset;
        else if (starts(L"FloatVal_")) l.real = f.offset;
        else if (starts(L"StringVal_")) l.text = f.offset;
        else if (starts(L"VectorVal_")) { l.vec = f.offset; vecSize = f.size; }
        else if (starts(L"TransformVal_")) { l.xform = f.offset; xformSize = f.size; }
    }
    l.ok = l.size > 0 && l.id >= 0 && l.flag >= 0 && l.flagMask != 0 && l.number >= 0 && l.real >= 0 && l.text >= 0 &&
           l.vec >= 0 && l.xform >= 0 && vecSize == 12 && xformSize == 48;
    if (!l.ok)
        UE_LOGE("photography_plus: its saved value is not the struct this build knows (size %d, id@%d flag@%d number@%d real@%d "
                "text@%d vec@%d/%d xform@%d/%d) -- its progress is left alone",
                l.size, l.id, l.flag, l.number, l.real, l.text, l.vec, vecSize, l.xform, xformSize);
    g_layout = l;
    return l.ok;
}

bool IsModClass(void* cls) { return cls && R::FindPropertyOffset(cls, kModField) >= 0; }

void Look() {
    const auto now = Clock::now();
    if (now < g_nextLook) return;
    g_nextLook = now + std::chrono::seconds(1);
    g_handler.Set(world_singleton::Find(kHandlerClass));
    if (!g_handler.Alive()) return;
    g_mod.Reset();
    for (void* const m : object_index::InstancesWhere([](void* cls, void*) {
             const wchar_t* const n = object_index::ClassListedName(cls);
             return n && std::wcscmp(n, kModClass) == 0 && IsModClass(cls);
         }))
        if (R::IsLive(m)) g_mod.Set(m);
}

void* Handler() { return g_handler.Alive() ? g_handler.Get() : nullptr; }
void* Mod() { return g_mod.Alive() ? g_mod.Get() : nullptr; }

template <class T>
T At(const uint8_t* base, int32_t off) {
    T v;
    std::memcpy(&v, base + off, sizeof(v));
    return v;
}

std::vector<std::wstring> Parts(const std::wstring& s) {
    std::vector<std::wstring> out;
    size_t at = 0;
    while (at < s.size()) {
        size_t end = s.find(L'|', at);
        if (end == std::wstring::npos) end = s.size();
        if (end > at) out.push_back(s.substr(at, end - at));
        at = end + 1;
    }
    return out;
}

// The ModActor's copies of a value under another name or shape than the value's own, as its load reads them.
struct Alias {
    const wchar_t* id;
    const wchar_t* field;
};
constexpr Alias kAliases[] = {
    {L"taskObjectName", L"nameTaskObjectName"},
    {L"droneMundanePhotoClasses", L"mundaneClassesInDrone"},
    {L"deactivatedTaskStructuresSaveVar", L"nameDeactivatedTaskStructures"},
    {L"mundaneClassesToExclude", L"mundaneClassesToExcludeForBestiary"},
    {L"entityClassesToExclude", L"entityClassesToExcludeForBestiary"},
};

void WriteNames(void* mod, int32_t off, const std::vector<std::wstring>& names) {
    // The array empties in place (a name needs no destructor) and fills again.
    auto* const view = reinterpret_cast<field_io::TArrayView*>(static_cast<uint8_t*>(mod) + off);
    if (view->num < 0 || (view->num > 0 && !view->data)) return;
    view->num = 0;
    for (const std::wstring& n : names) {
        const R::FName name = fname_utils::StringToFName(n);
        if (name.ComparisonIndex != 0) field_io::AppendToArrayField(mod, off, &name, sizeof(name));
    }
}

void WriteField(void* mod, const wchar_t* field, const Value& v) {
    void* const cls = R::ClassOf(mod);
    int32_t off = -1;
    std::wstring type;
    if (!R::PropertyOffsetAndClass(cls, field, off, type) || off < 0) return;  // a value the actor asks the array for each time
    if (type == L"BoolProperty") field_io::WriteBoolProperty(mod, field, v.flag);
    else if (type == L"IntProperty") field_io::WriteIntProperty(mod, field, v.number);
    else if (type == L"FloatProperty") field_io::WriteFloatProperty(mod, field, v.real);
    else if (type == L"StrProperty") field_io::WriteFStringField(mod, off, v.text);
    else if (type == L"NameProperty") {
        if (!v.text.empty()) field_io::WriteNameProperty(mod, field, v.text.c_str());
    } else if (type == L"ArrayProperty") {
        std::wstring element, strct;
        if (!R::ArrayElementType(cls, field, element, strct)) return;
        if (element == L"StrProperty") field_io::WriteFStringArrayField(mod, off, Parts(v.text));
        else if (element == L"NameProperty") WriteNames(mod, off, Parts(v.text));
    }
}

}  // namespace

bool Value::operator==(const Value& o) const {
    return id == o.id && flag == o.flag && number == o.number && std::memcmp(&real, &o.real, sizeof(real)) == 0 &&
           text == o.text && std::memcmp(vec, o.vec, sizeof(vec)) == 0 && std::memcmp(xform, o.xform, sizeof(xform)) == 0;
}

bool Present() {
    if (!g_handler.Alive() || !g_mod.Alive()) Look();
    void* const h = Handler();
    return h && Mod() && ResolveLayout(h);
}

bool IsModActor(void* obj) { return obj && IsModClass(R::ClassOf(obj)); }

void* Actor() { return Mod(); }

uintptr_t World() { return reinterpret_cast<uintptr_t>(Handler()); }

bool ReadAll(std::vector<Value>& out) {
    out.clear();
    if (!Present()) return false;
    void* const h = Handler();
    const int32_t off = g_offValues.Of(h);
    if (off < 0) return false;
    const auto view = At<field_io::TArrayView>(static_cast<uint8_t*>(h), off);
    if (view.num < 0 || view.num > kSaneValues || (view.num > 0 && !view.data)) return false;
    out.reserve(static_cast<size_t>(view.num));
    for (int32_t i = 0; i < view.num; ++i) {
        const uint8_t* const e = view.data + static_cast<size_t>(i) * static_cast<size_t>(g_layout.size);
        Value v;
        v.id = field_io::ReadFStringAt(e, g_layout.id);
        v.flag = (e[g_layout.flag] & g_layout.flagMask) != 0;
        v.number = At<int32_t>(e, g_layout.number);
        v.real = At<float>(e, g_layout.real);
        v.text = field_io::ReadFStringAt(e, g_layout.text);
        std::memcpy(v.vec, e + g_layout.vec, sizeof(v.vec));
        std::memcpy(v.xform, e + g_layout.xform, sizeof(v.xform));
        if (!v.id.empty()) out.push_back(std::move(v));
    }
    return true;
}

bool Write(const Value& v) {
    if (!Present() || v.id.empty()) return false;
    void* const h = Handler();
    void* const fn = R::FindFunction(R::ClassOf(h), L"SetModdedVariable");
    if (!fn) return false;
    ParamFrame f(fn);
    const int32_t at = f.valid() ? f.ParamOffset(L"SaveVariable") : -1;
    if (at < 0 || at + g_layout.size > f.FrameSize()) return false;
    // The two texts are lent for the call: the mod's function copies each member into its array.
    std::wstring id = v.id, text = v.text;
    uint8_t* const s = static_cast<uint8_t*>(f.data()) + at;
    const auto lend = [s](int32_t off, std::wstring& t) {
        const int32_t n = t.empty() ? 0 : static_cast<int32_t>(t.size()) + 1;
        const field_io::FStringView view{n ? t.data() : nullptr, n, n};
        std::memcpy(s + off, &view, sizeof(view));
    };
    lend(g_layout.id, id);
    lend(g_layout.text, text);
    if (v.flag) s[g_layout.flag] |= g_layout.flagMask;
    std::memcpy(s + g_layout.number, &v.number, sizeof(v.number));
    std::memcpy(s + g_layout.real, &v.real, sizeof(v.real));
    std::memcpy(s + g_layout.vec, v.vec, sizeof(v.vec));
    std::memcpy(s + g_layout.xform, v.xform, sizeof(v.xform));
    if (!Call(h, f)) return false;
    if (void* const mod = Mod()) {
        WriteField(mod, v.id.c_str(), v);
        for (const Alias& a : kAliases)
            if (v.id == a.id) WriteField(mod, a.field, v);
    }
    return true;
}

void ReloadPhotoNumbers() {
    void* const mod = Present() ? Mod() : nullptr;
    void* const fn = mod ? R::FindFunction(R::ClassOf(mod), L"setPhotoIndexMap") : nullptr;
    if (!fn) return;
    ParamFrame f(fn);
    if (f.valid()) Call(mod, f);
}

void NoteAlbumEnd(int32_t last) {
    void* const mod = Mod();
    if (!mod) return;
    for (R::InstanceOffset* const o : {&g_offLast, &g_offCurrent}) {
        const int32_t off = o->Of(mod);
        if (off >= 0) std::memcpy(static_cast<uint8_t*>(mod) + off, &last, sizeof(last));
    }
}

bool NotePaused() {
    void* const mod = Present() ? Mod() : nullptr;
    void* const fn = mod ? R::FindFunction(R::ClassOf(mod), L"OnGamePaused") : nullptr;
    ParamFrame f(fn);
    return fn && f.valid() && Call(mod, f);
}

bool NoteSpecialPhoto(const wchar_t* name) {
    void* const mod = Present() ? Mod() : nullptr;
    void* const fn = mod ? R::FindFunction(R::ClassOf(mod), L"Entity Photo Taken") : nullptr;
    ParamFrame f(fn);
    return fn && f.valid() && f.Set<bool>(L"entityIsSpecial", true) &&
           f.Set<R::FName>(L"nameOfSpecialEntity", fname_utils::StringToFName(name)) && Call(mod, f);
}

bool SaveOwnFile() {
    void* const h = Present() ? Handler() : nullptr;
    void* const fn = h ? R::FindFunction(R::ClassOf(h), L"SaveModdedData_HELL") : nullptr;
    ParamFrame f(fn);
    return fn && f.valid() && Call(h, f);
}

bool DeliveryWaiting() {
    void* const mod = Present() ? Mod() : nullptr;
    if (!mod) return false;
    for (const wchar_t* const field : {L"photoDeliveryOngoing", L"entityPhotoDeliveryOngoing"}) {
        int32_t off = -1;
        uint8_t mask = 0;
        if (R::FindBoolProperty(R::ClassOf(mod), field, off, mask) && (static_cast<const uint8_t*>(mod)[off] & mask)) return true;
    }
    const int32_t off = g_offInDrone.Of(mod);
    return off >= 0 && At<field_io::TArrayView>(static_cast<const uint8_t*>(mod), off).num > 0;
}

bool UpgradePrice(const std::wstring& id, int32_t& price) {
    void* const cls = object_index::ClassByName(L"laptopBestiaryUpgrade_C");
    if (!cls) return false;
    struct Ask {
        const std::wstring* id;
        int32_t offId, offPrice, price;
        bool    found;
    } ask{&id, R::FindPropertyOffset(cls, L"UpgradeInternalName"), R::FindPropertyOffset(cls, L"UpgradePrice"), 0, false};
    if (ask.offId < 0 || ask.offPrice < 0) return false;
    object_index::ForEachInstance(
        cls,
        [](void* ctx, void* obj, int32_t) {
            Ask& a = *static_cast<Ask*>(ctx);
            if (a.found || field_io::ReadFStringAt(obj, a.offId) != *a.id) return;
            a.price = At<int32_t>(static_cast<uint8_t*>(obj), a.offPrice);
            a.found = true;
        },
        &ask);
    if (ask.found) price = ask.price;
    return ask.found;
}

}  // namespace ue_wrap::photography_plus
