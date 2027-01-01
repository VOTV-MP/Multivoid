// ue_wrap/engine/component_template.cpp -- see ue_wrap/engine/component_template.h.

#include "ue_wrap/engine/component_template.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/class_resolve.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/types.h"

#include <cstdint>

namespace ue_wrap::component_template {

namespace R = ue_wrap::reflection;
using ue_wrap::FTransform;
using ue_wrap::FVector;
using ue_wrap::ParamFrame;
using ue_wrap::Call;
namespace fname_utils = ue_wrap::fname_utils;

void* Find(void* contextObject, const R::FName& name) {
    static int32_t s_off = -1;
    static void* s_bpgc = nullptr;   // the class object of Blueprint classes, whose property the offset is
    static bool s_said = false;
    constexpr int32_t kMaxTemplates = 4096;
    void* cls = contextObject ? R::ClassOf(contextObject) : nullptr;
    for (int hop = 0; cls && hop < 16; ++hop, cls = R::SuperStructOf(cls)) {
        void* const kind = R::ClassOf(cls);
        if (!s_bpgc) {
            const int32_t off = kind ? R::FindPropertyOffset(kind, L"ComponentTemplates") : -1;
            if (off < 0) continue;   // a native class: no templates of its own
            s_off = off;
            s_bpgc = kind;
        }
        if (kind != s_bpgc) continue;
        void** const data = *reinterpret_cast<void** const*>(static_cast<const uint8_t*>(cls) + s_off);
        const int32_t num = *reinterpret_cast<const int32_t*>(static_cast<const uint8_t*>(cls) + s_off + sizeof(void*));
        for (int32_t i = 0; data && i < num && i < kMaxTemplates; ++i) {
            void* const t = data[i];
            if (!t || !R::IsLive(t)) continue;
            const R::FName& n = R::NameOf(t);
            if (n.ComparisonIndex == name.ComparisonIndex && n.Number == name.Number) return t;
        }
    }
    if (!s_bpgc && !s_said && contextObject) {
        s_said = true;
        UE_LOGW("component_template: no Blueprint class on %ls's chain reflects ComponentTemplates -- no template is found",
                R::ClassNameOf(contextObject).c_str());
    }
    return nullptr;
}

void* DefaultObjectOf(const wchar_t* className) {
    namespace CR = ue_wrap::class_resolve;
    CR::ResolveClass(className, CR::AnyFamily(), CR::Load::Immediate);
    return R::FindClassDefaultObject(className);
}

void* Add(void* actor, const wchar_t* templateName, void* contextObject, bool deferred, bool& ran) {
    ran = false;
    ParamFrame f(actor && R::IsLive(actor) ? R::FindDispatchFunctionCached(R::ClassOf(actor), L"AddComponent") : nullptr);
    const R::FName name = fname_utils::StringToFName(templateName);
    const FTransform identity;
    if (!contextObject || !f.valid() || !f.SetRaw(L"TemplateName", &name, sizeof(name)) || !f.Set<bool>(L"bManualAttachment", false) ||
        !f.SetRaw(L"RelativeTransform", &identity, sizeof(identity)) || !f.Set<void*>(L"ComponentTemplateContext", contextObject) ||
        !f.Set<bool>(L"bDeferredFinish", deferred))
        return nullptr;
    ran = Call(actor, f);
    return ran ? f.Get<void*>(L"ReturnValue") : nullptr;
}

bool Finish(void* actor, void* component) {
    ParamFrame f(actor && R::IsLive(actor) ? R::FindDispatchFunctionCached(R::ClassOf(actor), L"FinishAddComponent") : nullptr);
    const FTransform identity;
    return component && f.valid() && f.Set<void*>(L"Component", component) && f.Set<bool>(L"bManualAttachment", false) &&
           f.SetRaw(L"RelativeTransform", &identity, sizeof(identity)) && Call(actor, f);
}

namespace {

Presence Lookup(void* actor, const wchar_t* componentClass, void*& component) {
    namespace CR = ue_wrap::class_resolve;
    component = nullptr;
    if (!actor || !R::IsLive(actor)) return Presence::Unknown;
    const CR::Resolved c = CR::ResolveClass(componentClass, CR::AnyFamily(), CR::Load::Immediate);
    if (c.state != CR::ClassState::Found || !c.cls) return Presence::Unknown;
    ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(actor), L"GetComponentByClass"));
    if (!f.valid() || !f.Set<void*>(L"ComponentClass", c.cls) || !Call(actor, f)) return Presence::Unknown;
    component = f.Get<void*>(L"ReturnValue");
    return component ? Presence::Present : Presence::Absent;
}

}  // namespace

Presence Has(void* actor, const wchar_t* componentClass) {
    void* component = nullptr;
    return Lookup(actor, componentClass, component);
}

void* Get(void* actor, const wchar_t* componentClass) {
    void* component = nullptr;
    Lookup(actor, componentClass, component);
    return component;
}

bool SetVectorProperty(void* object, const wchar_t* propertyName, const FVector& value) {
    if (!object || !R::IsLive(object)) return false;
    void* const ksl = R::FindClassDefaultObject(L"KismetSystemLibrary");
    ParamFrame f(ksl ? R::FindDispatchFunctionCached(R::ClassOf(ksl), L"SetVectorPropertyByName") : nullptr);
    const R::FName name = fname_utils::StringToFName(propertyName);
    return f.valid() && f.Set<void*>(L"Object", object) && f.SetRaw(L"PropertyName", &name, sizeof(name)) &&
           f.Set<FVector>(L"Value", value) && Call(ksl, f);
}

}  // namespace ue_wrap::component_template
