// ue_wrap/actors/save_record.cpp -- see ue_wrap/actors/save_record.h.

#include "ue_wrap/actors/save_record.h"

#include "ue_wrap/actors/prop.h"
#include "ue_wrap/actors/container_inventory.h"   // PlaceNested: a carried container's contents get a slot here
#include "ue_wrap/actors/inventory.h"             // ResolveSaveSlot: the live save those slots are in
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/class_ready.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/fstring_utils.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/desk/signal_dynamic.h"
#include "ue_wrap/engine/engine_attach.h"   // IsActorRootBodyAtRest
#include "ue_wrap/engine/engine_physics.h"  // PutComponentToSleep

#include <cstring>
#include <unordered_map>

namespace ue_wrap::save_record {
namespace {

namespace R = ue_wrap::reflection;

// Fstruct_save FIELD layout (struct_save.hpp; raw size 0xF8, ARRAY STRIDE 0x100 -- see
// kSaveStride in the header). class@0 + transform@0x10 + key@0x40 + 11 groups.
constexpr int32_t kSave_class      = 0x00;
constexpr int32_t kSave_transform  = 0x10;
constexpr int32_t kSave_key        = 0x40;
constexpr int32_t kSave_bools      = 0x48;
constexpr int32_t kSave_floats     = 0x58;
constexpr int32_t kSave_ints       = 0x68;
constexpr int32_t kSave_strings    = 0x78;
constexpr int32_t kSave_signals    = 0x88;  // TArray<Fstruct_signalDataDynamic> (flat)
constexpr int32_t kSave_classes    = 0x98;
constexpr int32_t kSave_vectors    = 0xA8;
constexpr int32_t kSave_rotators   = 0xB8;
constexpr int32_t kSave_transforms = 0xC8;
constexpr int32_t kSave_bytes      = 0xD8;
constexpr int32_t kSave_names      = 0xE8;

std::wstring ReadFStringAt(const void* base, int32_t off) {
    R::FString s{};
    std::memcpy(&s, reinterpret_cast<const uint8_t*>(base) + off, sizeof(s));
    if (!PlausibleObjPtr(s.Data) || s.Num <= 1 || s.Num > 1000000) return {};
    return std::wstring(s.Data, static_cast<size_t>(s.Num - 1));  // Num includes the null term
}
std::wstring ReadClassNameAt(const void* base, int32_t off) {
    void* cls = nullptr;
    std::memcpy(&cls, reinterpret_cast<const uint8_t*>(base) + off, sizeof(void*));
    if (!PlausibleObjPtr(cls) || !R::IsLive(cls)) return {};
    return R::ToString(R::NameOf(cls));  // leaf name; re-resolved through class_resolve on apply
}
std::array<float, 10> ReadXformAt(const void* base, int32_t off) {
    ue_wrap::FTransform t{};
    std::memcpy(&t, reinterpret_cast<const uint8_t*>(base) + off, sizeof(t));  // 48 B
    return {t.RotX, t.RotY, t.RotZ, t.RotW, t.TX, t.TY, t.TZ, t.SX, t.SY, t.SZ};
}

// Read a TArray<Fstruct_mX> at `off` into a vector<vector<X>>: each Fstruct_mX (0x10) wraps a
// TArray<X> at +0; `perElem(elemPtr, innerVec)` appends one X.
template <class V, class F>
void ReadGroups(const void* save, int32_t off, int32_t elemSize, std::vector<V>& out, F perElem) {
    const Arr outer = ReadArr(save, off);
    out.reserve(static_cast<size_t>(outer.num));
    for (int32_t i = 0; i < outer.num; ++i) {
        const uint8_t* mx = outer.data + static_cast<size_t>(i) * kMxStride;
        const Arr inner = ReadArr(mx, 0);
        V group;
        group.reserve(static_cast<size_t>(inner.num));
        for (int32_t j = 0; j < inner.num; ++j)
            perElem(inner.data + static_cast<size_t>(j) * elemSize, group);
        out.push_back(std::move(group));
    }
}

// Resolve `leaf` through class_resolve under `load` and `family` (the record's own class is the caller's family; a `classes` leaf is a
// class the record merely refers to, bounded by the load root alone) and write the UClass (or null) at `dst`.
// Returns false ONLY when a non-empty name did not resolve, so WriteSaveRecord can count the misses
// and say them once per record rather than once per leaf: a crafted record's `classes` group is
// thousands of unknown names, and a line each turned the write into its own flood.
bool WriteClassField(void* dst, const std::wstring& leaf, ClassLoad load, const ue_wrap::class_resolve::Family& family) {
    void* cls = leaf.empty() ? nullptr
                : ue_wrap::class_resolve::ResolveClass(leaf.c_str(), family, load).cls;
    std::memcpy(dst, &cls, sizeof(void*));
    return cls || leaf.empty();
}

// Build the outer TArray<Fstruct_mX> for a value group (vector<vector<X>>): each Fstruct_mX
// (0x10) wraps a TArray<X> at +0; `writeOne(elemPtr, x)` writes one X into a zeroed slot.
template <class V, class F>
void WriteGroups(void* save, int32_t off, int32_t elemSize, const std::vector<V>& groups, F writeOne) {
    void* outer = AllocZeroed(groups.size(), kMxStride);
    if (!outer) { WriteArrHeader(save, off, nullptr, 0); return; }
    for (size_t i = 0; i < groups.size(); ++i) {
        const V& inner = groups[i];
        uint8_t* mx = reinterpret_cast<uint8_t*>(outer) + i * kMxStride;
        void* ib = AllocZeroed(inner.size(), static_cast<size_t>(elemSize));
        if (!ib) { WriteArrHeader(mx, 0, nullptr, 0); continue; }
        for (size_t j = 0; j < inner.size(); ++j)
            writeOne(reinterpret_cast<uint8_t*>(ib) + j * elemSize, inner[j]);
        WriteArrHeader(mx, 0, ib, static_cast<int32_t>(inner.size()));
    }
    WriteArrHeader(save, off, outer, static_cast<int32_t>(groups.size()));
}

}  // namespace

Arr ReadArr(const void* base, int32_t off) {
    Arr a;
    const uint8_t* p = reinterpret_cast<const uint8_t*>(base) + off;
    std::memcpy(&a.data, p, sizeof(void*));   // TArray::Data
    std::memcpy(&a.num, p + 8, 4);            // TArray::Num
    // Reject a garbage header: negative/huge Num, or a non-empty array whose Data pointer is
    // not a plausible heap pointer (walking it would deref wild memory + fault the GT tick).
    if (a.num < 0 || a.num > kMaxArr || (a.num > 0 && !PlausibleObjPtr(a.data))) {
        a.data = nullptr;
        a.num = 0;
    }
    return a;
}

void WriteArrHeader(void* base, int32_t off, void* data, int32_t num) {
    uint8_t* p = reinterpret_cast<uint8_t*>(base) + off;
    std::memcpy(p, &data, sizeof(void*));
    std::memcpy(p + 8, &num, 4);
    std::memcpy(p + 12, &num, 4);
}

void* AllocZeroed(size_t count, size_t elemSize) {
    if (!count) return nullptr;
    void* buf = R::EngineAlloc(count * elemSize);
    if (buf) std::memset(buf, 0, count * elemSize);
    return buf;
}

bool ReplaceArray(void* base, int32_t off, const void* data, int32_t count, int32_t elemSize) {
    if (!base || elemSize <= 0 || count < 0 || count > kMaxArr || (count > 0 && !data)) return false;
    uint8_t* hdr = reinterpret_cast<uint8_t*>(base) + off;
    void* old = nullptr;
    int32_t oldNum = 0, oldMax = 0;
    std::memcpy(&old, hdr, sizeof(void*));
    std::memcpy(&oldNum, hdr + 8, 4);
    std::memcpy(&oldMax, hdr + 12, 4);
    const bool own = old && PlausibleObjPtr(old) && oldNum >= 0 && oldNum <= oldMax && oldMax <= kMaxArr;
    if (own && oldMax >= count) {   // the array's own slack holds it: the buffer stays, only Num moves
        if (count > 0) std::memcpy(old, data, static_cast<size_t>(count) * static_cast<size_t>(elemSize));
        std::memcpy(hdr + 8, &count, 4);
        return true;
    }
    void* buf = AllocZeroed(static_cast<size_t>(count), static_cast<size_t>(elemSize));
    if (count > 0 && !buf) return false;
    if (buf) std::memcpy(buf, data, static_cast<size_t>(count) * static_cast<size_t>(elemSize));
    WriteArrHeader(base, off, buf, count);
    if (own) R::EngineFree(old);
    return true;
}

std::wstring ReadFNameAt(const void* base, int32_t off) {
    R::FName n{};
    std::memcpy(&n, reinterpret_cast<const uint8_t*>(base) + off, sizeof(n));
    // ComparisonIndex 0 is ALWAYS NAME_None (regardless of Number) -- ToString on it can
    // null-deref the name pool. Also reject an implausibly huge index (garbage at a bad read).
    if (n.ComparisonIndex == 0 || n.ComparisonIndex > 0x0FFFFFFF) return {};
    return R::ToString(n);
}

void WriteFNameField(void* dst, const std::wstring& leaf) {
    R::FName n{0, 0};  // NAME_None for empty
    if (!leaf.empty()) n = ue_wrap::fname_utils::StringToFName(leaf);
    std::memcpy(dst, &n, sizeof(n));
}

std::wstring ReadRecordKeyAt(const void* base) { return ReadFNameAt(base, kSave_key); }

namespace {

// The element at group[outer][first] of the value group at `groupOff`, whose elements are `size` bytes; null when it is not there.
uint8_t* GroupElement(void* base, int32_t groupOff, size_t outer, size_t first, size_t size) {
    const Arr groups = ReadArr(base, groupOff);
    if (outer >= static_cast<size_t>(groups.num)) return nullptr;
    const Arr inner = ReadArr(groups.data + outer * kMxStride, 0);
    if (first >= static_cast<size_t>(inner.num)) return nullptr;
    return const_cast<uint8_t*>(inner.data) + first * size;
}

}  // namespace

bool WriteFloatAt(void* base, size_t outer, size_t first, float value) {
    uint8_t* const at = GroupElement(base, kSave_floats, outer, first, sizeof(float));
    if (!at) return false;
    std::memcpy(at, &value, sizeof(value));
    return true;
}

bool WriteIntAt(void* base, size_t outer, size_t first, int32_t value) {
    uint8_t* const at = GroupElement(base, kSave_ints, outer, first, sizeof(int32_t));
    if (!at) return false;
    std::memcpy(at, &value, sizeof(value));
    return true;
}

bool WriteBoolAt(void* base, size_t outer, size_t first, bool value) {
    uint8_t* const at = GroupElement(base, kSave_bools, outer, first, 1);
    if (!at) return false;
    *at = value ? 1 : 0;
    return true;
}

void ReadSaveRecord(const void* base, SaveRecord& rec, bool withImage) {
    rec.className = ReadClassNameAt(base, kSave_class);
    rec.xform     = ReadXformAt(base, kSave_transform);
    rec.key       = ReadFNameAt(base, kSave_key);
    ReadGroups(base, kSave_bools,   1, rec.bools,
               [](const uint8_t* e, std::vector<uint8_t>& g) { g.push_back(*e ? 1 : 0); });
    ReadGroups(base, kSave_floats,  4, rec.floats,
               [](const uint8_t* e, std::vector<float>& g) { float v; std::memcpy(&v, e, 4); g.push_back(v); });
    ReadGroups(base, kSave_ints,    4, rec.ints,
               [](const uint8_t* e, std::vector<int32_t>& g) { int32_t v; std::memcpy(&v, e, 4); g.push_back(v); });
    ReadGroups(base, kSave_strings, 16, rec.strings,
               [](const uint8_t* e, std::vector<std::wstring>& g) { g.push_back(ReadFStringAt(e, 0)); });
    ReadGroups(base, kSave_classes, 8, rec.classes,
               [](const uint8_t* e, std::vector<std::wstring>& g) { g.push_back(ReadClassNameAt(e, 0)); });
    ReadGroups(base, kSave_vectors, 12, rec.vectors,
               [](const uint8_t* e, std::vector<std::array<float, 3>>& g) { std::array<float, 3> v; std::memcpy(v.data(), e, 12); g.push_back(v); });
    ReadGroups(base, kSave_rotators, 12, rec.rotators,
               [](const uint8_t* e, std::vector<std::array<float, 3>>& g) { std::array<float, 3> v; std::memcpy(v.data(), e, 12); g.push_back(v); });
    ReadGroups(base, kSave_transforms, 48, rec.transforms,
               [](const uint8_t* e, std::vector<std::array<float, 10>>& g) { g.push_back(ReadXformAt(e, 0)); });
    ReadGroups(base, kSave_bytes,   1, rec.bytes,
               [](const uint8_t* e, std::vector<uint8_t>& g) { g.push_back(*e); });
    ReadGroups(base, kSave_names,   8, rec.names,
               [](const uint8_t* e, std::vector<std::wstring>& g) { g.push_back(ReadFNameAt(e, 0)); });
    // signals: TArray<Fstruct_signalDataDynamic> directly (reuse the proven 0x70 reader).
    const Arr sig = ReadArr(base, kSave_signals);
    rec.signals.reserve(static_cast<size_t>(sig.num));
    for (int32_t i = 0; i < sig.num; ++i) {
        ue_wrap::signal_dynamic::Row row;
        if (ue_wrap::signal_dynamic::ReadStruct(sig.data + static_cast<size_t>(i) * kSignalStride, row,
                                                withImage))
            rec.signals.push_back(std::move(row));
    }
}

bool ClassesReady(const SaveRecord& r, ClassLoad load, const ue_wrap::class_resolve::Family& ownClass) {
    namespace CR = ue_wrap::class_resolve;
    auto pending = [&](const std::wstring& leaf, const CR::Family& family) {
        return !leaf.empty() && CR::ResolveClass(leaf.c_str(), family, load).state == CR::ClassState::Pending;
    };
    if (pending(r.className, ownClass)) return false;
    for (const auto& group : r.classes)
        for (const auto& leaf : group)
            if (pending(leaf, CR::AnyFamily())) return false;
    // A carried container's contents are written under the same load (WriteSaveRecord), so their classes are ready too.
    for (const SaveRecord& n : r.nested)
        if (!ClassesReady(n, load)) return false;
    return true;
}

namespace {
void WriteFlat(uint8_t* base, const SaveRecord& r, ClassLoad load, const ue_wrap::class_resolve::Family& ownClass);
}  // namespace

void WriteSaveRecord(uint8_t* base, const SaveRecord& r, ClassLoad load, const ue_wrap::class_resolve::Family& ownClass) {
    if (!r.nestedCarried) {
        WriteFlat(base, r, load, ownClass);
        return;
    }
    // The contents first, into a slot of this machine's array, so the record names it; one that cannot be placed is
    // written with its index as it came (-1): the container is born empty, as before contents travelled.
    SaveRecord placed = r;
    container_inventory::PlaceNested(ue_wrap::inventory::ResolveSaveSlot(), placed, load);
    WriteFlat(base, placed, load, ownClass);
}

namespace {

void WriteFlat(uint8_t* base, const SaveRecord& r, ClassLoad load, const ue_wrap::class_resolve::Family& ownClass) {
    int classMiss = 0;          // non-empty class leaves that did not resolve, said once below
    std::wstring firstMiss;     // the first one's name, so an honest single miss is still debuggable
    auto noteMiss = [&](const std::wstring& leaf) { if (firstMiss.empty()) firstMiss = leaf; ++classMiss; };
    if (!WriteClassField(base + kSave_class, r.className, load, ownClass)) noteMiss(r.className);
    ue_wrap::FTransform t;  // identity defaults; we set all 10 packed floats
    t.RotX = r.xform[0]; t.RotY = r.xform[1]; t.RotZ = r.xform[2]; t.RotW = r.xform[3];
    t.TX = r.xform[4]; t.TY = r.xform[5]; t.TZ = r.xform[6];
    t.SX = r.xform[7]; t.SY = r.xform[8]; t.SZ = r.xform[9];
    std::memcpy(base + kSave_transform, &t, sizeof(t));
    WriteFNameField(base + kSave_key, r.key);
    WriteGroups(base, kSave_bools, 1, r.bools,
                [](uint8_t* e, uint8_t v) { *e = v ? 1 : 0; });
    WriteGroups(base, kSave_floats, 4, r.floats,
                [](uint8_t* e, float v) { std::memcpy(e, &v, 4); });
    WriteGroups(base, kSave_ints, 4, r.ints,
                [](uint8_t* e, int32_t v) { std::memcpy(e, &v, 4); });
    WriteGroups(base, kSave_strings, 16, r.strings,
                [](uint8_t* e, const std::wstring& v) { ue_wrap::fstring_utils::MintFString(v, e); });
    WriteGroups(base, kSave_classes, 8, r.classes,
                [&](uint8_t* e, const std::wstring& v) { if (!WriteClassField(e, v, load, ue_wrap::class_resolve::AnyFamily())) noteMiss(v); });
    // One line per record, not per leaf. A record with a null class is an item the game cannot
    // materialise, said out loud rather than lost -- but a crafted `classes` group is thousands of
    // unknown names, and the old per-leaf line was its own flood on exactly that input. The first
    // missing name is kept so an honest single miss can still be chased.
    if (classMiss > 0)
        // %.64ls, never %ls: the name is attacker-chosen and the wire admits up to 262144 chars, so
        // an unbounded print would be a 256 KB log line per crafted record.
        UE_LOGE("save_record: %d class name(s) in this record are not loaded (first: '%.64ls') -- "
                "written WITHOUT their class", classMiss, firstMiss.c_str());
    WriteGroups(base, kSave_vectors, 12, r.vectors,
                [](uint8_t* e, const std::array<float, 3>& v) { std::memcpy(e, v.data(), 12); });
    WriteGroups(base, kSave_rotators, 12, r.rotators,
                [](uint8_t* e, const std::array<float, 3>& v) { std::memcpy(e, v.data(), 12); });
    WriteGroups(base, kSave_transforms, 48, r.transforms,
                [](uint8_t* e, const std::array<float, 10>& v) {
                    ue_wrap::FTransform tt;
                    tt.RotX = v[0]; tt.RotY = v[1]; tt.RotZ = v[2]; tt.RotW = v[3];
                    tt.TX = v[4]; tt.TY = v[5]; tt.TZ = v[6];
                    tt.SX = v[7]; tt.SY = v[8]; tt.SZ = v[9];
                    std::memcpy(e, &tt, sizeof(tt));
                });
    WriteGroups(base, kSave_bytes, 1, r.bytes,
                [](uint8_t* e, uint8_t v) { *e = v; });
    WriteGroups(base, kSave_names, 8, r.names,
                [](uint8_t* e, const std::wstring& v) { WriteFNameField(e, v); });
    // signals: a FLAT TArray<Fstruct_signalDataDynamic> (0x70). Reuse the proven live writer
    // (engine-mints the row FStrings, interns the FNames, zeroes image), then the row's photo, a
    // byte array of its own in engine memory.
    void* sb = AllocZeroed(r.signals.size(), kSignalStride);
    if (!sb) { WriteArrHeader(base, kSave_signals, nullptr, 0); return; }
    // The row writer's bool is ignored: the slot is AllocZeroed, so a partial mint (KismetStringLibrary
    // unresolved) leaves a valid empty row (null FStrings / NAME_None / empty image) -- a safe blank
    // fallback, never garbage. We never crash a whole inventory over one signal.
    for (size_t i = 0; i < r.signals.size(); ++i) {
        uint8_t* row = reinterpret_cast<uint8_t*>(sb) + i * kSignalStride;
        ue_wrap::signal_dynamic::WriteStructLive(row, r.signals[i]);
        const std::vector<uint8_t>& png = r.signals[i].image;
        if (png.empty()) continue;
        // A photo whose buffer does not allocate is left out, as an empty one: the row stands.
        if (void* ib = AllocZeroed(png.size(), 1)) {
            std::memcpy(ib, png.data(), png.size());
            WriteArrHeader(row, ue_wrap::signal_dynamic::kOff_image, ib, static_cast<int32_t>(png.size()));
        }
    }
    WriteArrHeader(base, kSave_signals, sb, static_cast<int32_t>(r.signals.size()));
}

}  // namespace

// ---- The GAME's own codec, on a LIVE actor --------------------------------------------------

namespace {

// The prop_C class's own, set when it is ready and dropped when it is unlisted (class_ready).
void*    g_propCls      = nullptr;  // Aprop_C -- the root the override test measures against
void*    g_baseGetData  = nullptr;  // Aprop_C::getData, for the base half of a record

// Class -> "declares a getData of its own below Aprop_C", and the resolved verbs. Keyed by classes the prop_C group does not
// name, so each row carries the listing of its class (object_index::ClassListingId): a class unlisted and another listed at
// its address is a different listing, and its row is a miss that resolves again. A disconnect (ResetCodecCache) and a prop_C
// listing coming or going drop them all.
// The verbs are cached because a lookup reads the class's function list, rendering each name it
// passes: uncached, every capture and every apply paid that, at join-drain rates.
struct ClassVerbs { void* getData = nullptr; void* loadData = nullptr; bool overrides = false;
                    uint64_t listing = 0;    // the class's listing when the row was made
                    bool conventionChecked = false;
                    bool baseOnly = false;   // a prop class with no getData declared below Aprop_C: its record is the base's alone;
                                             // the convention check never moves it (it moves `overrides`)
};
std::unordered_map<void*, ClassVerbs> g_verbs;

class_ready::Group* g_propGroup = nullptr;

// Runs when prop_C is loaded, and again each time it loads again (class_ready): the verbs measured against the old
// listing are dropped with it. Refused for a prop_C with no getData: the base half of a record cannot be read, so no
// record would be applied.
bool OnPropClassReady(void*, void* const* classes) {
    g_verbs.clear();
    g_propCls = classes[0];
    g_baseGetData = R::FindFunction(g_propCls, L"getData");
    if (!g_baseGetData) {
        UE_LOGW("save_record: prop_C has no getData -- the base half of a record cannot be read, "
                "so no record will be applied");
        return false;   // g_propCls is dropped by OnPropClassGone, which a refused group gets too
    }
    UE_LOGI("save_record: prop_C resolved (getData=%p)", g_baseGetData);
    return true;
}

void OnPropClassGone(void*) {
    g_verbs.clear();
    g_propCls = nullptr;
    g_baseGetData = nullptr;
}

// Blueprint classes load on demand, so a first call before prop_C exists must not disable the lane for the session:
// the group answers it when the class loads.
bool EnsurePropClass() {
    if (!g_propGroup) {
        static const wchar_t* const kNames[] = {L"prop_C"};
        g_propGroup = class_ready::Watch(kNames, 1, &OnPropClassReady, &OnPropClassGone, nullptr);
    }
    return class_ready::IsReady(g_propGroup);
}

// The per-class row, resolved once.
const ClassVerbs* VerbsFor(void* cls) {
    if (!cls || !EnsurePropClass()) return nullptr;
    const uint64_t listing = object_index::ClassListingId(cls);
    const auto it = g_verbs.find(cls);
    if (it != g_verbs.end() && it->second.listing == listing) return &it->second;
    ClassVerbs v;
    v.listing = listing;
    // The lineage FIRST: a class off the Aprop_C chain resolves nothing. FindDispatchFunction
    // reads the function list of every level of the chain, and the key index this lane is driven
    // from also holds trash piles, clumps and chip piles, none descended from Aprop_C.
    if (R::IsDescendantOfAny(cls, &g_propCls, 1)) {
        v.getData  = R::FindDispatchFunction(cls, L"getData", nullptr);
        v.loadData = R::FindDispatchFunction(cls, L"loadData", nullptr);
        // Stop AT Aprop_C: its own getData is the base record, and every field of it already
        // rides the prop spawn row (class, key, name, the saved bools, the transform).
        for (void* c = cls; c && c != g_propCls; c = R::SuperStructOf(c))
            if (R::FindFunction(c, L"getData")) { v.overrides = true; break; }
        v.baseOnly = !v.overrides;
    }
    return &(g_verbs[cls] = v);
}

// Run `fn` on `actor` and read the Fstruct_save it leaves in the frame's `data` parameter.
// Published as CaptureRecordVia at the bottom of the file: a class off the Aprop_C chain needs
// exactly this dispatch and none of the lineage policy around it.
bool CallForRecord(void* actor, void* fn, SaveRecord& out) {
    if (!fn) return false;
    ParamFrame f(fn);
    const int32_t off = f.ParamOffset(L"data");
    if (!f.valid() || off < 0 || off + kSaveRecordBytes > f.FrameSize()) return false;
    if (!Call(actor, f)) return false;
    // The record the call left in the frame owns engine-allocated nested arrays; ReadSaveRecord
    // copies every one out, and the frame's own buffers are the deliberate leak this layer's
    // out-param doctrine already carries (fstring_utils.h).
    ReadSaveRecord(static_cast<const uint8_t*>(f.data()) + off, out);
    return true;
}

// The splice below gives the receiver's own value to every ELEMENT the base class wrote and lets
// the leaf keep everything past that extent. A leaf free to store what it likes out there is still
// not free to store something of its own AT one of the base's elements: the splice would hand it
// the base's value instead -- a lifespan arriving as a timer. So the convention is MEASURED per
// class, once, against the game, and a class that fails it leaves the lane with its state
// travelling no worse than before this codec existed.
//
// The groups are not hand-listed: a group the base never wrote is empty in the base record, so the
// comparison over it has no elements to run. And the comparison covers only the OVERLAP, so a leaf
// group SHORTER than the base's is admitted where a whole-group compare rejected it on length
// alone -- harmless, since the splice grows it back and fills the new indices from the base.
//
// Both dispatches are paid once per class and cached with the verbs.
bool EnsureConventionChecked(void* actor, void* cls) {
    auto it = g_verbs.find(cls);
    if (it == g_verbs.end()) return false;
    if (it->second.conventionChecked) return it->second.overrides;
    it->second.conventionChecked = true;
    if (!it->second.overrides) return false;
    SaveRecord base, leaf;
    if (!CallForRecord(actor, g_baseGetData, base)) return true;    // unresolvable: re-checked never; the apply's own guard catches it
    if (!CallForRecord(actor, it->second.getData, leaf)) return true;
    // Both records come off the SAME actor in the same frame, and the leaf's getData calls the
    // base's first, so every element the base wrote is in the leaf's record unchanged -- unless
    // the leaf overwrote it, which is exactly what this asks.
    auto clash = [](const auto& leafG, const auto& baseG) {
        for (size_t g = 0; g < leafG.size() && g < baseG.size(); ++g)
            for (size_t e = 0; e < leafG[g].size() && e < baseG[g].size(); ++e)
                if (!(leafG[g][e] == baseG[g][e])) return true;
        return false;
    };
    auto clashFlat = [](const auto& leafA, const auto& baseA) {
        for (size_t i = 0; i < leafA.size() && i < baseA.size(); ++i)
            if (!(leafA[i] == baseA[i])) return true;
        return false;
    };
    const wchar_t* which = nullptr;
    if      (clash(leaf.bools,      base.bools))      which = L"bools";
    else if (clash(leaf.floats,     base.floats))     which = L"floats";
    else if (clash(leaf.ints,       base.ints))       which = L"ints";
    else if (clash(leaf.strings,    base.strings))    which = L"strings";
    else if (clash(leaf.classes,    base.classes))    which = L"classes";
    else if (clash(leaf.vectors,    base.vectors))    which = L"vectors";
    else if (clash(leaf.rotators,   base.rotators))   which = L"rotators";
    else if (clash(leaf.transforms, base.transforms)) which = L"transforms";
    else if (clash(leaf.bytes,      base.bytes))      which = L"bytes";
    else if (clash(leaf.names,      base.names))      which = L"names";
    else if (clashFlat(leaf.signals, base.signals))   which = L"signals";
    if (!which) return true;
    it->second.overrides = false;   // and so Covers() is false for this class from here on
    UE_LOGW("save_record: '%ls' stores its own value in `%ls` at an element Aprop_C writes too -- "
            "the base splice would hand it the base's value instead, so this class LEAVES the "
            "save-record lane. Its state needs a carrier of its own.",
            R::ToString(R::NameOf(cls)).c_str(), which);
    return false;
}

// The base's elements over the base's OWN extent; past it, whatever `dst` already held stands.
template <class T>
void SpliceElements(std::vector<T>& dst, const std::vector<T>& src) {
    // A base array longer than the leaf's grows the leaf's rather than truncating to it: every
    // element the base wrote has to land, and out there the leaf has nothing of its own to lose.
    if (dst.size() < src.size()) dst.resize(src.size());
    for (size_t i = 0; i < src.size(); ++i) dst[i] = src[i];
}

// The same rule one level up, per group: the receiver's own value for every element the BASE class
// wrote, the sender's for the rest. A whole-group replace instead of this dropped the leaf's TAIL
// -- Aprop_food_C turns the base's one float into four and keeps three of its own out there -- and
// every food class had to leave the lane to avoid losing it.
template <class V>
void SpliceGroups(std::vector<V>& dst, const std::vector<V>& src) {
    if (dst.size() < src.size()) dst.resize(src.size());
    for (size_t i = 0; i < src.size(); ++i) SpliceElements(dst[i], src[i]);
}

}  // namespace

bool OverridesGetData(void* cls) {
    const ClassVerbs* v = VerbsFor(cls);
    return v && v->overrides;
}

bool HasBaseRecordOnly(void* cls) {
    const ClassVerbs* v = VerbsFor(cls);
    return v && v->baseOnly;
}

bool CaptureRecord(void* actor, SaveRecord& out) {
    if (!actor) return false;
    void* cls = R::ClassOf(actor);
    const ClassVerbs* v = VerbsFor(cls);
    if (!v || !v->getData) return false;
    // Measured before the first record of this class ever leaves: a class that fails the splice
    // convention must not be published, or every receiver would drop what it sent.
    if (!EnsureConventionChecked(actor, cls)) return false;
    return CallForRecord(actor, v->getData, out);
}

namespace {
int g_applying = 0;   // ApplyRecord calls in progress; game thread
struct ApplyingScope {
    ApplyingScope() { ++g_applying; }
    ~ApplyingScope() { --g_applying; }
};
}  // namespace

bool IsApplying() { return g_applying > 0; }

bool CaptureOwnRecord(void* actor, SaveRecord& out) {
    if (!actor) return false;
    const ClassVerbs* v = VerbsFor(R::ClassOf(actor));
    return v && v->getData && CallForRecord(actor, v->getData, out);
}

bool IsPropClass(void* cls) {
    return cls && EnsurePropClass() && R::IsDescendantOfAny(cls, &g_propCls, 1);
}

namespace {

// Whether `own` holds `f.count` elements at [outer][first] of one group.
template <class V>
bool HoldsAddress(const std::vector<std::vector<V>>& own, const RecordField& f) {
    return f.outer < own.size() && own[f.outer].size() >= static_cast<size_t>(f.first) + f.count;
}

bool HoldsField(const SaveRecord& own, const RecordField& f) {
    bool holds = false;
    VisitGroup(f.group, [&](const auto& group) { holds = HoldsAddress(group, f); }, own);
    return holds;
}

// `dst` grown to the address on both levels, then `own`'s elements there.
template <class V>
void KeepIn(std::vector<std::vector<V>>& dst, const std::vector<std::vector<V>>& own, const RecordField& f,
            uint32_t& replaced) {
    if (dst.size() <= f.outer) dst.resize(static_cast<size_t>(f.outer) + 1);
    std::vector<V>& d = dst[f.outer];
    const size_t end = static_cast<size_t>(f.first) + f.count;
    if (d.size() < end) d.resize(end);
    for (size_t i = f.first; i < end; ++i) {
        if (!(d[i] == own[f.outer][i])) ++replaced;
        d[i] = own[f.outer][i];
    }
}

void KeepField(SaveRecord& rec, const SaveRecord& own, const RecordField& f, uint32_t& replaced) {
    VisitGroup(f.group, [&](auto& dst, const auto& src) { KeepIn(dst, src, f, replaced); }, rec, own);
}

}  // namespace

bool KeepFields(SaveRecord& rec, const SaveRecord& own, const std::vector<RecordField>& fields, uint32_t* replaced) {
    for (const RecordField& f : fields)
        if (!HoldsField(own, f)) return false;
    uint32_t n = 0;
    for (const RecordField& f : fields) KeepField(rec, own, f, n);
    if (replaced) *replaced = n;
    return true;
}

namespace {
bool     g_loadWakes = false;   // [dev] SetLoadWakes
uint32_t g_keptAtRest = 0;
}  // namespace

namespace dev {
void SetLoadWakes(bool on) { g_loadWakes = on; }
}  // namespace dev

bool ApplyRecord(void* actor, const SaveRecord& r, ClassLoad load, RecordKeep* keep) {
    const ApplyingScope applying;
    if (!actor || !EnsurePropClass() || !g_baseGetData) return false;
    const ClassVerbs* v = VerbsFor(R::ClassOf(actor));
    // `overrides` and not merely "a loadData exists somewhere": this function dispatches
    // Aprop_C::getData on `actor` below, and Aprop_C::getData reads key, name, nametag and four
    // bools at Aprop_C's own property offsets. On an actor off that chain those offsets address
    // unrelated memory, and the caller's actor comes from a KEY the wire chose -- the key index
    // also holds trash piles, clumps and chip piles, none of which descend from Aprop_C. So the
    // lineage is a precondition of the codec, checked here rather than trusted from a call site.
    if (!v || !v->overrides || !v->loadData) return false;
    if (!EnsureConventionChecked(actor, R::ClassOf(actor))) return false;

    // THE BASE HALF IS NEVER THE SENDER'S. Aprop_C::loadData restores the save Key, the transform
    // scale, the four saved bools, the lifespan and the two names from whatever record it is
    // handed -- so a record taken at face value is a primitive for rewriting any prop's identity
    // and for destroying it through SetLifeSpan. Every one of those fields already rides the spawn
    // row, which is the authority for them. So the receiver's OWN base record is read here and
    // spliced over the incoming one: what survives from the sender is exactly the elements the base
    // class does not write, which is the leaf's own save state and the only thing this codec
    // exists to move.
    SaveRecord base;
    if (!CallForRecord(actor, g_baseGetData, base)) return false;
    SaveRecord merged = r;
    merged.className = base.className;
    merged.xform     = base.xform;
    merged.key       = base.key;
    SpliceGroups(merged.bools,      base.bools);
    SpliceGroups(merged.floats,     base.floats);
    SpliceGroups(merged.ints,       base.ints);
    SpliceGroups(merged.strings,    base.strings);
    SpliceGroups(merged.classes,    base.classes);
    SpliceGroups(merged.vectors,    base.vectors);
    SpliceGroups(merged.rotators,   base.rotators);
    SpliceGroups(merged.transforms, base.transforms);
    SpliceGroups(merged.bytes,      base.bytes);
    SpliceGroups(merged.names,      base.names);
    SpliceElements(merged.signals,  base.signals);   // a flat array, so the rule applies one level up
    // The fields the receiver keeps are its OWN values from the class's own getData (the leaf groups the base
    // capture above does not carry). A capture that fails or lacks an address leaves the record unapplied.
    if (keep && !keep->fields.empty()) {
        SaveRecord own;
        if (!CallForRecord(actor, v->getData, own) || !KeepFields(merged, own, keep->fields, &keep->replaced)) {
            keep->refused = true;
            return false;
        }
    }
    ParamFrame f(v->loadData);
    const int32_t off = f.ParamOffset(L"data");
    if (!f.valid() || off < 0 || off + kSaveRecordBytes > f.FrameSize()) return false;
    // The frame arrives zeroed, which is WriteSaveRecord's stated precondition.
    WriteSaveRecord(static_cast<uint8_t*>(f.data()) + off, merged, load);
    // loadData ends in Aprop_C::init, whose SetSimulatePhysics(true) wakes the body: one that rested in the air or against a
    // wall would fall at every record. A body that simulated and slept sleeps again where it is; no other is touched.
    void* const mesh = prop::GetStaticMesh(actor);
    const bool rested = !g_loadWakes && mesh && engine::IsComponentSimulatingPhysics(mesh) && engine::IsActorRootBodyAtRest(actor);
    const bool ran = Call(actor, f);
    if (rested && !engine::IsActorRootBodyAtRest(actor)) {
        engine::PutComponentToSleep(mesh);
        if (const uint32_t n = ++g_keptAtRest; (n & (n - 1)) == 0)
            UE_LOGI("save_record: a record woke the resting body of a '%ls', put back to sleep (%u)",
                    R::ClassNameOf(actor).c_str(), static_cast<unsigned>(n));
    }
    return ran;
}

bool CaptureRecordVia(void* actor, void* recordFn, SaveRecord& out) {
    if (!actor) return false;
    return CallForRecord(actor, recordFn, out);
}

bool ApplyRecordVia(void* actor, void* loadFn, const SaveRecord& r, ClassLoad load,
                    const ue_wrap::class_resolve::Family& ownClass) {
    if (!actor || !loadFn) return false;
    ParamFrame f(loadFn);
    const int32_t off = f.ParamOffset(L"data");
    if (!f.valid() || off < 0 || off + kSaveRecordBytes > f.FrameSize()) return false;
    // The slot must be zeroed before WriteSaveRecord: it constructs engine-owned TArrays in place
    // and reads nothing, so a dirty slot would leave the engine dereferencing whatever was there.
    std::memset(static_cast<uint8_t*>(f.data()) + off, 0, static_cast<size_t>(kSaveRecordBytes));
    WriteSaveRecord(static_cast<uint8_t*>(f.data()) + off, r, load, ownClass);
    return Call(actor, f);
}

void ResetCodecCache() {
    g_verbs.clear();
}

}  // namespace ue_wrap::save_record
