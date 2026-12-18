// ue_wrap/devices/floppy_slot.cpp -- see ue_wrap/devices/floppy_slot.h.

#include "ue_wrap/devices/floppy_slot.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/class_ready.h"
#include "ue_wrap/core/component_calls.h"
#include "ue_wrap/core/field_io.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine_component.h"  // SetStaticMesh
#include "ue_wrap/facts/function_row.h"

#include <chrono>

namespace ue_wrap::floppy_slot {

// The slots' overlap entries: the BeginOverlap delegates a device binds on the hitbox feeding its slot.
UE_FACT_FN(kRowLaptopFloppyHitbox, "floppy_slot", L"laptop_C",
           L"BndEvt__laptop_floppyHitbox_K2Node_ComponentBoundEvent_1_ComponentBeginOverlapSignature__DelegateSignature",
           Declared);
UE_FACT_FN(kRowLaptopZipHitbox, "floppy_slot", L"laptop_C",
           L"BndEvt__laptop_zipHitbox_K2Node_ComponentBoundEvent_0_ComponentBeginOverlapSignature__DelegateSignature",
           Declared);
UE_FACT_FN(kRowServerBoxBox, "floppy_slot", L"serverBox_C",
           L"BndEvt__serverBox_Box_K2Node_ComponentBoundEvent_0_ComponentBeginOverlapSignature__DelegateSignature",
           Declared);

namespace {

namespace R = reflection;

using field_io::FStringView;
using field_io::TArrayView;
using field_io::ReadFStringAt;
using field_io::WriteFStringField;
using field_io::ReadFStringArrayField;
using field_io::WriteFStringArrayField;

uint64_t NowMs() {
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count());
}

// A garbage TArray/FString header must never drive a loop or a read: both counts below are
// element counts the engine wrote, and anything outside this is not one.
constexpr int32_t kMaxCount = 200000;

// How many passes a delegate name gets before the resolver stops asking. Each miss is a full
// object-array walk with no cache, so a name this build does not have must not be asked forever.
constexpr int kMaxOverlapTries = 30;

// One device class's slot. `hasZip` and `hasNametype` say which members the CLASS declares, so
// an absent member is a fact about the game's class and an unresolved one is a fact about our
// resolve -- the two never look alike. There are no offset fallbacks: a member that does not
// resolve means this is not the class the wrapper was written against, and a guessed offset
// would write into whatever now lives there.
struct Desc {
    const wchar_t* className;
    bool           hasZip;
    bool           hasNametype;
    bool           refreshWidget;  // laptop: Widget -> ui_laptop.updFloppy
    bool           refreshMesh;    // box: floppyMesh -> lib_C::floppyFromType + SetStaticMesh
    // The BeginOverlap delegates on the hitboxes that feed the slot, null-terminated. The names
    // carry the K2Node_ segment the decompiler's rendering drops; without it FindFunction misses.
    const facts::Function* overlapRows[kMaxSlotOverlapEntries + 1];

    int32_t offType       = -1;
    int32_t offReadWrites = -1;
    int32_t offData       = -1;
    int32_t offObjectData = -1;
    int32_t offZip        = -1;
    int32_t offNametype   = -1;
    int32_t offWidget     = -1;
    int32_t offMesh       = -1;

    class_ready::Group* group = nullptr;  // the kind's class, watched once

