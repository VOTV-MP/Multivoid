// ue_wrap/devices/generator.cpp -- see ue_wrap/devices/generator.h. Offsets are the class's layout, read by name when the
// class_ready group is ready and dropped when a class of it is unlisted; verbs resolve on the instance in hand through the
// dispatch cache.

#include "ue_wrap/devices/generator.h"

#include "ue_wrap/actors/item_spawn.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/class_ready.h"
#include "ue_wrap/core/component_calls.h"
#include "ue_wrap/core/field_io.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/sdk_profile_names.h"
#include "ue_wrap/engine/engine.h"            // SpawnActor
#include "ue_wrap/engine/engine_component.h"  // GetComponentLocation
#include "ue_wrap/engine/hit_result.h"
#include "ue_wrap/world/world_singleton.h"

#include <cmath>
#include <cstdint>
#include <string>

namespace ue_wrap::generator {
namespace {

namespace R = reflection;
namespace P = profile;

class_ready::Group* g_group = nullptr;
int32_t  g_offList = -1;          // mainGamemode_C.generators
int32_t  g_offBroken = -1;
uint8_t  g_maskBroken = 0;
int32_t  g_offCyc = -1;
uint8_t  g_maskCyc = 0;
int32_t  g_offCycle = -1;
int32_t  g_offUpgrade = -1;
int32_t  g_offButton = -1;        // button_activate
int32_t  g_offTrigger = -1;       // triggerWhenCompleted
int32_t  g_offUpgradeRoot = -1;   // upgradeRoot
int32_t  g_offLookButton = -1;    // lookAtButton, the drill's press
uint8_t  g_maskLookButton = 0;
int32_t  g_offLookUpgrade = -1;   // lookAtUpgrade, the drill's install
uint8_t  g_maskLookUpgrade = 0;
int32_t  g_offUpgradeButtons = -1;  // upgradeButtons, the drill's install
int32_t  g_offUpgradeMeshes = -1;   // upgradeMeshes, the drill's read of what updUpgrades built
ue_wrap::CachedObjRef g_upgradeCls;  // prop_transformerUpgrade_C
int32_t  g_offPanelObj = -1;      // panelObj, the drill's puzzle shortcut
int32_t  g_offTurnOn = -1;        // turnon, the drill's read of the last cue

constexpr const wchar_t* kVerbs[] = { L"break", L"fullFix", L"damage", L"update", L"updUpgrades" };

bool ReadBit(void* obj, int32_t off, uint8_t mask) {
    return (*(reinterpret_cast<const uint8_t*>(obj) + off) & mask) != 0;
}

void WriteBit(void* obj, int32_t off, uint8_t mask, bool v) {
    uint8_t& b = *(reinterpret_cast<uint8_t*>(obj) + off);
    b = v ? static_cast<uint8_t>(b | mask) : static_cast<uint8_t>(b & ~mask);
}

int32_t& IntAt(void* gen, int32_t off) { return *reinterpret_cast<int32_t*>(reinterpret_cast<uint8_t*>(gen) + off); }

void* ObjectAt(void* obj, int32_t off) {
    return off < 0 ? nullptr : *reinterpret_cast<void* const*>(reinterpret_cast<const uint8_t*>(obj) + off);
}

bool CallVerb(void* gen, const wchar_t* verb) {
    return gen && class_ready::IsReady(g_group) && component_calls::CallParamlessNamed(gen, verb);
}

// The Activate route's last step: its `triggerWhenCompleted`, when set and a trigger, run as runTrigger(gen, 0).
// False when there is none.
bool RunCompletionTrigger(void* gen) {
    void* trigger = ObjectAt(gen, g_offTrigger);
    if (!trigger || !R::IsLive(trigger)) return false;
    // The Activate route casts it to the trigger interface and calls runTrigger(this, 0); an actor without the
    // verb is not a trigger, and the route skips it the same way.
    void* fn = R::FindDispatchFunctionCached(R::ClassOf(trigger), L"runTrigger");
    ParamFrame f(fn);
    return fn && f.valid() && f.Set<void*>(L"owner", gen) && f.Set<int32_t>(L"index", 0) && Call(trigger, f);
}


// A miss on a loaded class refuses the wrapper for that listing, said once (a loaded class gains no member later).
bool Refuse(const wchar_t* what) {
    UE_LOGE("generator: %ls did not resolve on a loaded class -- the grid's generator rows are OFF for this listing", what);
    return false;
}

// The generator class and the gamemode are loaded, and again each time either is listed anew (class_ready): the list of
// generators, and every offset and verb of the generator, BY NAME.
bool OnReady(void*, void* const* classes) {
    void* const cls = classes[0];
    g_offList = R::FindPropertyOffset(classes[1], L"generators");
    if (g_offList < 0) return Refuse(L"mainGamemode_C::generators");
    int32_t offBroken = -1, offCyc = -1;
    uint8_t maskBroken = 0, maskCyc = 0;
    if (!R::FindBoolProperty(cls, L"isBroken", offBroken, maskBroken)) return Refuse(L"isBroken");
    if (!R::FindBoolProperty(cls, L"cyc", offCyc, maskCyc)) return Refuse(L"cyc");
    const int32_t offCycle = R::FindPropertyOffset(cls, L"cycle");
    if (offCycle < 0) return Refuse(L"cycle");
    const int32_t offUpgrade = R::FindPropertyOffset(cls, L"upgradeLevel");
    if (offUpgrade < 0) return Refuse(L"upgradeLevel");
    const int32_t offButton = R::FindPropertyOffset(cls, L"button_activate");
    if (offButton < 0) return Refuse(L"button_activate");
    const int32_t offTrigger = R::FindPropertyOffset(cls, L"triggerWhenCompleted");
    if (offTrigger < 0) return Refuse(L"triggerWhenCompleted");
    const int32_t offUpgradeRoot = R::FindPropertyOffset(cls, L"upgradeRoot");
    if (offUpgradeRoot < 0) return Refuse(L"upgradeRoot");
    for (const wchar_t* verb : kVerbs)
        if (!R::FindDispatchFunctionCached(cls, verb)) return Refuse(verb);
    // The drill's reads only: a miss leaves its press, its shortcut or its cue unavailable, not the lane.
    R::FindBoolProperty(cls, L"lookAtButton", g_offLookButton, g_maskLookButton);
    R::FindBoolProperty(cls, L"lookAtUpgrade", g_offLookUpgrade, g_maskLookUpgrade);
    g_offUpgradeButtons = R::FindPropertyOffset(cls, L"upgradeButtons");
    g_offUpgradeMeshes = R::FindPropertyOffset(cls, L"upgradeMeshes");
    g_offPanelObj = R::FindPropertyOffset(cls, L"panelObj");
    g_offTurnOn = R::FindPropertyOffset(cls, L"turnon");

    g_offBroken = offBroken;  g_maskBroken = maskBroken;
    g_offCyc = offCyc;        g_maskCyc = maskCyc;
    g_offCycle = offCycle;
    g_offUpgrade = offUpgrade;
    g_offButton = offButton;
    g_offTrigger = offTrigger;
    g_offUpgradeRoot = offUpgradeRoot;
    UE_LOGI("generator: resolved list@0x%X isBroken@0x%X/%02X cyc@0x%X/%02X cycle@0x%X upgradeLevel@0x%X "
            "button_activate@0x%X triggerWhenCompleted@0x%X upgradeRoot@0x%X", g_offList, g_offBroken, g_maskBroken,
            g_offCyc, g_maskCyc, g_offCycle, g_offUpgrade, g_offButton, g_offTrigger, g_offUpgradeRoot);
    return true;
}

// Drops every offset the listing gave.
void OnGone(void*) {
    g_offList = g_offBroken = g_offCyc = g_offCycle = g_offUpgrade = g_offButton = g_offTrigger = g_offUpgradeRoot = -1;
    g_maskBroken = g_maskCyc = 0;
    g_offLookButton = g_offLookUpgrade = g_offUpgradeButtons = g_offUpgradeMeshes = g_offPanelObj = g_offTurnOn = -1;
    g_maskLookButton = g_maskLookUpgrade = 0;
}

}  // namespace

bool EnsureResolved() {
    if (!g_group) {
        static const wchar_t* const kNames[] = {L"generator_C", P::name::GamemodeClass};
        g_group = class_ready::Watch(kNames, 2, &OnReady, &OnGone, nullptr);
    }
    return class_ready::IsReady(g_group);
}

namespace {

// gamemode.generators in place, or null before the game mode resolves or when the list reads implausible.
const field_io::TArrayView* List() {
    if (!EnsureResolved()) return nullptr;
    void* gm = world_singleton::Gamemode();
    if (!gm) return nullptr;
    const auto* arr =
        reinterpret_cast<const field_io::TArrayView*>(reinterpret_cast<const uint8_t*>(gm) + g_offList);
    return (arr->data && arr->num > 0 && arr->num <= 64) ? arr : nullptr;
}

}  // namespace

size_t ReadGenerators(std::vector<void*>& out) {
    const field_io::TArrayView* arr = List();
    if (!arr) return 0;
    void* const* elems = reinterpret_cast<void* const*>(arr->data);
    const size_t before = out.size();
    for (int32_t i = 0; i < arr->num; ++i)  // positions kept: a peer names a generator by its place in the list
        out.push_back((elems[i] && R::IsLive(elems[i])) ? elems[i] : nullptr);
    return out.size() - before;
}

// Read in place: it runs on every client install, press and hit, and on every changed frame of a drag.
int32_t IndexOf(void* gen) {
    const field_io::TArrayView* arr = gen && R::IsLive(gen) ? List() : nullptr;
    if (!arr) return -1;
    void* const* elems = reinterpret_cast<void* const*>(arr->data);
    for (int32_t i = 0; i < arr->num; ++i)
        if (elems[i] == gen) return i;
    return -1;
}

void* At(int32_t index) {
    const field_io::TArrayView* arr = List();
    if (!arr || index < 0 || index >= arr->num) return nullptr;
    void* const gen = reinterpret_cast<void* const*>(arr->data)[index];
    return gen && R::IsLive(gen) ? gen : nullptr;
}

namespace {

// A Blueprint bool is an FBoolProperty: its byte offset and the bit inside that byte, found once per class object.
struct BoolField {
    const wchar_t* name;
    void* cls = nullptr;
    int32_t off = -1;
    uint8_t mask = 0;
};
BoolField g_opened{L"opened"};
BoolField g_moving{L"moving"};
BoolField g_lookDoor{L"lookAtDoor"};

bool ReadDoorFlag(void* gen, BoolField& f, bool& out) {
    void* const cls = gen ? R::ClassOf(gen) : nullptr;
    if (!cls) return false;
    if (f.cls != cls) {
        f.cls = cls;
        f.off = -1;
        f.mask = 0;
        if (!R::FindBoolProperty(cls, f.name, f.off, f.mask) || f.off < 0 || !f.mask) f.off = -1;
    }
    if (f.off < 0) return false;
    out = ReadBit(gen, f.off, f.mask);
    return true;
}

}  // namespace

bool ReadOpened(void* gen, bool& v) { return ReadDoorFlag(gen, g_opened, v); }
bool ReadMoving(void* gen, bool& v) { return ReadDoorFlag(gen, g_moving, v); }
bool ReadLookAtDoor(void* gen, bool& v) { return ReadDoorFlag(gen, g_lookDoor, v); }

bool CallOpenDoor(void* gen, bool open) {
    ParamFrame f(gen ? R::FindDispatchFunctionCached(R::ClassOf(gen), L"openDoor") : nullptr);
    return f.valid() && f.Set<bool>(L"open", open) && Call(gen, f);
}

bool ReadRow(void* gen, Row& out) {
    if (!gen || !class_ready::IsReady(g_group)) return false;
    out.broken = ReadBit(gen, g_offBroken, g_maskBroken);
    out.cyc = ReadBit(gen, g_offCyc, g_maskCyc);
    out.cycle = IntAt(gen, g_offCycle);
    out.upgradeLevel = IntAt(gen, g_offUpgrade);
    return true;
}

bool WriteBroken(void* gen, bool broken) {
    if (!gen || !class_ready::IsReady(g_group)) return false;
    WriteBit(gen, g_offBroken, g_maskBroken, broken);
    return true;
}

bool WriteCycle(void* gen, int32_t cycle) {
    if (!gen || !class_ready::IsReady(g_group)) return false;
    IntAt(gen, g_offCycle) = cycle;
    return true;
}

bool WriteCyc(void* gen, bool cyc) {
    if (!gen || !class_ready::IsReady(g_group)) return false;
    WriteBit(gen, g_offCyc, g_maskCyc, cyc);
    return true;
}

bool WriteUpgradeLevel(void* gen, int32_t level) {
    if (!gen || !class_ready::IsReady(g_group)) return false;
    IntAt(gen, g_offUpgrade) = level;
    return true;
}

bool CallBreak(void* gen) { return CallVerb(gen, L"break"); }
bool CallDamage(void* gen) { return CallVerb(gen, L"damage"); }
bool CallUpdUpgrades(void* gen) { return CallVerb(gen, L"updUpgrades"); }

bool Repair(void* gen) {
    if (!CallVerb(gen, L"fullFix") || !CallVerb(gen, L"update")) return false;
    RunCompletionTrigger(gen);
    return true;
}

void* ActivateButton(void* gen) {
    if (!gen || !class_ready::IsReady(g_group)) return nullptr;
    void* button = ObjectAt(gen, g_offButton);
    return (button && R::IsLive(button)) ? button : nullptr;
}

void* UpgradeSlot(void* gen) {
    if (!gen || !class_ready::IsReady(g_group)) return nullptr;
    void* slot = ObjectAt(gen, g_offUpgradeRoot);
    return (slot && R::IsLive(slot)) ? slot : nullptr;
}

bool IsUpgrade(void* actor) {
    if (!actor || !R::IsLive(actor)) return false;
    if (!g_upgradeCls.Alive()) {
        void* found = object_index::ClassByName(L"prop_transformerUpgrade_C");
        if (!found) return false;  // not loaded: no upgrade exists yet
        g_upgradeCls.Set(found);
    }
    void* base = g_upgradeCls.Raw();
    return R::IsDescendantOfAny(R::ClassOf(actor), &base, 1, 8);
}

void* SpawnUpgrade(const FVector& at) {
    return item_spawn::Spawn(L"prop_transformerUpgrade_C", at);
}

bool PressActivate(void* gen, void* player) {
    void* button = ActivateButton(gen);
    void* fn = gen ? R::FindDispatchFunctionCached(R::ClassOf(gen), L"actionOptionIndex") : nullptr;
    if (!button || !player || !fn || g_offLookButton < 0) return false;
    WriteBit(gen, g_offLookButton, g_maskLookButton, true);  // what getActionOptions writes for the button
    const FVector at = engine::GetComponentLocation(button);
    ParamFrame f(fn);
    return f.valid() && f.Set<void*>(L"player", player) && hit_result::Write(f, L"hit", gen, button, at) &&
           f.Set<uint8_t>(L"action", 4) && f.Set<void*>(L"lookAtComponent", button) && Call(gen, f);
}

bool InsertUpgrade(void* gen, void* player, void* upgrade) {
    void* fn = gen ? R::FindDispatchFunctionCached(R::ClassOf(gen), L"playerUsedOn") : nullptr;
    if (!fn || !player || !upgrade || g_offLookUpgrade < 0 || g_offUpgradeButtons < 0) return false;
    const auto* buttons =
        reinterpret_cast<const field_io::TArrayView*>(reinterpret_cast<const uint8_t*>(gen) + g_offUpgradeButtons);
    void* button = (buttons->data && buttons->num > 0) ? *reinterpret_cast<void* const*>(buttons->data) : nullptr;
    if (!button || !R::IsLive(button)) return false;
    WriteBit(gen, g_offLookUpgrade, g_maskLookUpgrade, true);  // what getActionOptions writes for an upgrade button
    const FVector at = engine::GetComponentLocation(button);
    ParamFrame f(fn);
    return f.valid() && f.Set<void*>(L"player", player) && hit_result::Write(f, L"hit", gen, button, at) &&
           f.Set<void*>(L"lookAtComponent", button) && f.Set<void*>(L"holdObject", upgrade) && Call(gen, f);
}

int UpgradesNear(const FVector& at, float radius, void** nearest) {
    struct Near { FVector at; float radius; int count; float best; void* nearest; } n{at, radius, 0, radius, nullptr};
    if (nearest) *nearest = nullptr;
    void* cls = object_index::ClassByName(L"prop_transformerUpgrade_C");
    if (!cls) return 0;
    object_index::ForEachInstance(cls, [](void* c, void* obj, int32_t index) {
        // An index member may still be loading, under construction or dying; the slot's flags say so.
        if (!obj || (R::SlotFlags(index) & (R::slot_flags::Dying | R::slot_flags::NotYetReadable))) return;
        if (!R::IsLive(obj) || R::NameStartsWith(R::NameOf(obj), L"Default__")) return;
        auto* x = static_cast<Near*>(c);
        FVector p{};
        if (!engine::TryGetActorLocation(obj, p)) return;
        const float d = std::sqrt((p.X - x->at.X) * (p.X - x->at.X) + (p.Y - x->at.Y) * (p.Y - x->at.Y) +
                                  (p.Z - x->at.Z) * (p.Z - x->at.Z));
        if (d > x->radius) return;
        ++x->count;
        if (d <= x->best) {
            x->best = d;
            x->nearest = obj;
        }
    }, &n);
    if (nearest) *nearest = n.nearest;
    return n.count;
}

int UpgradeMeshCount(void* gen) {
    if (!gen || !class_ready::IsReady(g_group) || g_offUpgradeMeshes < 0) return -1;
    const auto* arr =
        reinterpret_cast<const field_io::TArrayView*>(reinterpret_cast<const uint8_t*>(gen) + g_offUpgradeMeshes);
    if (arr->num < 0 || arr->num > 64 || (arr->num > 0 && !arr->data)) return -1;
    void* const* elems = reinterpret_cast<void* const*>(arr->data);
    int live = 0;
    for (int32_t i = 0; i < arr->num; ++i)
        if (elems[i] && R::IsLive(elems[i])) ++live;
    return live;
}

bool WritePuzzleSolved(void* gen) {
    if (!gen || !class_ready::IsReady(g_group)) return false;
    void* panel = ObjectAt(gen, g_offPanelObj);
    if (!panel || !R::IsLive(panel)) return false;
    for (const wchar_t* name : {L"isRotatorsComplete", L"isSineComplete", L"isSwitchesComplete"}) {
        int32_t off = -1;
        uint8_t mask = 0;
        if (!R::FindBoolProperty(R::ClassOf(panel), name, off, mask)) return false;
        WriteBit(panel, off, mask, true);
    }
    return true;
}

bool ReadLastCue(void* gen, bool& turnOn) {
    if (!gen || !class_ready::IsReady(g_group)) return false;
    void* comp = ObjectAt(gen, g_offTurnOn);
    if (!comp || !R::IsLive(comp)) return false;
    void* sound = ObjectAt(comp, R::FindPropertyOffset(R::ClassOf(comp), L"Sound"));
    if (!sound || !R::IsLive(sound)) return false;
    turnOn = R::ToString(R::NameOf(sound)) == L"turnon";
    return true;
}

}  // namespace ue_wrap::generator
