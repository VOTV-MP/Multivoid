// ue_wrap/actors/hook.cpp -- see the header for the three measured facts this file is shaped by.

#include "ue_wrap/actors/hook.h"

#include "ue_wrap/actors/prop.h"        // GetStaticMesh: the O(1) answer to a component name
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/class_ready.h"
#include "ue_wrap/core/class_resolve.h"
#include "ue_wrap/core/fname_utils.h"    // StringToFName: the Kinds' names, and the component lookup's
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine.h"

#include <chrono>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace ue_wrap::hook {
namespace {

namespace R = ue_wrap::reflection;
namespace E = ue_wrap::engine;
namespace P = ue_wrap::profile;
namespace SR = ue_wrap::save_record;

// The allowlist, indexed by Kind. `hook_Child_C` is absent on purpose -- the header says why.
constexpr const wchar_t* kClassNames[static_cast<size_t>(Kind::Count)] = {
    L"hook_C",
    L"hook_flesh_C",
    L"rope_C",
};

void* g_classes[static_cast<size_t>(Kind::Count)] = {};

// The same classes by name, minted once per process. KindOf compares a class's name against these:
// a name is in the pool before the class loads and outlives every world, so the compare answers
// from the first hook a loading world builds and never matches a freed class by its address.
R::FName g_classNames[static_cast<size_t>(Kind::Count)] = {};
bool     g_namesResolved   = false;
bool     g_namesLatchedOff = false;
int      g_nameAttempts    = 0;
// The conversion a mint dispatches is the engine's own, loaded before any session, so a mint still
// failing after this many passes is a build where it is broken, not a wait.
constexpr int kMaxNameAttempts = 600;

// A bool UPROPERTY's storage is a byte offset plus a bit mask: several flags pack into one byte, so
// a raw byte read cannot attribute a value to one flag.
struct BoolField {
    int32_t off  = -1;
    uint8_t mask = 0;
    bool resolved() const { return off >= 0 && mask != 0; }
};

BoolField g_attachedA, g_attachedB, g_isThrown, g_playerHooked, g_skipSave;
int32_t   g_offDist     = -1;  // float  hook_C::dist
int32_t   g_offCompA    = -1;  // UArrowComponent* hook_C::A -- the HEAD
int32_t   g_offCompB    = -1;  // UArrowComponent* hook_C::B -- the tail, which rides the thrower
int32_t   g_offActiveHk = -1;  // Ahook_C* mainPlayer_C::activeHook
int32_t   g_offMaxDist  = -1;  // float  hook_C::maxDist -- the arbiter's clamp on a wire dist
int32_t   g_offActorA   = -1;  // AActor* hook_C::actor_a -- what the head bit
int32_t   g_offActorB   = -1;  // AActor* hook_C::actor_b -- the tail's anchor
int32_t   g_offCompAField = -1;  // UPrimitiveComponent* hook_C::component_A -- the bitten component
int32_t   g_offAttachLocA = -1;  // FVector hook_C::attachLoc_A -- the head in component_A's frame
int32_t   g_offPhys       = -1;  // USphereComponent* hook_C::phys -- the flight sphere; set by throw only
int32_t   g_offConstraint = -1;  // UPhysicsConstraintComponent* hook_C::PhysicsConstraint -- the A-B tie

void* g_fnReceiveTick = nullptr;
void* g_fnGetData     = nullptr;
void* g_fnLoadData    = nullptr;
void* g_fnProcessKeys = nullptr;
void* g_fnSetLength   = nullptr;
void* g_fnAttachA     = nullptr;  // hook_C::attach_a, the programmatic attach
void* g_fnSetCompWorldLocRot = nullptr;  // USceneComponent::K2_SetWorldLocationAndRotation
void* g_fnAttachComp         = nullptr;  // USceneComponent::K2_AttachToComponent
void* g_fnDetachComp         = nullptr;  // USceneComponent::K2_DetachFromComponent
void* g_fnGetRootComp        = nullptr;  // AActor::K2_GetRootComponent
void* g_fnBreakConstraint    = nullptr;  // UPhysicsConstraintComponent::BreakConstraint

// The game's own component-by-name lookup, a static on its C++ library class. Optional: without it
// ComponentByName still answers for a prop's mesh, which is what a hook bites in practice, and
// says once what it could not resolve. Its class and verb are set when it is ready and dropped when it is unlisted; its
// default object is read by the first ComponentByName that needs it, and dropped with them.
void*        g_codeLibCls      = nullptr;
void*        g_cdoCodeLib      = nullptr;
void*        g_fnCompByName    = nullptr;
std::wstring g_compByNameActor;   // the first parameter's name, read off the live UFunction
std::wstring g_compByNameName;    // the second's
bool         g_saidNoCodeLib   = false;

// What hook waits on (class_ready). `g_main`: hook_C, the player class that holds activeHook, and the engine classes whose verbs
// hook_C's wrapper calls. The two variants and the component library are groups of their own: a session may never see a variant,
// and the library gates nothing.
class_ready::Group* g_main = nullptr;
class_ready::Group* g_codeLib = nullptr;
// The name mint is not a class wait (it needs a dispatch), so EnsureResolved keeps its one-second pace.
uint64_t g_nextNameTryMs = 0;

// Everything the wrapper needs: the main group ready (members, player field, engine verbs) and the minted names.
bool Resolved() { return g_namesResolved && class_ready::IsReady(g_main); }

uint64_t NowMs() {
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count());
}

