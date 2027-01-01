// ue_wrap/desk/phys_mods.cpp -- see ue_wrap/desk/phys_mods.h.

#include "ue_wrap/desk/phys_mods.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/class_ready.h"
#include "ue_wrap/desk/console_desk.h"
#include "ue_wrap/desk/desk_press.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine_component.h"
#include "ue_wrap/engine/hit_result.h"

#include <cstring>

namespace ue_wrap::phys_mods {
namespace {

namespace R = ue_wrap::reflection;

// class-level (class_ready sets each when its group is ready, and drops each when a class is unlisted): analogDScreenTest_C is a
// hard import of mainGamemode_C, and lib_C and prop_physModule_C are the desk's own imports
int32_t g_offPhysMods = -1;      // TArray<byte>, resolved live by property name
void*   g_updPhysModsFn = nullptr;
void*   g_soundPlugFn = nullptr;
int32_t g_offModule = -1;        // Aprop_physModule_C::module, the prop's type byte

// The desk's flags that make an edit explode it: coldswap on, and any of the five consoles active.
struct Flag { const wchar_t* name; int32_t off; uint8_t mask; };
Flag g_cold{L"coldswapEnabled", -1, 0};
Flag g_active[] = {{L"active_console", -1, 0}, {L"active_comp", -1, 0}, {L"active_coords", -1, 0},
                   {L"active_download", -1, 0}, {L"active_play", -1, 0}};

bool Resolve(void* cls, Flag& f) { return R::FindBoolProperty(cls, f.name, f.off, f.mask) && f.off >= 0; }
bool On(const void* desk, const Flag& f) { return (static_cast<const uint8_t*>(desk)[f.off] & f.mask) != 0; }
void*   g_moduleBaseCls = nullptr;  // Aprop_physModule_C
void*   g_libCls = nullptr;         // lib_C
void*   g_libCdo = nullptr;         // lib_C CDO (physModToActor is a static-lib call), read by the first ClassForByte that needs it
void*   g_physModToActorFn = nullptr;

// byte -> class probe cache (built lazily per byte; enum range is small).
// index = byte value; kProbeMax bounds the probe domain.
constexpr int kProbeMax = 64;
void* g_classForByte[kProbeMax] = {};
bool  g_probed[kProbeMax] = {};
// A panel's own answer per byte, asked once: the desk's isModuleAllowed and the radar's allowedModules.
struct Allowed { bool answer[kProbeMax]; bool asked[kProbeMax]; };
Allowed g_deskAllowed = {};
Allowed g_radarAllowed = {};

R::InstanceOffset g_slotsOff{L"physModSlots"};  // TArray<UPrimitiveComponent*>
R::InstanceOffset g_radarOff{L"radar"};         // the desk's radar panel
R::InstanceOffset g_radarModsOff{L"upgrades"};  // the radar's TArray<enum_physicalModules>
R::InstanceOffset g_radarSlotsOff{L"moduleMeshes"};

// UE TArray layout: data ptr @0, Num @8, Max @12.
uint8_t* ArrayData(void* desk, int32_t& num) {
    auto* base = reinterpret_cast<uint8_t*>(desk) + g_offPhysMods;
    num = *reinterpret_cast<int32_t*>(base + 8);
    return *reinterpret_cast<uint8_t**>(base);
}

class_ready::Group* g_group = nullptr;

// The component `i` of the TArray<UPrimitiveComponent*> at `off` of `owner`, or null.
void* ComponentAt(void* owner, int32_t off, int i) {
    if (off < 0) return nullptr;
    const uint8_t* base = reinterpret_cast<const uint8_t*>(owner) + off;
    void* const* data = *reinterpret_cast<void* const* const*>(base);
    const int32_t num = *reinterpret_cast<const int32_t*>(base + 8);
    return (data && i >= 0 && i < num) ? data[i] : nullptr;
}

// The radar's module bytes, or null with no radar panel that holds all four.
uint8_t* RadarData() {
    void* const radar = Radar();
    const int32_t off = radar ? g_radarModsOff.Of(radar) : -1;
    if (off < 0) return nullptr;
    auto* base = reinterpret_cast<uint8_t*>(radar) + off;
    return *reinterpret_cast<int32_t*>(base + 8) >= kRadarSlots ? *reinterpret_cast<uint8_t**>(base) : nullptr;
}

// `panel`'s function `fn` asked whether it takes `byte`; a call that fails is asked again next time.
bool AskAllowed(Allowed& kept, void* panel, const wchar_t* fn, const wchar_t* in, const wchar_t* out, uint8_t byte) {
    if (!class_ready::IsReady(g_group) || byte == 0 || byte >= kProbeMax) return false;
    if (kept.asked[byte]) return kept.answer[byte];
    void* const function = panel ? R::FindDispatchFunctionCached(R::ClassOf(panel), fn) : nullptr;
    if (!function) return false;
    ue_wrap::ParamFrame f(function);
    if (!f.valid() || !f.Set<uint8_t>(in, byte) || !ue_wrap::Call(panel, f)) return false;
    kept.answer[byte] = f.Get<bool>(out);
    kept.asked[byte] = true;  // a pure function of the byte: the answer holds
    return kept.answer[byte];
}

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
    g_soundPlugFn = R::FindFunction(deskCls, L"soundPlugModule");
    g_offModule = R::FindPropertyOffset(g_moduleBaseCls, L"module");
    bool flags = Resolve(deskCls, g_cold);
    for (Flag& f : g_active) flags = Resolve(deskCls, f) && flags;
    if (g_offPhysMods < 0 || !g_updPhysModsFn || !g_physModToActorFn || !g_soundPlugFn || g_offModule < 0 || !flags) {
        UE_LOGW("phys_mods: incomplete (off=%d upd=%d fn=%d sound=%d module=%d flags=%d) -- the lane stays off for "
                "this listing", g_offPhysMods >= 0 ? 1 : 0, g_updPhysModsFn ? 1 : 0, g_physModToActorFn ? 1 : 0,
                g_soundPlugFn ? 1 : 0, g_offModule >= 0 ? 1 : 0, flags ? 1 : 0);
        return false;
    }
    UE_LOGI("phys_mods: resolved (physMods@0x%X + updPhysMods + prop_physModule_C + lib.physModToActor)",
            g_offPhysMods);
    return true;
}

// Drops the listing's members, and the byte probes its lib answered.
void OnGone(void*) {
    g_offPhysMods = -1;
    g_updPhysModsFn = g_physModToActorFn = g_soundPlugFn = nullptr;
    g_offModule = -1;
    g_moduleBaseCls = nullptr;
    g_libCls = g_libCdo = nullptr;
    std::memset(g_classForByte, 0, sizeof(g_classForByte));
    std::memset(g_probed, 0, sizeof(g_probed));
    g_deskAllowed = {};
    g_radarAllowed = {};
}

}  // namespace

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
    const int n = num < kSlots ? num : kSlots;
    std::memcpy(out, data, static_cast<size_t>(n));
    return true;
}

