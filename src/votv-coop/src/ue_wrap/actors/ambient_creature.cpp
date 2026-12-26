// ue_wrap/actors/ambient_creature.cpp -- see ue_wrap/actors/ambient_creature.h.

#include "ue_wrap/actors/ambient_creature.h"

#include "ue_wrap/actors/save_record.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/class_ready.h"
#include "ue_wrap/core/component_calls.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/late_class.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/core/trace.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"

#include <atomic>
#include <cmath>
#include <cstdint>
#include <optional>

namespace ue_wrap::ambient_creature {
namespace {

namespace R = ue_wrap::reflection;
namespace OI = ue_wrap::object_index;
namespace P = ue_wrap::profile;

void KeepLive(void* ctx, void* obj, int32_t) {
    if (R::IsLive(obj) && !R::NameStartsWith(R::NameOf(obj), L"Default__")) static_cast<std::vector<void*>*>(ctx)->push_back(obj);
}

// The walkers' red (coop/dev/mannequin_kind_drill): list and recognise them by their exact class, as before the subclasses.
std::atomic<bool> g_walkerExactOnly{false};

// The live instances of exactly the class named: the lists below are of one class each (deer_ded_C, a subclass of deer_C,
// has a BeginPlay and a tick of its own, so it is not a deer here).
void Collect(const wchar_t* className, std::vector<void*>& out) {
    void* cls = OI::ClassByName(className);
    if (!cls) return;
    OI::ForEachInstance(cls, &KeepLive, &out);
}

// The live instances of the class named and of every class descending from it.
void CollectKind(const wchar_t* className, std::vector<void*>& out) {
    void* cls = OI::ClassByName(className);
    if (!cls) return;
    OI::ForEachInstanceOfKind(cls, &KeepLive, &out);
}

// Property offsets on the instance's class, kept per class object.
R::InstanceOffset g_staticMesh{L"StaticMesh"};
R::InstanceOffset g_rend{L"rend"};
R::InstanceOffset g_skeletalMesh{L"skeletalMesh"};
R::InstanceOffset g_hiveKey{L"hiveKey"};
R::InstanceOffset g_hive{L"hive"};
R::InstanceOffset g_graveStep{L"step"};

void* ComponentAt(void* actor, R::InstanceOffset& field) {
    const int32_t off = field.Of(actor);
    if (off < 0) return nullptr;
    return *reinterpret_cast<void**>(static_cast<uint8_t*>(actor) + off);
}

void SetVisible(void* comp, bool visible) {
    void* fn = comp ? R::FindDispatchFunctionCached(R::ClassOf(comp), P::name::SetVisibilityFn) : nullptr;
    if (!fn) return;
    ParamFrame f(fn);
    if (!f.valid()) return;
    f.Set<bool>(L"bNewVisibility", visible);
    f.Set<bool>(L"bPropagateToChildren", false);
    Call(comp, f);
}

// A bool field's place in a class, looked up when the class changes. An instance's class pointer names that instance's class
// whatever else has lived at the address, so a match cannot read another class's layout.
struct BoolField {
    const wchar_t* name;
    void* cls = nullptr;
    int32_t off = -1;
    uint8_t mask = 0;
    uint8_t* At(void* obj) {
        void* c = R::ClassOf(obj);
        if (c != cls) {
            cls = c;
            if (!R::FindBoolProperty(c, name, off, mask)) off = -1;
        }
        return off < 0 ? nullptr : static_cast<uint8_t*>(obj) + off;
    }
};
BoolField g_looking{L"looking"};
BoolField g_stand{L"stand"};

void* WalkerAnim(void* walker) {
    static void* s_cls = nullptr;
    static int32_t s_off = -1;
    void* c = R::ClassOf(walker);
    if (c != s_cls) {
        s_cls = c;
        s_off = R::FindPropertyOffset(c, L"anim");
    }
    return s_off < 0 ? nullptr : *reinterpret_cast<void**>(static_cast<uint8_t*>(walker) + s_off);
}

// The native functions and library objects the view test calls: two of the lookups walk the object table, while the test runs
// once a frame for each copy that hunts this player. A class_ready group on the two libraries reads them when both are listed
// and drops them at an unlisting. The parameter frames are kept with them: a call sets every input again and the call
// writes every output, so one frame serves each call and none is allocated per frame.
struct ViewCalls {
    void* sysCdo = nullptr;
    void* libCdo = nullptr;
    void* bounds = nullptr;
    void* frustum = nullptr;
    std::vector<R::ParamInfo> frustumParams;
    std::optional<ParamFrame> boundsFrame;
    std::optional<ParamFrame> frustumFrame;
    std::optional<ParamFrame> renderedFrame;  // the mesh class's WasRecentlyRendered; rebuilt if the function moves
    class_ready::Group* group = nullptr;
    bool Ready();
};
ViewCalls g_view;

bool OnViewReady(void* ctx, void* const* classes) {
    ViewCalls& v = *static_cast<ViewCalls*>(ctx);
    v.sysCdo = R::FindClassDefaultObject(L"KismetSystemLibrary");
    v.libCdo = R::FindClassDefaultObject(L"bpCodeLib");
    v.bounds = R::FindFunction(classes[0], L"GetComponentBounds");
    v.frustum = R::FindFunction(classes[1], L"isBoxInFrustum");
    if (v.frustum) v.frustumParams = R::FunctionParams(v.frustum);
    return v.sysCdo && v.libCdo && v.bounds && v.frustum && v.frustumParams.size() >= 4;
}

void OnViewGone(void* ctx) {
    ViewCalls& v = *static_cast<ViewCalls*>(ctx);
    v.sysCdo = v.libCdo = v.bounds = v.frustum = nullptr;
    v.frustumParams.clear();
    v.boundsFrame.reset();
    v.frustumFrame.reset();
    v.renderedFrame.reset();
}

// The first ask makes the group (a ready for libraries listed now runs inside the call); the answer is the group's.
bool ViewCalls::Ready() {
    static const wchar_t* const kNames[] = {L"KismetSystemLibrary", L"bpCodeLib"};
    if (!group) group = class_ready::Watch(kNames, 2, &OnViewReady, &OnViewGone, this);
    return class_ready::IsReady(group);
}

// The walker class, held while it is listed: IsWalker's one group.
std::atomic<void*>  g_walkerCls{nullptr};   // written on the game thread, read by a script-gate callback on any
class_ready::Group* g_walkerGroup = nullptr;  // game thread only

bool OnWalkerReady(void* /*ctx*/, void* const* classes) {
    g_walkerCls.store(classes[0], std::memory_order_release);
    return true;
}

void OnWalkerGone(void* /*ctx*/) { g_walkerCls.store(nullptr, std::memory_order_release); }

// WalkerGazeController's GameplayStatics function and default object, read when the class is listed.
struct GazeCall {
    void* cdo = nullptr;
    void* fn = nullptr;
    std::optional<ParamFrame> frame;  // kept: every input is set again and the call writes the return value
    class_ready::Group* group = nullptr;
};
GazeCall g_gaze;

bool OnGazeReady(void* /*ctx*/, void* const* classes) {
    g_gaze.cdo = R::FindClassDefaultObject(L"GameplayStatics");
    g_gaze.fn = R::FindFunction(classes[0], L"GetPlayerController");
    return g_gaze.cdo && g_gaze.fn;
}

void OnGazeGone(void* /*ctx*/) {
    g_gaze.cdo = g_gaze.fn = nullptr;
    g_gaze.frame.reset();
}

// The frame kept in `slot` for `fn`: built on first use and again if the function changed, null when the function cannot be framed.
ParamFrame* KeptFrame(std::optional<ParamFrame>& slot, void* fn) {
    if (slot && slot->function() != fn) slot.reset();
    if (!slot) slot.emplace(fn);
    if (!slot->valid()) {
        slot.reset();
        return nullptr;
    }
    return &*slot;
}

}  // namespace

void ListDeer(std::vector<void*>& out) { Collect(P::name::NpcClass_Deer, out); }

void ListTrees(std::vector<void*>& out) { Collect(P::name::NpcClass_WalkingTree, out); }

bool ReadTree(void* tree, float& scale, bool& landed) {
    void* mesh = ComponentAt(tree, g_staticMesh);
    if (!mesh) return false;
    void* scaleFn = R::FindDispatchFunctionCached(R::ClassOf(mesh), L"K2_GetComponentScale");
    void* visibleFn = R::FindDispatchFunctionCached(R::ClassOf(mesh), L"IsVisible");
    if (!scaleFn || !visibleFn) return false;
    ParamFrame s(scaleFn);
    ParamFrame v(visibleFn);
    if (!s.valid() || !v.valid() || !Call(mesh, s) || !Call(mesh, v)) return false;
    scale = s.Get<FVector>(L"ReturnValue").X;
    landed = v.Get<bool>(L"ReturnValue");
    return true;
}

void WriteTree(void* tree, float scale, bool landed) {
    void* mesh = ComponentAt(tree, g_staticMesh);
    if (!mesh) return;
    if (void* fn = R::FindDispatchFunctionCached(R::ClassOf(mesh), L"SetWorldScale3D")) {
        ParamFrame f(fn);
        if (f.valid()) {
            f.Set<FVector>(L"NewScale", {scale, scale, scale});
            Call(mesh, f);
        }
    }
    SetVisible(mesh, landed);
    SetVisible(ComponentAt(tree, g_rend), false);
}

bool Destroy(void* creature) {
    void* fn = R::FindDispatchFunctionCached(R::ClassOf(creature), L"K2_DestroyActor");
    return fn && component_calls::CallParamless(creature, fn);
}

bool Dissolve(void* deer) {
    void* fn = R::FindDispatchFunctionCached(R::ClassOf(deer), L"disappear");
    return fn && component_calls::CallParamless(deer, fn);
}

void DebugWalkerExactOnly(bool on) { g_walkerExactOnly.store(on, std::memory_order_relaxed); }

// prop_wAlien_C, prop_wAlien1_C and prop_wAlien2_C are walkers with no body of their own: they run the mannequin's graph.
void ListWalkers(std::vector<void*>& out) {
    if (g_walkerExactOnly.load(std::memory_order_relaxed)) Collect(L"prop_wMannequin_C", out);
    else CollectKind(L"prop_wMannequin_C", out);
}

bool WriteWalkerStanding(void* walker, bool standing) {
    void* anim = WalkerAnim(walker);
    uint8_t* b = anim ? g_stand.At(anim) : nullptr;
    if (!b) return false;
    *b = standing ? (*b | g_stand.mask) : (*b & static_cast<uint8_t>(~g_stand.mask));
    return true;
}

namespace {
// A bool field of `obj` by name, read by reflection (the diagnostic reads only).
bool ReadBoolField(void* obj, const wchar_t* name, bool& out) {
    int32_t off = -1;
    uint8_t mask = 0;
    if (!obj || !R::FindBoolProperty(R::ClassOf(obj), name, off, mask) || off < 0) return false;
    out = (*(static_cast<const uint8_t*>(obj) + off) & mask) != 0;
    return true;
}
}  // namespace

WalkerView WalkerViewParts(void* walker, void* playerController, bool diagnostics) {
    WalkerView v;
    void* mesh = ComponentAt(walker, g_skeletalMesh);
    v.mesh = mesh;
    if (diagnostics && mesh) {
        v.visibleRead = ReadBoolField(mesh, L"bVisible", v.visible);
        v.hiddenInGameRead = ReadBoolField(mesh, L"bHiddenInGame", v.hiddenInGame);
        v.actorHiddenRead = ReadBoolField(walker, L"bHidden", v.actorHidden);
    }
    if (!mesh || !playerController) return v;
    void* renderedFn = R::FindDispatchFunctionCached(R::ClassOf(mesh), L"WasRecentlyRendered");
    if (!renderedFn || !g_view.Ready()) return v;
    ParamFrame* bounds = KeptFrame(g_view.boundsFrame, g_view.bounds);
    if (!bounds) return v;
    bounds->Set<void*>(L"Component", mesh);
    if (!Call(g_view.sysCdo, *bounds)) return v;
    v.origin = bounds->Get<FVector>(L"Origin");
    v.extent = bounds->Get<FVector>(L"BoxExtent");
    v.boundsRead = true;
    // The library's parameter names are the game's own: by their order, controller, origin, extent, return.
    const std::vector<R::ParamInfo>& names = g_view.frustumParams;
    ParamFrame* frustum = KeptFrame(g_view.frustumFrame, g_view.frustum);
    if (!frustum) return v;
    frustum->Set<void*>(names[0].name.c_str(), playerController);
    frustum->Set<FVector>(names[1].name.c_str(), v.origin);
    frustum->Set<FVector>(names[2].name.c_str(), v.extent);
    if (!Call(g_view.libCdo, *frustum)) return v;
    v.frustumRead = true;
    v.inFrustum = frustum->Get<bool>(names[3].name.c_str());
    // The game's test is a conjunction: a frustum miss ends it, and only a diagnostic reads the rest.
    if (!v.inFrustum && !diagnostics) return v;
    ParamFrame* rendered = KeptFrame(g_view.renderedFrame, renderedFn);
    if (!rendered) return v;
    rendered->Set<float>(L"Tolerance", 3.f);
    if (!Call(mesh, *rendered)) return v;
    v.renderedRead = true;
    v.rendered = rendered->Get<bool>(L"ReturnValue");
    return v;
}

bool WalkerInView(void* walker, void* playerController) { return WalkerViewParts(walker, playerController).InView(); }

void* WalkerGazeController(void* worldContext) {
    if (!worldContext) return nullptr;
    static const wchar_t* const kNames[] = {L"GameplayStatics"};
    if (!g_gaze.group) g_gaze.group = class_ready::Watch(kNames, 1, &OnGazeReady, &OnGazeGone, nullptr);
    if (!class_ready::IsReady(g_gaze.group)) return nullptr;
    ParamFrame* f = KeptFrame(g_gaze.frame, g_gaze.fn);
    if (!f) return nullptr;
    f->Set<void*>(L"WorldContextObject", worldContext);
    f->Set<int32_t>(L"PlayerIndex", 0);
    return Call(g_gaze.cdo, *f) ? f->Get<void*>(L"ReturnValue") : nullptr;
}

bool ReadWalkerLooking(void* walker) {
    const uint8_t* b = g_looking.At(walker);
    return b && (*b & g_looking.mask) != 0;
}

void* WalkerClass() { return OI::ClassByName(L"prop_wMannequin_C"); }

bool IsWalker(void* actor) {
    // The class is held while it is listed (a class_ready group: a class unloaded and loaded again, even at the same address,
    // is a new listing): per call one pointer test and a climb of at most 8 SuperStruct hops, not a name hash.
    static const wchar_t* const kNames[] = {L"prop_wMannequin_C"};
    if (!actor) return false;
    // The group is made on the game thread (the class index is its alone): an off-thread ask reads what it set.
    if (!game_thread::IsDefinitelyOffGameThread() && !g_walkerGroup)
        g_walkerGroup = class_ready::Watch(kNames, 1, &OnWalkerReady, &OnWalkerGone, nullptr);
    void* cls = g_walkerCls.load(std::memory_order_acquire);
    if (!cls) {
        if (late_class::Counting()) late_class::Note(late_class::Reader::Walker, R::ClassOf(actor), kNames[0], 8);
        return false;
    }
    if (g_walkerExactOnly.load(std::memory_order_relaxed)) return R::ClassOf(actor) == cls;
    return R::IsDescendantOfAny(R::ClassOf(actor), &cls, 1, 8);   // the wAlien subclasses too
}

void ListHoles(std::vector<void*>& out) { Collect(L"susDirtHole_C", out); }

void ListBranches(std::vector<void*>& out) { Collect(L"beehiveBranch_C", out); }

void ListShips(std::vector<void*>& out) { Collect(L"arirShipVanishing_C", out); }

void* SpawnFixture(bool branch, const FVector& at, const FRotator& rot) {
    return SpawnFixtureOf(branch ? L"beehiveBranch_C" : L"susDirtHole_C", at, rot);
}

void* SpawnFixtureOf(const wchar_t* name, const FVector& at, const FRotator& rot) {
    void* cls = OI::ClassByName(name);
    if (!cls) cls = R::FindClass(name);
    void* a = cls ? engine::SpawnActor(cls, at) : nullptr;
    if (a) engine::SetActorRotation(a, rot);
    return a;
}

bool ReadBranch(void* branch, std::wstring& hiveKey, void*& hive) {
    const int32_t keyOff = g_hiveKey.Of(branch);
    const int32_t hiveOff = g_hive.Of(branch);
    if (keyOff < 0 || hiveOff < 0) return false;
    hiveKey = save_record::ReadFNameAt(branch, keyOff);
    void* nest = *reinterpret_cast<void**>(static_cast<uint8_t*>(branch) + hiveOff);
    hive = nest && R::IsLive(nest) ? nest : nullptr;
    return true;
}

bool BindBranchNest(void* branch, void* nest) {
    const int32_t hiveOff = g_hive.Of(branch);
    if (hiveOff < 0 || !nest) return false;
    engine::WriteObjectField(branch, static_cast<size_t>(hiveOff), nest);
    return component_calls::CallParamlessNamed(branch, L"getBee");
}

bool ReleaseBranchNest(void* branch) { return component_calls::CallParamlessNamed(branch, L"touched"); }

void DropBranchNest(void* branch) {
    const int32_t hiveOff = g_hive.Of(branch);
    if (hiveOff >= 0) engine::WriteObjectField(branch, static_cast<size_t>(hiveOff), nullptr);
}

bool ReadGraveStep(void* grave, int& step) {
    const int32_t off = g_graveStep.Of(grave);
    if (off < 0) return false;
    step = *reinterpret_cast<const int32_t*>(static_cast<const uint8_t*>(grave) + off);
    return true;
}

bool WriteGraveStep(void* grave, int step) {
    const int32_t off = g_graveStep.Of(grave);
    if (off < 0) return false;
    *reinterpret_cast<int32_t*>(static_cast<uint8_t*>(grave) + off) = step;
    return true;
}

bool DigGrave(void* grave) { return component_calls::CallParamlessNamed(grave, L"digOut"); }

bool HoleSpot(const FVector& point, FVector& at, FRotator& rot) {
    void* ctx = engine::GetWorldContext();
    static CachedObjRef sGrass;
    if (!sGrass.Alive()) sGrass.Set(R::FindObject(L"grass", L"PhysicalMaterial"));
    void* const grass = sGrass.Get();
    if (!ctx || !grass) return false;
    const uint8_t kStatic = 0;
    trace::Hit hit;
    if (!trace::LineHitForObjects(ctx, {point.X, point.Y, point.Z + 1000.f}, {point.X, point.Y, point.Z - 1000.f}, &kStatic, 1,
                                  nullptr, 0, &hit) ||
        !hit.blocked || hit.physMaterial != grass)
        return false;
    at = hit.point;
    const FVector& n = hit.normal;
    rot = FRotator{std::atan2(n.Z, std::sqrt(n.X * n.X + n.Y * n.Y)) * 57.29578f, std::atan2(n.Y, n.X) * 57.29578f, 0.f};
    return true;
}

}  // namespace ue_wrap::ambient_creature
