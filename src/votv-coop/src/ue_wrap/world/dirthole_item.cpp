// ue_wrap/world/dirthole_item.cpp -- see ue_wrap/world/dirthole_item.h.

#include "ue_wrap/world/dirthole_item.h"

#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_pawn.h"
#include "ue_wrap/world/world_singleton.h"

#include <cstring>

namespace ue_wrap::dirthole_item {
namespace {

namespace R  = ue_wrap::reflection;
namespace OI = ue_wrap::object_index;
namespace E  = ue_wrap::engine;

const wchar_t* const kClassNames[kClassCount] = {L"dirthole_item_C", L"dirthole_item_3am_C", L"dirthole_item_goreSlither_C"};
const wchar_t* const kClassPaths[kClassCount] = {L"/Game/objects/dirthole_item.dirthole_item_C",
                                                  L"/Game/objects/dirthole_item_3am.dirthole_item_3am_C",
                                                  L"/Game/objects/dirthole_item_goreSlither.dirthole_item_goreSlither_C"};

// The three class names as the engine's own FNames, made once: a class compares by its name's index, so a world that reloads
// the class at a new address still matches, and no comparison renders a name.
R::FName g_names[kClassCount] = {};
bool g_namesMade = false;

bool MakeNames() {
    if (g_namesMade) return true;
    if (!ue_wrap::fname_utils::Resolved()) return false;
    for (int i = 0; i < kClassCount; ++i) g_names[i] = ue_wrap::fname_utils::StringToFName(kClassNames[i]);
    g_namesMade = true;
    return true;
}

constexpr int32_t kMaxHeld = 65536;   // a corrupt TArray count never drives a runaway loop
constexpr size_t kMaxName = 255;

// A property's offset is cached for ONE class, so each of the three mound classes keeps its own: a list that alternates them
// re-walks no class's properties.
struct ClassOffsets {
    R::InstanceOffset name{L"name"}, time{L"time"}, s{L"s"}, ac{L"ac"};
    R::BoolOffset grab{L"grab"}, showItem{L"showItem"};
};
ClassOffsets g_off[kClassCount];
R::InstanceOffset g_heldOff{L"allDirtholeItems"};

template <class T>
bool ReadAt(void* obj, R::InstanceOffset& off, T& out) {
    const int32_t o = obj ? off.Of(obj) : -1;
    if (o < 0) return false;
    std::memcpy(&out, static_cast<const uint8_t*>(obj) + o, sizeof(T));
    return true;
}

template <class T>
bool WriteAt(void* obj, R::InstanceOffset& off, const T& value) {
    const int32_t o = obj ? off.Of(obj) : -1;
    if (o < 0) return false;
    std::memcpy(static_cast<uint8_t*>(obj) + o, &value, sizeof(T));
    return true;
}

bool ReadBool(void* obj, R::BoolOffset& off, bool& out) {
    int32_t byteOff = -1;
    uint8_t mask = 0;
    if (!obj || !off.Of(obj, byteOff, mask) || byteOff < 0) return false;
    out = (static_cast<const uint8_t*>(obj)[byteOff] & mask) != 0;
    return true;
}

bool WriteBool(void* obj, R::BoolOffset& off, bool value) {
    int32_t byteOff = -1;
    uint8_t mask = 0;
    if (!obj || !off.Of(obj, byteOff, mask) || byteOff < 0) return false;
    uint8_t& b = static_cast<uint8_t*>(obj)[byteOff];
    b = value ? static_cast<uint8_t>(b | mask) : static_cast<uint8_t>(b & ~mask);
    return true;
}

bool CallNoArg(void* object, const wchar_t* fnName) {
    if (!object) return false;
    void* fn = R::FindDispatchFunctionCached(R::ClassOf(object), fnName);
    if (!fn) return false;
    ParamFrame f(fn);
    return f.valid() && Call(object, f);
}

}  // namespace

const wchar_t* ClassName(int index) { return index >= 0 && index < kClassCount ? kClassNames[index] : nullptr; }

int ClassIndexOfClass(void* cls) {
    if (!cls || !MakeNames()) return -1;
    const R::FName& n = R::NameOf(cls);
    for (int i = 0; i < kClassCount; ++i)
        if (n.ComparisonIndex == g_names[i].ComparisonIndex && n.Number == g_names[i].Number) return i;
    return -1;
}

int ClassIndexOf(void* actor) { return actor ? ClassIndexOfClass(R::ClassOf(actor)) : -1; }

uint64_t HashName(const std::wstring& name) {
    constexpr uint64_t kPrime = 1099511628211ull;
    uint64_t h = 1469598103934665603ull;
    auto put = [&](uint32_t b) { h = (h ^ b) * kPrime; };
    for (size_t i = 0; i < name.size(); ++i) {
        uint32_t c = static_cast<uint16_t>(name[i]);
        if (c >= 0xD800 && c <= 0xDBFF && i + 1 < name.size()) {   // a surrogate pair is one code point
            const uint32_t lo = static_cast<uint16_t>(name[i + 1]);
            if (lo >= 0xDC00 && lo <= 0xDFFF) {
                c = 0x10000 + ((c - 0xD800) << 10) + (lo - 0xDC00);
                ++i;
            }
        }
        if (c < 0x80) {
            put(c);
        } else if (c < 0x800) {
            put(0xC0 | (c >> 6));
            put(0x80 | (c & 0x3F));
        } else if (c < 0x10000) {
            put(0xE0 | (c >> 12));
            put(0x80 | ((c >> 6) & 0x3F));
            put(0x80 | (c & 0x3F));
        } else {
            put(0xF0 | (c >> 18));
            put(0x80 | ((c >> 12) & 0x3F));
            put(0x80 | ((c >> 6) & 0x3F));
            put(0x80 | (c & 0x3F));
        }
    }
    return h;
}

ReadState ReadPartial(void* mound, Mound& out) {
    if (!mound || !R::IsLive(mound)) return ReadState::Gone;
    const int cls = ClassIndexOf(mound);
    if (cls < 0) return ReadState::Gone;
    out = Mound{};
    if (!E::TryGetActorLocation(mound, out.at)) return ReadState::Unplaced;
    out.cls = cls;
    ue_wrap::FRotator rot{};
    if (E::TryGetActorRotation(mound, rot)) out.yaw = rot.Yaw;
    else out.unread |= kUnreadYaw;
    R::FName name{};
    const std::wstring wide = ReadAt(mound, g_off[cls].name, name) ? R::ToString(name) : std::wstring();
    if (wide.empty()) {
        out.unread |= kUnreadName;
    } else {
        out.nameHash = HashName(wide);
        out.nameAscii = wide.size() <= kMaxName;
        for (wchar_t c : wide)
            if (c < 0x20 || c > 0x7e) out.nameAscii = false;
        if (out.nameAscii)
            for (wchar_t c : wide) out.name.push_back(static_cast<char>(c));
    }
    if (!ReadAt(mound, g_off[cls].time, out.time)) out.unread |= kUnreadTime;
    if (!ReadAt(mound, g_off[cls].s, out.s)) out.unread |= kUnreadS;
    if (!ReadBool(mound, g_off[cls].grab, out.grab)) out.unread |= kUnreadGrab;
    if (!ReadBool(mound, g_off[cls].showItem, out.showItem)) out.unread |= kUnreadShowItem;
    return out.unread == 0 ? ReadState::Whole : ReadState::Partial;
}

bool Read(void* mound, Mound& out) { return ReadPartial(mound, out) == ReadState::Whole && out.nameAscii; }

namespace {
R::InstanceOffset g_lootOff{L"loot"};                 // the spawner's TMap<FName, float>
R::InstanceOffset g_areasOff{L"allBuriedItemAreas"};  // the gamemode's TArray of buried-item areas
R::InstanceOffset g_areaItemsOff{L"items"};           // an area's TMap<FName, float>
constexpr int32_t kMaxItems = 4096;

// The keys of a TMap<FName, float> property: the map is a TSparseArray whose head {data, num, max} sits at the property, each element
// a TSetElement {FName key, float value, int32 hashNext, int32 hashIndex} of 20 bytes. The 20 is the size of the engine's 4.27
// TSetElement<TPair<FName, float>>, not read from this build (the table walk of ue_wrap/engine/data_table is measured for an 8-byte
// value); a cooked default map no entry was removed from has no free slot in it.
constexpr int32_t kMapElemStride = 20;
bool AddMapNames(void* obj, R::InstanceOffset& off, std::vector<ItemName>& out) {
    struct { uint8_t* data; int32_t num, max; } arr{};
    if (!ReadAt(obj, off, arr) || arr.num < 0 || arr.num > kMaxItems || (arr.num > 0 && !arr.data)) return false;
    for (int32_t i = 0; i < arr.num; ++i) {
        R::FName key{};
        std::memcpy(&key, arr.data + static_cast<size_t>(i) * kMapElemStride, sizeof(key));
        const std::wstring wide = R::ToString(key);
        bool ascii = !wide.empty() && wide.size() <= kMaxName;
        for (wchar_t c : wide)
            if (c < 0x20 || c > 0x7e) ascii = false;
        if (ascii) out.push_back({HashName(wide), std::string(wide.begin(), wide.end())});
    }
    return true;
}
}  // namespace

bool ReadItemNames(std::vector<ItemName>& out) {
    out.clear();
    OI::DrainAll();
    void* const cls = OI::ClassByName(L"undergroundGarbageSpawner_C");
    if (!cls) return false;
    // The table a roll draws from: the spawner's `loot` plus the `items` of the buried-item area the roll's place lies in
    // (prepareItems), so every area's.
    struct Ctx { std::vector<ItemName>* out; bool any; } ctx{&out, false};
    OI::ForEachInstance(cls, [](void* p, void* o, int32_t) {
        auto* x = static_cast<Ctx*>(p);
        if (!o || !R::IsLive(o) || R::NameStartsWith(R::NameOf(o), L"Default__")) return;
        if (AddMapNames(o, g_lootOff, *x->out)) x->any = true;
    }, &ctx);
    if (!ctx.any) return false;
    void* const gm = ue_wrap::world_singleton::Gamemode();
    struct { void** data; int32_t num, max; } areas{};
    if (ReadAt(gm, g_areasOff, areas) && areas.num > 0 && areas.num <= kMaxItems && areas.data)
        for (int32_t i = 0; i < areas.num; ++i)
            if (areas.data[i] && R::IsLive(areas.data[i])) AddMapNames(areas.data[i], g_areaItemsOff, out);
    return true;
}

void* AcOf(void* mound) {
    void* ac = nullptr;
    const int cls = ClassIndexOf(mound);
    return (cls >= 0 && ReadAt(mound, g_off[cls].ac, ac) && ac && R::IsLive(ac)) ? ac : nullptr;
}

// The array is a UPROPERTY of the gamemode, so the collector nulls an entry whose actor is pending kill and an entry still set is
// mapped on this thread: IsLive reads it safely.
bool ReadHeld(std::vector<void*>& out) {
    void* const gm = ue_wrap::world_singleton::Gamemode();
    struct { void** data; int32_t num, max; } arr{};
    if (!ReadAt(gm, g_heldOff, arr) || arr.num < 0 || arr.num > kMaxHeld || (arr.num > 0 && !arr.data)) return false;
    out.clear();
    for (int32_t i = 0; i < arr.num; ++i)
        if (arr.data[i] && R::IsLive(arr.data[i])) out.push_back(arr.data[i]);
    return true;
}

namespace {
ue_wrap::CachedObjRef g_cls[kClassCount];   // the class each index resolved to (a class outlives worlds)
bool g_loadFailed[kClassCount] = {};        // the path load of a class failed: not asked again until ForgetFailedLoads

// A class kept already, else one the index resolves by name; one the level has not loaded (the 3am and goreSlither mounds are rare)
// loads by its path, once per class: a burst of rows of one class dispatches one load, and a load that failed is not repeated.
void* ClassFor(int index) {
    if (index < 0 || index >= kClassCount) return nullptr;
    if (void* kept = g_cls[index].Get()) return kept;
    void* cls = OI::ClassByName(kClassNames[index]);
    if (!cls && !g_loadFailed[index]) {
        cls = ue_wrap::asset_load::LoadObjectByPath(kClassPaths[index]);
        if (!cls) g_loadFailed[index] = true;
    }
    if (cls) g_cls[index].Set(cls);
    return cls;
}
}  // namespace

void ForgetFailedLoads() {
    for (bool& failed : g_loadFailed) failed = false;
}

void* Spawn(const Mound& m) {
    void* const cls = ClassFor(m.cls);
    if (!cls) return nullptr;
    const ue_wrap::FRotator rot{0.f, m.yaw, 0.f};
    void* const actor = E::BeginDeferredSpawn(cls, m.at, rot);
    if (!actor) return nullptr;
    const R::FName fname = ue_wrap::fname_utils::StringToFName(std::wstring(m.name.begin(), m.name.end()));
    if (!WriteAt(actor, g_off[m.cls].name, fname) || !WriteAt(actor, g_off[m.cls].time, m.time) || !WriteAt(actor, g_off[m.cls].s, m.s) ||
        !WriteBool(actor, g_off[m.cls].grab, m.grab) || !WriteBool(actor, g_off[m.cls].showItem, m.showItem)) {
        if (E::FinishDeferredSpawn(actor, m.at, rot)) E::DestroyActor(actor);   // a begun actor is finished, then ended: never left half made
        return nullptr;
    }
    return E::FinishDeferredSpawn(actor, m.at, rot) ? actor : nullptr;
}

bool BuryItem(void* mound, void* prop) {
    if (!mound || !prop) return false;
    void* fn = R::FindDispatchFunctionCached(R::ClassOf(mound), L"buryItem");
    if (!fn) return false;
    ParamFrame f(fn);
    return f.valid() && f.Set<void*>(L"ac", prop) && Call(mound, f);
}

bool PullOut(void* mound) { return CallNoArg(mound, L"pullOut"); }

bool DigUp(void* prop) { return CallNoArg(prop, L"digUp"); }

}  // namespace ue_wrap::dirthole_item