bool WriteArray(const uint8_t in[kSlots]) {
    void* d = ue_wrap::console_desk::Instance();
    if (!d || !class_ready::IsReady(g_group)) return false;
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

uint8_t ModuleByte(void* module) {
    if (!module || !IsModuleClass(R::ClassOf(module))) return 0;
    return static_cast<const uint8_t*>(module)[g_offModule];
}

bool IsHot() {
    const void* d = ue_wrap::console_desk::Instance();
    if (!d || !class_ready::IsReady(g_group) || !On(d, g_cold)) return false;
    for (const Flag& f : g_active)
        if (On(d, f)) return true;
    return false;
}

bool CallSoundPlug(const FVector& at, bool in) {
    void* d = ue_wrap::console_desk::Instance();
    if (!d || !class_ready::IsReady(g_group)) return false;
    ue_wrap::ParamFrame f(g_soundPlugFn);
    return f.valid() && f.Set<FVector>(L"Location", at) && f.Set<bool>(L"in", in) && ue_wrap::Call(d, f);
}

void* SlotComponent(void* desk, int slot) {
    return desk ? ComponentAt(desk, g_slotsOff.Of(desk), slot) : nullptr;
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
    if (!class_ready::IsReady(g_group) || byte >= kProbeMax) return nullptr;
    if (g_probed[byte]) return g_classForByte[byte];
    if (!g_libCdo) g_libCdo = R::DefaultObjectOf(g_libCls);
    if (!g_libCdo) return nullptr;  // the class holds none yet: transient, asked again, nothing cached
    ue_wrap::ParamFrame f(g_physModToActorFn);
    if (!f.valid()) return nullptr;  // transient -- do NOT negative-cache
    f.Set<uint8_t>(L"physmod", byte);
    // The returned class is taken as loaded, since the game's own function names it; the item-spawn drill's last leg
    // lists it per byte. A null answer is cached as unmapped, and what spawns this class (the desk's unplug, the
    // ATV fit's refund) would lose the module.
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
    return AskAllowed(g_deskAllowed, ue_wrap::console_desk::Instance(), L"isModuleAllowed", L"ItemToFind", L"allowed", byte);
}

uint8_t ByteForClass(void* cls) {
    if (!cls) return 0;
    for (int b = 1; b < kProbeMax; ++b) {
        if (ClassForByte(static_cast<uint8_t>(b)) == cls) return static_cast<uint8_t>(b);
    }
    return 0;
}

void* Radar() {
    void* const desk = ue_wrap::console_desk::Instance();
    const int32_t off = desk ? g_radarOff.Of(desk) : -1;
    void* const radar = off >= 0 ? *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(desk) + off) : nullptr;
    return radar && R::IsLive(radar) ? radar : nullptr;
}

