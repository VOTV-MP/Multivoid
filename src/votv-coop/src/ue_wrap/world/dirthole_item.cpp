// ue_wrap/world/dirthole_item.cpp -- see ue_wrap/world/dirthole_item.h.

#include "ue_wrap/world/dirthole_item.h"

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

R::InstanceOffset g_nameOff{L"name"};
R::InstanceOffset g_timeOff{L"time"};
R::InstanceOffset g_sOff{L"s"};
R::InstanceOffset g_acOff{L"ac"};
R::InstanceOffset g_heldOff{L"allDirtholeItems"};
R::BoolOffset g_grabOff{L"grab"};
R::BoolOffset g_showOff{L"showItem"};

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

bool Read(void* mound, Mound& out) {
    if (!mound || !R::IsLive(mound)) return false;
    const int cls = ClassIndexOf(mound);
    if (cls < 0) return false;
    ue_wrap::FRotator rot{};
    R::FName name{};
    if (!E::TryGetActorLocation(mound, out.at) || !E::TryGetActorRotation(mound, rot) || !ReadAt(mound, g_nameOff, name) ||
        !ReadAt(mound, g_timeOff, out.time) || !ReadAt(mound, g_sOff, out.s) || !ReadBool(mound, g_grabOff, out.grab) ||
        !ReadBool(mound, g_showOff, out.showItem))
        return false;
    const std::wstring wide = R::ToString(name);
    if (wide.empty() || wide.size() > kMaxName) return false;
    out.name.clear();
    for (wchar_t c : wide) {
        if (c < 0x20 || c > 0x7e) return false;
        out.name.push_back(static_cast<char>(c));
    }
    out.cls = cls;
    out.yaw = rot.Yaw;
    return true;
}

void* AcOf(void* mound) {
    void* ac = nullptr;
    return (ReadAt(mound, g_acOff, ac) && ac && R::IsLive(ac)) ? ac : nullptr;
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

void* Spawn(const Mound& m) {
    const wchar_t* const clsName = ClassName(m.cls);
    void* const cls = clsName ? OI::ClassByName(clsName) : nullptr;
    if (!cls) return nullptr;
    const ue_wrap::FRotator rot{0.f, m.yaw, 0.f};
    void* const actor = E::BeginDeferredSpawn(cls, m.at, rot);
    if (!actor) return nullptr;
    const R::FName fname = ue_wrap::fname_utils::StringToFName(std::wstring(m.name.begin(), m.name.end()));
    if (!WriteAt(actor, g_nameOff, fname) || !WriteAt(actor, g_timeOff, m.time) || !WriteAt(actor, g_sOff, m.s) ||
        !WriteBool(actor, g_grabOff, m.grab) || !WriteBool(actor, g_showOff, m.showItem)) {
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
