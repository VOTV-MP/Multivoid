// ue_wrap/world/halloween.cpp -- see ue_wrap/world/halloween.h.

#include "ue_wrap/world/halloween.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/component_calls.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/world/world_singleton.h"

#include <cstring>

namespace ue_wrap::halloween {
namespace {

namespace R = reflection;

// The address of the master's `pumpkins`, or null.
int32_t* Pumpkins(void* master) {
    static R::InstanceOffset sPumpkins{L"pumpkins"};
    if (!master || !R::IsLive(master)) return nullptr;
    const int32_t off = sPumpkins.Of(master);
    return off >= 0 ? reinterpret_cast<int32_t*>(static_cast<uint8_t*>(master) + off) : nullptr;
}

}  // namespace

void* Master() {
    static R::InstanceOffset sMaster{L"halloweenMaster"};
    void* const gamemode = world_singleton::Gamemode();
    const int32_t off = gamemode ? sMaster.Of(gamemode) : -1;
    if (off < 0) return nullptr;
    void* master = nullptr;
    std::memcpy(&master, static_cast<const uint8_t*>(gamemode) + off, sizeof(master));
    return master && R::IsLive(master) ? master : nullptr;
}

bool ReadCount(void* master, int32_t& out) {
    const int32_t* const at = Pumpkins(master);
    if (!at) return false;
    out = *at;
    return true;
}

bool WriteCount(void* master, int32_t count) {
    int32_t* const at = Pumpkins(master);
    if (!at) return false;
    *at = count;
    return true;
}

bool AddPumpkin(void* master) { return component_calls::CallParamlessNamed(master, L"addPumpkin"); }

bool Check(void* master) {
    if (!master || !R::IsLive(master)) return false;
    ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(master), L"check"));  // its one param is the answer
    return f.valid() && Call(master, f);
}

}  // namespace ue_wrap::halloween