    facts::Resolved fnOverlap[kMaxSlotOverlapEntries] = {};
    size_t   overlapCount     = 0;
    bool     overlapResolved  = false;
    bool     overlapGaveUp    = false;
    int      overlapTries     = 0;
    uint64_t overlapNextTryMs = 0;
};

Desc g_desc[kDeviceKindCount] = {
    { L"laptop_C",    /*zip*/ true,  /*nametype*/ true,  /*widget*/ true,  /*mesh*/ false,
      { &kRowLaptopFloppyHitbox, &kRowLaptopZipHitbox, nullptr } },
    { L"serverBox_C", /*zip*/ false, /*nametype*/ false, /*widget*/ false, /*mesh*/ true,
      { &kRowServerBoxBox, nullptr, nullptr } },
};

bool Ready(const Desc& d) { return class_ready::IsReady(d.group); }

Desc* DescOf(DeviceKind kind) {
    const auto i = static_cast<uint8_t>(kind);
    return i < kDeviceKindCount ? &g_desc[i] : nullptr;
}

// ---- the box's mesh swap ---------------------------------------------------------------------
//
// lib_C::floppyFromType(type, getMesh, getType, __WorldContext, out class, out staticMeshes,
// out typeName) indexes a seven-entry mesh list, so a type is a valid index or it is not a type.

void*    g_libCls = nullptr;
void*    g_libCdo = nullptr;   // read by the first MeshForType that needs it, dropped with the class
void*    g_fnFloppyFromType = nullptr;
class_ready::Group* g_libGroup = nullptr;

// lib_C is loaded, and again each time it is listed anew (class_ready). The class's default object is not read here (its birth
// may not have drained): MeshForType takes it from the index on first use. Refused when the verb is missing: a box's mesh is
// not swapped for this listing.
bool OnLibReady(void*, void* const* classes) {
    void* const libCls = classes[0];
    g_libCls = libCls;
    g_fnFloppyFromType = R::FindFunction(libCls, L"floppyFromType");
    if (g_fnFloppyFromType) {
        UE_LOGI("floppy_slot: lib_C resolved (floppyFromType=%p)", g_fnFloppyFromType);
        return true;
    }
    UE_LOGW("floppy_slot: lib_C incomplete (floppyFromType=0) -- a box's mesh is not swapped for this listing");
    return false;
}

void OnLibGone(void*) {
    g_libCls = g_libCdo = nullptr;
    g_fnFloppyFromType = nullptr;
}

bool EnsureLib() {
    if (!g_libGroup) {
        static const wchar_t* const kNames[] = {L"lib_C"};
        g_libGroup = class_ready::Watch(kNames, 1, &OnLibReady, &OnLibGone, nullptr);
    }
    return class_ready::IsReady(g_libGroup);
}

// The mesh the game would show for this slot type. False when we could not ASK -- which is not the
// same answer as "no mesh", and telling them apart is the difference between a box that renders
// empty because it is and one that renders empty because a resolve failed while it holds a disc.
bool MeshForType(void* worldContext, int32_t type, void*& out) {
    // An empty slot shows no mesh. floppyFromType would answer the same, by indexing its list out
    // of range -- which is the game's own array-bounds warning, once per box, on every join.
    if (type < 0) { out = nullptr; return true; }
    if (!EnsureLib()) return false;
    if (!g_libCdo) g_libCdo = object_index::DefaultObjectOf(g_libCls);
    if (!g_libCdo) return false;
    ParamFrame f(g_fnFloppyFromType);
    if (!f.valid()) return false;
    const bool getMesh = true, getType = false;
    if (!f.Set(L"type", type) || !f.Set(L"getMesh", getMesh) || !f.Set(L"getType", getType) ||
        !f.Set(L"__WorldContext", worldContext))
        return false;
    if (!Call(g_libCdo, f)) return false;
    out = f.Get<void*>(L"staticMeshes");
    return true;
}

// Refresh whatever the device shows for its slot. The laptop's widget redraws itself; the box
// has no refresh verb of its own, so the mesh is swapped here exactly as insertFloppy and
// ejectFloppy do it.
bool Refresh(const Desc& d, void* device, int32_t type) {
    bool done = true;
    if (d.refreshWidget && d.offWidget >= 0) {
        // updFloppy is looked up on the widget's own class, which is loaded by construction.
        void* widget = *reinterpret_cast<void* const*>(
            reinterpret_cast<const uint8_t*>(device) + d.offWidget);
        if (widget) component_calls::CallParamlessNamed(widget, L"updFloppy");
    }
    if (d.refreshMesh && d.offMesh >= 0) {
        void* comp = *reinterpret_cast<void* const*>(
            reinterpret_cast<const uint8_t*>(device) + d.offMesh);
        void* mesh = nullptr;
        if (!comp) done = false;
        else if (!MeshForType(device, type, mesh)) done = false;
        // An empty slot shows nothing, and that is a call in its own right: SetStaticMesh
        // refuses a null mesh, so the empty case says what it means instead.
        else if (mesh) engine::SetStaticMesh(comp, mesh);
        else           engine::ClearStaticMesh(comp);
    }
    return done;
}

// ---- the digest ------------------------------------------------------------------------------

constexpr uint64_t kFnvOffset = 1469598103934665603ull;
constexpr uint64_t kFnvPrime  = 1099511628211ull;

void Mix(uint64_t& h, const void* p, size_t n) {
    const auto* b = static_cast<const uint8_t*>(p);
    for (size_t i = 0; i < n; ++i) { h ^= b[i]; h *= kFnvPrime; }
}

// An FString's own bytes, straight out of its header -- no wstring minted.
void MixFString(uint64_t& h, const void* base, int32_t off) {
    if (off < 0) return;
    const auto* v = reinterpret_cast<const FStringView*>(
        reinterpret_cast<const uint8_t*>(base) + off);
    const int32_t n = (v->data && v->num > 0 && v->num <= kMaxCount) ? v->num : 0;
    Mix(h, &n, sizeof(n));
    if (n > 0) Mix(h, v->data, static_cast<size_t>(n) * sizeof(wchar_t));
}

}  // namespace

