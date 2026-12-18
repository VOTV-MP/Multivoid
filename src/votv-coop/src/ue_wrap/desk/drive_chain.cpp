// ue_wrap/desk/drive_chain.cpp -- see ue_wrap/desk/drive_chain.h.

#include "ue_wrap/desk/drive_chain.h"

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/class_ready.h"
#include "ue_wrap/core/component_calls.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/desk/console_desk.h"
#include "ue_wrap/world/world_singleton.h"

#include <cstring>

namespace ue_wrap::drive_chain {
namespace {

namespace R  = ue_wrap::reflection;
namespace SD = ue_wrap::signal_dynamic;

// ---- class-level resolves (set by class_ready when each class loads, and again when it loads again) ----
void*   g_slotCls = nullptr;      // driveSlot_C
CachedObjRef g_driveCls;         // prop_drive_C, found again by DriveCls once its slot dies

int32_t g_offSlotDrive = -1;        // driveSlot_C::drive
int32_t g_offSlotDetached = -1;     // driveSlot_C::isRecentlyDetached (plain EX_Let bool)
int32_t g_offSlotPort = -1;         // driveSlot_C::drivePort (component ptr)
int32_t g_offDriveData = -1;        // prop_drive_C::data_0 (Fstruct_signalDataDynamic)
int32_t g_offDeskSlotPlay = -1;     // analogDScreenTest_C::obj_driveSlot_play
int32_t g_offDeskSlotComp = -1;     // analogDScreenTest_C::obj_driveSlot_comp

void* g_putDriveInFn = nullptr;     // driveSlot_C::putDriveIn(overlapped)
void* g_pulledOutFn = nullptr;      // driveSlot_C::drivePulledOut()
void* g_driveUpdFn = nullptr;       // prop_drive_C::upd()

bool g_resolved = false;

// The eraser, the rack and the port are reached through instances in hand, whose classes are loaded
// by construction: their fields from the instance's class, their verbs through the dispatch cache.
R::InstanceOffset g_eraserSlot{L"driveSLot_obj"};  // signalDriveEraser_C (typo'd in the BP)
R::InstanceOffset g_rackData{L"data"};             // prop_driveRack_C (TArray<row>, stride 0x70)
R::InstanceOffset g_rackHas{L"has"};               // prop_driveRack_C (TArray<bool>)

// ---- instance caches (slot, serial and world, validated per access) ----
CachedObjRef g_slots[kRoleCount];   // resolved slot ACTORS per role

// The drive prop's class: the held one while it lives, else one hash probe of the object index.
void* DriveCls() {
    if (!g_driveCls.Alive()) g_driveCls.Set(object_index::ClassByName(L"prop_drive_C"));
    return g_driveCls.Raw();
}

// UE TArray view {data @0, Num @8}.
uint8_t* ArrayAt(void* obj, int32_t off, int32_t& num) {
    auto* base = reinterpret_cast<uint8_t*>(obj) + off;
    num = *reinterpret_cast<int32_t*>(base + 8);
    return *reinterpret_cast<uint8_t**>(base);
}

// Says the chain resolved, once for each listing that completes it: the last of the three classes to arrive.
void Conclude() {
    const bool core = g_offSlotDrive >= 0 && g_offSlotDetached >= 0 && g_offSlotPort >= 0 &&
                      g_offDriveData >= 0 && g_offDeskSlotPlay >= 0 && g_offDeskSlotComp >= 0 &&
                      g_putDriveInFn && g_pulledOutFn && g_driveUpdFn;
    if (!core || g_resolved) return;
    g_resolved = true;
    UE_LOGI("drive_chain: resolved (slot.drive=0x%X det=0x%X port=0x%X data_0=0x%X "
            "deskPlay=0x%X deskComp=0x%X)",
            g_offSlotDrive, g_offSlotDetached, g_offSlotPort, g_offDriveData,
            g_offDeskSlotPlay, g_offDeskSlotComp);
}

// Each class's own callback (class_ready): called when it is loaded, and again each time it loads again.
void OnSlotLoaded(void*, void* slotCls) {
    g_resolved = false;
    g_slotCls = slotCls;
    g_offSlotDrive    = R::FindPropertyOffset(g_slotCls, L"drive");
    g_offSlotDetached = R::FindPropertyOffset(g_slotCls, L"isRecentlyDetached");
    g_offSlotPort     = R::FindPropertyOffset(g_slotCls, L"drivePort");
    g_putDriveInFn = R::FindFunction(g_slotCls, L"putDriveIn");
    g_pulledOutFn  = R::FindFunction(g_slotCls, L"drivePulledOut");
    if (g_offSlotDrive < 0 || g_offSlotDetached < 0 || g_offSlotPort < 0 || !g_putDriveInFn || !g_pulledOutFn)
        UE_LOGW("drive_chain: driveSlot_C incomplete (drive=%d det=%d port=%d putIn=%d pull=%d) -- the chain stays off",
                g_offSlotDrive, g_offSlotDetached, g_offSlotPort, g_putDriveInFn ? 1 : 0, g_pulledOutFn ? 1 : 0);
    Conclude();
}

void OnDriveLoaded(void*, void* driveCls) {
    g_resolved = false;
    g_driveCls.Set(driveCls);
    g_offDriveData = R::FindPropertyOffset(driveCls, L"data_0");
    g_driveUpdFn   = R::FindFunction(driveCls, L"upd");
    if (g_offDriveData < 0 || !g_driveUpdFn)
        UE_LOGW("drive_chain: prop_drive_C incomplete (data=%d upd=%d) -- the chain stays off", g_offDriveData,
                g_driveUpdFn ? 1 : 0);
    Conclude();
}

void OnDeskLoaded(void*, void* deskCls) {
    g_resolved = false;
    g_offDeskSlotPlay = R::FindPropertyOffset(deskCls, L"obj_driveSlot_play");
    g_offDeskSlotComp = R::FindPropertyOffset(deskCls, L"obj_driveSlot_comp");
    if (g_offDeskSlotPlay < 0 || g_offDeskSlotComp < 0)
        UE_LOGW("drive_chain: the desk's drive slots missing (play=%d comp=%d) -- the chain stays off",
                g_offDeskSlotPlay, g_offDeskSlotComp);
    Conclude();
}

}  // namespace

bool EnsureResolved() {
    if (g_resolved) return true;
    static bool s_asked = false;
    if (!s_asked)
        s_asked = class_ready::WhenLoaded(L"driveSlot_C", &OnSlotLoaded, nullptr) &&
                  class_ready::WhenLoaded(L"prop_drive_C", &OnDriveLoaded, nullptr) &&
                  class_ready::WhenLoaded(L"analogDScreenTest_C", &OnDeskLoaded, nullptr);
    return g_resolved;
}

bool IsDriveClass(void* cls) {
    void* const drive = DriveCls();
    if (!cls || !drive) return false;
    if (cls == drive) return true;
    void* base[1] = { drive };
    return R::IsDescendantOfAny(cls, base, 1);
}
bool IsRackClass(void* cls) { return cls && cls == object_index::ClassByName(L"prop_driveRack_C"); }
void* DriveClass() { return DriveCls(); }

void* SlotActor(int role) {
    if (!g_resolved || role < 0 || role >= kRoleCount) return nullptr;
    if (void* live = g_slots[role].Get()) return live;

    void* slot = nullptr;
    if (role == kRoleDeskPlay || role == kRoleDeskComp) {
        void* desk = ue_wrap::console_desk::Instance();
        if (desk) {
            const int32_t off = (role == kRoleDeskPlay) ? g_offDeskSlotPlay : g_offDeskSlotComp;
            slot = *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(desk) + off);
            if (slot && !R::IsLive(slot)) slot = nullptr;
        }
    } else if (void* eraser = world_singleton::Find(L"signalDriveEraser_C")) {  // the eraser's slot
        const int32_t off = g_eraserSlot.Of(eraser);
        if (off >= 0) {
            slot = *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(eraser) + off);
            if (slot && !R::IsLive(slot)) slot = nullptr;
        }
    }
    if (slot) g_slots[role].Set(slot);
    return slot;
}

