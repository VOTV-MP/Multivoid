// ue_wrap/world/halloween.cpp -- see ue_wrap/world/halloween.h.

#include "ue_wrap/world/halloween.h"

#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/world/world_singleton.h"

#include <cstdint>
#include <cstring>

namespace ue_wrap::halloween {
namespace {

namespace R = ue_wrap::reflection;

constexpr const wchar_t* kPumpkinClass = L"halloweenPumpkin_C";
R::InstanceOffset g_master{L"halloweenMaster"};
R::InstanceOffset g_count{L"pumpkins"};

}  // namespace

std::vector<void*> Pumpkins() {
    std::vector<void*> out;
    object_index::DrainAll();
    if (void* const cls = object_index::ClassByName(kPumpkinClass))
        object_index::ForEachInstanceOfKind(
            cls, [](void* ctx, void* o, int32_t) { static_cast<std::vector<void*>*>(ctx)->push_back(o); }, &out);
    std::erase_if(out, [](void* o) { return !o || !R::IsLive(o) || R::NameStartsWith(R::NameOf(o), L"Default__"); });
    return out;
}

bool IsPumpkin(void* actor) {
    void* cls = actor ? object_index::ClassByName(kPumpkinClass) : nullptr;
    return cls && R::IsDescendantOfAny(R::ClassOf(actor), &cls, 1);
}

void* Master() {
    void* const gm = world_singleton::Gamemode();
    const int32_t off = gm ? g_master.Of(gm) : -1;
    void* master = nullptr;
    if (off >= 0) std::memcpy(&master, static_cast<const uint8_t*>(gm) + off, sizeof(master));
    return master && R::IsLive(master) ? master : nullptr;
}

int Count(void* master) {
    const int32_t off = master ? g_count.Of(master) : -1;
    int32_t n = -1;
    if (off >= 0) std::memcpy(&n, static_cast<const uint8_t*>(master) + off, sizeof(n));
    return n;
}

bool WriteCount(void* master, int count) {
    const int32_t off = master ? g_count.Of(master) : -1;
    const int32_t n = count;
    if (off >= 0) std::memcpy(static_cast<uint8_t*>(master) + off, &n, sizeof(n));
    return off >= 0;
}

}  // namespace ue_wrap::halloween
