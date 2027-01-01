// ue_wrap/world/cave_spawner.cpp -- see ue_wrap/world/cave_spawner.h.

#include "ue_wrap/world/cave_spawner.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/engine/engine_attach.h"
#include "ue_wrap/engine/engine_component.h"
#include "ue_wrap/world/world_singleton.h"

#include <cstdint>
#include <cstring>

namespace ue_wrap::cave_spawner {
namespace {

namespace R = reflection;

// The component the spawner's own variable `name` holds, or null.
void* Component(void* spawner, const wchar_t* name) {
    if (!spawner || !R::IsLive(spawner)) return nullptr;
    const int32_t off = R::FindPropertyOffset(R::ClassOf(spawner), name);
    if (off < 0) return nullptr;
    void* component = nullptr;
    std::memcpy(&component, static_cast<const uint8_t*>(spawner) + off, sizeof(component));
    return component && R::IsLive(component) ? component : nullptr;
}

bool CanPlayBit(void* spawner, int32_t& off, uint8_t& mask) {
    return spawner && R::IsLive(spawner) && R::FindBoolProperty(R::ClassOf(spawner), L"canPlay", off, mask) && off >= 0;
}

// The block's own call, which leaves `bHiddenInGame` as it is.
bool SetVisibility(void* component, bool visible) {
    ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(component), L"SetVisibility"));
    return f.valid() && f.Set<bool>(L"bNewVisibility", visible) && f.Set<bool>(L"bPropagateToChildren", true) &&
           Call(component, f);
}

}  // namespace

void* Find() { return world_singleton::Find(L"antibreatherSPawner_C"); }

bool Read(void* spawner, bool& shut, bool& canPlay) {
    void* const rock = Component(spawner, L"blockRock");
    int32_t off = -1;
    uint8_t mask = 0;
    bool visible = false;
    if (!rock || !engine::ReadComponentVisible(rock, visible) || !CanPlayBit(spawner, off, mask)) return false;
    shut = visible;
    canPlay = (static_cast<const uint8_t*>(spawner)[off] & mask) != 0;
    return true;
}

bool Write(void* spawner, bool shut, bool canPlay) {
    void* const rock = Component(spawner, L"blockRock");
    int32_t off = -1;
    uint8_t mask = 0;
    if (!rock || !CanPlayBit(spawner, off, mask)) return false;
    if (!SetVisibility(rock, shut) || !engine::SetComponentCollisionEnabled(rock, shut ? 3 : 0)) return false;
    uint8_t* const base = static_cast<uint8_t*>(spawner);
    base[off] = static_cast<uint8_t>(canPlay ? (base[off] | mask) : (base[off] & ~mask));
    return true;
}

bool StandsInEntry(void* spawner, void* actor) {
    return engine::IsOverlappingActor(Component(spawner, L"caveEntryCheck"), actor);
}

int RockCollision(void* spawner) { return engine::GetComponentCollisionEnabled(Component(spawner, L"blockRock")); }

}  // namespace ue_wrap::cave_spawner
