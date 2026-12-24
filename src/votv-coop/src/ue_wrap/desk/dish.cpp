// ue_wrap/desk/dish.cpp -- see ue_wrap/desk/dish.h.

#include "ue_wrap/desk/dish.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/class_ready.h"
#include "ue_wrap/core/component_calls.h"
#include "ue_wrap/core/kismet_timer.h"
#include "ue_wrap/core/field_io.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/world/world_singleton.h"

namespace ue_wrap::dish {
namespace {

namespace R = ue_wrap::reflection;

struct TArrayView { uint8_t* data; int32_t num; int32_t max; };

int32_t g_offDishs = -1;        // mainGamemode_C::dishs (TArray<Adish_C*>)
int32_t g_offActiveDishes = -1; // mainGamemode_C::activeDishes (TArray<bool>)

int32_t g_offLookAt = -1;       // Adish_C::lookAt (FVector -- absolute post-write)
int32_t g_offIsMoving = -1;     // Adish_C::isMoving
int32_t g_offAxisY = -1;        // Adish_C::axis_Y (UBillboardComponent*)
int32_t g_offAxisZ = -1;        // Adish_C::axis_Z (UBillboardComponent*)
int32_t g_offMoveCue = -1;      // Adish_C::satellite_move_Cue
int32_t g_offCue = -1;          // Adish_C::satellite_Cue
// The slew-sound edges' components, looked up once (a miss stays -1: the edge then plays nothing).
int32_t g_offMoveStop = -1;     // Adish_C::satellite_moveStop
int32_t g_offStop = -1;         // Adish_C::satellite_stop
int32_t g_offTurnoff = -1;      // Adish_C::turnoff (the timeline whose length is the fade)
int32_t g_offCalibration = -1;  // Adish_C::calibration (float)
int32_t g_offTechName = -1;     // Adish_C::techName (FString)
int32_t g_offHashcode = -1;     // Adish_C::hashcode (FString), outside the L4 set: nothing mirrors it
// The server box group, apart from the core and L4 tiers.
int32_t g_offIndex = -1;        // Adish_C::index (int)
int32_t g_offServer = -1;       // Adish_C::server (AserverBox_C*)
int32_t g_offServerKey = -1;    // Adish_C::serverKey (FName)

// Engine-class functions -- resolved on their DECLARING class (FindFunction
// is exact-owner, no SuperStruct climb).
int32_t g_offRelRot = -1;       // USceneComponent::RelativeRotation (raw READ ok)
void* g_setRelRotFn = nullptr;  // USceneComponent::K2_SetRelativeRotation

bool g_coreResolved = false;
bool g_l4Resolved = false;

// Says each tier resolved, once for each listing that completes it: the gamemode's members and the dish's both arrive here.
void Conclude() {
    const bool core = g_offDishs >= 0 && g_offLookAt >= 0 && g_offIsMoving >= 0;
    if (core && !g_coreResolved) {
        g_coreResolved = true;
        UE_LOGI("dish: resolved (dishs=0x%X lookAt=0x%X isMoving=0x%X)", g_offDishs, g_offLookAt, g_offIsMoving);
    }
    const bool l4 = g_offActiveDishes >= 0 && g_offAxisY >= 0 && g_offAxisZ >= 0 &&
                    g_offMoveCue >= 0 && g_offCue >= 0 && g_offCalibration >= 0 &&
                    g_offTechName >= 0 && g_offRelRot >= 0 && g_setRelRotFn &&
                    kismet_timer::Resolved();
    if (l4 && !g_l4Resolved) {
        g_l4Resolved = true;
        UE_LOGI("dish: L4 surface resolved (axes=0x%X/0x%X cues=0x%X/0x%X activeDishes=0x%X "
                "calib=0x%X)",
                g_offAxisZ, g_offAxisY, g_offMoveCue, g_offCue, g_offActiveDishes,
                g_offCalibration);
    }
}

class_ready::Group* g_group = nullptr;

// The gamemode, the dish and the engine's scene component are loaded, and again each time any is listed anew (class_ready):
// every offset is read anew. Refused without the core tier; the L4 tier says itself in its own line.
bool OnReady(void*, void* const* classes) {
    void* const gamemodeCls = classes[0];
    void* const dishCls = classes[1];
    void* const sceneCls = classes[2];
    g_offDishs = R::FindPropertyOffset(gamemodeCls, L"dishs");
    g_offActiveDishes = R::FindPropertyOffset(gamemodeCls, L"activeDishes");
    g_offLookAt = R::FindPropertyOffset(dishCls, L"lookAt");
    g_offIsMoving = R::FindPropertyOffset(dishCls, L"isMoving");

    // L4 surface (pose mirror + park + calibration).
    g_offAxisY = R::FindPropertyOffset(dishCls, L"axis_Y");
    g_offAxisZ = R::FindPropertyOffset(dishCls, L"axis_Z");
    g_offMoveCue = R::FindPropertyOffset(dishCls, L"satellite_move_Cue");
    g_offCue = R::FindPropertyOffset(dishCls, L"satellite_Cue");
    g_offMoveStop = R::FindPropertyOffset(dishCls, L"satellite_moveStop");
    g_offStop = R::FindPropertyOffset(dishCls, L"satellite_stop");
    g_offTurnoff = R::FindPropertyOffset(dishCls, L"turnoff");
    if (g_offMoveStop < 0 || g_offStop < 0 || g_offTurnoff < 0)
        UE_LOGW("dish: slew-sound edge components unresolved (moveStop=0x%X stop=0x%X turnoff=0x%X)",
                g_offMoveStop, g_offStop, g_offTurnoff);
    g_offCalibration = R::FindPropertyOffset(dishCls, L"calibration");
    g_offTechName = R::FindPropertyOffset(dishCls, L"techName");
    g_offHashcode = R::FindPropertyOffset(dishCls, L"hashcode");
    g_offIndex = R::FindPropertyOffset(dishCls, L"index");
    g_offServer = R::FindPropertyOffset(dishCls, L"server");
    g_offServerKey = R::FindPropertyOffset(dishCls, L"serverKey");
    if (g_offIndex < 0 || g_offServer < 0 || g_offServerKey < 0)
        UE_LOGW("dish: server box members unresolved (index=0x%X server=0x%X serverKey=0x%X) -- off for this listing",
                g_offIndex, g_offServer, g_offServerKey);
    g_offRelRot = R::FindPropertyOffset(sceneCls, L"RelativeRotation");
    g_setRelRotFn = R::FindFunction(sceneCls, L"K2_SetRelativeRotation");
    g_coreResolved = g_l4Resolved = false;
    Conclude();
    if (!g_coreResolved)
        UE_LOGW("dish: a core member is missing (dishs=0x%X lookAt=0x%X isMoving=0x%X) -- the dish lane stays off "
                "for this listing", g_offDishs, g_offLookAt, g_offIsMoving);
    return g_coreResolved;
}

// Drops every offset and verb the listing gave.
void OnGone(void*) {
    g_coreResolved = g_l4Resolved = false;
    g_offDishs = g_offActiveDishes = g_offLookAt = g_offIsMoving = -1;
    g_offAxisY = g_offAxisZ = g_offMoveCue = g_offCue = -1;
    g_offMoveStop = g_offStop = g_offTurnoff = -1;
    g_offCalibration = g_offTechName = g_offHashcode = -1;
    g_offIndex = g_offServer = g_offServerKey = -1;
    g_offRelRot = -1;
    g_setRelRotFn = nullptr;
}

void ResolvePass() {
    if (g_group) return;
    static const wchar_t* const kNames[] = {L"mainGamemode_C", L"dish_C", L"SceneComponent"};
    g_group = class_ready::Watch(kNames, 3, &OnReady, &OnGone, nullptr);
}

void* Gamemode() { return world_singleton::Gamemode(); }

TArrayView* Dishs() {
    void* gm = Gamemode();
    if (!gm || g_offDishs < 0) return nullptr;
    return reinterpret_cast<TArrayView*>(reinterpret_cast<uint8_t*>(gm) + g_offDishs);
}

void* DishAt(TArrayView* a, int32_t i) {
    void* d = reinterpret_cast<void**>(a->data)[i];
    return (d && R::IsLive(d)) ? d : nullptr;
}

}  // namespace

void* DishByIndex(int32_t index) {
    TArrayView* a = Dishs();
    if (!a || a->num < 0 || a->num > 64 || index < 0 || index >= a->num) return nullptr;
    return DishAt(a, index);
}

namespace {

void* ComponentAt(void* d, int32_t off) {
    if (!d || off < 0) return nullptr;
    void* c = *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(d) + off);
    return (c && R::IsLive(c)) ? c : nullptr;
}

bool CallNoArg(void* obj, void* fn) {
    if (!obj || !fn) return false;
    ue_wrap::ParamFrame f(fn);
    if (!f.valid()) return false;
    return ue_wrap::Call(obj, f);
}

bool SetRelRot(void* comp, const ue_wrap::FRotator& rot) {
    if (!comp || !g_setRelRotFn) return false;
    ue_wrap::ParamFrame f(g_setRelRotFn);
    if (!f.valid()) return false;
    f.Set<ue_wrap::FRotator>(L"NewRotation", rot);
    f.Set<bool>(L"bSweep", false);
    f.Set<bool>(L"bTeleport", true);
    return ue_wrap::Call(comp, f);  // SweepHitResult out param zero-filled by the frame
}

// One live instance of a singleton ticker class, CACHED like Gamemode(): pointer plus
// InternalIndexOf fast path, with the GUObjectArray walk only on a cache miss (boot, or a
// level reload that killed the old instance). Uncached, this cost the client two full walks
// a second at the 1 Hz park latch.
struct SingletonCache { void* obj = nullptr; int32_t idx = -1; };

void* SingletonOf(void* cls, const wchar_t* clsName, SingletonCache& cache) {
    if (cache.obj && R::IsLiveByIndex(cache.obj, cache.idx)) return cache.obj;
    cache = {};
    if (!cls) return nullptr;
    for (void* obj : R::FindObjectsByClass(clsName)) {
        if (obj && R::IsLive(obj) &&
            !R::NameStartsWith(R::NameOf(obj), L"Default__")) {
            cache.obj = obj;
            cache.idx = R::InternalIndexOf(obj);
            return obj;
        }
    }
    return nullptr;
}

SingletonCache g_disherCache;

}  // namespace