bool ReadBool(const void* obj, const BoolField& f) {
    if (!obj || !f.resolved()) return false;
    const uint8_t b = *(reinterpret_cast<const uint8_t*>(obj) + f.off);
    return (b & f.mask) != 0;
}

bool WriteBool(void* obj, const BoolField& f, bool on) {
    if (!obj || !f.resolved()) return false;
    uint8_t* p = reinterpret_cast<uint8_t*>(obj) + f.off;
    *p = on ? static_cast<uint8_t>(*p | f.mask) : static_cast<uint8_t>(*p & ~f.mask);
    return true;
}

void* ReadObj(const void* obj, int32_t off) {
    if (!obj || off < 0) return nullptr;
    return *reinterpret_cast<void* const*>(reinterpret_cast<const uint8_t*>(obj) + off);
}

// What hook_C's own class and the engine's classes give, in one predicate, so the incomplete line can name what is missing.
bool HookMembersResolved() {
    return g_classes[0] && g_attachedA.resolved() && g_attachedB.resolved() &&
           g_isThrown.resolved() && g_playerHooked.resolved() && g_skipSave.resolved() &&
           g_offDist >= 0 && g_offCompA >= 0 && g_offCompB >= 0 &&
           g_fnReceiveTick && g_fnGetData && g_fnLoadData && g_fnProcessKeys && g_fnSetLength &&
           g_offMaxDist >= 0 && g_offActorA >= 0 && g_offActorB >= 0 && g_fnAttachA &&
           g_fnSetCompWorldLocRot && g_fnAttachComp && g_fnDetachComp && g_fnGetRootComp &&
           g_offCompAField >= 0 && g_offAttachLocA >= 0 && g_offPhys >= 0 &&
           g_offConstraint >= 0 && g_fnBreakConstraint;
}

// The component library's class, verb and parameter names, resolved beside the class members but never gating them. The
// default object is not read here: its birth may not have drained, and a refusal would hold the listing off for the world.
// The two parameter names are read off the live UFunction rather than guessed: a native static's parameter names are the one
// thing no dump in the tree records. False for a class that is not the two-argument lookup this was written against: a build
// difference, refused once for the listing.
bool OnCodeLibReady(void*, void* const* classes) {
    void* const cls = classes[0];
    g_codeLibCls   = cls;
    g_fnCompByName = R::FindFunction(cls, L"getComponentObjectByName");
    std::vector<std::wstring> in;
    if (g_fnCompByName)
        for (const R::ParamInfo& pi : R::FunctionParams(g_fnCompByName))
            if (!(pi.flags & P::cpf::ReturnParm)) in.push_back(pi.name);
    if (in.size() != 2) return false;
    g_compByNameActor = in[0];
    g_compByNameName  = in[1];
    return true;
}

