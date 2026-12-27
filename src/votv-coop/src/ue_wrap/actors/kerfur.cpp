// ue_wrap/actors/kerfur.cpp -- see ue_wrap/actors/kerfur.h for the contract.

#include "ue_wrap/actors/kerfur.h"

#include "ue_wrap/actors/creature_body.h"  // ComponentOf
#include "ue_wrap/actors/puppet.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/component_calls.h"
#include "ue_wrap/core/field_io.h"
#include "ue_wrap/core/kismet_timer.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_anim.h"
#include "ue_wrap/engine/engine_attach.h"
#include "ue_wrap/engine/engine_component.h"  // SetComponentVisible, ReadStaticMesh, TryGetComponentLocation
#include "ue_wrap/engine/engine_pawn.h"  // DestroyActor
#include "ue_wrap/engine/engine_skel_physics.h"  // SetComponentWorldLocation
#include "ue_wrap/world/world_singleton.h"

#include <cstring>
#include <cwchar>
#include <vector>

namespace ue_wrap::kerfur {
namespace {

namespace R = ue_wrap::reflection;
namespace P = ue_wrap::profile;

// kerfurOmega_C resolves once (loads with the level; re-resolve while still null).
void* ResolveKerfurClass() {
    static void* sCls = nullptr;
    if (!sCls) sCls = R::FindClass(P::name::NpcClass_KerfurOmega);
    return sCls;
}

// Cached field offsets (resolved ONCE vs kerfurOmega_C; the offsets are inherited by every
// skin subclass, so resolving on the base is correct + stable). Sentinel -2 = "not attempted";
// FindPropertyOffset returns -1 when absent (>= 0 is a valid offset). The hot reads
// (ReadKerfurState per tick) never re-walk once these settle.
int32_t g_offState     = -2;  // TEnumAsByte<enum_kerfurCommand> "State"
int32_t g_offFace      = -2;  // int32 "faceMaterialIndex"
int32_t g_offKill      = -2;  // bool "kill" (murderfur-mode guard)

void ResolveKerfurOffsets() {
    void* kc = ResolveKerfurClass();
    if (!kc) return;
    if (g_offState  == -2) g_offState  = R::FindPropertyOffset(kc, L"State");
    if (g_offFace   == -2) g_offFace   = R::FindPropertyOffset(kc, L"faceMaterialIndex");
    if (g_offKill   == -2) g_offKill   = R::FindPropertyOffset(kc, L"kill");
}

// The Omega's `occupyCar` field, resolved once.
int32_t OccupyCarOffset() {
    static int32_t sOff = -2;
    if (sOff == -2) sOff = R::FindPropertyOffset(ResolveKerfurClass(), L"occupyCar");
    return sOff;
}

}  // namespace

bool IsKerfurActor(void* actor) {
    if (!actor || !R::IsLive(actor)) return false;
    void* kc = ResolveKerfurClass();
    if (!kc) return false;
    void* cls = R::ClassOf(actor);
    if (!cls) return false;
    if (cls == kc) return true;
    void* bases[1] = {kc};
    return R::IsDescendantOfAny(cls, bases, 1);
}

bool HasSaveKey(void* actor) {
    if (!actor || !R::IsLive(actor)) return false;
    void* cls = R::ClassOf(actor);
    if (!cls) return false;
    // 1-entry memo: the host sender iterates same-class NPCs (kerfurs) at the connect edge;
    // avoid re-walking the FProperty chain for the repeated class. Cold path (per-NPC at
    // connect), so a single-slot memo is plenty.
    static void*   sMemoCls = nullptr;
    static int32_t sMemoOff = -2;
    int32_t off;
    if (cls == sMemoCls) {
        off = sMemoOff;
    } else {
        off = R::FindPropertyOffset(cls, L"Key");
        sMemoCls = cls;
        sMemoOff = off;
    }
    if (off < 0) return false;  // class has no int_save "Key" (host-spawned transient enemy)
    const R::FName key = *reinterpret_cast<const R::FName*>(
        reinterpret_cast<const uint8_t*>(actor) + off);
    const std::wstring w = R::ToString(key);
    return !(w.empty() || w == L"None");  // a non-None key -> this NPC is a save object
}

bool ReadKerfurState(void* actor, uint8_t& state, uint8_t& face) {
    if (!IsKerfurActor(actor)) return false;
    ResolveKerfurOffsets();
    if (g_offState < 0) return false;
    state  = *reinterpret_cast<const uint8_t*>(reinterpret_cast<const uint8_t*>(actor) + g_offState);
    face   = (g_offFace >= 0)
                 ? static_cast<uint8_t>(*reinterpret_cast<const int32_t*>(
                       reinterpret_cast<const uint8_t*>(actor) + g_offFace))
                 : uint8_t{0};
    return true;
}

void DriveKerfurState(void* actor, uint8_t state) {
    if (!IsKerfurActor(actor)) return;
    ResolveKerfurOffsets();
    if (g_offState >= 0)
        *reinterpret_cast<uint8_t*>(reinterpret_cast<uint8_t*>(actor) + g_offState) = state;
}

bool ClearOwnTimers(void* actor) {
    if (!IsKerfurActor(actor)) return false;
    if (!kismet_timer::Resolved()) {
        static bool sWarned = false;
        if (!sWarned) { sWarned = true;
            UE_LOGW("kerfur: K2_ClearTimer unresolved -- a copy's timers are NOT cleared (its local AI may run)"); }
        return false;
    }
    // K2_ClearTimer(Object, FunctionName), the inverse of the Blueprint's K2_SetTimerDelegate on {self, name}. Only the
    // Asmodena arms timerFireball; a class without the function has no such timer.
    bool ran = true;
    for (const wchar_t* fn : {L"timer_face", L"timer_kerf", L"checkDoor", L"timerFireball"})
        ran = kismet_timer::Clear(actor, fn) && ran;
    return ran;
}

bool WriteGamemode(void* actor) {
    if (!IsKerfurActor(actor)) return false;
    void* const gamemode = world_singleton::Gamemode();
    return gamemode && field_io::WriteObjectProperty(actor, L"gamemode", gamemode);
}

bool SetUpHeadCamera(void* actor) {
    if (!IsKerfurActor(actor)) return false;
    void* const holder = creature_body::ComponentOf(actor, L"cam");
    void* const camera = holder ? creature_body::ComponentOf(holder, L"ChildActor") : nullptr;
    void* base = object_index::ClassByName(L"prop_camera_good_C");
    if (!camera || !base || !R::IsDescendantOfAny(R::ClassOf(camera), &base, 1)) return false;
    bool ran = field_io::WriteObjectProperty(actor, L"camera", camera);
    std::vector<void*> parts;
    engine::OwnWalkStop stop;
    ran = engine::OwnPrimitiveComponents(camera, parts, stop) > 0 && ran;
    for (void* part : parts) ran = engine::SetComponentCollisionEnabled(part, 0) && ran;  // 0: none
    ran = field_io::WriteBoolProperty(camera, L"active", true) && ran;
    return component_calls::CallParamlessNamed(camera, L"upd") && ran;
}

bool MakeFace(void* actor) { return IsKerfurActor(actor) && component_calls::CallParamlessNamed(actor, L"makeFace"); }

bool DestroyFace(void* actor) {
    if (!IsKerfurActor(actor)) return false;
    void* const face = creature_body::ComponentOf(actor, L"face");
    if (!face) return true;
    const bool destroyed = engine::DestroyActor(face);
    return field_io::WriteObjectProperty(actor, L"face", nullptr) && destroyed;
}

bool DropHeld(void* actor) {
    if (!IsKerfurActor(actor)) return false;
    if (!creature_body::ComponentOf(actor, L"holdObject")) return true;
    return component_calls::CallParamlessNamed(actor, L"dropObject");
}

namespace {

// The Omega's own fields a held object is shown by, resolved once against its class.
struct HandFields {
    int32_t pivot = -2, spot = -2, spot2 = -2, held = -2, anim = -2, forward = -2;
};

const HandFields& Hands() {
    static HandFields f;
    void* const kc = f.held == -2 ? ResolveKerfurClass() : nullptr;
    if (kc) {
        f.pivot = R::FindPropertyOffset(kc, L"grabPivot");
        f.spot = R::FindPropertyOffset(kc, L"grabPivot1");
        f.spot2 = R::FindPropertyOffset(kc, L"grabPivot2");
        f.held = R::FindPropertyOffset(kc, L"holdObject");
        f.anim = R::FindPropertyOffset(kc, L"anim");
        f.forward = R::FindPropertyOffset(kc, L"meshForw");
    }
    return f;
}

void* ObjectField(void* actor, int32_t off) {
    if (off < 0) return nullptr;
    void* const o = *reinterpret_cast<void* const*>(static_cast<const uint8_t*>(actor) + off);
    return (o && R::IsLive(o)) ? o : nullptr;
}

// The half-width along X of the static mesh `component` draws, as UStaticMesh::GetBounds gives it.
bool MeshHalfWidth(void* component, float& half) {
    void* mesh = nullptr;
    if (!engine::ReadStaticMesh(component, mesh) || !mesh) return false;
    static void* sFn = nullptr;
    if (!sFn) {
        if (void* cls = R::FindClass(L"StaticMesh")) sFn = R::FindFunction(cls, L"GetBounds");
    }
    if (!sFn) return false;
    ParamFrame f(sFn);
    if (!f.valid() || !Call(mesh, f)) return false;
    struct { FVector origin, extent; float radius; } bounds{};  // FBoxSphereBounds
    static_assert(sizeof(bounds) == 28);
    if (!f.GetRaw(L"ReturnValue", &bounds, sizeof(bounds))) return false;
    half = bounds.extent.X;
    return true;
}

bool PlayGrab(void* actor, bool forward) {
    void* const fn = R::FindDispatchFunctionCached(R::ClassOf(actor), L"grabAnimation");
    if (!fn) return false;
    ParamFrame f(fn);
    return f.valid() && f.Set<bool>(L"forward", forward) && Call(actor, f);
}

bool RightVectorOf(void* component, FVector& out) {
    void* const fn = R::FindDispatchFunctionCached(R::ClassOf(component), L"GetRightVector");
    if (!fn) return false;
    ParamFrame f(fn);
    if (!f.valid() || !Call(component, f)) return false;
    out = f.Get<FVector>(L"ReturnValue");
    return true;
}

}  // namespace

void* HeldObject(void* actor) {
    if (!IsKerfurActor(actor)) return nullptr;
    return ObjectField(actor, Hands().held);
}

bool HoldShown(void* copy, void* object) {
    if (!IsKerfurActor(copy) || !object || !R::IsLive(object)) return false;
    const HandFields& at = Hands();
    void* const pivot = ObjectField(copy, at.pivot);
    void* const spot = ObjectField(copy, at.spot);
    FVector loc{};
    FRotator turn{};
    if (!pivot || !spot || !engine::TryGetComponentLocation(spot, loc) ||
        !engine::TryGetComponentWorldRotation(pivot, turn))
        return false;
    bool ran = engine::SetActorRootMovable(object);  // a static root neither moves nor attaches under a movable parent
    ran = engine::SetActorLocationAndRotation(object, loc, turn) && ran;
    ran = engine::AttachActorToComponentKeepWorld(object, pivot, /*weld=*/true) && ran;
    ran = field_io::WriteObjectProperty(copy, L"holdObject", object) && ran;
    ran = component_calls::CallParamlessNamed(copy, L"bindedHoldObject") && ran;
    ran = PlayGrab(copy, true) && ran;
    void* const anim = ObjectField(copy, at.anim);
    float half = 0.f;
    if (anim && MeshHalfWidth(engine::RootComponentOf(object), half))
        ran = field_io::WriteFloatProperty(anim, L"objectSize", half) && ran;
    return ran;
}

bool TakeObject(void* kerfur, void* player, void* object) {
    if (!IsKerfurActor(kerfur) || !player || !object || !R::IsLive(object)) return false;
    void* const fn = R::FindDispatchFunctionCached(R::ClassOf(kerfur), L"holdObject_kerf");
    if (!fn) return false;
    ParamFrame f(fn);
    if (!f.valid() || !f.Set<void*>(L"player", player) || !f.Set<void*>(L"actor", object) || !Call(kerfur, f))
        return false;
    return HeldObject(kerfur) != nullptr;
}

bool LetGoShown(void* copy) {
    void* const held = HeldObject(copy);
    if (!held) return IsKerfurActor(copy);
    bool ran = component_calls::CallParamlessNamed(copy, L"dest");  // its DestroyedActor is read by nothing
    ran = engine::DetachActorFromParent(held) && ran;
    return ran && !HeldObject(copy);
}

void PoseHands(void* copy) {
    if (!IsKerfurActor(copy)) return;
    const HandFields& at = Hands();
    void* const pivot = ObjectField(copy, at.pivot);
    void* const spot = ObjectField(copy, at.spot);
    void* const spot2 = ObjectField(copy, at.spot2);
    FVector a{}, b{};
    if (!pivot || !spot || !spot2 || !engine::TryGetComponentLocation(spot, a) ||
        !engine::TryGetComponentLocation(spot2, b))
        return;
    const FVector mid{(a.X + b.X) * 0.5f, (a.Y + b.Y) * 0.5f, (a.Z + b.Z) * 0.5f};
    engine::SetComponentWorldLocation(pivot, mid);
    void* const anim = ObjectField(copy, at.anim);
    if (!anim) return;
    static R::InstanceOffset sGrab{L"grabLoc"};
    static R::InstanceOffset sRight{L"rVec"};
    uint8_t* const base = static_cast<uint8_t*>(anim);
    if (const int32_t off = sGrab.Of(anim); off >= 0) std::memcpy(base + off, &mid, sizeof(mid));
    FVector right{};
    void* const forward = ObjectField(copy, at.forward);
    if (const int32_t off = sRight.Of(anim); off >= 0 && forward && RightVectorOf(forward, right))
        std::memcpy(base + off, &right, sizeof(right));
}

bool ShowSentient(void* actor) {
    if (!IsKerfurActor(actor)) return false;
    // A zeroed frame: setStyle's `contrcut` is false.
    bool ran = component_calls::CallParamlessNamed(actor, L"setStyle");
    ran = component_calls::CallParamlessNamed(actor, L"makeSentient") && ran;
    void* coloured = object_index::ClassByName(L"kerfurOmega_col_C");
    if (coloured && R::IsDescendantOfAny(R::ClassOf(actor), &coloured, 1))
        ran = component_calls::CallParamlessNamed(actor, L"setStyle") && ran;
    return ran;
}

bool SetFaceAngry(void* actor) {
    if (!IsKerfurActor(actor)) return false;
    void* const face = creature_body::ComponentOf(actor, L"face");
    void* const mesh = face ? creature_body::ComponentOf(face, L"face") : nullptr;
    void* const instance = mesh ? anim::RunningAnimInstance(mesh) : nullptr;
    return instance && field_io::WriteFloatProperty(instance, L"angy", 1.f);
}

bool ShowKillMesh(void* actor) {
    if (!IsKerfurActor(actor)) return false;
    void* const mesh = creature_body::ComponentOf(actor, L"StaticMesh1");
    return mesh && engine::SetComponentVisible(mesh, true, false);
}

bool ReadSentient(void* actor) {
    int32_t off = -1;
    uint8_t mask = 0;
    return IsKerfurActor(actor) && R::FindBoolProperty(R::ClassOf(actor), L"sentient", off, mask) && off >= 0 &&
           (static_cast<const uint8_t*>(actor)[off] & mask) != 0;
}

bool ReadKill(void* actor) {
    if (!IsKerfurActor(actor)) return false;
    ResolveKerfurOffsets();
    if (g_offKill < 0) return false;
    return *reinterpret_cast<const bool*>(reinterpret_cast<const uint8_t*>(actor) + g_offKill);
}

bool RunActionName(void* kerfurActor, void* playerActor, const wchar_t* name) {
    if (!IsKerfurActor(kerfurActor) || !name) return false;
    static void* sActionNameFn = nullptr;
    if (!sActionNameFn) {
        if (void* kc = ResolveKerfurClass())
            sActionNameFn = R::FindFunction(kc, L"actionName");  // case-insensitive (engine FName)
    }
    if (!sActionNameFn) {
        static bool sWarned = false;
        if (!sWarned) { sWarned = true;
            UE_LOGW("kerfur: actionName unresolved -- cannot run menu verb on host"); }
        return false;
    }
    ue_wrap::ParamFrame f(sActionNameFn);
    if (!f.valid()) return false;
    f.Set<void*>(L"Player", playerActor);
    const int32_t num = static_cast<int32_t>(std::wcslen(name)) + 1;
    struct { const wchar_t* data; int32_t n; int32_t m; } fs{name, num, num};
    f.SetRaw(L"Name", &fs, sizeof(fs));
    // Hit (FHitResult) is left zeroed -- the State-change verbs do not read it.
    return ue_wrap::Call(kerfurActor, f);
}

bool IsInsertPlayerRead(void* callerFunction, const uint8_t* callerLocals, const uint8_t* out) {
    // Resolved per class object, and again when the ubergraph function held is no longer that class's live
    // one: a world that reloads the class brings a new function, possibly at the old class's address.
    static void*   sCls = nullptr;
    static void*   sUber = nullptr;
    static R::SlotId sUberIdx;
    static int32_t sOff = -1;
    void* kc = ue_wrap::object_index::ClassByName(P::name::NpcClass_KerfurOmega);
    if (!kc) return false;
    if (kc != sCls || (sUber && (!R::IsLiveAt(sUber, sUberIdx) || R::OuterOf(sUber) != kc))) {
        sCls = kc;
        sUber = R::FindFunction(kc, L"ExecuteUbergraph_kerfurOmega");
        sUberIdx = sUber ? R::SlotOf(sUber) : R::SlotId{};
        sOff = sUber ? R::FindPropertyOffset(sUber, L"CallFunc_getMainPlayer_AsMain_Player_1") : -1;
        if (sOff < 0)
            UE_LOGW("kerfur: the disc insert's player variable did not resolve (ubergraph %p) -- a served "
                    "Omega's insert reads player 0 while this class lives", sUber);
    }
    return sOff >= 0 && callerFunction == sUber && callerLocals && out == callerLocals + sOff;
}

bool ReadHasFloppy(void* actor, bool& has) {
    if (!IsKerfurActor(actor)) return false;
    static int32_t sOff = -2;
    static uint8_t sMask = 0;
    if (sOff == -2 && !R::FindBoolProperty(ResolveKerfurClass(), L"hasFloppy", sOff, sMask)) sOff = -1;
    if (sOff < 0) return false;
    has = (static_cast<const uint8_t*>(actor)[sOff] & sMask) != 0;
    return true;
}

namespace {

// One bool property of the Omega's class, by name, resolved once per call site.
bool ReadOmegaBool(void* actor, const wchar_t* name, int32_t& off, uint8_t& mask, bool& out) {
    if (!IsKerfurActor(actor)) return false;
    if (off == -2 && !R::FindBoolProperty(ResolveKerfurClass(), name, off, mask)) off = -1;
    if (off < 0) return false;
    out = (static_cast<const uint8_t*>(actor)[off] & mask) != 0;
    return true;
}

}  // namespace

bool ReadAnimation(void* actor, bool& set) {
    static int32_t sOff = -2;
    static uint8_t sMask = 0;
    return ReadOmegaBool(actor, L"animation", sOff, sMask, set);
}

bool ReadRemoteControl(void* actor, bool& set) {
    static int32_t sOff = -2;
    static uint8_t sMask = 0;
    return ReadOmegaBool(actor, L"remoteControl", sOff, sMask, set);
}

bool ReadServerValid(void* actor, bool& valid) {
    if (!IsKerfurActor(actor)) return false;
    static int32_t sOff = -2;
    if (sOff == -2) sOff = R::FindPropertyOffset(ResolveKerfurClass(), L"server");
    if (sOff < 0) return false;
    void* const p = *reinterpret_cast<void* const*>(static_cast<const uint8_t*>(actor) + sOff);
    valid = p && R::IsLive(p);
    return true;
}

void* ReadTargetActor(void* actor) {
    if (!IsKerfurActor(actor)) return nullptr;
    static int32_t sOff = -2;
    if (sOff == -2) sOff = R::FindPropertyOffset(ResolveKerfurClass(), L"targetActor");
    if (sOff < 0) return nullptr;
    void* t = *reinterpret_cast<void* const*>(static_cast<const uint8_t*>(actor) + sOff);
    return (t && R::IsLive(t)) ? t : nullptr;
}

void* GetOccupyCar(void* kerfur) {
    if (!IsKerfurActor(kerfur)) return nullptr;
    const int32_t off = OccupyCarOffset();
    if (off < 0) return nullptr;
    void* const c = *reinterpret_cast<void* const*>(static_cast<const uint8_t*>(kerfur) + off);
    return (c && R::IsLive(c)) ? c : nullptr;
}

bool OccupiesCar(void* kerfur, void* car) {
    if (!car || !IsKerfurActor(kerfur)) return false;
    const int32_t off = OccupyCarOffset();
    if (off < 0) return false;
    return *reinterpret_cast<void* const*>(static_cast<const uint8_t*>(kerfur) + off) == car;
}

std::vector<void*> AllKerfurs() {
    std::vector<void*> classes, out;
    object_index::ForEachClass([](void* c, void* cls, void* anyInstance) {
        if (IsKerfurActor(anyInstance)) static_cast<std::vector<void*>*>(c)->push_back(cls);
    }, &classes);
    for (void* cls : classes) {
        object_index::ForEachInstance(cls, [](void* c, void* obj, int32_t idx) {
            if (R::SlotFlags(idx) & (R::slot_flags::Dying | R::slot_flags::NotYetReadable)) return;
            if (R::NameStartsWith(R::NameOf(obj), L"Default__")) return;
            static_cast<std::vector<void*>*>(c)->push_back(obj);
        }, &out);
    }
    return out;
}

namespace {

// One of the kerfur's own ATV functions, its one parameter (the ATV, or none) set by name.
bool CallCar(void* kerfur, const wchar_t* fn, const wchar_t* param, void* atv) {
    if (!IsKerfurActor(kerfur)) return false;
    void* const f = R::FindDispatchFunctionCached(R::ClassOf(kerfur), fn);
    if (!f) return false;
    ParamFrame pf(f);
    if (!pf.valid()) return false;
    if (param && !pf.Set<void*>(param, atv)) return false;
    return Call(kerfur, pf);
}

}  // namespace

bool TryToOccupyCar(void* kerfur, void* atv) { return atv && CallCar(kerfur, L"tryToOccupyCar", L"car", atv); }
bool SitOnCar(void* kerfur, void* atv) { return atv && CallCar(kerfur, L"sitOnCar", L"occupyCar", atv); }
bool GetOffCar(void* kerfur) { return CallCar(kerfur, L"getOffCar", nullptr, nullptr); }  // kill: false, the frame's zero
bool FailCar(void* kerfur) { return CallCar(kerfur, L"failCar", nullptr, nullptr); }

namespace {

// One bool property of `ownerClass`, by name, written on `obj`; `off` is resolved once per call site (-2 = not tried).
bool WriteBoolOf(void* obj, void* ownerClass, const wchar_t* name, int32_t& off, uint8_t& mask, bool value) {
    if (!obj || !ownerClass || !R::IsLive(obj)) return false;
    if (off == -2 && !R::FindBoolProperty(ownerClass, name, off, mask)) off = -1;
    if (off < 0) return false;
    uint8_t& byte = static_cast<uint8_t*>(obj)[off];
    byte = value ? static_cast<uint8_t>(byte | mask) : static_cast<uint8_t>(byte & ~mask);
    return true;
}

// A step of the unseat that did not read or write is said once per step.
bool Step(bool took, int step, const char* what) {
    static bool sSaid[6] = {};
    if (!took && !sSaid[step]) {
        sSaid[step] = true;
        UE_LOGW("kerfur: UnseatWithoutCar step '%s' did not take -- the rest still ran", what);
    }
    return took;
}

}  // namespace

bool UnseatWithoutCar(void* kerfur) {
    if (!IsKerfurActor(kerfur)) return false;
    ResolveKerfurOffsets();
    uint8_t* const base = static_cast<uint8_t*>(kerfur);
    bool ok = Step(engine::DetachActorFromParent(kerfur), 0, "detach");
    ok = Step(engine::SetActorEnableCollision(kerfur, true), 1, "collision on") && ok;
    const bool stateOk = g_offState >= 0;
    if (stateOk) base[g_offState] = 0;
    ok = Step(stateOk, 2, "state") && ok;
    const int32_t carOff = OccupyCarOffset();
    if (carOff >= 0) *reinterpret_cast<void**>(base + carOff) = nullptr;
    ok = Step(carOff >= 0, 3, "occupyCar") && ok;
    ok = Step(puppet::SetNpcOnAtv(kerfur, false), 4, "isOnAtv") && ok;
    static int32_t sAbsOff = -2;
    static uint8_t sAbsMask = 0;
    static void* sSceneClass = nullptr;   // resolved once; asked again only while it did not resolve
    if (!sSceneClass) sSceneClass = R::FindClass(P::name::SceneComponentClass);
    void* const mesh = *reinterpret_cast<void* const*>(base + P::off::ACharacter_Mesh);
    ok = Step(mesh && WriteBoolOf(mesh, sSceneClass, L"bAbsoluteRotation", sAbsOff, sAbsMask, true),
              5, "Mesh bAbsoluteRotation") && ok;
    return ok;
}

}  // namespace ue_wrap::kerfur