bool EnsureResolved() {
    ResolvePass();
    return g_coreResolved && g_l4Resolved;
}

int32_t Count() {
    TArrayView* a = Dishs();
    if (!a || a->num < 0 || a->num > 64) return 0;  // sanity (the map places ~10)
    return a->num;
}

int32_t MovingCount() {
    TArrayView* a = Dishs();
    if (!a || !g_coreResolved) return -1;
    if (a->num < 0 || a->num > 64) return -1;
    int32_t moving = 0;
    for (int32_t i = 0; i < a->num; ++i) {
        void* d = DishAt(a, i);
        if (d && *(reinterpret_cast<uint8_t*>(d) + g_offIsMoving)) ++moving;
    }
    return moving;
}

int32_t ReadAllDishStates(DishState* out, int32_t cap) {
    TArrayView* a = Dishs();
    if (!a || !g_coreResolved || !out || cap <= 0) return 0;
    if (a->num < 0 || a->num > 64) return 0;
    int32_t n = 0;
    for (int32_t i = 0; i < a->num && n < cap; ++i) {
        void* d = DishAt(a, i);
        if (!d) continue;
        // lookAt = the absolute commanded TARGET (rewritten param+ActorLocation
        // at startMovingTo). It is the SETTLED per-dish discriminator: readable
        // WHILE isMoving=true, so a diff can compare aim targets mid-slew.
        const auto* la = reinterpret_cast<const float*>(
            reinterpret_cast<uint8_t*>(d) + g_offLookAt);
        out[n].index    = i;
        out[n].lookAtX  = la[0];
        out[n].lookAtY  = la[1];
        out[n].lookAtZ  = la[2];
        out[n].isMoving = *(reinterpret_cast<uint8_t*>(d) + g_offIsMoving) != 0;
        ++n;
    }
    return n;
}