void OnCodeLibGone(void*) {
    g_codeLibCls = g_cdoCodeLib = g_fnCompByName = nullptr;
    g_compByNameActor.clear();
    g_compByNameName.clear();
}

// hook_C's own members, and the engine classes' verbs it needs (the group names them, so none is read by name here).
void ResolveHookMembers(void* cls, void* sceneCls, void* actorCls, void* constraintCls) {
    g_attachedA = g_attachedB = g_isThrown = g_playerHooked = g_skipSave = BoolField{};
    g_offDist = g_offCompA = g_offCompB = g_offMaxDist = g_offActorA = g_offActorB = -1;
    g_offCompAField = g_offAttachLocA = g_offPhys = g_offConstraint = -1;
    g_fnReceiveTick = g_fnGetData = g_fnLoadData = g_fnProcessKeys = g_fnSetLength = g_fnAttachA = nullptr;
    g_fnSetCompWorldLocRot = g_fnAttachComp = g_fnDetachComp = g_fnGetRootComp = g_fnBreakConstraint = nullptr;

    R::FindBoolProperty(cls, L"attached_a",   g_attachedA.off,    g_attachedA.mask);
    R::FindBoolProperty(cls, L"attached_b",   g_attachedB.off,    g_attachedB.mask);
    R::FindBoolProperty(cls, L"isThrown",     g_isThrown.off,     g_isThrown.mask);
    R::FindBoolProperty(cls, L"playerHooked", g_playerHooked.off, g_playerHooked.mask);
    // Declared on Aactor_save_C; FindBoolProperty climbs the SuperStruct chain.
    R::FindBoolProperty(cls, L"skipSave",     g_skipSave.off,     g_skipSave.mask);
    g_offDist       = R::FindPropertyOffset(cls, L"dist");
    g_offCompA      = R::FindPropertyOffset(cls, L"A");
    g_offCompB      = R::FindPropertyOffset(cls, L"B");
    g_offMaxDist    = R::FindPropertyOffset(cls, L"maxDist");
    g_offActorA     = R::FindPropertyOffset(cls, L"actor_a");
    g_offActorB     = R::FindPropertyOffset(cls, L"actor_b");
    g_offCompAField = R::FindPropertyOffset(cls, L"component_A");
    g_offAttachLocA = R::FindPropertyOffset(cls, L"attachLoc_A");
    g_offPhys       = R::FindPropertyOffset(cls, L"phys");
    g_offConstraint = R::FindPropertyOffset(cls, L"PhysicsConstraint");

    g_fnReceiveTick = R::FindFunction(cls, L"ReceiveTick");
    g_fnGetData     = R::FindFunction(cls, L"getData");
    g_fnLoadData    = R::FindFunction(cls, L"loadData");
    g_fnProcessKeys = R::FindFunction(cls, L"processKeys");
    g_fnSetLength   = R::FindFunction(cls, L"setLength");
    g_fnAttachA     = R::FindFunction(cls, L"attach_a");

    g_fnSetCompWorldLocRot = R::FindFunction(sceneCls, L"K2_SetWorldLocationAndRotation");
    g_fnAttachComp = R::FindFunction(sceneCls, L"K2_AttachToComponent");
    g_fnDetachComp = R::FindFunction(sceneCls, L"K2_DetachFromComponent");
    g_fnGetRootComp = R::FindFunction(actorCls, L"K2_GetRootComponent");
    g_fnBreakConstraint = R::FindFunction(constraintCls, P::name::BreakConstraintFn);
}

