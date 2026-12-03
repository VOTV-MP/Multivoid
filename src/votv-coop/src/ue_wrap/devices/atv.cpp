// ue_wrap/devices/atv.cpp -- see ue_wrap/devices/atv.h. Engine access for the ATV/quadbike
// (AATV_C). Offsets are resolved from the live class through reflection, with the Alpha
// 0.9.0-n values kept as logged fallbacks. Transform reads and writes go through
// ue_wrap::engine at the actor level: the root Mesh IS the actor root, so the actor transform
// is the physics body transform.

#include "ue_wrap/devices/atv.h"

#include "ue_wrap/actors/item_spawn.h"  // LoadedClass -- the battery prop's class, loaded when this process has not
#include "ue_wrap/actors/kerfur.h"   // the kerfur's own ATV functions (InviteKerfurs, ReleaseKerfurs)
#include "ue_wrap/actors/save_record.h"  // ReadArr / ReplaceArray -- the Modules and allKerfuros arrays
#include "ue_wrap/core/cached_obj_ref.h"  // the battery prop class, found again after a world reload
#include "ue_wrap/core/call.h"      // ParamFrame / Call -- the GameplayStatics spawn (SpawnMirror)
#include "ue_wrap/core/class_resolve.h"
#include "ue_wrap/core/component_calls.h"  // CallParamlessNamed -- the ATV's own parameterless functions
#include "ue_wrap/core/fname_utils.h"  // StringToFName -- SpawnMirror's key
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_component.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/types.h"     // FTransform (SpawnMirror)

#include <atomic>
#include <cmath>
#include <cstring>
#include <cstdint>
#include <string>
#include <vector>

