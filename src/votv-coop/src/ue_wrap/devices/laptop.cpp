// ue_wrap/devices/laptop.cpp -- see ue_wrap/devices/laptop.h. Offsets resolved live via reflection when the class_ready
// group is ready and dropped when it is unlisted; the Alpha 0.9.0-n fallbacks come from the CXX header dump.

#include "ue_wrap/devices/laptop.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/class_ready.h"
#include "ue_wrap/core/component_calls.h"
#include "ue_wrap/core/field_io.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/world/world_singleton.h"

#include <cstring>

namespace ue_wrap::laptop {
namespace {

namespace R = reflection;

// Field IO lives in ue_wrap/core/field_io, shared with floppybox -- one implementation, and the
// free-what-we-replaced doctrine is documented there.
using field_io::FStringView;
using field_io::TArrayView;
using field_io::WriteFStringField;
using field_io::ReadFStringArrayField;
using field_io::WriteFStringArrayField;
using field_io::ReadInt32ArrayField;
using field_io::WriteInt32ArrayField;

// ---- resolved state ----
class_ready::Group* g_group = nullptr;
int32_t g_offPowered = -1, g_offIsOpened = -1, g_offAnim = -1;
int32_t g_offReadWrites = -1, g_offFloppyData = -1;
int32_t g_offWidget = -1;
// The buffer fields.
int32_t g_offFloppyBuffer = -1;     // laptop.floppyBuffer (TArray<FString>)
int32_t g_offFloppyBufUids = -1;    // laptop.floppyBufferUIDs (TArray<int32>)
int32_t g_offFloppyProcess = -1;   // laptop.floppyProcess (bool): the slot timeline is moving a disc
int32_t g_offBeginplayTurnOn = -1;  // laptop.beginplayTurnOn (bool)
int32_t g_offInstantHit = -1, g_offStartup = -1;  // laptop.instantHit (bool) and laptop.startup (its sound component)

// The widget seam is resolved from the widget and its rows where they are used: an instance's class
// is loaded by construction, so nothing waits on a widget class by name, and its verbs go through
// the dispatch cache, which climbs to the declaring class (RemoveFromParent is UWidget's).
R::InstanceOffset g_widgetBufferSlots{L"bufferSlots"};  // ui_laptop.bufferSlots (TArray<UUserWidget*>)
R::InstanceOffset g_widgetNearestActor{L"nearestActor"};  // ui_laptop.nearestActor (AActor*)
R::InstanceOffset g_childActor{L"ChildActor"};            // UChildActorComponent.ChildActor

constexpr const wchar_t* kPartComponents[kPartCount] = {L"pcpart_block", L"pcpart_keyboard", L"pcpart_mouse",
                                                        L"pcpart_speakerR", L"pcpart_zip"};
R::InstanceOffset g_partOffsets[kPartCount] = {
    R::InstanceOffset{kPartComponents[0]}, R::InstanceOffset{kPartComponents[1]},
    R::InstanceOffset{kPartComponents[2]}, R::InstanceOffset{kPartComponents[3]},
    R::InstanceOffset{kPartComponents[4]}};

// The live object `owner`'s property at `off` points to, or null.
void* LiveAt(void* owner, int32_t off) {
    if (off < 0) return nullptr;
    void* const o = *reinterpret_cast<void* const*>(reinterpret_cast<const uint8_t*>(owner) + off);
    return (o && R::IsLive(o)) ? o : nullptr;
}

void* WidgetOf(void* inst) {
    if (g_offWidget < 0) return nullptr;
    return *reinterpret_cast<void* const*>(
        reinterpret_cast<const uint8_t*>(inst) + g_offWidget);
}

bool CallWidgetUpdFloppy(void* inst) {
    void* widget = WidgetOf(inst);
    return widget && component_calls::CallParamlessNamed(widget, L"updFloppy");
}

// laptop_C is loaded, and again each time it is listed anew (class_ready).
bool OnReady(void*, void* const* classes) {
    void* const cls = classes[0];
    struct Row { const wchar_t* name; int32_t* slot; int32_t fallback; };
    const Row rows[] = {
        { L"powered",          &g_offPowered,     0x42B },
        { L"isOpened",         &g_offIsOpened,    0x418 },
        { L"Anim",             &g_offAnim,        0x42A },
        { L"floppyReadwrites", &g_offReadWrites,  0x4E8 },
        { L"floppyData",       &g_offFloppyData,  0x458 },
        { L"Widget",           &g_offWidget,      0x420 },
    };
    for (const Row& r : rows) {
        *r.slot = R::FindPropertyOffset(cls, r.name);
        if (*r.slot < 0) {
            UE_LOGW("laptop: offset '%ls' not found -- fallback 0x%X", r.name, r.fallback);
            *r.slot = r.fallback;
        }
    }
    // The buffer fields.
    g_offFloppyBuffer  = R::FindPropertyOffset(cls, L"floppyBuffer");
    g_offFloppyBufUids = R::FindPropertyOffset(cls, L"floppyBufferUIDs");
    if (g_offFloppyBuffer < 0)  { UE_LOGW("laptop: floppyBuffer offset -- fallback 0x4B8"); g_offFloppyBuffer = 0x4B8; }
    if (g_offFloppyBufUids < 0) { UE_LOGW("laptop: floppyBufferUIDs offset -- fallback 0x4D8"); g_offFloppyBufUids = 0x4D8; }
    // No fallback: a busy flag read from a guessed offset would answer for a field it is not.
    g_offFloppyProcess = R::FindPropertyOffset(cls, L"floppyProcess");
    if (g_offFloppyProcess < 0) UE_LOGW("laptop: floppyProcess not found -- the slot reads as never busy");
    g_offBeginplayTurnOn = R::FindPropertyOffset(cls, L"beginplayTurnOn");
    if (g_offBeginplayTurnOn < 0) UE_LOGW("laptop: beginplayTurnOn not found -- it reads as unknown");
    // No fallbacks: these two are written, and a guessed offset would write a field it is not.
    g_offInstantHit = R::FindPropertyOffset(cls, L"instantHit");
    g_offStartup = R::FindPropertyOffset(cls, L"startup");
    if (g_offInstantHit < 0 || g_offStartup < 0)
        UE_LOGW("laptop: instantHit or startup not found -- a chain cannot be shortened");

    UE_LOGI("laptop: resolved (isOpened=0x%X floppyData=0x%X readWrites=0x%X)",
            g_offIsOpened, g_offFloppyData, g_offReadWrites);
    return true;
}

// Drops every offset the listing gave (the fallbacks included: a new listing takes its own).
void OnGone(void*) {
    g_offPowered = g_offIsOpened = g_offAnim = -1;
    g_offReadWrites = g_offFloppyData = g_offWidget = -1;
    g_offFloppyBuffer = g_offFloppyBufUids = g_offFloppyProcess = g_offBeginplayTurnOn = -1;
    g_offInstantHit = g_offStartup = -1;
}

}  // namespace

bool EnsureResolved() {
    if (!g_group) {
        static const wchar_t* const kNames[] = {L"laptop_C"};
        g_group = class_ready::Watch(kNames, 1, &OnReady, &OnGone, nullptr);
    }
    return class_ready::IsReady(g_group);
}
void* Instance() {
    if (!class_ready::IsReady(g_group)) return nullptr;
    return world_singleton::Find(L"laptop_C");
}

const wchar_t* PartComponent(int i) { return (i >= 0 && i < kPartCount) ? kPartComponents[i] : L""; }

void* PartOf(void* laptop, int i) {
    if (!laptop || i < 0 || i >= kPartCount) return nullptr;
    void* const comp = LiveAt(laptop, g_partOffsets[i].Of(laptop));
    return comp ? LiveAt(comp, g_childActor.Of(comp)) : nullptr;
}

bool CallResetParts(void* laptop) {
    return laptop && component_calls::CallParamlessNamed(laptop, L"setPcPartsDefaults");
}

void* TerminalInUse() {
    void* l = Instance();
    void* widget = l ? WidgetOf(l) : nullptr;
    const int32_t off = (widget && R::IsLive(widget)) ? g_widgetNearestActor.Of(widget) : -1;
    if (off < 0) return nullptr;
    void* a = *reinterpret_cast<void* const*>(reinterpret_cast<const uint8_t*>(widget) + off);
    return (a && R::IsLive(a)) ? a : nullptr;
}

bool FloppyBusy() {
    void* l = Instance();
    if (!l || g_offFloppyProcess < 0) return false;
    return *(reinterpret_cast<const uint8_t*>(l) + g_offFloppyProcess) != 0;
}

bool ReadPowerOf(void* laptop, PowerState& out) {
    if (!laptop || !class_ready::IsReady(g_group)) return false;
    const uint8_t* p = reinterpret_cast<const uint8_t*>(laptop);
    out.powered  = p[g_offPowered]  != 0;
    out.isOpened = p[g_offIsOpened] != 0;
    out.anim     = p[g_offAnim]     != 0;
    out.beginplayTurnOn = g_offBeginplayTurnOn < 0 ? -1 : (p[g_offBeginplayTurnOn] != 0 ? 1 : 0);
    return true;
}

bool ReadPower(PowerState& out) { return ReadPowerOf(Instance(), out); }

bool CallInsertDisc(void* disc) {
    void* l = Instance();
    void* cls = l ? R::ClassOf(l) : nullptr;
    void* fn = cls ? R::FindDispatchFunctionCached(cls, L"processFloppy") : nullptr;
    const int32_t offHitbox = cls ? R::FindPropertyOffset(cls, L"floppyHitbox") : -1;
    if (!fn || offHitbox < 0 || !disc) return false;
    void* hitbox = *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(l) + offHitbox);
    if (!hitbox) return false;
    ParamFrame f(fn);
    return f.valid() && f.Set<void*>(L"slot", hitbox) && f.Set<void*>(L"player", nullptr) &&
           f.Set<void*>(L"manual", disc) && f.Set<bool>(L"errorNotif", false) && Call(l, f);
}

