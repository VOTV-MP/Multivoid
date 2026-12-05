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
    if (wide.empty()) out.unread |= kUnreadName;
    else out.name = wide;
    if (!ReadAt(mound, g_off[cls].time, out.time)) out.unread |= kUnreadTime;
    if (!ReadAt(mound, g_off[cls].s, out.s)) out.unread |= kUnreadS;
    if (!ReadBool(mound, g_off[cls].grab, out.grab)) out.unread |= kUnreadGrab;
    if (!ReadBool(mound, g_off[cls].showItem, out.showItem)) out.unread |= kUnreadShowItem;
    return out.unread == 0 ? ReadState::Whole : ReadState::Partial;
}

bool Read(void* mound, Mound& out) { return ReadPartial(mound, out) == ReadState::Whole; }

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
    const R::FName fname = ue_wrap::fname_utils::StringToFName(m.name);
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
