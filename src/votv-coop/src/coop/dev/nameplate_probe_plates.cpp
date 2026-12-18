// coop/dev/nameplate_probe_plates.cpp -- the nameplate probe's widgets (see coop/dev/nameplate_probe.h): one plate, which the
// screen-space arm puts on the viewport and the world-space arm hands to a UWidgetComponent on an anchor actor.

#include "nameplate_probe_detail.h"

#include "ui/native_screen.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/umg_build.h"

#include <cstdint>
#include <cstring>

namespace coop::dev::nameplate_probe::detail {
namespace {

namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace U  = ue_wrap::umg;
namespace P  = ue_wrap::profile;
namespace NS = ui::native_screen;
using ue_wrap::FLinearColor;
using ue_wrap::FVector;

constexpr int kViewportZ = 200;
// The world plate's actor scale: the value the first native plate was verified on, with a nick at font 56.
constexpr float kWorldScale = 0.15f;

// A UFunction of one value parameter, called with `value` written to its first non-return parameter. The parameter's name is
// read from the live function, so a setter whose name was not measured still takes its value. False when the function does not
// resolve, its parameter is not `size` bytes, or the dispatch is refused.
bool CallOneValue(void* obj, const wchar_t* cls, const wchar_t* fnName, const void* value, int32_t size) {
    void* const c = R::FindClass(cls);
    void* const fn = c ? R::FindFunction(c, fnName) : nullptr;
    if (!obj || !fn) return false;
    for (const R::ParamInfo& p : R::FunctionParams(fn)) {
        if (p.flags & P::cpf::ReturnParm) continue;
        if (p.size != size) return false;
        ue_wrap::ParamFrame f(fn);
        return f.SetRaw(p.name.c_str(), value, size) && ue_wrap::Call(obj, f);
    }
    return false;
}

// The UWidgetComponent members the recipe writes, found by reflection once: the profile no longer carries their offsets.
struct CompProps {
    bool resolved = false;
    int32_t blend = -1, redrawTime = -1, target = -1, material = -1, translucent = -1, translucentOneSided = -1;
    int32_t twoSidedOff = -1, desiredOff = -1, manualOff = -1;
    uint8_t twoSidedMask = 0, desiredMask = 0, manualMask = 0;
};
CompProps g_props;

bool ResolveProps(void* compCls) {
    if (g_props.resolved) return true;
    CompProps p;
    p.blend = R::FindPropertyOffset(compCls, L"BlendMode");
    p.redrawTime = R::FindPropertyOffset(compCls, L"RedrawTime");
    p.target = R::FindPropertyOffset(compCls, L"RenderTarget");
    p.material = R::FindPropertyOffset(compCls, L"MaterialInstance");
    p.translucent = R::FindPropertyOffset(compCls, L"TranslucentMaterial");
    p.translucentOneSided = R::FindPropertyOffset(compCls, L"TranslucentMaterialOneSided");
    const bool two = R::FindBoolProperty(compCls, L"bIsTwoSided", p.twoSidedOff, p.twoSidedMask);
    const bool desired = R::FindBoolProperty(compCls, L"bDrawAtDesiredSize", p.desiredOff, p.desiredMask);
    const bool manual = R::FindBoolProperty(compCls, L"bManuallyRedraw", p.manualOff, p.manualMask);
    Fact("widget component members: BlendMode=%d RedrawTime=%d RenderTarget=%d MaterialInstance=%d TranslucentMaterial=%d "
         "OneSided=%d bIsTwoSided=%d%s bDrawAtDesiredSize=%d%s bManuallyRedraw=%d%s",
         p.blend, p.redrawTime, p.target, p.material, p.translucent, p.translucentOneSided, p.twoSidedOff, two ? "" : "(missing)",
         p.desiredOff, desired ? "" : "(missing)", p.manualOff, manual ? "" : "(missing)");
    p.resolved = true;
    g_props = p;
    return true;
}

void SetBoolBit(void* obj, int32_t off, uint8_t mask, bool on) {
    if (off < 0 || mask == 0) return;
    uint8_t* const b = static_cast<uint8_t*>(obj) + off;
    if (on) *b = static_cast<uint8_t>(*b | mask);
    else *b = static_cast<uint8_t>(*b & ~mask);
}

void* AnchorClass() { return R::FindClass(P::name::ActorClassName); }

}  // namespace

bool BuildPlate(void* outer, int fontPx, float barW, float barH, PlateParts& out) {
    out = PlateParts{};
    void* const root = NS::Spawn(P::name::UserWidgetClass, outer);
    void* const tree = root ? NS::Spawn(P::name::WidgetTreeClass, root) : nullptr;
    void* const border = tree ? NS::Spawn(L"Border", tree) : nullptr;
    void* const vbox = tree ? NS::Spawn(P::name::VerticalBoxClass, tree) : nullptr;
    void* const nick = tree ? NS::Spawn(P::name::TextBlockClass, tree) : nullptr;
    void* const sizeBox = tree ? NS::Spawn(L"SizeBox", tree) : nullptr;
    void* const bar = tree ? NS::Spawn(L"ProgressBar", tree) : nullptr;
    if (!root || !tree || !border || !vbox || !nick || !sizeBox || !bar) {
        Fact("the plate did not build (root=%p tree=%p border=%p vbox=%p nick=%p sizeBox=%p bar=%p)", root, tree, border, vbox,
             nick, sizeBox, bar);
        return false;
    }
    // The two back-pointers UMG writes for a cooked widget; without them the tree renders nothing.
    *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(root) + P::off::UUserWidget_WidgetTree) = tree;
    *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(tree) + P::off::UWidgetTree_RootWidget) = border;

    const FLinearColor back{0.f, 0.f, 0.f, 0.55f};
    const FLinearColor fill{0.55f, 0.f, 0.f, 1.f};
    const float percent = 0.7f;
    int unset = 0;
    if (!CallOneValue(border, L"Border", L"SetBrushColor", &back, sizeof(back))) ++unset;
    if (!CallOneValue(bar, L"ProgressBar", L"SetPercent", &percent, sizeof(percent))) ++unset;
    if (!CallOneValue(bar, L"ProgressBar", L"SetFillColorAndOpacity", &fill, sizeof(fill))) ++unset;
    if (unset) Fact("the plate's look: %d of 3 setters (border colour, bar percent, bar colour) did not run", unset);

    U::StyleTextBlock(nick, fontPx, NS::Text(), NS::kJustCenter);
    E::SetWidgetText(nick, L"Player");
    U::SetSizeBoxWidth(sizeBox, barW);
    U::SetSizeBoxHeight(sizeBox, barH);
    if (!U::SetContent(sizeBox, bar) || !U::SetContent(border, vbox) || !U::AddChild(vbox, nick) || !U::AddChild(vbox, sizeBox)) {
        Fact("the plate's parts did not attach to one another");
        return false;
    }
    out.root = root;
    out.nick = nick;
    return true;
}

