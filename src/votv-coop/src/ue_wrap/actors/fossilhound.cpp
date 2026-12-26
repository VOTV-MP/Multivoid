// ue_wrap/actors/fossilhound.cpp -- see ue_wrap/actors/fossilhound.h.

#include "ue_wrap/actors/fossilhound.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace ue_wrap::fossilhound {
namespace {

namespace R = reflection;

R::InstanceOffset g_springArm{L"SpringArm"};
R::InstanceOffset g_anim{L"anim"};
R::InstanceOffset g_owner{L"owner"};  // on the AnimBP: the creature whose velocity it reads

// A live object in the pointer slot `off` bytes into `base`, or null.
void* LiveAt(void* base, size_t off) {
    void* p = *reinterpret_cast<void* const*>(static_cast<const uint8_t*>(base) + off);
    return (p && R::IsLive(p)) ? p : nullptr;
}

// Says a step failed, once per step for this hound's class (keyed by the class's name, which a world change does
// not move). False, so a step's failure reads `ok = Failed(...)`.
bool Failed(void* hound, const char* step) {
    struct Seen {
        R::FName    cls;
        const char* step;
    };
    static Seen seen[8];
    static int count = 0;
    const R::FName& name = R::NameOf(R::ClassOf(hound));
    for (int i = 0; i < count; ++i)
        if (seen[i].cls.ComparisonIndex == name.ComparisonIndex && seen[i].cls.Number == name.Number &&
            std::strcmp(seen[i].step, step) == 0)
            return false;
    if (count < 8) seen[count++] = Seen{name, step};
    UE_LOGW("fossilhound: %ls mirror presentation step '%s' did not run", R::ClassNameOf(hound).c_str(), step);
    return false;
}

// this.anim.owner = this, when `anim` holds an instance: a mesh with another animation blueprint is the game's own
// failed cast, and then `anim` stays empty and there is nothing to write.
bool WriteAnimOwner(void* hound) {
    const int32_t animOff = g_anim.Of(hound);
    void* anim = animOff >= 0 ? LiveAt(hound, static_cast<size_t>(animOff)) : nullptr;
    if (!anim) return true;
    const int32_t ownerOff = g_owner.Of(anim);
    if (ownerOff < 0) return false;
    *reinterpret_cast<void**>(static_cast<uint8_t*>(anim) + ownerOff) = hound;
    return true;
}

// ExecuteUbergraph_fossilhound(EntryPoint = kPerViewerEntry). The function and its EntryPoint parameter resolve,
// or the call is not made.
bool EnterPerViewerLoop(void* hound) {
    void* fn = R::FindDispatchFunctionCached(R::ClassOf(hound), L"ExecuteUbergraph_fossilhound");
    if (!fn || R::FindParamOffset(fn, L"EntryPoint") < 0) return false;
    ParamFrame f(fn);
    return f.valid() && f.Set<int32_t>(L"EntryPoint", kPerViewerEntry) && Call(hound, f);
}

}  // namespace

void* SpringArm(void* hound) {
    if (!hound || !R::IsLive(hound)) return nullptr;
    const int32_t off = g_springArm.Of(hound);
    return off >= 0 ? LiveAt(hound, static_cast<size_t>(off)) : nullptr;
}

bool ApplyBeginPlayPresentation(void* hound, bool ownBeginPlayRan) {
    if (!hound || !R::IsLive(hound)) return false;
    bool ok = true;
    if (!WriteAnimOwner(hound)) ok = Failed(hound, "anim");
    if (ownBeginPlayRan) {
        static bool sSaid = false;
        if (!sSaid) {
            sSaid = true;
            UE_LOGI("fossilhound: %ls's own BeginPlay already started the per-viewer loop -- not entered again",
                    R::ClassNameOf(hound).c_str());
        }
    } else if (!EnterPerViewerLoop(hound)) {
        ok = Failed(hound, "per-viewer loop");
    }
    return ok;
}

}  // namespace ue_wrap::fossilhound