int32_t ReadAllRows(DishRow* out, int32_t cap) {
    TArrayView* a = Dishs();
    if (!a || !g_l4Resolved || !out || cap <= 0) return 0;
    if (a->num < 0 || a->num > 64) return 0;
    int32_t n = 0;
    for (int32_t i = 0; i < a->num && n < cap; ++i) {
        void* d = DishAt(a, i);
        if (!d) continue;
        out[n].index = i;
        out[n].isMoving = *(reinterpret_cast<uint8_t*>(d) + g_offIsMoving) != 0;
        // FRotator is {Pitch, Yaw, Roll} floats; raw READS are fine (only
        // writes need the K2 pipeline).
        out[n].yawZ = 0.f;
        out[n].rollY = 0.f;
        if (void* az = ComponentAt(d, g_offAxisZ)) {
            const auto* r = reinterpret_cast<const float*>(
                reinterpret_cast<uint8_t*>(az) + g_offRelRot);
            out[n].yawZ = r[1];
        }
        if (void* ay = ComponentAt(d, g_offAxisY)) {
            const auto* r = reinterpret_cast<const float*>(
                reinterpret_cast<uint8_t*>(ay) + g_offRelRot);
            out[n].rollY = r[2];
        }
        ++n;
    }
    return n;
}

int32_t ReadCalibrations(DishCalibration* out, int32_t cap) {
    TArrayView* a = Dishs();
    if (!a || !g_l4Resolved || !out || cap <= 0) return 0;
    if (a->num < 0 || a->num > 64) return 0;
    int32_t n = 0;
    for (int32_t i = 0; i < a->num && n < cap; ++i) {
        void* d = DishAt(a, i);
        if (!d) continue;
        out[n].index = i;
        out[n].value = *reinterpret_cast<float*>(reinterpret_cast<uint8_t*>(d) + g_offCalibration);
        ++n;
    }
    return n;
}