namespace ue_wrap::atv {
namespace {

namespace R = reflection;

std::atomic<bool> g_resolved{false};
int32_t g_keyOff      = -1;       // Key      (Alpha 0.9.0-n: 0x0618, FName)
int32_t g_playerOff   = -1;       // Player   (0x05B0, AmainPlayer_C*)
int32_t g_isDrivenOff = -1;       // isDriven (0x05F7, bool)
int32_t g_fuelOff     = -1;       // fuel     (0x05D4, float)
int32_t g_healthOff   = -1;       // health   (0x05E4, float)
int32_t g_batteryOff  = -1;       // battery  (float; -1 none fitted), by reflection alone
int32_t g_brakeOff    = -1;       // Brake    (0x05D9, bool)
uint8_t g_brakeMask   = 0xFF;     // its bit; the whole byte when the bit could not be resolved
int32_t g_lightsOff   = -1;       // lights, turbo: bool bits, byte and mask each
uint8_t g_lightsMask  = 0;
int32_t g_turboOff    = -1;
uint8_t g_turboMask   = 0;
int32_t g_speedOff    = -1;       // speed, speed_turbo: floats; the turbo key copies the second onto the first
int32_t g_speedTurboOff = -1;
int32_t g_trapOff     = -1;       // trap     (a bool bit: the byte, with its mask below)
uint8_t g_trapMask    = 0;
int32_t g_tpOff       = -1;       // tp       (a UBillboardComponent*: where `explode` places its blast)
int32_t g_emptyOff    = -1;       // empty, brokenn, input_alt, fly: bool bits, byte and mask each
uint8_t g_emptyMask   = 0;
int32_t g_brokenOff   = -1;
uint8_t g_brokenMask  = 0;
int32_t g_inputAltOff = -1;
uint8_t g_inputAltMask = 0;
int32_t g_flyOff      = -1;
uint8_t g_flyMask     = 0;
int32_t g_forwardOff  = -1;       // input_forward, input_back: the driver's throttle keys, bool bits (the stream's driveBits)
uint8_t g_forwardMask = 0;
int32_t g_backOff     = -1;
uint8_t g_backMask    = 0;
int32_t g_modulesOff  = -1;       // Modules (TArray<byte>), upgradesNames (TArray<FName>)
int32_t g_namesOff    = -1;

constexpr const wchar_t* kHonkPress = L"InpActEvt_atv_honk_K2Node_InputActionEvent_14";
constexpr const wchar_t* kHonkRelease = L"InpActEvt_atv_honk_K2Node_InputActionEvent_15";
constexpr int kModulesCap = 64;   // a Modules array longer than this is unreadable garbage

int32_t ResolveOff(void* cls, const wchar_t* name, int32_t fallback) {
    int32_t o = R::FindPropertyOffset(cls, name);
    if (o < 0) {
        UE_LOGW("atv: %ls offset not found -- using fallback 0x%04X", name, fallback);
        o = fallback;
    }
    return o;
}

// ATV_C as the object index holds it, looked up where it is used -- one lookup that walks nothing --
// and never kept: a Blueprint class can come back as a new object after a world change (127 did in
// a same-process rejoin, ATV_C not among them), and one still loading answers null here. The field
// offsets above are its layout, the same in every world, so they are resolved once.
void* AtvClass() { return object_index::ClassByName(L"ATV_C"); }

// A class is an ATV when it descends from ATV_C (a skin subclass included).
bool IsAtvClass(void* cls) {
    void* atv = AtvClass();
    return cls && atv && R::IsDescendantOfAny(cls, &atv, 1);
}
constexpr const wchar_t* kAtvBases[] = {L"ATV_C"};
const class_resolve::Family kAtvFamily{L"ATV", kAtvBases, 1, &IsAtvClass};
bool ReadBit(void* atv, int32_t off, uint8_t mask) {
    return (*(reinterpret_cast<const uint8_t*>(atv) + off) & mask) != 0;
}

void WriteBit(void* atv, int32_t off, uint8_t mask, bool v) {
    uint8_t& byte = *(reinterpret_cast<uint8_t*>(atv) + off);
    byte = v ? static_cast<uint8_t>(byte | mask) : static_cast<uint8_t>(byte & ~mask);
}

}  // namespace

bool EnsureResolved() {
    if (g_resolved.load(std::memory_order_acquire)) return true;

    void* cls = AtvClass();
    if (!cls) return false;

    g_keyOff      = ResolveOff(cls, L"Key",      0x0618);
    g_playerOff   = ResolveOff(cls, L"Player",   0x05B0);
    g_isDrivenOff = ResolveOff(cls, L"isDriven", 0x05F7);
    g_fuelOff     = ResolveOff(cls, L"fuel",     0x05D4);
    g_healthOff   = ResolveOff(cls, L"health",   0x05E4);
    g_batteryOff  = R::FindPropertyOffset(cls, L"battery");
    if (g_batteryOff < 0) UE_LOGW("atv: battery offset not found -- an ATV's battery is not carried");
    g_brakeOff    = ResolveOff(cls, L"Brake",    0x05D9);
    {
        int32_t off = -1;
        uint8_t mask = 0;
        if (R::FindBoolProperty(cls, L"Brake", off, mask) && off >= 0 && mask != 0) { g_brakeOff = off; g_brakeMask = mask; }
    }
    // No fallback for the rest: a miss leaves the copy's lights, turbo or speed unwritten and said once.
    if (!R::FindBoolProperty(cls, L"lights", g_lightsOff, g_lightsMask) || g_lightsOff < 0 || g_lightsMask == 0) {
        g_lightsOff = -1;
        UE_LOGW("atv: lights offset not found -- a copy's lights are not written");
    }
    if (!R::FindBoolProperty(cls, L"turbo", g_turboOff, g_turboMask) || g_turboOff < 0 || g_turboMask == 0) {
        g_turboOff = -1;
        UE_LOGW("atv: turbo offset not found -- a copy's turbo is not written");
    }
    g_speedOff = R::FindPropertyOffset(cls, L"speed");
    g_speedTurboOff = R::FindPropertyOffset(cls, L"speed_turbo");
    if (g_speedOff < 0 || g_speedTurboOff < 0) UE_LOGW("atv: speed offsets not found -- a copy's turbo is not set on");
    // No fallback: a miss leaves the trap host-only, as it was before it travelled. The flag is a bit packed with its
    // neighbours (inWater, floater), so its byte and mask are both resolved.
    if (!R::FindBoolProperty(cls, L"trap", g_trapOff, g_trapMask) || g_trapOff < 0 || g_trapMask == 0) {
        g_trapOff = -1;
        UE_LOGW("atv: trap offset not found -- the story event's trap stays host-only");
    }
    // No fallback for the vitals' marks, the horn's two flags and the module arrays: a miss leaves that write false, said
    // once, and the caller's lane reports what it could not carry.
    struct Bit { int32_t* off; uint8_t* mask; const wchar_t* name; };
    const Bit bits[] = {{&g_emptyOff, &g_emptyMask, L"empty"},         {&g_brokenOff, &g_brokenMask, L"brokenn"},
                        {&g_inputAltOff, &g_inputAltMask, L"input_alt"}, {&g_flyOff, &g_flyMask, L"fly"}};
    for (const Bit& b : bits)
        if (!R::FindBoolProperty(cls, b.name, *b.off, *b.mask) || *b.off < 0 || *b.mask == 0) {
            *b.off = -1;
            UE_LOGW("atv: %ls offset not found -- the host's copy of it is not carried", b.name);
        }
    // No fallback: a miss leaves the throttle unread, so a block carries none and a copy sounds none, said once.
    if (!R::FindBoolProperty(cls, L"input_forward", g_forwardOff, g_forwardMask) || g_forwardOff < 0 || g_forwardMask == 0 ||
        !R::FindBoolProperty(cls, L"input_back", g_backOff, g_backMask) || g_backOff < 0 || g_backMask == 0) {
        g_forwardOff = g_backOff = -1;
        UE_LOGW("atv: input_forward or input_back offset not found -- the driver's throttle is not carried");
    }
    g_modulesOff = R::FindPropertyOffset(cls, L"modules");
    g_namesOff = R::FindPropertyOffset(cls, L"upgradesNames");
    if (g_modulesOff < 0 || g_namesOff < 0) UE_LOGW("atv: modules offsets not found -- an ATV's modules are not carried");
    // No fallback: a miss leaves a client's ATV explosion unrequested, since the host has no place to put it.
    g_tpOff = R::FindPropertyOffset(cls, L"tp");
    if (g_tpOff < 0) UE_LOGW("atv: tp offset not found -- a client's ATV explosion cannot be requested");

    g_resolved.store(true, std::memory_order_release);
    UE_LOGI("atv: resolved ATV_C=%p Key@0x%04X Player@0x%04X isDriven@0x%04X fuel@0x%04X "
            "health@0x%04X Brake@0x%04X",
            cls, g_keyOff, g_playerOff, g_isDrivenOff, g_fuelOff, g_healthOff, g_brakeOff);
    return true;
}

bool IsAtv(void* obj) {
    if (!obj) return false;
    void* atvCls = AtvClass();
    if (!atvCls) return false;
    void* cls = R::ClassOf(obj);
    return cls && R::IsDescendantOfAny(cls, &atvCls, 1);
}

size_t ForEachAtv(void (*fn)(void* ctx, void* actor, int32_t idx), void* ctx) {
    if (!fn) return 0;
    // The classes first: the instance walk does not run from inside the class walk.
    std::vector<void*> classes;
    object_index::ForEachClass([](void* c, void* cls, void* anyInstance) {
        if (IsAtv(anyInstance)) static_cast<std::vector<void*>*>(c)->push_back(cls);
    }, &classes);
    struct Walk { void (*fn)(void*, void*, int32_t); void* ctx; size_t loading; } walk{fn, ctx, 0};
    for (void* cls : classes) {
        object_index::ForEachInstance(cls, [](void* p, void* obj, int32_t idx) {
            Walk* w = static_cast<Walk*>(p);
            const auto flags = R::SlotFlags(idx);
            if (flags & R::slot_flags::Dying) return;   // leaving: not counted
            if (flags & R::slot_flags::NotYetReadable) { ++w->loading; return; }
            if (R::NameStartsWith(R::NameOf(obj), L"Default__")) return;
            w->fn(w->ctx, obj, idx);
        }, &walk);
    }
    return walk.loading;
}

std::wstring GetKeyString(void* atv) {
    if (!atv || g_keyOff < 0) return std::wstring();
    const R::FName& key = *reinterpret_cast<const R::FName*>(
        reinterpret_cast<const char*>(atv) + g_keyOff);
    return R::ToString(key);
}

bool GetRootTransform(void* atv, FVector& loc, FRotator& rot) {
    return atv && engine::TryGetActorLocation(atv, loc) && engine::TryGetActorRotation(atv, rot);
}

void* GetOccupantPlayer(void* atv) {
    if (!atv || g_playerOff < 0) return nullptr;
    return *reinterpret_cast<void* const*>(reinterpret_cast<const char*>(atv) + g_playerOff);
}

bool IsDriven(void* atv) {
    if (!atv || g_isDrivenOff < 0) return false;
    return *reinterpret_cast<const bool*>(reinterpret_cast<const char*>(atv) + g_isDrivenOff);
}

float GetFuel(void* atv) {
    if (!atv || g_fuelOff < 0) return 0.f;
    return *reinterpret_cast<const float*>(reinterpret_cast<const char*>(atv) + g_fuelOff);
}

float GetHealth(void* atv) {
    if (!atv || g_healthOff < 0) return 0.f;
    return *reinterpret_cast<const float*>(reinterpret_cast<const char*>(atv) + g_healthOff);
}

bool GetBrake(void* atv) {
    if (!atv || g_brakeOff < 0) return false;
    return ReadBit(atv, g_brakeOff, g_brakeMask);
}

bool GetLights(void* atv) {
    return atv && g_lightsOff >= 0 && ReadBit(atv, g_lightsOff, g_lightsMask);
}

bool GetTurbo(void* atv) {
    return atv && g_turboOff >= 0 && ReadBit(atv, g_turboOff, g_turboMask);
}

bool SetLights(void* atv, bool on) {
    if (!atv || g_lightsOff < 0) return false;
    WriteBit(atv, g_lightsOff, g_lightsMask, on);
    return component_calls::CallParamlessNamed(atv, L"Upd Lights");
}

bool SetBrake(void* atv, bool on) {
    if (!atv || g_brakeOff < 0) return false;
    WriteBit(atv, g_brakeOff, g_brakeMask, on);
    return component_calls::CallParamlessNamed(atv, L"setBrake");
}

bool SetTurbo(void* atv, bool on) {
    if (!atv) return false;
    if (!on) return component_calls::CallParamlessNamed(atv, L"unturbo");
    if (g_turboOff < 0 || g_speedOff < 0 || g_speedTurboOff < 0) return false;
    WriteBit(atv, g_turboOff, g_turboMask, true);
    *reinterpret_cast<float*>(reinterpret_cast<char*>(atv) + g_speedOff) =
        *reinterpret_cast<const float*>(reinterpret_cast<const char*>(atv) + g_speedTurboOff);
    return true;
}

bool SetFuel(void* atv, float v) {
    if (!atv || g_fuelOff < 0) return false;
    *reinterpret_cast<float*>(reinterpret_cast<char*>(atv) + g_fuelOff) = v;
    return true;
}

bool SetHealth(void* atv, float v) {
    if (!atv || g_healthOff < 0) return false;
    *reinterpret_cast<float*>(reinterpret_cast<char*>(atv) + g_healthOff) = v;
    return true;
}

bool GetEmpty(void* atv) { return atv && g_emptyOff >= 0 && ReadBit(atv, g_emptyOff, g_emptyMask); }

bool SetEmpty(void* atv, bool v) {
    if (!atv || g_emptyOff < 0) return false;
    WriteBit(atv, g_emptyOff, g_emptyMask, v);
    return true;
}

bool GetBroken(void* atv) { return atv && g_brokenOff >= 0 && ReadBit(atv, g_brokenOff, g_brokenMask); }

bool SetBroken(void* atv, bool v) {
    if (!atv || g_brokenOff < 0) return false;
    WriteBit(atv, g_brokenOff, g_brokenMask, v);
    return true;
}

bool CallUpdHealth(void* atv) { return atv && component_calls::CallParamlessNamed(atv, L"updHealth"); }

bool BatteryResolved() { return g_batteryOff >= 0; }

float GetBattery(void* atv) {
    if (!atv || g_batteryOff < 0) return kNoBattery;
    return *reinterpret_cast<const float*>(reinterpret_cast<const char*>(atv) + g_batteryOff);
}

bool SetBattery(void* atv, float v) {
    if (!atv || g_batteryOff < 0) return false;
    *reinterpret_cast<float*>(reinterpret_cast<char*>(atv) + g_batteryOff) = v;
    return true;
}

bool CallUpdBattery(void* atv) { return atv && component_calls::CallParamlessNamed(atv, L"updBattery"); }

float ClampCharge(float v) { return std::fmin(std::fmax(v, 0.f), 100.f); }

void* SpawnBattery(const FVector& loc, const FRotator& rot, const FVector& scale, uint8_t collision, float charge) {
    // The prop's class and its `battery` offset, resolved once and again when a world reload has re-created the class.
    static CachedObjRef s_batteryCls;
    static int32_t s_batteryPropOff = -1;
    if (!s_batteryCls.Alive()) {
        void* const found = item_spawn::LoadedClass(L"prop_atvcarbattery_C");
        s_batteryCls.Set(found);
        s_batteryPropOff = found ? R::FindPropertyOffset(found, L"battery") : -1;
    }
    void* const cls = s_batteryCls.Get();
    const int32_t off = s_batteryPropOff;
    if (!cls || off < 0) {
        UE_LOGW("atv: prop_atvcarbattery_C or its battery field does not resolve -- no battery prop is spawned");
        return nullptr;
    }
    void* const actor = engine::BeginDeferredSpawn(cls, loc, rot, collision, &scale);
    if (!actor) return nullptr;
    const int32_t idx = R::InternalIndexOf(actor);
    const float clamped = ClampCharge(charge);
    std::memcpy(static_cast<uint8_t*>(actor) + off, &clamped, sizeof(clamped));
    if (!engine::FinishDeferredSpawn(actor, loc, rot, &scale)) {
        // No caller holds the begun actor (the result is null) and the engine would keep it.
        if (R::IsLiveByIndex(actor, idx)) engine::DestroyActor(actor);
        return nullptr;
    }
    return actor;
}

int ReadModules(void* atv, uint8_t* out, int cap) {
    if (!atv || g_modulesOff < 0) return -1;
    const save_record::Arr arr = save_record::ReadArr(atv, g_modulesOff);
    if (arr.num > kModulesCap || (arr.num > 0 && !arr.data)) return -1;
    for (int32_t i = 0; i < arr.num && i < cap && out; ++i) out[i] = arr.data[i];
    return arr.num;
}

bool WriteModules(void* atv, const uint8_t* mods, int count) {
    if (!atv || g_modulesOff < 0 || count < 0 || count > kModulesCap || (count > 0 && !mods)) return false;
    if (!save_record::ReplaceArray(atv, g_modulesOff, mods, count, 1)) return false;
    return component_calls::CallParamlessNamed(atv, L"updUpgrades");
}

bool ModuleByName(void* atv, const R::FName& name, uint8_t& value) {
    if (!atv || g_modulesOff < 0 || g_namesOff < 0) return false;
    const save_record::Arr names = save_record::ReadArr(atv, g_namesOff);
    const save_record::Arr mods = save_record::ReadArr(atv, g_modulesOff);
    if (!names.data || !mods.data) return false;
    for (int32_t i = 0; i < names.num && i < mods.num; ++i) {
        R::FName n{};
        std::memcpy(&n, names.data + static_cast<size_t>(i) * sizeof(R::FName), sizeof(n));
        if (n.ComparisonIndex != name.ComparisonIndex || n.Number != name.Number) continue;
        value = mods.data[i];
        return true;
    }
    return false;
}

bool ReplayHorn(void* atv, bool press) {
    if (!atv || g_inputAltOff < 0 || g_flyOff < 0) return false;
    void* const fn = R::FindDispatchFunctionCached(R::ClassOf(atv), press ? kHonkPress : kHonkRelease);
    if (!fn) return false;
    ParamFrame f(fn);
    if (!f.valid()) return false;
    const bool alt = ReadBit(atv, g_inputAltOff, g_inputAltMask), fly = ReadBit(atv, g_flyOff, g_flyMask);
    const bool ran = Call(atv, f);
    WriteBit(atv, g_inputAltOff, g_inputAltMask, alt);
    WriteBit(atv, g_flyOff, g_flyMask, fly);
    return ran;
}

bool CheckIfRunout(void* atv) {
    return atv && component_calls::CallParamlessNamed(atv, L"checkIfRunout");
}

bool ReadTrap(void* atv, bool& out) {
    if (!atv || g_trapOff < 0) return false;
    out = (*(reinterpret_cast<const uint8_t*>(atv) + g_trapOff) & g_trapMask) != 0;
    return true;
}

bool WriteTrap(void* atv, bool v) {
    if (!atv || g_trapOff < 0) return false;
    uint8_t& byte = *(reinterpret_cast<uint8_t*>(atv) + g_trapOff);
    byte = v ? static_cast<uint8_t>(byte | g_trapMask) : static_cast<uint8_t>(byte & ~g_trapMask);
    return true;
}

bool ReadTpLocation(void* atv, FVector& out) {
    out = FVector{};
    if (!atv || g_tpOff < 0) return false;
    void* tp = *reinterpret_cast<void* const*>(reinterpret_cast<const char*>(atv) + g_tpOff);
    return tp && engine::TryGetComponentLocation(tp, out);
}

bool TeleportRig(void* atv, const FVector& loc, const FRotator& rot) {
    if (!atv || !EnsureResolved()) return false;
    // The memoised lookup, on the rig's own class: a warp comes at up to 20 Hz and a hit renders no
    // name, and the answer is held by slot and serial, so a class a world change replaced is asked
    // again and a miss is held as a miss while its class lives.
    void* const fn = R::FindDispatchFunctionCached(R::ClassOf(atv), L"teleportVehicle");
    if (!fn) {
        static bool sWarned = false;
        if (!sWarned) {
            sWarned = true;
            UE_LOGE("atv: teleportVehicle unresolved -- the rig can never be warped; "
                    "a mirror that drifts past the threshold will not be re-placed");
        }
        return false;
    }
    ParamFrame f(fn);
    if (!f.valid()) return false;
    f.Set<FVector>(L"NewLocation", loc);
    f.Set<FRotator>(L"NewRotation", rot);
    return Call(atv, f);
}

const char* SpawnFailText(SpawnFail why) {
    switch (why) {
        case SpawnFail::None:          return "no failure";
        case SpawnFail::Unresolved:    return "the ATV wrapper, the spawn functions or the world are unresolved";
        case SpawnFail::NoKey:         return "the class name or the key is empty";
        case SpawnFail::ClassNotFound: return "the class is not resolvable on this peer";
        case SpawnFail::NotAnAtv:      return "the class is not an ATV subclass";
        case SpawnFail::NoOffset:      return "the class has no key property";
        case SpawnFail::NameNone:      return "the key did not convert to a name";
        case SpawnFail::BeginFailed:   return "the deferred spawn failed";
        case SpawnFail::FinishFailed:  return "finishing the spawn failed (the orphan was destroyed)";
        case SpawnFail::KeyMismatch:   return "the mirror was born under another key (destroyed)";
    }
    return "unknown";
}

// The key is written as a raw FName into the deferred actor, before its finish: the construction script
// runs in the finish and, finding a key, keeps it and registers it; finding none, it mints a random one.
// A raw write because ATV_C's own setKey is an empty stub in the Blueprint (its entry is a bare return),
// so the props lane's setKey call (coop/props/prop_fresh_spawn.cpp, the deferred key write) writes nothing on
// an ATV. The offset and the FName are resolved before anything is spawned; a miss spawns nothing,
// never a mirror with a random key. A failure sets `why` and logs nothing: the caller says it once per key.
void* SpawnMirror(const std::wstring& className, const FVector& loc, const FRotator& rot,
                  const std::wstring& key, SpawnFail* why, std::wstring* bornKey) {
    SpawnFail local = SpawnFail::None;
    SpawnFail& fail = why ? *why : local;
    fail = SpawnFail::None;
    if (!EnsureResolved()) { fail = SpawnFail::Unresolved; return nullptr; }
    if (className.empty() || key.empty()) { fail = SpawnFail::NoKey; return nullptr; }
    // A skin class this peer has not loaded loads from its asset, as the host named it; the caller answers at
    // once, so the load is not parked. Trust boundary: the className arrives over the wire -- only ATV-lineage
    // classes are loaded or spawned.
    const class_resolve::Resolved resolved =
        class_resolve::ResolveClass(className.c_str(), kAtvFamily, class_resolve::Load::Immediate);
    if (resolved.state == class_resolve::ClassState::Refused) { fail = SpawnFail::NotAnAtv; return nullptr; }
    void* actorClass = resolved.cls;
    if (!actorClass) { fail = SpawnFail::ClassNotFound; return nullptr; }
    if (!IsAtvClass(actorClass)) { fail = SpawnFail::NotAnAtv; return nullptr; }
    const int32_t keyOff = R::FindPropertyOffset(actorClass, L"key");
    if (keyOff < 0) { fail = SpawnFail::NoOffset; return nullptr; }
    const R::FName keyName = fname_utils::StringToFName(key);
    if (keyName.ComparisonIndex == 0) { fail = SpawnFail::NameNone; return nullptr; }
    // GameplayStatics spawn refs (resolved once; same pair npc_mirror drives).
    static void* sGsCdo   = nullptr;
    static void* sBeginFn = nullptr;
    static void* sFinishFn = nullptr;
    if (!sGsCdo) sGsCdo = R::FindClassDefaultObject(L"GameplayStatics");
    if (sGsCdo && (!sBeginFn || !sFinishFn)) {
        if (void* gc = R::FindClass(L"GameplayStatics")) {
            sBeginFn  = R::FindFunction(gc, L"BeginDeferredActorSpawnFromClass");
            sFinishFn = R::FindFunction(gc, L"FinishSpawningActor");
        }
    }
    if (!sGsCdo || !sBeginFn || !sFinishFn) {
        static bool sWarned = false;
        if (!sWarned) { sWarned = true;
            UE_LOGW("atv: SpawnMirror -- GameplayStatics BeginDeferred/Finish unresolved; cannot spawn an ATV mirror"); }
        fail = SpawnFail::Unresolved;
        return nullptr;
    }
    void* worldCtx = engine::GetWorldContext();
    if (!worldCtx) { fail = SpawnFail::Unresolved; return nullptr; }

    FTransform xform{};
    engine::RotatorToQuat(rot.Pitch, rot.Yaw, rot.Roll, xform.RotX, xform.RotY, xform.RotZ, xform.RotW);
    xform.TX = loc.X; xform.TY = loc.Y; xform.TZ = loc.Z;  // scale stays unit (ctor default)

    void* spawned = nullptr;
    {
        ParamFrame begin(sBeginFn);
        if (!begin.valid()) { fail = SpawnFail::BeginFailed; return nullptr; }
        begin.Set<void*>(L"WorldContextObject", worldCtx);
        begin.Set<void*>(L"ActorClass", actorClass);
        begin.SetRaw(L"SpawnTransform", &xform, sizeof(xform));
        begin.Set<uint8_t>(L"CollisionHandlingOverride", uint8_t{1});  // AlwaysSpawn
        begin.Set<void*>(L"Owner", nullptr);
        if (!Call(sGsCdo, begin)) { fail = SpawnFail::BeginFailed; return nullptr; }
        spawned = begin.Get<void*>(L"ReturnValue");
    }
    if (!spawned) { fail = SpawnFail::BeginFailed; return nullptr; }
    // While the actor is still deferred: its construction script runs in the finish.
    *reinterpret_cast<R::FName*>(reinterpret_cast<char*>(spawned) + keyOff) = keyName;
    {
        ParamFrame finish(sFinishFn);
        if (!finish.valid()) {
            // The BeginDeferred actor was created but never finished -- UE does NOT GC it (it lingers
            // in the world). Destroy the orphan, exactly as npc_mirror does on the same failure.
            DestroyMirror(spawned);
            fail = SpawnFail::FinishFailed;
            return nullptr;
        }
        finish.Set<void*>(L"Actor", spawned);
        finish.SetRaw(L"SpawnTransform", &xform, sizeof(xform));
        if (!Call(sGsCdo, finish)) {
            DestroyMirror(spawned);  // don't leak the half-spawned actor
            fail = SpawnFail::FinishFailed;
            return nullptr;
        }
    }
    // The construction script's keeping of a preset key is read back, not assumed: a mirror that stands
    // under another key, a case-different one included (the index and the prune file key exactly), would
    // be filed by the caller under the host's and be pruned as a stranger by the next pass. The same rig
    // destroy as the failures above.
    const std::wstring born = GetKeyString(spawned);
    if (born != key) {
        if (bornKey) *bornKey = born;
        DestroyMirror(spawned);
        fail = SpawnFail::KeyMismatch;
        return nullptr;
    }
    return spawned;  // physics LEFT ON -- a native idle ATV (grabbable). atv_sync owns lifetime/sync.
}

bool Dismount(void* atv) {
    if (!atv || !R::IsLive(atv)) return false;
    void* const fn = R::FindDispatchFunctionCached(R::ClassOf(atv), L"dismount");
    ParamFrame f(fn);
    return fn && f.valid() && Call(atv, f);
}

bool DestroyMirror(void* atv) {
    if (!atv || !R::IsLive(atv)) return false;
    // A driver this peer's controller holds in it is handed back first, through the ATV's own dismount,
    // which re-possesses and shows the player as a driver's own leaving does: the rig possesses the ATV
    // while driven, so destroying it seated would leave the player hidden and unpossessed. MTA's vehicle
    // removes its driver and passengers before its game vehicle goes
    // (reference/mtasa-blue/Client/mods/deathmatch/logic/CClientVehicle.cpp:3075-3094). A dismount that
    // cannot run is said: the destroy still goes ahead, and the player is left as the seat held them.
    if (engine::GetController(atv) && !Dismount(atv))
        UE_LOGW("atv: DestroyMirror could not run the ATV's own dismount -- the local driver stays "
                "unpossessed and hidden after the ATV goes");
    // K2_DestroyActor is declared on Actor, not on ATV_C, so it is resolved there.
    return engine::DestroyActor(atv);
}

namespace {

// A field of ATV_C by name, resolved once per field: the layout is the same in every world. -1 while ATV_C is not loaded
// (asked again) or when it has no such field.
struct Field {
    const wchar_t* name;
    int32_t off = -1;
    bool tried = false;
    int32_t Get() {
        if (!tried) {
            void* cls = AtvClass();
            if (!cls) return -1;
            off = R::FindPropertyOffset(cls, name);
            tried = true;
            if (off < 0) UE_LOGW("atv: ATV_C has no `%ls`", name);
        }
        return off;
    }
};
Field g_camera{L"Camera"}, g_sitarrow{L"sitarrow"}, g_playerHit{L"playerHit"}, g_sittingKerfuro{L"sittingKerfuro"},
    g_allKerfuros{L"allKerfuros"}, g_billboard4{L"Billboard4"}, g_lookAtTire{L"lookAtTire"},
    g_lookAtTireSocket{L"lookAtTireSocket"};

void* ReadObj(void* atv, int32_t off) {
    if (!atv || off < 0) return nullptr;
    void* o = *reinterpret_cast<void* const*>(static_cast<const char*>(atv) + off);
    return o && R::IsLive(o) ? o : nullptr;
}

// The engine's sound and smoke components, which the game switches only in its own sit, dismount and key events; indexed by
// EngineComponent. The turbo loop and the volume timeline are driven here but never read.
Field g_engineParts[] = {{L"audio_car_start_Cue"}, {L"audio_car_drive_loop"}, {L"audio_car_drive_start"},
                         {L"audio_car_drive_brake"}, {L"eff_atvExhaust"}, {L"audio_car_stop"}};
Field g_audioTurbo{L"audio_car_turbo"}, g_driveVolumeTL{L"driveVolumeTL"};

void* EnginePart(void* atv, EngineComponent c) {
    return ReadObj(atv, g_engineParts[static_cast<size_t>(c)].Get());
}

bool SetPartActive(void* atv, EngineComponent c, bool on) {
    return component_calls::SetActive(EnginePart(atv, c), on, true);
}

bool WriteKerfurList(void* atv, const std::vector<void*>& list) {
    const int32_t off = g_allKerfuros.Get();
    if (off < 0) return false;
    return save_record::ReplaceArray(atv, off, list.data(), static_cast<int32_t>(list.size()),
                                     static_cast<int32_t>(sizeof(void*)));
}

}  // namespace

bool GetSeatTransform(void* atv, FVector& loc, FRotator& rot) {
    if (!atv || !R::IsLive(atv)) return false;
    // The ATV's own sit attaches the player to the ATV and sets its location and rotation to the world transform of
    // `playerHit` (in its `playerHitWith` event), so the body of a remote driver goes to the same place.
    void* hit = ReadObj(atv, g_playerHit.Get());
    return hit && engine::TryGetComponentLocation(hit, loc) && engine::TryGetComponentWorldRotation(hit, rot);
}

bool GetThrottle(void* atv) {
    return atv && R::IsLive(atv) && g_forwardOff >= 0 &&
           (ReadBit(atv, g_forwardOff, g_forwardMask) || ReadBit(atv, g_backOff, g_backMask));
}

bool ReadIsDown(void* atv, bool& down) {
    void* const fn = atv && R::IsLive(atv) ? R::FindDispatchFunctionCached(R::ClassOf(atv), L"isDown") : nullptr;
    ParamFrame p(fn);
    if (!fn || !p.valid() || !Call(atv, p)) return false;
    down = p.Get<bool>(L"ReturnValue");
    return true;
}

// The game's sit starts the cue, the loop and the exhaust after its Delay(0), unless isDown() (ATV.cpp:542-558).
bool EngineStart(void* atv, bool withCue) {
    bool down = false;
    if (!ReadIsDown(atv, down)) return false;
    if (down) return true;
    bool ok = !withCue || SetPartActive(atv, EngineComponent::StartCue, true);
    ok = SetPartActive(atv, EngineComponent::DriveLoop, true) && ok;
    return SetPartActive(atv, EngineComponent::Exhaust, true) && ok;
}

// The game's dismount (ATV.cpp:584-644), without its keys, which this copy never wrote.
bool EngineStop(void* atv, bool wasDriving) {
    if (!atv || !R::IsLive(atv)) return false;
    bool ok = SetPartActive(atv, EngineComponent::StartCue, false);
    ok = component_calls::SetActive(ReadObj(atv, g_audioTurbo.Get()), false, true) && ok;
    ok = SetPartActive(atv, EngineComponent::Exhaust, false) && ok;
    ok = SetPartActive(atv, EngineComponent::DriveStart, false) && ok;
    ok = SetPartActive(atv, EngineComponent::DriveLoop, false) && ok;
    ok = SetPartActive(atv, EngineComponent::DriveBrake, false) && ok;
    if (wasDriving) ok = DriveSound(atv, false) && ok;
    bool down = false;
    if (!ReadIsDown(atv, down)) return false;
    return (down || SetPartActive(atv, EngineComponent::Stop, true)) && ok;
}

// The sound branch of the game's sound_drive (ATV.cpp:4188-4215), after the isDrive it writes (4229-4274) and which a copy
// never writes: the drive or the brake sound and the volume
// timeline that eases the loop's volume and pitch (driveVolumeTL, ATV.cpp:3954-3974).
bool DriveSound(void* atv, bool on) {
    bool down = false;
    if (!ReadIsDown(atv, down)) return false;
    if (down) return true;
    bool ok = SetPartActive(atv, EngineComponent::DriveStart, on);
    ok = SetPartActive(atv, EngineComponent::DriveBrake, !on) && ok;
    return component_calls::CallParamlessNamed(ReadObj(atv, g_driveVolumeTL.Get()), on ? L"Play" : L"Reverse") && ok;
}

bool ReadEngineComponentActive(void* atv, EngineComponent c, bool& active) {
    void* const comp = atv && R::IsLive(atv) ? EnginePart(atv, c) : nullptr;
    void* const fn = comp ? R::FindDispatchFunctionCached(R::ClassOf(comp), L"IsActive") : nullptr;
    ParamFrame p(fn);
    if (!fn || !p.valid() || !Call(comp, p)) return false;
    active = p.Get<bool>(L"ReturnValue");
    return true;
}

bool GetSitArrowLocation(void* atv, FVector& loc) {
    if (!atv || !R::IsLive(atv)) return false;
    void* sit = ReadObj(atv, g_sitarrow.Get());
    return sit && engine::TryGetComponentLocation(sit, loc);
}

bool GetCameraLocation(void* atv, FVector& loc) {
    if (!atv || !R::IsLive(atv)) return false;
    void* camera = ReadObj(atv, g_camera.Get());
    return camera && engine::TryGetComponentLocation(camera, loc);
}

bool GetUnscrewSpawnTransform(void* atv, FVector& loc, FRotator& rot, FVector& scale) {
    if (!atv || !R::IsLive(atv)) return false;
    // getUnscrewSpawn returns `Billboard4` when no tire is looked at, and unscrewPanel's battery arm spawns at that
    // component's world transform. It is read here directly: calling the game's function would answer with a wheel
    // whenever this copy's own player looks at a tire.
    void* const panel = ReadObj(atv, g_billboard4.Get());
    return panel && engine::TryGetComponentLocation(panel, loc) && engine::TryGetComponentWorldRotation(panel, rot) &&
           engine::TryGetComponentWorldScale(panel, scale);
}

bool ReadTireLook(void* atv, bool& atTire) {
    const int32_t tireOff = g_lookAtTire.Get(), socketOff = g_lookAtTireSocket.Get();
    if (!atv || !R::IsLive(atv) || tireOff < 0 || socketOff < 0) return false;
    const auto* const o = static_cast<const uint8_t*>(atv);
    atTire = *reinterpret_cast<const int32_t*>(o + tireOff) >= 0 || *reinterpret_cast<const int32_t*>(o + socketOff) >= 0;
    return true;
}

void* GetSittingKerfur(void* atv) {
    if (!atv || !R::IsLive(atv)) return nullptr;
    return ReadObj(atv, g_sittingKerfuro.Get());
}

void ForgetSittingKerfur(void* atv, void* kerfur) {
    const int32_t off = g_sittingKerfuro.Get();
    if (!atv || !kerfur || !R::IsLive(atv) || off < 0) return;
    void** slot = reinterpret_cast<void**>(static_cast<char*>(atv) + off);
    if (*slot == kerfur) *slot = nullptr;
}

bool InviteKerfurs(void* atv, const std::vector<void*>& kerfurs) {
    if (!atv || !R::IsLive(atv) || !WriteKerfurList(atv, kerfurs)) return false;
    for (void* k : kerfurs) kerfur::TryToOccupyCar(k, atv);
    return true;
}

bool ReleaseKerfurs(void* atv) {
    if (!atv || !R::IsLive(atv)) return false;
    const int32_t listOff = g_allKerfuros.Get(), riderOff = g_sittingKerfuro.Get();
    if (listOff < 0 || riderOff < 0) return false;
    if (void* rider = ReadObj(atv, riderOff)) kerfur::GetOffCar(rider);
    const save_record::Arr arr = save_record::ReadArr(atv, listOff);
    std::vector<void*> rest;
    for (int32_t i = 0; arr.data && i < arr.num && i < 256; ++i)
        rest.push_back(reinterpret_cast<void* const*>(arr.data)[i]);
    for (void* k : rest)
        if (k && R::IsLive(k)) kerfur::FailCar(k);
    *reinterpret_cast<void**>(static_cast<char*>(atv) + riderOff) = nullptr;
    return WriteKerfurList(atv, {});
}

}  // namespace ue_wrap::atv