bool ReadRadar(uint8_t out[kRadarSlots]) {
    const uint8_t* const data = class_ready::IsReady(g_group) ? RadarData() : nullptr;
    if (data) std::memcpy(out, data, kRadarSlots);
    return data != nullptr;
}

bool WriteRadar(const uint8_t in[kRadarSlots]) {
    uint8_t* const data = class_ready::IsReady(g_group) ? RadarData() : nullptr;
    if (data) std::memcpy(data, in, kRadarSlots);
    return data != nullptr;
}

bool CallUpdRadarModules() {
    void* const radar = Radar();
    void* const fn = radar ? R::FindDispatchFunctionCached(R::ClassOf(radar), L"updModules") : nullptr;
    if (!fn) return false;
    ue_wrap::ParamFrame f(fn);
    return f.valid() && ue_wrap::Call(radar, f);
}

bool IsRadarModuleAllowed(uint8_t byte) {
    return AskAllowed(g_radarAllowed, Radar(), L"allowedModules", L"module", L"isAllowed", byte);
}

void* RadarSlotComponent(int i) {
    void* const radar = Radar();
    return radar ? ComponentAt(radar, g_radarSlotsOff.Of(radar), i) : nullptr;
}

bool CallRadarSoundPlug(const FVector& at, bool in) {
    void* const radar = Radar();
    void* const fn = radar ? R::FindDispatchFunctionCached(R::ClassOf(radar), L"soundPlugModule") : nullptr;
    if (!fn) return false;
    ue_wrap::ParamFrame f(fn);
    return f.valid() && f.Set<FVector>(L"Location", at) && f.Set<bool>(L"in", in) && ue_wrap::Call(radar, f);
}

bool CallRadarPressSlot(void* player, int i) {
    void* const comp = RadarSlotComponent(i);
    void* const radar = Radar();
    void* const fn = comp ? R::FindDispatchFunctionCached(R::ClassOf(radar), L"getActionOptions") : nullptr;
    if (!fn || !player) {
        UE_LOGW("phys_mods: press on radar slot %d not made: the slot or the radar's options do not read", i);
        return false;
    }
    // Its body takes the slot from the player's own hit, which the player's next trace writes over.
    ue_wrap::ParamFrame f(fn);
    if (!f.valid() ||
        !ue_wrap::hit_result::WriteField(player, L"hitResult", radar, comp, ue_wrap::engine::GetComponentLocation(comp)) ||
        !f.Set<void*>(L"player", player) || !ue_wrap::Call(radar, f)) {
        UE_LOGW("phys_mods: press on radar slot %d not made: the radar's options with a hit on the slot did not run", i);
        return false;
    }
    for (const wchar_t* out : {L"options", L"options_enum", L"optionsNamesOverlay"}) {  // the engine wrote them
        struct { void* data; int32_t num; int32_t max; } list{};
        if (f.GetRaw(out, &list, sizeof(list)) && list.data) R::EngineFree(list.data);
    }
    constexpr uint8_t kUse = 4;  // the one action the radar offers and answers
    return ue_wrap::desk_press::Press(radar, player, comp, kUse);
}

}  // namespace ue_wrap::phys_mods
