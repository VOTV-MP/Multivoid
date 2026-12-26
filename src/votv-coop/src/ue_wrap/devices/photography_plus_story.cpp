// ue_wrap/devices/photography_plus_story.cpp -- see ue_wrap/devices/photography_plus_story.h.

#include "ue_wrap/devices/photography_plus_story.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/devices/photography_plus.h"
#include "ue_wrap/engine/engine_component.h"

#include <cfloat>
#include <cstring>

namespace ue_wrap::photography_plus {
namespace {

namespace R = ue_wrap::reflection;

R::InstanceOffset g_kind{L"dailyTaskObjectType"};
R::InstanceOffset g_maxDistance{L"taskMaxDistance"};
R::InstanceOffset g_minDistance{L"taskMinDistance"};
R::InstanceOffset g_minAccuracy{L"taskMinAccuracy"};
R::InstanceOffset g_object{L"objectPosition"};
R::InstanceOffset g_aim{L"objectAimTarget"};
R::InstanceOffset g_corner1{L"landscapeCorner1"};
R::InstanceOffset g_corner2{L"landscapeCorner2"};
R::InstanceOffset g_land{L"landscapePosition"};
R::InstanceOffset g_landAim{L"landscapeTarget"};
R::InstanceOffset g_component{L"componentToPhotograph"};
R::InstanceOffset g_axis{L"axis_motor"};

constexpr const wchar_t* kSwitches[] = {L"storyEventsAvailable", L"finalKEventEmailActivated", L"finalKEventEmailEnd",
                                        L"consequencesActive"};
struct Bit {
    int32_t off = -1;
    uint8_t mask = 0;
};
Bit   g_bits[sizeof(kSwitches) / sizeof(kSwitches[0])];
void* g_bitsOf = nullptr;

// One copy of a field, out of the actor or into it.
struct Copy {
    uint8_t* mod;
    bool     write;
    bool     ok = true;
    void Do(R::InstanceOffset& at, void* p, size_t n) {
        const int32_t off = at.Of(mod);
        if (off < 0) {
            ok = false;
            return;
        }
        if (write) std::memcpy(mod + off, p, n);
        else std::memcpy(p, mod + off, n);
    }
};

bool Fields(void* mod, TaskView& v, bool write) {
    Copy c{static_cast<uint8_t*>(mod), write};
    c.Do(g_kind, &v.kind, sizeof(v.kind));
    c.Do(g_maxDistance, &v.maxDistance, sizeof(float));
    c.Do(g_minDistance, &v.minDistance, sizeof(float));
    c.Do(g_minAccuracy, &v.minAccuracy, sizeof(float));
    c.Do(g_object, v.object, sizeof(v.object));
    c.Do(g_aim, v.aim, sizeof(v.aim));
    c.Do(g_corner1, v.corner1, sizeof(v.corner1));
    c.Do(g_corner2, v.corner2, sizeof(v.corner2));
    c.Do(g_land, v.land, sizeof(v.land));
    c.Do(g_landAim, v.landAim, sizeof(v.landAim));
    return c.ok;
}

void* ComponentAt(void* obj, R::InstanceOffset& at) {
    const int32_t off = at.Of(obj);
    void* c = nullptr;
    if (off >= 0) std::memcpy(&c, static_cast<uint8_t*>(obj) + off, sizeof(c));
    return c && R::IsLive(c) ? c : nullptr;
}

void* NearestHub(const float* at) {
    void* const cls = object_index::ClassByName(L"windturbine_C");
    struct Ask {
        const float* at;
        void*        best = nullptr;
        float        d = FLT_MAX;
    } ask{at};
    if (cls)
        object_index::ForEachInstance(
            cls,
            [](void* ctx, void* obj, int32_t) {
                Ask& a = *static_cast<Ask*>(ctx);
                void* const hub = R::IsLive(obj) ? ComponentAt(obj, g_axis) : nullptr;
                FVector p{};
                if (!hub || !engine::TryGetComponentLocation(hub, p)) return;
                const float x = p.X - a.at[0], y = p.Y - a.at[1], z = p.Z - a.at[2], d = x * x + y * y + z * z;
                if (d >= a.d) return;
                a.d = d;
                a.best = hub;
            },
            &ask);
    return ask.best;
}

}  // namespace

bool ReadTaskView(TaskView& out) {
    void* const mod = Present() ? Actor() : nullptr;
    if (!mod || !Fields(mod, out, false)) return false;
    FVector p{};
    void* const hub = out.kind == 1 ? ComponentAt(mod, g_component) : nullptr;
    out.turbine = hub && engine::TryGetComponentLocation(hub, p);
    if (out.turbine) {
        out.axis[0] = p.X;
        out.axis[1] = p.Y;
        out.axis[2] = p.Z;
    }
    return true;
}

bool WriteTaskView(const TaskView& v) {
    void* const mod = Present() ? Actor() : nullptr;
    TaskView t = v;
    if (!mod || !Fields(mod, t, true)) return false;
    const int32_t off = v.turbine ? g_component.Of(mod) : -1;
    void* const hub = off >= 0 ? NearestHub(v.axis) : nullptr;
    if (hub) std::memcpy(static_cast<uint8_t*>(mod) + off, &hub, sizeof(hub));
    return true;
}

int LowerStorySwitches() {
    void* const mod = Present() ? Actor() : nullptr;
    if (!mod) return 0;
    void* const cls = R::ClassOf(mod);
    if (cls != g_bitsOf) {
        g_bitsOf = cls;
        for (size_t i = 0; i < sizeof(kSwitches) / sizeof(kSwitches[0]); ++i)
            if (!R::FindBoolProperty(cls, kSwitches[i], g_bits[i].off, g_bits[i].mask)) g_bits[i] = Bit{};
    }
    int stood = 0;
    for (const Bit& b : g_bits) {
        if (b.off < 0) continue;
        uint8_t& at = static_cast<uint8_t*>(mod)[b.off];
        if (!(at & b.mask)) continue;
        at = static_cast<uint8_t>(at & ~b.mask);
        ++stood;
    }
    return stood;
}

bool RunStep(void* obj, const wchar_t* fn) {
    void* const f = obj && R::IsLive(obj) ? R::FindFunction(R::ClassOf(obj), fn) : nullptr;
    ParamFrame frame(f);
    return f && frame.valid() && Call(obj, frame);
}

}  // namespace ue_wrap::photography_plus