int RoleOfSlotActor(void* slotActor) {
    if (!slotActor) return -1;
    for (int r = 0; r < kRoleCount; ++r) {
        if (g_slots[r].Raw() == slotActor) return r;  // pure cached compare (bracket-safe)
    }
    return -1;
}

void* SlotDrive(void* slotActor) {
    if (!slotActor || g_offSlotDrive < 0) return nullptr;
    void* d = *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(slotActor) + g_offSlotDrive);
    return (d && R::IsLive(d)) ? d : nullptr;
}

bool CallPutDriveIn(void* slotActor, void* driveActor) {
    if (!slotActor || !driveActor || !g_putDriveInFn) return false;
    ue_wrap::ParamFrame f(g_putDriveInFn);
    if (!f.valid()) return false;
    f.Set<void*>(L"overlapped", driveActor);
    return ue_wrap::Call(slotActor, f);
}

bool CallDrivePulledOut(void* slotActor) {
    if (!slotActor || !g_pulledOutFn) return false;
    ue_wrap::ParamFrame f(g_pulledOutFn);
    return f.valid() && ue_wrap::Call(slotActor, f);
}

void* Port(void* slotActor) {
    if (!slotActor || g_offSlotPort < 0) return nullptr;
    void* port = *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(slotActor) + g_offSlotPort);
    return (port && R::IsLive(port)) ? port : nullptr;
}