bool ShowOnViewport(void* root) {
    if (!root) return false;
    E::SetWidgetVisibility(root, 3);   // HitTestInvisible: the plate never takes a click
    if (!E::AddWidgetToViewport(root, kViewportZ)) return false;
    const ue_wrap::FVector2D pivot{0.5f, 1.f};
    return CallOneValue(root, P::name::UserWidgetClass, P::name::SetAlignmentInViewportFn, &pivot, sizeof(pivot));
}

bool PlaceOnViewport(void* root, float x, float y) {
    static void* fn = nullptr;
    if (!fn) {
        if (void* const c = R::FindClass(P::name::UserWidgetClass)) fn = R::FindFunction(c, P::name::SetPositionInViewportFn);
    }
    if (!root || !fn) return false;
    const ue_wrap::FVector2D pos{x, y};
    ue_wrap::ParamFrame f(fn);
    f.SetRaw(L"Position", &pos, sizeof(pos));
    f.Set<bool>(L"bRemoveDPIScale", true);   // pixels from the projection, not DPI-scaled units
    return ue_wrap::Call(root, f);
}

bool BuildWorldPlate(const FVector& at, float yawDeg, bool plain, WorldPlate& out) {
    out = WorldPlate{};
    void* const actorCls = AnchorClass();
    void* const compCls = R::FindClass(P::name::WidgetComponentClass);
    void* const addFn = actorCls ? R::FindFunction(actorCls, P::name::AddComponentByClassFn) : nullptr;
    void* const finFn = actorCls ? R::FindFunction(actorCls, P::name::FinishAddComponentFn) : nullptr;
    void* const setWidgetFn = compCls ? R::FindFunction(compCls, P::name::SetWidgetFn) : nullptr;
    if (!actorCls || !compCls || !addFn || !finFn || !setWidgetFn || !ResolveProps(compCls)) {
        Fact("the world plate's engine names did not resolve (actor=%p component=%p add=%p finish=%p setWidget=%p)", actorCls,
             compCls, addFn, finFn, setWidgetFn);
        return false;
    }
    const ue_wrap::FRotator rot{0.f, yawDeg, 0.f};
    void* const anchor = E::BeginDeferredSpawn(actorCls, at, rot);
    if (!anchor || !E::FinishDeferredSpawn(anchor, at, rot)) {
        Fact("the anchor actor did not spawn");
        return false;
    }
    out.anchor.Set(anchor);

    const ue_wrap::FTransform identity{};
    void* comp = nullptr;
    {
        ue_wrap::ParamFrame f(addFn);
        f.Set<void*>(L"Class", compCls);
        f.Set<bool>(L"bManualAttachment", false);
        f.SetRaw(L"relativeTransform", &identity, sizeof(identity));
        f.Set<bool>(L"bDeferredFinish", !plain);
        if (ue_wrap::Call(anchor, f)) comp = f.Get<void*>(L"ReturnValue");
    }
    if (!comp) {
        Fact("AddComponentByClass returned no component");
        DestroyWorldPlate(out);
        return false;
    }
    out.comp.Set(comp);
    uint8_t* const c = static_cast<uint8_t*>(comp);

    if (!plain) {
        // Before the component registers: Masked is the constructor's default, and it alpha-clips the content away.
        if (g_props.blend >= 0) c[g_props.blend] = 2;   // Transparent
        SetBoolBit(comp, g_props.twoSidedOff, g_props.twoSidedMask, true);
        SetBoolBit(comp, g_props.desiredOff, g_props.desiredMask, true);
        ue_wrap::ParamFrame f(finFn);
        f.Set<void*>(L"Component", comp);
        f.Set<bool>(L"bManualAttachment", false);
        f.SetRaw(L"relativeTransform", &identity, sizeof(identity));
        if (!ue_wrap::Call(anchor, f)) {
            Fact("FinishAddComponent did not run");
            DestroyWorldPlate(out);
            return false;
        }
        void* const trans = R::FindObject(P::name::Widget3DTranslucentMatName, P::name::MaterialInstanceConstantClass);
        void* const one = R::FindObject(P::name::Widget3DTranslucentOneSidedMatName, P::name::MaterialInstanceConstantClass);
        if (trans && g_props.translucent >= 0) *reinterpret_cast<void**>(c + g_props.translucent) = trans;
        if (one && g_props.translucentOneSided >= 0) *reinterpret_cast<void**>(c + g_props.translucentOneSided) = one;
        const FLinearColor white{1.f, 1.f, 1.f, 1.f};
        CallOneValue(comp, P::name::WidgetComponentClass, P::name::SetTintColorAndOpacityFn, &white, sizeof(white));
    }

    // A nick at font 56 on a bar of the same proportions as the screen plate's, so the render target is sharp at the actor's scale.
    PlateParts parts;
    if (!BuildPlate(anchor, 56, 373.f, 24.f, parts)) {
        DestroyWorldPlate(out);
        return false;
    }
    {
        ue_wrap::ParamFrame f(setWidgetFn);
        f.Set<void*>(L"Widget", parts.root);
        ue_wrap::Call(comp, f);
    }
    if (!plain) ApplyDrawWorkarounds(comp);
    E::SetActorScale3D(anchor, FVector{kWorldScale, kWorldScale, kWorldScale});
    return true;
}

