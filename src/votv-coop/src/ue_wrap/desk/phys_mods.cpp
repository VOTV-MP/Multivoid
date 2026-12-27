// ue_wrap/desk/phys_mods.cpp -- see ue_wrap/desk/phys_mods.h.

#include "ue_wrap/desk/phys_mods.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/class_ready.h"
#include "ue_wrap/desk/console_desk.h"
#include "ue_wrap/desk/desk_press.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"  // GetComponentLocation
#include "ue_wrap/engine/hit_result.h"

#include <cstring>

namespace ue_wrap::phys_mods {
namespace {

namespace R = ue_wrap::reflection;

// class-level (class_ready sets each when its group is ready, and drops each when a class is unlisted): analogDScreenTest_C is a
// hard import of mainGamemode_C, and lib_C and prop_physModule_C are the desk's own imports
int32_t g_offPhysMods = -1;      // TArray<byte>, resolved live by property name
void*   g_updPhysModsFn = nullptr;
void*   g_moduleBaseCls = nullptr;  // Aprop_physModule_C
void*   g_libCls = nullptr;         // lib_C
void*   g_libCdo = nullptr;         // lib_C CDO (physModToActor is a static-lib call), read by the first ClassForByte that needs it
void*   g_physModToActorFn = nullptr;

// byte -> class probe cache (built lazily per byte; enum range is small).
// index = byte value; kProbeMax bounds the probe domain.
constexpr int kProbeMax = 64;
void* g_classForByte[kProbeMax] = {};
bool  g_probed[kProbeMax] = {};
bool  g_allowed[2][kProbeMax] = {};        // the desk's isModuleAllowed and the radar's allowedModules, per byte
bool  g_allowedAsked[2][kProbeMax] = {};

R::InstanceOffset g_slotsOff{L"physModSlots"};  // the desk's TArray<UPrimitiveComponent*>
R::InstanceOffset g_radarOff{L"radar"};           // the desk's radar panel
R::InstanceOffset g_radarModsOff{L"upgrades"};    // the radar's TArray<enum_physicalModules>
R::InstanceOffset g_radarSlotsOff{L"moduleMeshes"};
bool g_radarSaid = false;                         // a radar that cannot take its modules is said once per listing

// UE TArray layout: data ptr @0, Num @8, Max @12.
uint8_t* ArrayData(void* desk, int32_t& num) {
    auto* base = reinterpret_cast<uint8_t*>(desk) + g_offPhysMods;
    num = *reinterpret_cast<int32_t*>(base + 8);
    return *reinterpret_cast<uint8_t**>(base);
}

// The radar panel's module bytes, or null when it has no place for all four.
uint8_t* RadarData(void* desk) {
    void* const radar = PanelOf(desk, kDeskSlots);
    const int32_t off = radar ? g_radarModsOff.Of(radar) : -1;
    if (off < 0) return nullptr;
    auto* base = reinterpret_cast<uint8_t*>(radar) + off;
    return *reinterpret_cast<int32_t*>(base + 8) >= kRadarSlots ? *reinterpret_cast<uint8_t**>(base) : nullptr;
}

class_ready::Group* g_group = nullptr;

// The desk, the module base and lib_C are loaded, and again each time any is listed anew (class_ready). lib_C's default
// object (physModToActor is a static call on it) is not read here, since its birth may not have drained: ClassForByte takes
// it from the index on first use. Refused with the missing part named: the lane stays off for this listing.
bool OnReady(void*, void* const* classes) {
    void* const deskCls = classes[0];
    void* const libCls = classes[2];
    g_moduleBaseCls = classes[1];
    g_libCls = libCls;
    g_offPhysMods = R::FindPropertyOffset(deskCls, L"physMods");
    g_updPhysModsFn = R::FindFunction(deskCls, L"updPhysMods");
    g_physModToActorFn = R::FindFunction(libCls, L"physModToActor");
    if (g_offPhysMods < 0 || !g_updPhysModsFn || !g_physModToActorFn) {
        UE_LOGW("phys_mods: incomplete (off=%d upd=%d fn=%d) -- the lane stays off for this listing",
                g_offPhysMods >= 0 ? 1 : 0, g_updPhysModsFn ? 1 : 0, g_physModToActorFn ? 1 : 0);
        return false;
    }
    UE_LOGI("phys_mods: resolved (physMods@0x%X + updPhysMods + prop_physModule_C + lib.physModToActor)",
            g_offPhysMods);
    return true;
}

// Drops the listing's members, and the byte probes its lib answered.
void OnGone(void*) {
    g_offPhysMods = -1;
    g_updPhysModsFn = g_physModToActorFn = nullptr;
    g_moduleBaseCls = nullptr;
    g_libCls = g_libCdo = nullptr;
    std::memset(g_classForByte, 0, sizeof(g_classForByte));
    std::memset(g_probed, 0, sizeof(g_probed));
    std::memset(g_allowed, 0, sizeof(g_allowed));
    std::memset(g_allowedAsked, 0, sizeof(g_allowedAsked));
    g_radarSaid = false;
}

}  // namespace

void* PanelOf(void* desk, int slot) {
    if (!desk || slot < 0 || slot >= kSlots) return nullptr;
    if (slot < kDeskSlots) return desk;
    const int32_t off = g_radarOff.Of(desk);
    void* const radar = off >= 0 ? *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(desk) + off) : nullptr;
    return radar && R::IsLive(radar) ? radar : nullptr;
}