// Drops everything the main group's classes gave: hook_C's members and verbs, the player's field and the engine verbs.
void OnMainGone(void*) {
    g_classes[static_cast<size_t>(Kind::Hook)] = nullptr;
    g_attachedA = g_attachedB = g_isThrown = g_playerHooked = g_skipSave = BoolField{};
    g_offDist = g_offCompA = g_offCompB = g_offMaxDist = g_offActorA = g_offActorB = -1;
    g_offCompAField = g_offAttachLocA = g_offPhys = g_offConstraint = g_offActiveHk = -1;
    g_fnReceiveTick = g_fnGetData = g_fnLoadData = g_fnProcessKeys = g_fnSetLength = g_fnAttachA = nullptr;
    g_fnSetCompWorldLocRot = g_fnAttachComp = g_fnDetachComp = g_fnGetRootComp = g_fnBreakConstraint = nullptr;
}

// hook_C, mainPlayer_C and the three engine classes are all loaded: resolve the members. Refused for a hook_C with a member
// missing: this is not the class the wrapper was written against, and a guessed offset would write into whatever now lives
// there. A loaded class does not gain a member later, so it is said once for the listing.
bool OnMainReady(void*, void* const* classes) {
    void* const hookCls = classes[0];
    g_classes[static_cast<size_t>(Kind::Hook)] = hookCls;
    ResolveHookMembers(hookCls, classes[2], classes[3], classes[4]);
    g_offActiveHk = R::FindPropertyOffset(classes[1], L"activeHook");
    if (g_offActiveHk < 0) UE_LOGW("hook: mainPlayer_C has no activeHook -- the hook lane stays OFF; game version mismatch?");
    if (g_offActiveHk < 0 || !HookMembersResolved()) {
        UE_LOGW("hook: resolution INCOMPLETE with hook_C in hand "
                "(attached_a=%d attached_b=%d isThrown=%d playerHooked=%d skipSave=%d dist=%d "
                "A=%d B=%d tick=%d getData=%d loadData=%d processKeys=%d "
                "setLength=%d setWorldLocRot=%d attach=%d detach=%d root=%d actor_a=%d actor_b=%d "
                "attach_a=%d component_A=%d attachLoc_A=%d phys=%d PhysicsConstraint=%d "
                "BreakConstraint=%d) -- the hook lane stays OFF and writes nothing; game version "
                "mismatch?",
                g_attachedA.resolved(), g_attachedB.resolved(), g_isThrown.resolved(),
                g_playerHooked.resolved(), g_skipSave.resolved(), g_offDist >= 0, g_offCompA >= 0,
                g_offCompB >= 0, g_fnReceiveTick != nullptr,
                g_fnGetData != nullptr, g_fnLoadData != nullptr, g_fnProcessKeys != nullptr,
                g_fnSetLength != nullptr, g_fnSetCompWorldLocRot != nullptr,
                g_fnAttachComp != nullptr, g_fnDetachComp != nullptr, g_fnGetRootComp != nullptr,
                g_offActorA >= 0, g_offActorB >= 0, g_fnAttachA != nullptr, g_offCompAField >= 0,
                g_offAttachLocA >= 0, g_offPhys >= 0, g_offConstraint >= 0,
                g_fnBreakConstraint != nullptr);
        return false;   // what was stored on the way is dropped by OnMainGone, which a refused group gets too
    }
    UE_LOGI("hook: resolved (hook_C=%p dist@0x%X A@0x%X B@0x%X activeHook@0x%X tick=%p getData=%p loadData=%p processKeys=%p)",
            hookCls, g_offDist, g_offCompA, g_offCompB, g_offActiveHk, g_fnReceiveTick, g_fnGetData, g_fnLoadData,
            g_fnProcessKeys);
    return true;
}

// A variant's class (hook_flesh_C, rope_C), each its own group: the variants load with the assets that use them and a session
// may legitimately never see one. A Kind whose class never loads simply cannot be spawned, and SpawnMirror says so once.
bool OnVariantReady(void* ctx, void* const* classes) {
    g_classes[reinterpret_cast<size_t>(ctx)] = classes[0];
    return true;
}

void OnVariantGone(void* ctx) { g_classes[reinterpret_cast<size_t>(ctx)] = nullptr; }