bool WritePose(int32_t index, float yawZ, float rollY) {
    if (!g_l4Resolved) return false;
    void* d = DishByIndex(index);
    if (!d) return false;
    // The native loop's own channel shape: each write zeroes the component's other two channels.
    // FRotator = {Pitch, Yaw, Roll}.
    bool ok = true;
    if (void* az = ComponentAt(d, g_offAxisZ))
        ok &= SetRelRot(az, ue_wrap::FRotator{0.f, yawZ, 0.f});
    else ok = false;
    if (void* ay = ComponentAt(d, g_offAxisY))
        ok &= SetRelRot(ay, ue_wrap::FRotator{0.f, 0.f, rollY});
    else ok = false;
    return ok;
}

bool WriteIsMoving(int32_t index, bool moving) {
    if (!g_coreResolved) return false;
    void* d = DishByIndex(index);
    if (!d) return false;
    *(reinterpret_cast<uint8_t*>(d) + g_offIsMoving) = moving ? 1 : 0;
    return true;
}

bool DeactivateCues(int32_t index) {
    if (!g_l4Resolved) return false;
    void* d = DishByIndex(index);
    if (!d) return false;
    bool ok = true;
    if (void* c = ComponentAt(d, g_offMoveCue)) ok &= component_calls::CallParamlessNamed(c, L"Deactivate");
    if (void* c = ComponentAt(d, g_offCue)) ok &= component_calls::CallParamlessNamed(c, L"Deactivate");
    return ok;
}