namespace {

// One device class's group (class_ready), `ctx` the Desc of that class: ready when it is loaded, and again each time it is
// listed anew. A member a loaded class lacks does not appear later, so the slot stays off for that listing.
bool OnKindReady(void* ctx, void* const* classes) {
    Desc* const d = static_cast<Desc*>(ctx);
    void* const cls = classes[0];
    d->offZip = d->offNametype = d->offWidget = d->offMesh = -1;
    d->offType       = R::FindPropertyOffset(cls, L"floppyType");
    d->offReadWrites = R::FindPropertyOffset(cls, L"floppyReadwrites");
    d->offData       = R::FindPropertyOffset(cls, L"floppyData");
    d->offObjectData = R::FindPropertyOffset(cls, L"floppyObjectData");
    if (d->hasZip)      d->offZip      = R::FindPropertyOffset(cls, L"zip");
    if (d->hasNametype) d->offNametype = R::FindPropertyOffset(cls, L"floppyNametype");
    if (d->refreshWidget) d->offWidget = R::FindPropertyOffset(cls, L"Widget");
    if (d->refreshMesh) d->offMesh = R::FindPropertyOffset(cls, L"floppyMesh");

    const bool ok = d->offType >= 0 && d->offReadWrites >= 0 && d->offData >= 0 &&
                    d->offObjectData >= 0 && (!d->hasZip || d->offZip >= 0) &&
                    (!d->hasNametype || d->offNametype >= 0) &&
                    (!d->refreshWidget || d->offWidget >= 0) &&
                    (!d->refreshMesh || d->offMesh >= 0);
    if (!ok) {
        UE_LOGW("floppy_slot: %ls resolution incomplete (type=%d rw=%d data=%d json=%d zip=%d "
                "nametype=%d widget=%d mesh=%d) -- the slot stays off for this device",
                d->className, d->offType, d->offReadWrites, d->offData, d->offObjectData,
                d->offZip, d->offNametype, d->offWidget, d->offMesh);
        return false;
    }
    UE_LOGI("floppy_slot: %ls resolved (type=0x%X rw=0x%X data=0x%X json=0x%X)",
            d->className, d->offType, d->offReadWrites, d->offData, d->offObjectData);
    return true;
}

OverlapGoneFn g_overlapGone = nullptr;

// The class's own go: its offsets, and the overlap entries (UFunctions of that listing, and a name that never resolved
// gets its tries again). The holder of the entries' interceptors hears it after they are dropped.
void OnKindGone(void* ctx) {
    Desc* const d = static_cast<Desc*>(ctx);
    d->offType = d->offReadWrites = d->offData = d->offObjectData = -1;
    d->offZip = d->offNametype = d->offWidget = d->offMesh = -1;
    for (auto& fn : d->fnOverlap) fn = {};
    d->overlapCount = 0;
    d->overlapResolved = false;
    d->overlapGaveUp = false;
    d->overlapTries = 0;
    d->overlapNextTryMs = 0;
    if (g_overlapGone) g_overlapGone();
}

}  // namespace