bool EnsureResolved() {
    if (!g_group) {
        ue_wrap::console_desk::EnsureResolved();   // the desk instance rides console_desk, which asks for its own class
        static const wchar_t* const kNames[] = {L"analogDScreenTest_C", L"prop_physModule_C", L"lib_C"};
        g_group = class_ready::Watch(kNames, 3, &OnReady, &OnGone, nullptr);
    }
    return class_ready::IsReady(g_group);
}

bool ReadArray(uint8_t out[kSlots]) {
    void* d = ue_wrap::console_desk::Instance();
    if (!d || !class_ready::IsReady(g_group)) return false;
    int32_t num = 0;
    uint8_t* data = ArrayData(d, num);
    if (!data || num < 0) return false;
    std::memset(out, 0, kSlots);
    const int n = num < kDeskSlots ? num : kDeskSlots;
    std::memcpy(out, data, static_cast<size_t>(n));
    if (const uint8_t* radar = RadarData(d)) std::memcpy(out + kDeskSlots, radar, kRadarSlots);
    return true;
}

bool WriteArray(const uint8_t in[kSlots]) {
    void* d = ue_wrap::console_desk::Instance();
    if (!d || !class_ready::IsReady(g_group)) return false;
    int32_t num = 0;
    uint8_t* data = ArrayData(d, num);
    if (!data || num < kDeskSlots) {
        // The CDO array is fixed-12; a smaller live Num means the desk isn't
        // the shape we measured -- refuse rather than realloc engine memory.
        UE_LOGW("phys_mods: WriteArray refused (Num=%d < %d)", num, kDeskSlots);
        return false;
    }
    std::memcpy(data, in, kDeskSlots);
    if (uint8_t* radar = RadarData(d)) {
        std::memcpy(radar, in + kDeskSlots, kRadarSlots);
    } else if (!g_radarSaid) {
        g_radarSaid = true;
        UE_LOGW("phys_mods: the desk has no radar panel with %d module slots -- the radar's modules are not written", kRadarSlots);
    }
    return true;
}

bool CallUpdPhysMods() {
    void* d = ue_wrap::console_desk::Instance();
    if (!d || !g_updPhysModsFn) return false;
    if (void* const radar = PanelOf(d, kDeskSlots)) {
        if (void* const fn = R::FindDispatchFunctionCached(R::ClassOf(radar), L"updModules")) {
            ue_wrap::ParamFrame r(fn);
            if (r.valid()) ue_wrap::Call(radar, r);
        }
    }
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
    void* const panel = PanelOf(desk, slot);
    const bool onRadar = slot >= kDeskSlots;
    const int32_t off = panel ? (onRadar ? g_radarSlotsOff : g_slotsOff).Of(panel) : -1;
    if (off < 0) return nullptr;
    if (onRadar) slot -= kDeskSlots;
    const uint8_t* base = reinterpret_cast<const uint8_t*>(panel) + off;
    void* const* data = *reinterpret_cast<void* const* const*>(base);
    const int32_t num = *reinterpret_cast<const int32_t*>(base + 8);
    return (data && slot >= 0 && slot < num) ? data[slot] : nullptr;
}