void ApplyDrawWorkarounds(void* comp) {
    if (!comp) return;
    const bool on = true;
    CallOneValue(comp, P::name::ActorComponentClass, P::name::SetComponentTickEnabledFn, &on, sizeof(on));
    SetBoolBit(comp, g_props.manualOff, g_props.manualMask, false);
    if (g_props.redrawTime >= 0) *reinterpret_cast<float*>(static_cast<uint8_t*>(comp) + g_props.redrawTime) = 0.f;
    for (const wchar_t* name : {P::name::RequestRenderUpdateFn, P::name::RequestRedrawFn}) {
        void* const c = R::FindClass(P::name::WidgetComponentClass);
        void* const fn = c ? R::FindFunction(c, name) : nullptr;
        if (!fn) continue;
        ue_wrap::ParamFrame f(fn);
        ue_wrap::Call(comp, f);
    }
}

RenderState ReadRender(void* comp) {
    RenderState s;
    if (!comp || g_props.target < 0) return s;
    const uint8_t* const c = static_cast<const uint8_t*>(comp);
    std::memcpy(&s.target, c + g_props.target, sizeof(void*));
    if (g_props.material >= 0) std::memcpy(&s.material, c + g_props.material, sizeof(void*));
    if (g_props.blend >= 0) s.blend = c[g_props.blend];
    s.readable = true;
    return s;
}

void DestroyWorldPlate(WorldPlate& p) {
    if (void* const a = p.anchor.Get()) E::DestroyActor(a);
    p.anchor.Reset();
    p.comp.Reset();
}

}  // namespace coop::dev::nameplate_probe::detail