// Every group, asked until the index takes the listener: all of them answer or none does, so the main group's handle is the
// test. A repeat of a registered group answers the same handle.
void WatchGroups() {
    static const wchar_t* const kMain[] = {kClassNames[static_cast<size_t>(Kind::Hook)], P::name::MainPlayerClass, L"SceneComponent",
                                           L"Actor", P::name::PhysicsConstraintComponentClass};
    static const wchar_t* const kCodeLib[] = {L"bpCodeLib"};
    g_main = class_ready::Watch(kMain, 5, &OnMainReady, &OnMainGone, nullptr);
    for (size_t i = 1; i < static_cast<size_t>(Kind::Count); ++i)
        class_ready::Watch(&kClassNames[i], 1, &OnVariantReady, &OnVariantGone, reinterpret_cast<void*>(i));
    g_codeLib = class_ready::Watch(kCodeLib, 1, &OnCodeLibReady, &OnCodeLibGone, nullptr);
}

}  // namespace

bool ResolveNames() {
    if (g_namesResolved) return true;
    if (g_namesLatchedOff) return false;
    R::FName minted[static_cast<size_t>(Kind::Count)] = {};
    for (size_t i = 0; i < static_cast<size_t>(Kind::Count); ++i) {
        minted[i] = ue_wrap::fname_utils::StringToFName(kClassNames[i]);
        if (minted[i].ComparisonIndex != 0) continue;   // None: the mint did not dispatch
        if (++g_nameAttempts >= kMaxNameAttempts) {
            g_namesLatchedOff = true;
            UE_LOGE("hook: the class name '%ls' did not mint in %d passes -- no hook is judged, mirrored "
                    "or tied for the rest of this process", kClassNames[i], g_nameAttempts);
        }
        return false;
    }
    for (size_t i = 0; i < static_cast<size_t>(Kind::Count); ++i) g_classNames[i] = minted[i];
    g_namesResolved = true;
    return true;
}

bool EnsureResolved() {
    if (!g_main) WatchGroups();
    // The names are no class: the mint needs a dispatch, so it is asked once a second until it takes.
    if (!g_namesResolved && !g_namesLatchedOff) {
        const uint64_t now = NowMs();
        if (now >= g_nextNameTryMs) {
            g_nextNameTryMs = now + 1000;
            ResolveNames();
        }
    }
    return Resolved();
}

Kind KindOf(void* actor) {
    if (!actor || !g_namesResolved) return Kind::Count;
    // An EXACT class compare, never a descent test: hook_Child_C descends from hook_C, is placed by
    // the level and attaches itself on every peer, so a descent test would mirror and double it.
    void* cls = R::ClassOf(actor);
    if (!cls) return Kind::Count;
    const R::FName& n = R::NameOf(cls);
    for (size_t i = 0; i < static_cast<size_t>(Kind::Count); ++i)
        if (n.ComparisonIndex == g_classNames[i].ComparisonIndex && n.Number == g_classNames[i].Number)
            return static_cast<Kind>(i);
    return Kind::Count;
}

void* ClassForKind(Kind k) {
    const size_t i = static_cast<size_t>(k);
    if (i >= static_cast<size_t>(Kind::Count)) return nullptr;
    // A variant loads with the assets that use it, which can be after the resolve that found hook_C, while
    // KindOf already names its instances: the resolver loads a variant this peer has not loaded. The kind's
    // name comes from this table and no wire, so the table is the bound; the caller returns the mirror's
    // actor at once, so the load is not parked. The class the load answers is used for this spawn and never kept: the
    // variant's group holds it once the index lists it, and drops it when it is unlisted.
    if (!Resolved()) return nullptr;
    if (g_classes[i]) return g_classes[i];
    const auto r = class_resolve::ResolveClass(kClassNames[i], class_resolve::AnyFamily(), class_resolve::Load::Immediate);
    return r.state == class_resolve::ClassState::Found ? r.cls : nullptr;
}

const wchar_t* ClassNameOf(Kind k) {
    const size_t i = static_cast<size_t>(k);
    if (i >= static_cast<size_t>(Kind::Count)) return L"";
    return kClassNames[i];
}

