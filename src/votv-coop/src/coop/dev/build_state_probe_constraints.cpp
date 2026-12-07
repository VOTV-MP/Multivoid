// coop/dev/build_state_probe_constraints.cpp -- the building-state probe's constraint census: every live
// PhysicsConstraintComponent (the class and every subclass), counted by owner class, with what each nail's constraint holds.
// Measures and judges nothing. See coop/dev/build_state_probe.h.

#include "build_state_probe_detail.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

namespace coop::dev::build_state_probe::detail {
namespace {

namespace OI = ue_wrap::object_index;
namespace R  = ue_wrap::reflection;

constexpr size_t kTopOwners = 10;

struct Walk {
    void*    base = nullptr;
    void*    nailBase = nullptr;
    uint32_t total = 0;
    uint32_t templates = 0;   // a Default__ object of a constraint class: not a live component
    uint32_t unreadable = 0;  // a slot that is dying or still loading: not read
    std::vector<std::pair<void*, uint32_t>> owners;   // owner class -> its count
    std::vector<void*> nailOwned;                     // the components a nail_C owns
    std::vector<void*> classes;
};

void OnClass(void* ctx, void* cls, void*) {
    auto& w = *static_cast<Walk*>(ctx);
    if (w.base && R::IsDescendantOfAny(cls, &w.base, 1)) w.classes.push_back(cls);
}

void OnInstance(void* ctx, void* obj, int32_t index) {
    auto& w = *static_cast<Walk*>(ctx);
    if (R::SlotFlags(index) & (R::slot_flags::Dying | R::slot_flags::NotYetReadable)) {
        ++w.unreadable;
        return;
    }
    if (R::NameStartsWith(R::NameOf(obj), L"Default__")) {
        ++w.templates;
        return;
    }
    ++w.total;
    void* owner = R::OuterOf(obj);
    void* ownerCls = owner && R::IsLive(owner) ? R::ClassOf(owner) : nullptr;
    auto it = std::find_if(w.owners.begin(), w.owners.end(), [&](const auto& o) { return o.first == ownerCls; });
    if (it == w.owners.end()) w.owners.emplace_back(ownerCls, 1u);
    else ++it->second;
    if (ownerCls && w.nailBase && R::IsDescendantOfAny(ownerCls, &w.nailBase, 1)) w.nailOwned.push_back(obj);
}

// "<class>/<label>@(x,y,z)" of an actor the probe can say.
std::string ActorDesc(void* actor) {
    if (!actor) return "null";
    return ClassOrNull(actor) + "/" + LabelOf(actor) + "@" + Loc(actor);
}

// A reflected object field of `c` by name: the actor it holds, or why it reads nothing.
std::string ActorField(void* c, const wchar_t* name) {
    const int32_t off = R::FindPropertyOffset(R::ClassOf(c), name);
    if (off < 0) return "unreflected";
    void* p = nullptr;
    std::memcpy(&p, static_cast<const uint8_t*>(c) + off, sizeof(p));
    return p && R::IsLive(p) ? ActorDesc(p) : "null";
}

// A reflected TWeakObjectPtr field of `c` by name (an index and a serial): the component it names, with its owner.
std::string ComponentField(void* c, const wchar_t* name) {
    const int32_t off = R::FindPropertyOffset(R::ClassOf(c), name);
    if (off < 0) return "unreflected";
    struct { int32_t idx; int32_t serial; } weak{};
    std::memcpy(&weak, static_cast<const uint8_t*>(c) + off, sizeof(weak));
    void* comp = weak.idx >= 0 ? R::ResolveWeakObject(weak.idx, weak.serial) : nullptr;
    if (!comp) return "null";
    return ClassOrNull(comp) + " of " + ActorDesc(R::OuterOf(comp));
}

int BrokenOf(void* c) {
    void* fn = FnOf(c, L"IsBroken");
    if (!fn) return -1;
    ue_wrap::ParamFrame f(fn);
    if (!f.valid() || !ue_wrap::Call(c, f)) return -1;
    return f.Get<bool>(L"ReturnValue") ? 1 : 0;
}

}  // namespace

void SayConstraintCensus(const char* when) {
    void* base = OI::ClassByName(L"PhysicsConstraintComponent");
    if (!base) {
        Unmeasured("m13", "the PhysicsConstraintComponent class is not loaded (%s)", when);
        return;
    }
    Walk w;
    w.base = base;
    w.nailBase = OI::ClassByName(L"nail_C");
    const auto t0 = std::chrono::steady_clock::now();
    OI::ForEachClass(&OnClass, &w);
    for (void* cls : w.classes) OI::ForEachInstance(cls, &OnInstance, &w);
    const long long us = std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - t0).count();

    std::sort(w.owners.begin(), w.owners.end(), [](const auto& a, const auto& b) { return a.second > b.second; });
    std::string top;
    uint32_t rest = 0;
    for (size_t i = 0; i < w.owners.size(); ++i) {
        if (i >= kTopOwners) {
            rest += w.owners[i].second;
            continue;
        }
        const std::string name = w.owners[i].first ? Narrow(R::ClassNameOf(w.owners[i].first)) : std::string("no owner");
        top += (i ? ", " : "") + name + "=" + std::to_string(w.owners[i].second);
    }
    Event("census m13 %s: %u live constraint component(s) in %zu class(es), %u of them a nail_C's; walk %lld us; "
          "%u class default object(s) and %u dying or loading slot(s) not counted; owners (top %zu, %u more in %zu other "
          "class(es)): %s",
          when, w.total, w.classes.size(), static_cast<unsigned>(w.nailOwned.size()), us, w.templates, w.unreadable,
          kTopOwners, rest, w.owners.size() > kTopOwners ? w.owners.size() - kTopOwners : size_t{0}, top.c_str());

    for (void* c : w.nailOwned) {
        void* nail = R::OuterOf(c);
        Event("census m13 %s: nail constraint %s of nail %s: %s | IsBroken=%d", when, ClassOrNull(c).c_str(),
              ActorDesc(nail).c_str(), NailState(nail).c_str(), BrokenOf(c));
        Event("census m13 %s: nail constraint of %s holds OverrideComponent1=%s OverrideComponent2=%s ConstraintActor1=%s "
              "ConstraintActor2=%s",
              when, LabelOf(nail).c_str(), ComponentField(c, L"OverrideComponent1").c_str(),
              ComponentField(c, L"OverrideComponent2").c_str(), ActorField(c, L"ConstraintActor1").c_str(),
              ActorField(c, L"ConstraintActor2").c_str());
    }
}

}  // namespace coop::dev::build_state_probe::detail
