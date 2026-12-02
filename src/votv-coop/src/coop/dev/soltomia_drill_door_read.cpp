// coop/dev/soltomia_drill_door_read.cpp -- see coop/dev/soltomia_drill_door_read.h.

#include "coop/dev/soltomia_drill_door_read.h"

#include "ue_wrap/core/reflection.h"
#include "ue_wrap/devices/door.h"
#include "ue_wrap/devices/passwordlock.h"

#include <cstdint>
#include <cstdio>
#include <cstring>

namespace coop::dev::soltomia_drill::door_read {

namespace R  = ue_wrap::reflection;
namespace PL = ue_wrap::passwordlock;

std::string DoorLine(void* door) {
    char swing[200];
    ue_wrap::door::DescribeSwing(door, swing, sizeof(swing));
    bool active = false;
    const int act = ue_wrap::door::TryReadActive(door, active) ? (active ? 1 : 0) : -1;
    bool superClosed = false;
    const int sup = ue_wrap::door::TryReadSuperClosed(door, superClosed) ? (superClosed ? 1 : 0) : -1;
    char buf[520];
    std::snprintf(buf, sizeof(buf), "door=%ls key=%ls %s active=%d superClosed=%d", R::ToString(R::NameOf(door)).c_str(),
                  ue_wrap::door::GetKeyString(door).c_str(), swing, act, sup);
    return buf;
}

std::string KeypadLine(void* lock) {
    PL::State st;
    if (!PL::ReadState(lock, st)) return "keypad unread";
    void* const gated = PL::GatedDoor(lock);
    char buf[520];
    std::snprintf(buf, sizeof(buf), "keypad=%ls key=%ls active=%d buf='%ls' reset=%d entering=%d password='%ls' (%zu digit(s)) gates=%ls",
                  R::ToString(R::NameOf(lock)).c_str(), PL::GetKeyString(lock).c_str(), st.active ? 1 : 0, st.buffer.c_str(),
                  st.isReset ? 1 : 0, PL::IsEntering(lock) ? 1 : 0, st.password.c_str(), st.password.size(),
                  gated ? R::ToString(R::NameOf(gated)).c_str() : L"none");
    return buf;
}

bool ReadDoor(void* door, bool& opened, bool& moving) {
    return ue_wrap::door::TryReadOpen(door, opened) && ue_wrap::door::TryReadMoving(door, moving);
}

// The `passlocks` is a TArray of passwordLock_C pointers: the element pointer, the count, the capacity.
void* FirstPasslock(void* door) {
    const int32_t off = door ? R::FindPropertyOffset(R::ClassOf(door), L"passlocks") : -1;
    if (off < 0) return nullptr;
    const uint8_t* const base = static_cast<const uint8_t*>(door) + off;
    void* const* data = nullptr;
    int32_t num = 0, max = 0;
    std::memcpy(&data, base, sizeof(data));
    std::memcpy(&num, base + sizeof(void*), sizeof(num));
    std::memcpy(&max, base + sizeof(void*) + 4, sizeof(max));
    if (num < 0 || num > max || (num > 0 && !data)) return nullptr;
    for (int32_t i = 0; i < num; ++i)
        if (data[i] && R::IsLive(data[i]) && PL::IsPasswordLock(data[i])) return data[i];
    return nullptr;
}

}  // namespace coop::dev::soltomia_drill::door_read