namespace {

constexpr float kSlewVolume = 1.5f;  // startMove's own

bool ActivateAt(void* d, int32_t off) {
    return component_calls::Activate(ComponentAt(d, off), true);
}

void SetVolumeAt(void* d, int32_t off, float volume) {
    void* c = ComponentAt(d, off);
    void* fn = c ? R::FindDispatchFunctionCached(R::ClassOf(c), L"SetVolumeMultiplier") : nullptr;
    if (!fn) return;
    ue_wrap::ParamFrame f(fn);
    if (f.valid() && f.Set<float>(L"NewVolumeMultiplier", volume)) ue_wrap::Call(c, f);
}

}  // namespace

bool StartHum(int32_t index) {
    if (!g_l4Resolved) return false;
    void* d = DishByIndex(index);
    if (!d) return false;
    SetVolumeAt(d, g_offCue, kSlewVolume);
    SetVolumeAt(d, g_offMoveCue, kSlewVolume);
    return ActivateAt(d, g_offCue);
}

bool SetMotor(int32_t index, bool on) {
    if (!g_l4Resolved) return false;
    void* d = DishByIndex(index);
    if (!d) return false;
    if (on) return ActivateAt(d, g_offMoveCue);
    void* c = ComponentAt(d, g_offMoveCue);
    return c && component_calls::CallParamlessNamed(c, L"Deactivate");
}

bool PlayAxisStop(int32_t index) {
    if (!g_l4Resolved) return false;
    void* d = DishByIndex(index);
    return d && ActivateAt(d, g_offMoveStop);
}

bool SetFade(int32_t index, float volume) {
    if (!g_l4Resolved) return false;
    void* d = DishByIndex(index);
    if (!d) return false;
    SetVolumeAt(d, g_offCue, volume);
    SetVolumeAt(d, g_offMoveCue, volume);
    return true;
}

bool PlayStopAndEndHum(int32_t index) {
    if (!g_l4Resolved) return false;
    void* d = DishByIndex(index);
    if (!d) return false;
    const bool played = ActivateAt(d, g_offStop);
    void* c = ComponentAt(d, g_offCue);
    return (c && component_calls::CallParamlessNamed(c, L"Deactivate")) && played;
}

float FadeSeconds(int32_t index) {
    if (!g_l4Resolved) return 0.f;
    void* d = DishByIndex(index);
    void* timeline = d ? ComponentAt(d, g_offTurnoff) : nullptr;
    void* fn = timeline ? R::FindDispatchFunctionCached(R::ClassOf(timeline), L"GetTimelineLength") : nullptr;
    if (!fn) return 0.f;
    ue_wrap::ParamFrame f(fn);
    float seconds = 0.f;
    return f.valid() && ue_wrap::Call(timeline, f) && f.GetRaw(L"ReturnValue", &seconds, sizeof(seconds)) ? seconds : 0.f;
}

void ReadCues(int32_t index, bool& hum, bool& motor) {
    hum = motor = false;
    if (!g_l4Resolved) return;
    void* d = DishByIndex(index);
    if (!d) return;
    component_calls::IsActive(ComponentAt(d, g_offCue), hum);
    component_calls::IsActive(ComponentAt(d, g_offMoveCue), motor);
}

bool AnyCueActive(int32_t index, bool& ok) {
    ok = false;
    if (!g_l4Resolved) return false;
    void* d = DishByIndex(index);
    if (!d) return false;
    bool a1 = false, a2 = false;
    const bool ok1 = component_calls::IsActive(ComponentAt(d, g_offMoveCue), a1);
    const bool ok2 = component_calls::IsActive(ComponentAt(d, g_offCue), a2);
    ok = ok1 || ok2;
    return a1 || a2;
}