bool CallEjectDisc() {
    void* l = Instance();
    void* fn = l ? R::FindDispatchFunctionCached(R::ClassOf(l), L"ejectFloppy") : nullptr;
    if (!fn) return false;
    ParamFrame f(fn);
    return f.valid() && Call(l, f);
}

bool SkipChainWait(void* laptop) {
    if (!laptop || !class_ready::IsReady(g_group) || g_offInstantHit < 0 || g_offStartup < 0) return false;
    uint8_t* p = reinterpret_cast<uint8_t*>(laptop);
    p[g_offInstantHit] = 1;
    void* startup = *reinterpret_cast<void**>(p + g_offStartup);
    if (startup && R::IsLive(startup)) component_calls::CallParamlessNamed(startup, L"Deactivate");
    return true;
}

// ---- the file-buffer quad --------------------------------------------------

bool ReadQuad(BufferQuad& out) {
    void* l = Instance();
    if (!l) return false;
    const uint8_t* p = reinterpret_cast<const uint8_t*>(l);
    out.data       = ReadFStringArrayField(l, g_offFloppyData);
    out.buffer     = ReadFStringArrayField(l, g_offFloppyBuffer);
    out.bufferUids = ReadInt32ArrayField(l, g_offFloppyBufUids);
    out.readWrites = *reinterpret_cast<const int32_t*>(p + g_offReadWrites);
    return true;
}