void SetOverlapGoneFn(OverlapGoneFn fn) { g_overlapGone = fn; }

bool EnsureResolved(DeviceKind kind) {
    Desc* d = DescOf(kind);
    if (!d) return false;
    if (!d->group) {
        const wchar_t* const names[] = {d->className};
        d->group = class_ready::Watch(names, 1, &OnKindReady, &OnKindGone, d);
    }
    return Ready(*d);
}

size_t SlotOverlapEntryCount(DeviceKind kind) {
    const Desc* d = DescOf(kind);
    if (!d) return 0;
    size_t n = 0;
    while (n < kMaxSlotOverlapEntries && d->overlapRows[n]) ++n;
    return n;
}

size_t SlotOverlapEntries(DeviceKind kind, facts::Resolved out[], size_t cap) {
    Desc* d = DescOf(kind);
    if (!d || !out || cap == 0) return 0;
    if (!d->overlapResolved) {
        if (d->overlapGaveUp) return 0;
        const uint64_t now = NowMs();
        if (now < d->overlapNextTryMs) return 0;
        d->overlapNextTryMs = now + 1000;
        if (!EnsureResolved(kind)) return 0;   // the class is not ready: no world yet, or a member of it missing
        const size_t named = SlotOverlapEntryCount(kind);
        size_t found = 0;
        for (size_t i = 0; i < named; ++i)
            if (const facts::Resolved fn = facts::Resolve(*d->overlapRows[i])) d->fnOverlap[found++] = fn;
        if (found != named) {
            // Named and not found is a fact about THIS build, not about the device: the delegate's
            // name carries the component's name and the K2Node index the asset assigned it, so a
            // renamed hitbox silently unbinds the entry. A name that will never resolve is said once and
            // given up on, not asked for again on every tick.
            if (++d->overlapTries >= kMaxOverlapTries) {
                d->overlapGaveUp = true;
                UE_LOGE("floppy_slot: %ls resolved %zu of %zu overlap entries in %d tries -- GIVING "
                        "UP. An entry nobody holds is an unattended way into the slot.",
                        d->className, found, named, kMaxOverlapTries);
            }
            return 0;
        }
        d->overlapCount = found;
        d->overlapResolved = true;
        UE_LOGI("floppy_slot: %ls overlap entries resolved (%zu)", d->className, found);
    }
    const size_t n = d->overlapCount < cap ? d->overlapCount : cap;
    for (size_t i = 0; i < n; ++i) out[i] = d->fnOverlap[i];
    return n;
}

bool ReadScalars(DeviceKind kind, void* device, Scalars& out) {
    const Desc* d = DescOf(kind);
    if (!device || !d || !Ready(*d)) return false;
    const auto* p = reinterpret_cast<const uint8_t*>(device);
    out.floppyType = *reinterpret_cast<const int32_t*>(p + d->offType);
    out.readWrites = *reinterpret_cast<const int32_t*>(p + d->offReadWrites);
    out.zip        = d->offZip >= 0 && p[d->offZip] != 0;
    return true;
}

bool ReadContent(DeviceKind kind, void* device, Content& out) {
    const Desc* d = DescOf(kind);
    if (!device || !d || !Ready(*d)) return false;
    out.nametype   = d->offNametype >= 0 ? ReadFStringAt(device, d->offNametype) : std::wstring();
    out.objectData = ReadFStringAt(device, d->offObjectData);
    out.data       = ReadFStringArrayField(device, d->offData);
    // The row reader answers an empty vector both for an empty array and for one past the bound it
    // will read, and those two must never look alike here: the second published as the first would
    // tell every receiver to delete rows it has. Say we could not read it instead.
    const auto* arr = reinterpret_cast<const TArrayView*>(
        reinterpret_cast<const uint8_t*>(device) + d->offData);
    const int32_t rawRows = (arr->data && arr->num > 0 && arr->num <= kMaxCount) ? arr->num : 0;
    return !(rawRows > 0 && out.data.empty());
}