bool ReadActiveDish(int32_t index, bool& out) {
    void* gm = Gamemode();
    if (!gm || g_offActiveDishes < 0) return false;
    auto* a = reinterpret_cast<TArrayView*>(reinterpret_cast<uint8_t*>(gm) + g_offActiveDishes);
    if (!a->data || index < 0 || index >= a->num || a->num > 64) return false;
    out = a->data[index] != 0;
    return true;
}

bool WriteActiveDish(int32_t index, bool active) {
    void* gm = Gamemode();
    if (!gm || g_offActiveDishes < 0) return false;
    auto* a = reinterpret_cast<TArrayView*>(reinterpret_cast<uint8_t*>(gm) + g_offActiveDishes);
    if (!a->data || index < 0 || index >= a->num || a->num > 64) return false;
    a->data[index] = active ? 1 : 0;
    return true;
}

bool WriteCalibration(int32_t index, float v) {
    if (!g_l4Resolved) return false;
    void* d = DishByIndex(index);
    if (!d) return false;
    *reinterpret_cast<float*>(reinterpret_cast<uint8_t*>(d) + g_offCalibration) = v;
    return true;
}

void* HitComponent(int32_t index) {
    if (!g_l4Resolved) return nullptr;
    void* d = DishByIndex(index);
    return d ? ComponentAt(d, g_offAxisZ) : nullptr;
}

std::wstring TechName(int32_t index) {
    if (!g_l4Resolved) return L"?";
    void* d = DishByIndex(index);
    if (!d) return L"?";
    // FString = {wchar_t* data, int32 num, int32 max}; num includes the NUL.
    const auto* s = reinterpret_cast<const TArrayView*>(
        reinterpret_cast<uint8_t*>(d) + g_offTechName);
    if (!s->data || s->num <= 1 || s->num > 128) return L"?";
    return std::wstring(reinterpret_cast<const wchar_t*>(s->data),
                        static_cast<size_t>(s->num - 1));
}

bool ReadHashDigest(HashDigest& out) {
    out = HashDigest{};
    ResolvePass();
    TArrayView* a = Dishs();
    if (!a || g_offHashcode < 0 || a->num < 0 || a->num > 64) return false;
    uint64_t h = 0xcbf29ce484222325ull;
    const auto mix = [&h](uint8_t byte) { h ^= byte; h *= 0x100000001b3ull; };
    const auto mix32 = [&mix](int32_t v) {
        for (int k = 0; k < 4; ++k) mix(static_cast<uint8_t>(static_cast<uint32_t>(v) >> (8 * k)));
    };
    for (int32_t i = 0; i < a->num; ++i) {
        void* d = DishAt(a, i);
        // Each entry mixes its length first, so the concatenation of two codes cannot collide with
        // a different split of the same characters. A dead entry mixes -1, and a code longer than
        // the bound mixes -2 and is not counted as filled, so neither reads as an empty dish.
        const auto* s = d ? reinterpret_cast<const TArrayView*>(reinterpret_cast<uint8_t*>(d) + g_offHashcode)
                          : nullptr;
        int32_t len = -1;
        if (d) len = (!s || !s->data || s->num <= 1) ? 0 : (s->num > 4096 ? -2 : s->num - 1);
        mix32(len);
        if (len <= 0) continue;
        const auto* w = reinterpret_cast<const wchar_t*>(s->data);
        for (int32_t c = 0; c < len; ++c) {
            mix(static_cast<uint8_t>(w[c] & 0xFF));
            mix(static_cast<uint8_t>((w[c] >> 8) & 0xFF));
        }
        ++out.filled;
    }
    out.digest = h;
    out.dishes = a->num;
    return true;
}

bool ReadHashcode(int32_t index, std::wstring& out) {
    out.clear();
    ResolvePass();
    void* d = DishByIndex(index);
    if (!d || g_offHashcode < 0) return false;
    const auto* s = reinterpret_cast<const TArrayView*>(reinterpret_cast<uint8_t*>(d) + g_offHashcode);
    if (!s->data || s->num <= 1) return true;
    if (s->num - 1 > kMaxHashcodeChars) return false;
    out.assign(reinterpret_cast<const wchar_t*>(s->data), static_cast<size_t>(s->num - 1));
    return true;
}

