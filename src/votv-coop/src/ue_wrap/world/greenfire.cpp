// ue_wrap/world/greenfire.cpp -- see ue_wrap/world/greenfire.h.

#include "ue_wrap/world/greenfire.h"

#include "ue_wrap/core/component_calls.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/engine/engine.h"

#include <cstring>

namespace ue_wrap::greenfire {
namespace {

namespace R = ue_wrap::reflection;

R::InstanceOffset g_touches(L"exts");
R::InstanceOffset g_flame(L"ParticleSystem");
R::InstanceOffset g_spawner(L"spawner");

}  // namespace

bool IsClass(void* cls) { return cls && R::NameEquals(R::NameOf(cls), kClass); }

bool ReadTouches(void* fire, int32_t& out) {
    const int32_t off = fire ? g_touches.Of(fire) : -1;
    if (off < 0) return false;
    std::memcpy(&out, static_cast<const uint8_t*>(fire) + off, sizeof(out));
    return true;
}

bool WriteTouches(void* fire, int32_t left) {
    const int32_t off = fire ? g_touches.Of(fire) : -1;
    if (off < 0) return false;
    std::memcpy(static_cast<uint8_t*>(fire) + off, &left, sizeof(left));
    return true;
}

bool Touch(void* fire) { return fire && ue_wrap::component_calls::CallParamlessNamed(fire, L"extinguishFire"); }

bool SetSpawner(void* fire, void* spawner) {
    const int32_t off = fire ? g_spawner.Of(fire) : -1;
    if (off < 0) return false;
    std::memcpy(static_cast<uint8_t*>(fire) + off, &spawner, sizeof(spawner));
    return true;
}

void Douse(void* fire) {
    const int32_t off = fire ? g_flame.Of(fire) : -1;
    if (off < 0) return;
    void* flame = nullptr;
    std::memcpy(&flame, static_cast<const uint8_t*>(fire) + off, sizeof(flame));
    if (flame) ue_wrap::component_calls::SetActive(flame, /*value=*/false, /*reset=*/false);
    ue_wrap::engine::SetActorEnableCollision(fire, false);
}

}  // namespace ue_wrap::greenfire
