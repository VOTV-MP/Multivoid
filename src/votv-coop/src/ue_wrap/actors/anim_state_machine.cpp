// ue_wrap/actors/anim_state_machine.cpp -- see ue_wrap/actors/anim_state_machine.h for the contract.

#include "ue_wrap/actors/anim_state_machine.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/sdk_profile.h"

#include <string>
#include <vector>

namespace ue_wrap::anim_state_machine {
namespace {

namespace R = ue_wrap::reflection;
namespace P = ue_wrap::profile;

// A state machine node of one class: its property name and the MachineIndex the engine's getters take for it.
struct Machine {
    std::wstring name;
    int32_t index;
};

// One AnimBP class, held by its slot and serial as reflection::InstanceOffset holds a class: asked again
// when a class a new world reloaded, or a new class at a dead one's address, comes.
struct ClassEntry {
    void* cls = nullptr;
    int32_t clsIdx = -1;
    int32_t clsSerial = 0;
    std::vector<Machine> machines;
    int32_t chosen = -1;
    bool loggedNone = false;
};

std::vector<ClassEntry> g_entries;

// The class's own name for the log lines.
std::wstring Label(void* cls) { return R::ToString(R::NameOf(cls)); }

// True iff `structObj` (a UScriptStruct*) is `baseName` or derives from it, down its SuperStruct chain.
bool StructIsOrDerives(void* structObj, const wchar_t* baseName) {
    void* s = structObj;
    for (int hops = 0; hops < 16 && s; ++hops) {
        if (R::NameEquals(R::NameOf(s), baseName)) return true;
        s = *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(s) + P::off::UStruct_SuperStruct);
    }
    return false;
}

// The class's anim nodes in field order (the order UAnimBlueprintGeneratedClass links them in), its state machine
// nodes with the index the getters take: Num - 1 - position.
void DeriveMachines(ClassEntry& e) {
    struct Node {
        std::wstring name;
        bool machine;
    };
    std::vector<Node> nodes;
    for (const R::StructFieldInfo& f : R::EnumerateStructFields(e.cls)) {
        int32_t off = -1;
        std::wstring typeName;
        if (!R::PropertyOffsetAndClass(e.cls, f.name.c_str(), off, typeName) || typeName != L"StructProperty") continue;
        void* const st = R::PropertyInnerStruct(e.cls, f.name.c_str());
        if (!st || !StructIsOrDerives(st, P::name::AnimNodeBaseStruct)) continue;
        nodes.push_back({f.name, StructIsOrDerives(st, P::name::AnimNodeStateMachineStruct)});
    }
    const int32_t num = static_cast<int32_t>(nodes.size());
    for (int32_t pos = 0; pos < num; ++pos) {
        if (!nodes[pos].machine) continue;
        e.machines.push_back({nodes[pos].name, num - 1 - pos});
        UE_LOGI("anim_state_machine: %ls: %d anim nodes, state machine node '%ls' at field %d -> MachineIndex %d",
                Label(e.cls).c_str(), num, nodes[pos].name.c_str(), pos, num - 1 - pos);
    }
    if (e.machines.empty())
        UE_LOGW("anim_state_machine: %ls: %d anim nodes, none a state machine", Label(e.cls).c_str(), num);
}

ClassEntry* EntryFor(void* cls) {
    for (ClassEntry& e : g_entries) {
        if (e.cls == cls && R::IsLiveByIndex(e.cls, e.clsIdx) && R::SlotSerial(e.clsIdx) == e.clsSerial) return &e;
    }
    for (ClassEntry& e : g_entries) {
        if (e.cls == cls || !R::IsLiveByIndex(e.cls, e.clsIdx) || R::SlotSerial(e.clsIdx) != e.clsSerial) {
            e = ClassEntry{};  // a dead class's slot, or this class's stale record
            e.cls = cls;
            e.clsIdx = R::InternalIndexOf(cls);
            e.clsSerial = R::AllocateSlotSerial(e.clsIdx);
            DeriveMachines(e);
            return &e;
        }
    }
    g_entries.emplace_back();
    ClassEntry& e = g_entries.back();
    e.cls = cls;
    e.clsIdx = R::InternalIndexOf(cls);
    e.clsSerial = R::AllocateSlotSerial(e.clsIdx);
    DeriveMachines(e);
    return &e;
}

}  // namespace

int32_t MachineIndexInState(void* anim, const wchar_t* stateA, const wchar_t* stateB) {
    if (!anim || !R::IsLive(anim)) return -1;
    void* const cls = R::ClassOf(anim);
    if (!cls) return -1;
    ClassEntry* const e = EntryFor(cls);
    if (e->chosen >= 0) return e->chosen;
    if (e->machines.empty()) return -1;
    static void* s_nameFn = nullptr;
    if (!s_nameFn) {
        void* const animCls = R::FindClass(P::name::AnimInstanceClass);
        if (!animCls) return -1;
        s_nameFn = R::FindFunction(animCls, P::name::GetCurrentStateNameFn);
        if (!s_nameFn) return -1;
    }
    for (const Machine& m : e->machines) {
        ParamFrame nf(s_nameFn);
        nf.Set<int32_t>(L"MachineIndex", m.index);
        if (!Call(anim, nf)) continue;
        const std::wstring state = R::ToString(nf.Get<R::FName>(L"ReturnValue"));
        if (state != stateA && state != stateB) continue;
        e->chosen = m.index;
        UE_LOGI("anim_state_machine: %ls: chose state machine node '%ls' MachineIndex %d (state '%ls')",
                Label(cls).c_str(), m.name.c_str(), m.index, state.c_str());
        return e->chosen;
    }
    if (!e->loggedNone) {
        e->loggedNone = true;
        UE_LOGW("anim_state_machine: %ls: no state machine node reports '%ls' or '%ls' yet",
                Label(cls).c_str(), stateA, stateB);
    }
    return -1;
}

}  // namespace ue_wrap::anim_state_machine
