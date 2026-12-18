// ue_wrap/desk/phys_mods.cpp -- see ue_wrap/desk/phys_mods.h.

#include "ue_wrap/desk/phys_mods.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/class_ready.h"
#include "ue_wrap/desk/console_desk.h"
#include "ue_wrap/desk/desk_press.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"

#include <cstring>

namespace ue_wrap::phys_mods {
namespace {

namespace R = ue_wrap::reflection;

// class-level (class_ready sets each when its class loads, and again when it loads again): analogDScreenTest_C is a
// hard import of mainGamemode_C, and lib_C and prop_physModule_C are the desk's own imports
void*   g_deskCls = nullptr;
int32_t g_offPhysMods = -1;      // TArray<byte>, resolved live by property name
void*   g_updPhysModsFn = nullptr;
void*   g_moduleBaseCls = nullptr;  // Aprop_physModule_C
void*   g_libCdo = nullptr;         // lib_C CDO (physModToActor is a static-lib call)
void*   g_physModToActorFn = nullptr;
bool    g_resolved = false;

// byte -> class probe cache (built lazily per byte; enum range is small).
// index = byte value; kProbeMax bounds the probe domain.
constexpr int kProbeMax = 64;
void* g_classForByte[kProbeMax] = {};
bool  g_probed[kProbeMax] = {};
bool  g_allowed[kProbeMax] = {};        // the desk's isModuleAllowed, per byte
bool  g_allowedAsked[kProbeMax] = {};

R::InstanceOffset g_slotsOff{L"physModSlots"};  // TArray<UPrimitiveComponent*>

// UE TArray layout: data ptr @0, Num @8, Max @12.
uint8_t* ArrayData(void* desk, int32_t& num) {
    auto* base = reinterpret_cast<uint8_t*>(desk) + g_offPhysMods;
    num = *reinterpret_cast<int32_t*>(base + 8);
    return *reinterpret_cast<uint8_t**>(base);
}

// Says the lane resolved, once for each listing that completes it: the last of the three classes to arrive.
void Conclude() {
    if (g_resolved) return;
    if (g_offPhysMods < 0 || !g_updPhysModsFn || !g_moduleBaseCls || !g_libCdo || !g_physModToActorFn) return;
    g_resolved = true;
    UE_LOGI("phys_mods: resolved (physMods@0x%X + updPhysMods + prop_physModule_C + "
            "lib.physModToActor)", g_offPhysMods);
}

// Each class's own callback (class_ready): called when it is loaded, and again each time it loads again.
void OnDeskLoaded(void*, void* deskCls) {
    g_resolved = false;
    g_deskCls = deskCls;
    g_offPhysMods = R::FindPropertyOffset(g_deskCls, L"physMods");
    g_updPhysModsFn = R::FindFunction(g_deskCls, L"updPhysMods");
    if (g_offPhysMods < 0 || !g_updPhysModsFn)
        UE_LOGW("phys_mods: the desk's members missing (off=%d upd=%d) -- the lane stays off", g_offPhysMods >= 0 ? 1 : 0,
                g_updPhysModsFn ? 1 : 0);
    Conclude();
}

void OnModuleLoaded(void*, void* moduleCls) {
    g_resolved = false;
    g_moduleBaseCls = moduleCls;
    Conclude();
}

// lib_C's default object is made with the class, so it is read here; physModToActor is a static call on it.
void OnLibLoaded(void*, void* libCls) {
    g_resolved = false;
    g_libCdo = R::FindClassDefaultObject(L"lib_C");
    g_physModToActorFn = R::FindFunction(libCls, L"physModToActor");
    if (!g_libCdo || !g_physModToActorFn)
        UE_LOGW("phys_mods: lib_C incomplete (cdo=%d fn=%d) -- the lane stays off", g_libCdo ? 1 : 0,
                g_physModToActorFn ? 1 : 0);
    Conclude();
}

}  // namespace

bool EnsureResolved() {
    if (g_resolved) return true;
    static bool s_asked = false;
    if (!s_asked) {
        ue_wrap::console_desk::EnsureResolved();   // the desk instance rides console_desk, which asks for its own class
        s_asked = class_ready::WhenLoaded(L"analogDScreenTest_C", &OnDeskLoaded, nullptr) &&
                  class_ready::WhenLoaded(L"prop_physModule_C", &OnModuleLoaded, nullptr) &&
                  class_ready::WhenLoaded(L"lib_C", &OnLibLoaded, nullptr);
    }
    return g_resolved;
}

bool ReadArray(uint8_t out[kSlots]) {
    void* d = ue_wrap::console_desk::Instance();
    if (!d || !g_resolved) return false;
    int32_t num = 0;
    uint8_t* data = ArrayData(d, num);
    if (!data || num < 0) return false;
    std::memset(out, 0, kSlots);
    const int n = num < kSlots ? num : kSlots;
    std::memcpy(out, data, static_cast<size_t>(n));
    return true;
}

bool WriteArray(const uint8_t in[kSlots]) {
    void* d = ue_wrap::console_desk::Instance();
    if (!d || !g_resolved) return false;
    int32_t num = 0;
    uint8_t* data = ArrayData(d, num);
    if (!data || num < kSlots) {
        // The CDO array is fixed-12; a smaller live Num means the desk isn't
        // the shape we measured -- refuse rather than realloc engine memory.
        UE_LOGW("phys_mods: WriteArray refused (Num=%d < %d)", num, kSlots);
        return false;
    }
    std::memcpy(data, in, kSlots);
    return true;
}

bool CallUpdPhysMods() {
    void* d = ue_wrap::console_desk::Instance();
    if (!d || !g_updPhysModsFn) return false;
    ue_wrap::ParamFrame f(g_updPhysModsFn);
    return f.valid() && ue_wrap::Call(d, f);
}

bool IsModuleClass(void* cls) {
    if (!cls || !g_moduleBaseCls) return false;
    if (cls == g_moduleBaseCls) return true;
    void* base[1] = { g_moduleBaseCls };
    return R::IsDescendantOfAny(cls, base, 1);
}

void* SlotComponent(void* desk, int slot) {
    const int32_t off = desk ? g_slotsOff.Of(desk) : -1;
    if (off < 0) return nullptr;
    const uint8_t* base = reinterpret_cast<const uint8_t*>(desk) + off;
    void* const* data = *reinterpret_cast<void* const* const*>(base);
    const int32_t num = *reinterpret_cast<const int32_t*>(base + 8);
    return (data && slot >= 0 && slot < num) ? data[slot] : nullptr;
}

bool CallPlugInModule(void* desk, void* module, int slot, void* player) {
    void* fn = desk ? R::FindDispatchFunctionCached(R::ClassOf(desk), L"plugInModule") : nullptr;
    void* comp = SlotComponent(desk, slot);
    if (!fn || !comp || !module) return false;
    ue_wrap::ParamFrame f(fn);
    return f.valid() && f.Set<void*>(L"holdActor", module) && f.Set<void*>(L"slot", comp) &&
           f.Set<void*>(L"player", player) && ue_wrap::Call(desk, f);
}

bool CallPressSlot(void* desk, void* player, int slot) {
    void* comp = SlotComponent(desk, slot);
    if (!comp) {
        UE_LOGW("phys_mods: press on slot %d not made: the slot's component does not read", slot);
        return false;
    }
    return ue_wrap::desk_press::Press(desk, player, comp);
}

void* ClassForByte(uint8_t byte) {
    if (!g_resolved || byte >= kProbeMax) return nullptr;
    if (g_probed[byte]) return g_classForByte[byte];
    ue_wrap::ParamFrame f(g_physModToActorFn);
    if (!f.valid()) return nullptr;  // transient -- do NOT negative-cache
    f.Set<uint8_t>(L"physmod", byte);
    // The returned class is taken as loaded, since the game's own function names it; the item-spawn drill's last leg
    // lists it per byte. A null answer is cached as unmapped, and the refunds that spawn this class (physmods, the
    // ATV fit) would lose the module.
    // __WorldContext: the lib CDO itself suffices for a pure class-map call
    // (the function only reads a static mapping -- bytecode-verified no world use
    // beyond the K2 boilerplate; passing the CDO matches the votv_lib pattern).
    f.Set<void*>(L"__WorldContext", g_libCdo);
    if (!ue_wrap::Call(g_libCdo, f)) return nullptr;  // transient call failure -- retry next event
    void* cls = f.Get<void*>(L"Actor");
    g_probed[byte] = true;  // latch only on a SUCCESSFUL call (a null result = a
    g_classForByte[byte] = cls;  // legit unmapped byte, cached as a negative)
    return cls;
}

bool IsModuleAllowed(uint8_t byte) {
    if (!g_resolved || byte == 0 || byte >= kProbeMax) return false;
    if (g_allowedAsked[byte]) return g_allowed[byte];
    void* desk = ue_wrap::console_desk::Instance();
    void* fn = desk ? R::FindDispatchFunctionCached(R::ClassOf(desk), L"isModuleAllowed") : nullptr;
    if (!fn) return false;
    ue_wrap::ParamFrame f(fn);
    if (!f.valid() || !f.Set<uint8_t>(L"ItemToFind", byte) || !ue_wrap::Call(desk, f)) return false;  // asked again
    g_allowed[byte] = f.Get<bool>(L"allowed");
    g_allowedAsked[byte] = true;  // a pure function of the byte: the answer holds
    return g_allowed[byte];
}

uint8_t ByteForClass(void* cls) {
    if (!cls) return 0;
    for (int b = 1; b < kProbeMax; ++b) {
        if (ClassForByte(static_cast<uint8_t>(b)) == cls) return static_cast<uint8_t>(b);
    }
    return 0;
}

void ResetCache() {
    // Class-level resolves persist; nothing instance-cached here (the desk
    // instance rides console_desk's own cache).
}

}  // namespace ue_wrap::phys_mods