void* ActiveHookOf(void* mainPlayer) {
    if (!mainPlayer || !Resolved()) return nullptr;
    return ReadObj(mainPlayer, g_offActiveHk);
}

bool ReadState(void* hookActor, State& out) {
    if (!hookActor || !Resolved()) return false;
    out.attachedA    = ReadBool(hookActor, g_attachedA);
    out.attachedB    = ReadBool(hookActor, g_attachedB);
    out.thrown       = ReadBool(hookActor, g_isThrown);
    out.playerHooked = ReadBool(hookActor, g_playerHooked);
    out.dist = *reinterpret_cast<const float*>(reinterpret_cast<const uint8_t*>(hookActor) + g_offDist);
    // The HEAD's pose comes from the `A` component and not from the actor: during flight `A` is
    // re-parented onto the thrown `phys` sphere while the actor root stays at the camera.
    void* compA = ReadObj(hookActor, g_offCompA);
    if (compA) {
        out.aLoc = E::GetComponentLocation(compA);
        out.aRot = E::GetComponentWorldRotation(compA);
    }
    return true;
}

bool WriteSkipSave(void* hookActor, bool on) {
    if (!Resolved()) return false;
    return WriteBool(hookActor, g_skipSave, on);
}

void* SpawnMirror(Kind kind, const FVector& aLoc, const FRotator& aRot) {
    if (!EnsureResolved()) return nullptr;
    void* cls = ClassForKind(kind);
    if (!cls) {
        static bool sSaid[static_cast<size_t>(Kind::Count)] = {};
        const size_t i = static_cast<size_t>(kind);
        if (i < static_cast<size_t>(Kind::Count) && !sSaid[i]) {
            sSaid[i] = true;
            UE_LOGW("hook: no mirror for kind %u -- its class is not resolvable on this peer", (unsigned)i);
        }
        return nullptr;
    }
    void* actor = E::BeginDeferredSpawn(cls, aLoc, aRot);
    if (!actor) return nullptr;

    // IN THE WINDOW, before the finish: the save mark. hook_C is an Aactor_save_C and the game's
    // save walk asks every one of them; a mirror standing on the HOST would otherwise be written
    // into the one save in the session, and come back on the next load as an unattached hook lying
    // where this one happened to be.
    if (!WriteSkipSave(actor, true)) {
        UE_LOGE("hook: skipSave unwritable on a mirror -- refusing to finish the spawn rather than "
                "leave an actor the host's save would swallow");
        E::DestroyActor(actor);
        return nullptr;
    }

    if (!E::FinishDeferredSpawn(actor, aLoc, aRot)) {
        E::DestroyActor(actor);
        return nullptr;
    }
    // The Blueprint body is cancelled at the ReceiveTick interceptor by the lane that owns the
    // mirror table; this is the cheap complement, so the engine does not even dispatch.
    E::SetActorTickEnabled(actor, false);
    E::SetActorEnableCollision(actor, false);
    return actor;
}

void* SpawnCanonical(Kind kind, const FVector& aLoc, const FRotator& aRot) {
    if (!EnsureResolved()) return nullptr;
    void* cls = ClassForKind(kind);
    if (!cls) return nullptr;
    void* actor = E::BeginDeferredSpawn(cls, aLoc, aRot);
    if (!actor) return nullptr;
    if (!E::FinishDeferredSpawn(actor, aLoc, aRot)) {
        E::DestroyActor(actor);
        return nullptr;
    }
    return actor;
}

bool DriveMirror(void* mirror, const FVector& aLoc, const FRotator& aRot, float dist) {
    if (!mirror || !Resolved()) return false;
    void* compA = ReadObj(mirror, g_offCompA);
    if (!compA) return false;
    ParamFrame f(g_fnSetCompWorldLocRot);
    if (!f.valid()) return false;
    f.Set<FVector>(L"NewLocation", aLoc);
    f.Set<FRotator>(L"NewRotation", aRot);
    f.Set<bool>(L"bSweep", false);
    f.Set<bool>(L"bTeleport", true);
    if (!Call(compA, f)) return false;
    return SetMirrorLength(mirror, dist);
}