bool ReadQuadInts(int32_t& fdNum, int32_t& fbNum, int32_t& uidNum, int32_t& rw) {
    void* l = Instance();
    if (!l) return false;
    const uint8_t* p = reinterpret_cast<const uint8_t*>(l);
    auto num = [&](int32_t off) -> int32_t {
        if (off < 0) return 0;
        const auto* v = reinterpret_cast<const TArrayView*>(p + off);
        return (v->data && v->num > 0) ? v->num : 0;
    };
    fdNum  = num(g_offFloppyData);
    fbNum  = num(g_offFloppyBuffer);
    uidNum = num(g_offFloppyBufUids);
    rw = *reinterpret_cast<const int32_t*>(p + g_offReadWrites);
    return true;
}

bool WriteQuadAndRebuild(const BufferQuad& in) {
    void* l = Instance();
    if (!l) return false;
    uint8_t* p = reinterpret_cast<uint8_t*>(l);
    bool wrote = true;
    wrote &= WriteFStringArrayField(l, g_offFloppyData, in.data);
    wrote &= WriteFStringArrayField(l, g_offFloppyBuffer, in.buffer);
    wrote &= WriteInt32ArrayField(l, g_offFloppyBufUids, in.bufferUids);
    *reinterpret_cast<int32_t*>(p + g_offReadWrites) = in.readWrites;
    if (!wrote)
        UE_LOGW("laptop: quad apply PARTIAL (an array mint failed) -- widget rebuilds "
                "from the actual fields; the next canonical re-converges");

    void* widget = WidgetOf(l);
    const int32_t slotsOff = g_widgetBufferSlots.Of(widget);
    if (slotsOff < 0 || !R::FindDispatchFunctionCached(R::ClassOf(widget), L"genFloppyBuffer")) {
        UE_LOGW("laptop: quad fields written but widget rebuild unreachable");
        return false;
    }
    // Teardown: RemoveFromParent each bufferSlots row (native removeBuffer
    // per-row semantics, measured @166-311) then num=0 (buffer kept for the
    // engine's Array_Add reuse -- no free, elements are engine-owned widgets).
    auto* slots = reinterpret_cast<TArrayView*>(reinterpret_cast<uint8_t*>(widget) + slotsOff);
    if (slots->data && slots->num > 0 && slots->num <= 4096) {
        for (int32_t i = 0; i < slots->num; ++i) {
            void* row = *reinterpret_cast<void* const*>(slots->data + i * 8);
            if (!row || !R::IsLive(row)) continue;
            component_calls::CallParamlessNamed(row, L"RemoveFromParent");
        }
    }
    slots->num = 0;
    // Rebuild: the native loadData recipe (genFloppyBuffer + updFloppy).
    component_calls::CallParamlessNamed(widget, L"genFloppyBuffer");
    CallWidgetUpdFloppy(l);
    return true;
}

}  // namespace ue_wrap::laptop
