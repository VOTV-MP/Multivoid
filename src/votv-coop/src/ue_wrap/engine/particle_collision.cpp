// ue_wrap/engine/particle_collision.cpp -- see ue_wrap/engine/particle_collision.h.

#include "ue_wrap/engine/particle_collision.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/safe_read.h"

#include <windows.h>

#include <cstdint>
#include <cstring>

namespace ue_wrap::particle_collision {
namespace {

namespace R = reflection;

constexpr int kSlots = 160;  // more than a particle module's table holds; the place stands at 106 in 4.27.2

constexpr uint8_t kSayYes[] = {0xB0, 0x01, 0xC3};        // mov al, 1; ret
constexpr uint8_t kSayNo[] = {0x32, 0xC0, 0xC3};         // xor al, al; ret
constexpr uint8_t kReadByte[] = {0x0F, 0xB6, 0x81};      // movzx eax, byte [rcx + disp32]
constexpr uint8_t kNotIt[] = {0xF6, 0xD0, 0x24, 0x01, 0xC3};  // not al; and al, 1; ret

void** TableOf(const wchar_t* className) {
    void* const cdo = R::FindClassDefaultObject(className);
    void** table = nullptr;
    return cdo && SafeReadBytes(cdo, &table, sizeof(table)) ? table : nullptr;
}

// The function in `slot` of `table` and its first bytes.
template <size_t N>
bool Code(void** table, int slot, void*& fn, uint8_t (&out)[N]) {
    return SafeReadBytes(table + slot, &fn, sizeof(fn)) && fn && SafeReadBytes(fn, out, N);
}

// The collision module's own answer: the bApplyPhysics bit, turned over.
bool ReadsApplyPhysics(const uint8_t (&code)[12], int32_t offset) {
    int32_t disp = 0;
    std::memcpy(&disp, code + sizeof(kReadByte), sizeof(disp));
    return std::memcmp(code, kReadByte, sizeof(kReadByte)) == 0 && disp == offset &&
           std::memcmp(code + sizeof(kReadByte) + sizeof(disp), kNotIt, sizeof(kNotIt)) == 0;
}

}  // namespace

bool KeepOnGameThread() {
    void** const base = TableOf(L"ParticleModule");
    void** const parameter = TableOf(L"ParticleModuleParameterBase");
    void** const collision = TableOf(L"ParticleModuleCollision");
    int32_t offset = -1;
    uint8_t mask = 0;
    void* const cls = R::FindClass(L"ParticleModuleCollision");
    const bool known = base && parameter && collision && cls && R::FindBoolProperty(cls, L"bApplyPhysics", offset, mask) && mask == 1;
    int place = -1, places = 0;
    void* sayNo = nullptr;
    for (int i = 0; known && i < kSlots; ++i) {
        void *yes = nullptr, *no = nullptr, *own = nullptr;
        uint8_t yesCode[3], noCode[3], ownCode[12];
        if (!Code(base, i, yes, yesCode) || !Code(parameter, i, no, noCode) || !Code(collision, i, own, ownCode)) break;
        if (std::memcmp(yesCode, kSayYes, sizeof(kSayYes)) != 0 || std::memcmp(noCode, kSayNo, sizeof(kSayNo)) != 0 ||
            !ReadsApplyPhysics(ownCode, offset))
            continue;
        place = i;
        sayNo = no;
        ++places;
    }
    if (places != 1) {
        UE_LOGE("particle_collision: the collision module's answer was found %d time(s) (classes and bApplyPhysics known: %d) -- "
                "a colliding particle stopped inside the physics step can still hang the game", places, known ? 1 : 0);
        return false;
    }
    DWORD old = 0;
    if (!::VirtualProtect(collision + place, sizeof(void*), PAGE_READWRITE, &old)) {
        UE_LOGE("particle_collision: the collision module's table could not be written (error %lu) -- a colliding particle "
                "stopped inside the physics step can still hang the game", ::GetLastError());
        return false;
    }
    ::InterlockedExchangePointer(collision + place, sayNo);
    DWORD ignored = 0;
    ::VirtualProtect(collision + place, sizeof(void*), old, &ignored);
    UE_LOGI("particle_collision: the particles that collide are computed on the game thread (table place %d)", place);
    return true;
}

}  // namespace ue_wrap::particle_collision