bool SetMirrorLength(void* mirror, float dist) {
    if (!mirror || !Resolved()) return false;
    // The cable length is the game's own verb, not a field write: setLength clamps `dist`, writes
    // the three constraint limits AND `Cable.CableLength = dist / 1.5` in one call, which is the
    // ratio a hand-written mirror gets wrong.
    *reinterpret_cast<float*>(reinterpret_cast<uint8_t*>(mirror) + g_offDist) = dist;
    ParamFrame sl(g_fnSetLength);
    if (!sl.valid()) return false;
    return Call(mirror, sl);
}

bool AttachTailTo(void* mirror, void* ownerRootActor) {
    if (!mirror || !Resolved()) return false;
    void* compB = ReadObj(mirror, g_offCompB);
    if (!compB) return false;

    if (!ownerRootActor) {
        ParamFrame d(g_fnDetachComp);
        if (!d.valid()) return false;
        d.Set<uint8_t>(L"LocationRule", uint8_t{1});  // EDetachmentRule::KeepWorld
        d.Set<uint8_t>(L"RotationRule", uint8_t{1});
        d.Set<uint8_t>(L"ScaleRule",    uint8_t{1});
        d.Set<bool>(L"bCallModify", true);
        return Call(compB, d);
    }

    ParamFrame rc(g_fnGetRootComp);
    if (!rc.valid() || !Call(ownerRootActor, rc)) return false;
    void* root = rc.Get<void*>(L"ReturnValue");
    if (!root) return false;

    ParamFrame f(g_fnAttachComp);
    if (!f.valid()) return false;
    R::FName none{};
    f.Set<void*>(L"Parent", root);
    f.SetRaw(L"SocketName", &none, sizeof(none));
    f.Set<uint8_t>(L"LocationRule", uint8_t{2});  // EAttachmentRule::SnapToTarget
    f.Set<uint8_t>(L"RotationRule", uint8_t{2});
    f.Set<uint8_t>(L"ScaleRule",    uint8_t{1});  // KeepWorld: do not inherit the puppet's scale
    f.Set<bool>(L"bWeldSimulatedBodies", false);
    return Call(compB, f);
}

bool CaptureRecord(void* hookActor, SR::SaveRecord& out) {
    if (!hookActor || !Resolved()) return false;
    return SR::CaptureRecordVia(hookActor, g_fnGetData, out);
}

bool AdoptRecord(void* hookActor, const SR::SaveRecord& r, SR::ClassLoad load) {
    if (!hookActor || !Resolved()) return false;
    if (!SR::ApplyRecordVia(hookActor, g_fnLoadData, r, load)) return false;

    // processKeys is what turns the two saved attach KEYS into this world's two actors and
    // re-attaches; without it the record is a pose and nothing else.
    ParamFrame pk(g_fnProcessKeys);
    if (pk.valid()) Call(hookActor, pk);
    return true;
}

bool WriteAttachedFlags(void* hookActor, bool attachedA, bool attachedB) {
    if (!hookActor || !Resolved()) return false;
    return WriteBool(hookActor, g_attachedA, attachedA) &&
           WriteBool(hookActor, g_attachedB, attachedB);
}

bool AttachedActors(void* hookActor, void*& outA, void*& outB) {
    outA = outB = nullptr;
    if (!hookActor || !Resolved()) return false;
    outA = ReadObj(hookActor, g_offActorA);
    outB = ReadObj(hookActor, g_offActorB);
    return true;
}

bool EndLocations(void* hookActor, FVector& outA, FVector& outB) {
    if (!hookActor || !Resolved() || g_offCompA < 0 || g_offCompB < 0) return false;
    void* a = ReadObj(hookActor, g_offCompA);
    void* b = ReadObj(hookActor, g_offCompB);
    return a && b && E::TryGetComponentLocation(a, outA) && E::TryGetComponentLocation(b, outB);
}

bool WriteActiveHook(void* mainPlayer, void* hookActor) {
    if (!mainPlayer || !Resolved() || g_offActiveHk < 0) return false;
    *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(mainPlayer) + g_offActiveHk) = hookActor;
    return true;
}