bool ReadDigest(DeviceKind kind, void* device, uint64_t& out, DigestScope scope) {
    const Desc* d = DescOf(kind);
    if (!device || !d || !Ready(*d)) return false;
    const auto* p = reinterpret_cast<const uint8_t*>(device);
    uint64_t h = kFnvOffset;
    Mix(h, p + d->offType, sizeof(int32_t));
    // An empty slot is a type, and its other fields are residue an eject left for its own deferred
    // spawn. Hashing them would raise an edge for a change nobody carries or applies: the eject's
    // own second phase clears floppyObjectData once it has read it -- floppyReadwrites it never
    // clears at all -- and a poll reading either would publish twice.
    if (*reinterpret_cast<const int32_t*>(p + d->offType) < 0) { out = h; return true; }
    if (d->offZip >= 0) Mix(h, p + d->offZip, 1);
    MixFString(h, device, d->offNametype);
    MixFString(h, device, d->offObjectData);
    if (scope == DigestScope::Occupancy) { out = h; return true; }
    Mix(h, p + d->offReadWrites, sizeof(int32_t));
    const auto* arr = reinterpret_cast<const TArrayView*>(p + d->offData);
    const int32_t rows = (arr->data && arr->num > 0 && arr->num <= kMaxCount) ? arr->num : 0;
    Mix(h, &rows, sizeof(rows));
    for (int32_t i = 0; i < rows; ++i)
        MixFString(h, arr->data, i * static_cast<int32_t>(sizeof(FStringView)));
    out = h;
    return true;
}

bool WriteSlot(DeviceKind kind, void* device, const Scalars& st, const Content& content) {
    const Desc* d = DescOf(kind);
    if (!device || !d || !Ready(*d)) return false;
    auto* p = reinterpret_cast<uint8_t*>(device);
    *reinterpret_cast<int32_t*>(p + d->offType)       = st.floppyType;
    *reinterpret_cast<int32_t*>(p + d->offReadWrites) = st.readWrites;
    if (d->offZip >= 0) p[d->offZip] = st.zip ? 1 : 0;
    if (d->offNametype >= 0) WriteFStringField(device, d->offNametype, content.nametype);
    WriteFStringField(device, d->offObjectData, content.objectData);
    WriteFStringArrayField(device, d->offData, content.data);
    // The fields are written either way; false says the LOOK of the device is still wrong, so a
    // caller that can come back should.
    return Refresh(*d, device, st.floppyType);
}

// Emptying a slot writes what the device's OWN eject writes at the moment it empties it, and
// nothing else. The eject is two-phase: it clears floppyType and floppyData, and about a second
// later, when the carrier's timeline finishes, the deferred spawn reads floppyReadwrites and
// floppyObjectData to rebuild the disc from. Zeroing those here as well destroys the second
// phase's inputs, and the disc comes back with no content under a freshly minted key. They are
// residue the next insert overwrites; the type is what every busy and eject gate reads.
bool ClearSlot(DeviceKind kind, void* device) {
    const Desc* d = DescOf(kind);
    if (!device || !d || !Ready(*d)) return false;
    auto* p = reinterpret_cast<uint8_t*>(device);
    *reinterpret_cast<int32_t*>(p + d->offType) = -1;
    WriteFStringArrayField(device, d->offData, {});
    return Refresh(*d, device, -1);
}

std::wstring ObjectDataKey(const std::wstring& json) {
    // The member is `key`, possibly with the struct's generated suffix; its value is a string.
    size_t at = json.find(L"\"key");
    if (at == std::wstring::npos) at = json.find(L"\"Key");
    if (at == std::wstring::npos) return std::wstring();
    at = json.find(L':', at);
    if (at == std::wstring::npos) return std::wstring();
    at = json.find_first_not_of(L" \t\r\n", at + 1);
    if (at == std::wstring::npos || json[at] != L'"') return std::wstring();
    const size_t end = json.find(L'"', at + 1);
    if (end == std::wstring::npos) return std::wstring();
    return json.substr(at + 1, end - at - 1);
}

}  // namespace ue_wrap::floppy_slot