bool WriteHashcode(int32_t index, const std::wstring& code) {
    ResolvePass();
    void* d = DishByIndex(index);
    if (!d || g_offHashcode < 0 || code.size() > static_cast<size_t>(kMaxHashcodeChars)) return false;
    return ue_wrap::field_io::WriteFStringField(d, g_offHashcode, code);
}

int32_t IndexOf(void* dish) {
    ResolvePass();
    TArrayView* a = Dishs();
    if (!dish || !a || a->num < 0 || a->num > 64) return -1;
    for (int32_t i = 0; i < a->num; ++i)
        if (reinterpret_cast<void**>(a->data)[i] == dish) return i;
    return -1;
}

bool EnsureServerResolved() {
    ResolvePass();
    return g_offIndex >= 0 && g_offServer >= 0 && g_offServerKey >= 0;
}

int32_t ReadIndex(void* dish) {
    if (!dish || g_offIndex < 0) return -1;
    return *reinterpret_cast<const int32_t*>(static_cast<const uint8_t*>(dish) + g_offIndex);
}

void* ReadServerBox(void* dish) {
    if (!dish || g_offServer < 0) return nullptr;
    return *reinterpret_cast<void* const*>(static_cast<const uint8_t*>(dish) + g_offServer);
}

std::wstring ReadServerKey(void* dish) {
    if (!dish || g_offServerKey < 0) return std::wstring();
    return R::ToString(*reinterpret_cast<const R::FName*>(static_cast<const uint8_t*>(dish) + g_offServerKey));
}

bool CallRespawnServer(void* dish) {
    void* fn = dish ? R::FindDispatchFunctionCached(R::ClassOf(dish), L"respawnServer") : nullptr;
    return fn && CallNoArg(dish, fn);
}

bool CallCheckFordDishes() {
    void* gm = Gamemode();
    void* fn = gm ? R::FindDispatchFunctionCached(R::ClassOf(gm), L"checkFordDishes") : nullptr;
    return fn && CallNoArg(gm, fn);
}

bool CallGenerteHashcode(int32_t index) {
    void* d = DishByIndex(index);
    void* fn = d ? R::FindDispatchFunctionCached(R::ClassOf(d), L"generteHashcode") : nullptr;
    return fn && CallNoArg(d, fn);
}

bool CallSetPrec() {
    void* gm = Gamemode();
    void* fn = gm ? R::FindDispatchFunctionCached(R::ClassOf(gm), kSetPrec) : nullptr;
    return fn && CallNoArg(gm, fn);
}

void* DisherInstance() {
    ResolvePass();
    return SingletonOf(object_index::ClassByName(L"ticker_disher_C"), L"ticker_disher_C", g_disherCache);
}

bool ParkDisher(void* inst) {
    // K2_ClearTimer(Object, FunctionName="do") -- the exact inverse of the blueprint's one-shot
    // K2_SetTimerDelegate({self, do}) arm, the same shape space_renderer's KillClientSpawnTimer
    // uses.
    return kismet_timer::Clear(inst, L"do");
}

bool RestoreDisher(void* inst) {
    // ReceiveBeginPlay is the native initializer, and re-firing it is safe. Its bytecode runs the
    // parent BeginPlay, gates on the gamemode, then binds a delegate to this object's `do` and
    // arms a one-shot K2_SetTimerDelegate for a random 1800-3600 s. Nothing spawns, `do` itself is
    // never called, and the engine keys a dynamic timer by object and function name, so a second
    // arm re-arms that timer instead of stacking another.
    void* fn = inst ? R::FindDispatchFunctionCached(R::ClassOf(inst), L"ReceiveBeginPlay") : nullptr;
    return fn && CallNoArg(inst, fn);
}

}  // namespace ue_wrap::dish