bool AttachHead(void* hookActor, void* actor, void* component, const FVector& location,
                const FVector& normal, void* actorAttach, bool checkLen, bool unfreezeFrozen) {
    if (!hookActor || !Resolved() || !actor || !component) return false;
    ParamFrame f(g_fnAttachA);
    if (!f.valid()) return false;
    // `hit` stays zeroed: the verb takes the replace set when actorReplace is valid.
    f.Set<void*>(L"ActorAttach", actorAttach);
    f.Set<bool>(L"checkLen", checkLen);
    f.Set<void*>(L"actorReplace", actor);
    f.Set<void*>(L"componentReplace", component);
    f.Set<FVector>(L"locationReplace", location);
    f.Set<FVector>(L"normalReplace", normal);
    f.Set<bool>(L"unfreezeFrozen", unfreezeFrozen);
    return Call(hookActor, f);
}

bool ReadBite(void* hookActor, Bite& out) {
    out = Bite{};
    if (!hookActor || !Resolved()) return false;
    out.actor     = ReadObj(hookActor, g_offActorA);
    out.component = ReadObj(hookActor, g_offCompAField);
    out.localHead = *reinterpret_cast<const FVector*>(
        reinterpret_cast<const uint8_t*>(hookActor) + g_offAttachLocA);
    out.thrown    = ReadObj(hookActor, g_offPhys) != nullptr;
    return true;
}

bool IsHookFamily(void* actor) {
    if (!actor || !Resolved()) return false;
    void* base = g_classes[static_cast<size_t>(Kind::Hook)];
    return R::IsDescendantOfAny(R::ClassOf(actor), &base, 1);
}

void* PhysicsConstraintOf(void* hookActor) {
    if (!hookActor || !Resolved()) return nullptr;
    return ReadObj(hookActor, g_offConstraint);
}

bool BreakConstraint(void* hookActor) {
    void* comp = PhysicsConstraintOf(hookActor);
    if (!comp || !g_fnBreakConstraint) return false;
    ParamFrame f(g_fnBreakConstraint);
    if (!f.valid()) return false;
    return Call(comp, f);
}

void* ComponentByName(void* actor, const wchar_t* name) {
    if (!actor || !name || !*name) return nullptr;
    // The prop's mesh is what a hook bites in practice, and its name is one compare away.
    if (void* mesh = ue_wrap::prop::GetStaticMesh(actor)) {
        if (R::NameEquals(R::NameOf(mesh), name)) return mesh;
    }
    if (!g_codeLib) WatchGroups();
    if (!class_ready::IsReady(g_codeLib)) {
        if (!g_saidNoCodeLib) {
            g_saidNoCodeLib = true;
            UE_LOGW("hook: bpCodeLib::getComponentObjectByName did not resolve -- a component that "
                    "is not the prop's mesh cannot be found by name (said once)");
        }
        return nullptr;
    }
    if (!g_cdoCodeLib) g_cdoCodeLib = object_index::DefaultObjectOf(g_codeLibCls);   // read on first use, dropped with the class
    if (!g_cdoCodeLib) return nullptr;
    const R::FName n = ue_wrap::fname_utils::StringToFName(name);
    if (n.ComparisonIndex == 0 && n.Number == 0) return nullptr;
    ParamFrame f(g_fnCompByName);
    if (!f.valid()) return nullptr;
    f.Set<void*>(g_compByNameActor.c_str(), actor);
    f.SetRaw(g_compByNameName.c_str(), &n, sizeof(n));
    if (!Call(g_cdoCodeLib, f)) return nullptr;
    return f.Get<void*>(L"ReturnValue");
}

float MaxDistOf(void* hookActor) {
    if (!hookActor || !Resolved() || g_offMaxDist < 0) return 0.f;
    return *reinterpret_cast<const float*>(
        reinterpret_cast<const uint8_t*>(hookActor) + g_offMaxDist);
}

}  // namespace ue_wrap::hook