bool CallPlugInModule(void* desk, void* module, int slot, void* player) {
    void* const panel = PanelOf(desk, slot);
    const bool onRadar = slot >= kDeskSlots;
    void* fn = panel ? R::FindDispatchFunctionCached(R::ClassOf(panel), onRadar ? L"setUpgSlot" : L"plugInModule") : nullptr;
    void* comp = SlotComponent(desk, slot);
    if (!fn || !comp || !module) return false;
    ue_wrap::ParamFrame f(fn);
    if (onRadar)
        return f.valid() && f.Set<void*>(L"upgrade", module) && f.Set<void*>(L"slotComponent", comp) && ue_wrap::Call(panel, f);
    return f.valid() && f.Set<void*>(L"holdActor", module) && f.Set<void*>(L"slot", comp) &&
           f.Set<void*>(L"player", player) && ue_wrap::Call(desk, f);
}

bool CallPressSlot(void* desk, void* player, int slot) {
    void* comp = SlotComponent(desk, slot);
    if (!comp) {
        UE_LOGW("phys_mods: press on slot %d not made: the slot's component does not read", slot);
        return false;
    }
    if (slot < kDeskSlots) return ue_wrap::desk_press::Press(desk, player, comp);
    void* const radar = PanelOf(desk, slot);
    void* const fn = R::FindDispatchFunctionCached(R::ClassOf(radar), L"getActionOptions");
    if (!fn) return false;
    ue_wrap::ParamFrame f(fn);
    // Its body takes the slot from the player's own hit, which the player's next trace writes over.
    if (!f.valid() || !ue_wrap::hit_result::WriteField(player, L"hitResult", radar, comp, ue_wrap::engine::GetComponentLocation(comp)) ||
        !f.Set<void*>(L"player", player) || !ue_wrap::Call(radar, f)) {
        UE_LOGW("phys_mods: press on slot %d not made: the radar's options with a hit on the slot did not run", slot);
        return false;
    }
    for (const wchar_t* out : {L"options", L"options_enum", L"optionsNamesOverlay"}) {   // the engine wrote them
        struct { void* data; int32_t num; int32_t max; } list{};
        if (f.GetRaw(out, &list, sizeof(list)) && list.data) R::EngineFree(list.data);
    }
    constexpr uint8_t kUse = 4;   // the one action the radar offers and answers
    return ue_wrap::desk_press::Press(radar, player, comp, kUse);
}

void* ClassForByte(uint8_t byte) {
    if (!class_ready::IsReady(g_group) || byte >= kProbeMax) return nullptr;
    if (g_probed[byte]) return g_classForByte[byte];
    if (!g_libCdo) g_libCdo = R::DefaultObjectOf(g_libCls);
    if (!g_libCdo) return nullptr;  // the class holds none yet: transient, asked again, nothing cached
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

bool IsModuleAllowed(int slot, uint8_t byte) {
    if (!class_ready::IsReady(g_group) || byte == 0 || byte >= kProbeMax) return false;
    const int on = slot >= kDeskSlots ? 1 : 0;
    if (g_allowedAsked[on][byte]) return g_allowed[on][byte];
    void* panel = PanelOf(ue_wrap::console_desk::Instance(), slot);
    void* fn = panel ? R::FindDispatchFunctionCached(R::ClassOf(panel), on ? L"allowedModules" : L"isModuleAllowed") : nullptr;
    if (!fn) return false;
    ue_wrap::ParamFrame f(fn);
    if (!f.valid() || !f.Set<uint8_t>(on ? L"module" : L"ItemToFind", byte) || !ue_wrap::Call(panel, f)) return false;  // asked again
    g_allowed[on][byte] = f.Get<bool>(on ? L"isAllowed" : L"allowed");
    g_allowedAsked[on][byte] = true;  // a pure function of the byte: the answer holds
    return g_allowed[on][byte];
}

uint8_t ByteForClass(void* cls) {
    if (!cls) return 0;
    for (int b = 1; b < kProbeMax; ++b) {
        if (ClassForByte(static_cast<uint8_t>(b)) == cls) return static_cast<uint8_t>(b);
    }
    return 0;
}

}  // namespace ue_wrap::phys_mods