bool PortOverlaps(void* slotActor, void* actor) {
    void* port = Port(slotActor);
    if (!port || !actor || !R::IsLive(actor)) return false;
    // IsOverlappingActor is UPrimitiveComponent's; the dispatch cache climbs to it.
    void* const fn = R::FindDispatchFunctionCached(R::ClassOf(port), L"IsOverlappingActor");
    if (!fn) return false;
    ue_wrap::ParamFrame f(fn);
    if (!f.valid()) return false;
    f.Set<void*>(L"Other", actor);
    return ue_wrap::Call(port, f) && f.Get<bool>(L"ReturnValue");
}

bool ReadSlotLatch(void* slotActor, bool& recentlyDetached, int& portCollision) {
    if (!slotActor || g_offSlotDetached < 0) return false;
    recentlyDetached = *(reinterpret_cast<uint8_t*>(slotActor) + g_offSlotDetached) != 0;
    portCollision = -1;
    if (void* port = Port(slotActor)) {
        void* const fn = R::FindDispatchFunctionCached(R::ClassOf(port), L"GetCollisionEnabled");
        ue_wrap::ParamFrame f(fn);
        if (fn && f.valid() && ue_wrap::Call(port, f)) portCollision = f.Get<uint8_t>(L"ReturnValue");
    }
    return true;
}

bool WriteSlotLatch(void* slotActor, bool recentlyDetached) {
    if (!slotActor || g_offSlotDetached < 0) return false;
    *(reinterpret_cast<uint8_t*>(slotActor) + g_offSlotDetached) = recentlyDetached ? 1 : 0;
    return true;
}

void CompleteEjectLatch(void* slotActor, void* driveActor) {
    if (!slotActor || g_offSlotDetached < 0 || g_offSlotPort < 0) return;
    // Dead/absent drive -> the organic EndOverlap can never come; complete now.
    if (!PortOverlaps(slotActor, driveActor))
        *(reinterpret_cast<uint8_t*>(slotActor) + g_offSlotDetached) = 0;
}

bool ReadDriveRow(void* driveActor, SD::Row& out) {
    if (!driveActor || g_offDriveData < 0) return false;
    return SD::ReadStruct(reinterpret_cast<uint8_t*>(driveActor) + g_offDriveData, out);
}

bool WriteDriveRow(void* driveActor, const SD::Row& in) {
    if (!driveActor || g_offDriveData < 0) return false;
    return SD::WriteStructLive(reinterpret_cast<uint8_t*>(driveActor) + g_offDriveData, in);
}

bool CallDriveUpd(void* driveActor) {
    if (!driveActor || !g_driveUpdFn) return false;
    ue_wrap::ParamFrame f(g_driveUpdFn);
    return f.valid() && ue_wrap::Call(driveActor, f);
}

bool ReadRack(void* rackActor, RackRow out[kRackSlots], int& outNum) {
    outNum = 0;
    const int32_t offData = g_rackData.Of(rackActor), offHas = g_rackHas.Of(rackActor);
    if (offData < 0 || offHas < 0) return false;
    int32_t nData = 0, nHas = 0;
    uint8_t* data = ArrayAt(rackActor, offData, nData);
    uint8_t* has  = ArrayAt(rackActor, offHas, nHas);
    if (!data || !has || nData < 0 || nHas < 0) return false;
    const int n = (nData < nHas ? nData : nHas);
    outNum = n < kRackSlots ? n : kRackSlots;
    for (int i = 0; i < outNum; ++i) {
        out[i].has = has[i] != 0;
        if (!SD::ReadStruct(data + static_cast<size_t>(i) * SD::kStride, out[i].row))
            return false;
    }
    return true;
}

bool WriteRackRow(void* rackActor, int idx, const RackRow& in) {
    if (idx < 0 || idx >= kRackSlots) return false;
    const int32_t offData = g_rackData.Of(rackActor), offHas = g_rackHas.Of(rackActor);
    if (offData < 0 || offHas < 0) return false;
    int32_t nData = 0, nHas = 0;
    uint8_t* data = ArrayAt(rackActor, offData, nData);
    uint8_t* has  = ArrayAt(rackActor, offHas, nHas);
    if (!data || !has || idx >= nData || idx >= nHas) return false;
    static const SD::Row kEmpty{};
    if (!SD::WriteStructLive(data + static_cast<size_t>(idx) * SD::kStride,
                             in.has ? in.row : kEmpty))
        return false;
    has[idx] = in.has ? 1 : 0;
    return true;
}

bool CallRackGen(void* rackActor) {
    return component_calls::CallParamlessNamed(rackActor, L"gen");
}

}  // namespace ue_wrap::drive_chain
