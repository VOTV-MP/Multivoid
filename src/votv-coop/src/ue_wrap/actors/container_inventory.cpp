// ue_wrap/actors/container_inventory.cpp -- see ue_wrap/actors/container_inventory.h.

#include "ue_wrap/actors/container_inventory.h"

#include "ue_wrap/actors/inventory.h"      // ResolveSaveSlot
#include "ue_wrap/actors/prop.h"           // WalksToBase
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/class_resolve.h"
#include "ue_wrap/core/component_calls.h"  // CallParamless
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/sdk_profile.h"

#include <cstring>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace ue_wrap::container_inventory {
namespace {

namespace R  = ue_wrap::reflection;
namespace SR = ue_wrap::save_record;

int32_t g_offInvIndex  = -2;  // propInventory_C.Index
int32_t g_offInvPlayer = -2;  // propInventory_C.Player  -- the world-vs-PERSONAL discriminator
int32_t g_offInvOwner  = -2;  // propInventory_C.Owner   -- the Aprop_container_C
int32_t g_offGObjStack = -2;  // saveSlot_C.GObjStack
int32_t g_offPropInv   = -2;  // prop_container_C.propInventory
int32_t g_offCurrVol   = -2;  // propInventory_C.currVol
int32_t g_offMaxVol    = -2;  // propInventory_C.maxVol  -- the capacity addObject's volume check reads
int32_t g_offInvObj    = -2;  // propInventory_C.obj  -- set by init, never cleared
int32_t g_offLootEntry = -2;  // propInventory_C.lootTableEntry -- a row of list_lootTable
int32_t g_offLootList  = -2;  // propInventory_C.randomLoot     -- TArray of a name, an amount and a weight
int32_t g_offAllContainers = -2;  // mainGamemode_C.allContainers
int32_t g_offNameData  = -2;  // prop_container_C.nameData

int32_t CachedOffset(int32_t& slot, void* cls, const wchar_t* name) {
    if (slot == -2) {
        slot = cls ? R::FindPropertyOffset(cls, name) : -1;
        if (slot < 0)
            UE_LOGW("container_inventory: could not resolve %ls -- the contents lane is inert for it", name);
    }
    return slot;
}

template <class T> T ReadAt(const void* base, int32_t off) {
    T v{};
    std::memcpy(&v, reinterpret_cast<const uint8_t*>(base) + off, sizeof(T));
    return v;
}

// Looked up per use, one index lookup each, so a class not loaded yet is asked for again.
void* ContainerClass() { return ue_wrap::object_index::ClassByName(L"prop_container_C"); }
void* InventoryClass() { return ue_wrap::object_index::ClassByName(L"propInventory_C"); }

// What may be loaded for a container record: a Blueprint of the container class and nothing else.
bool IsContainerClass(void* cls) {
    void* const base = ContainerClass();
    return base && ue_wrap::prop::WalksToBase(cls, base);
}
constexpr const wchar_t* kContainerBases[] = {L"prop_container_C"};
const ue_wrap::class_resolve::Family kContainerFamily{L"container", kContainerBases, 1, &IsContainerClass};

}  // namespace

bool IsContainer(void* actor) {
    void* base = ContainerClass();
    return base && actor && ue_wrap::prop::WalksToBase(R::ClassOf(actor), base);
}

bool IsInventory(void* obj) {
    void* base = InventoryClass();
    return base && obj && ue_wrap::prop::WalksToBase(R::ClassOf(obj), base);
}

void* InventoryOf(void* container) {
    if (!container) return nullptr;
    if (CachedOffset(g_offPropInv, R::ClassOf(container), L"propInventory") < 0) return nullptr;
    void* inv = ReadAt<void*>(container, g_offPropInv);
    return (inv && R::IsLive(inv)) ? inv : nullptr;
}

void* OwnerOf(void* inventory) {
    if (!inventory) return nullptr;
    if (CachedOffset(g_offInvOwner, R::ClassOf(inventory), L"Owner") < 0) return nullptr;
    void* owner = ReadAt<void*>(inventory, g_offInvOwner);
    return (owner && R::IsLive(owner)) ? owner : nullptr;
}

bool IsWorldInventory(void* inventory) {
    if (!inventory) return false;
    if (CachedOffset(g_offInvPlayer, R::ClassOf(inventory), L"Player") < 0) return false;
    return ReadAt<uint8_t>(inventory, g_offInvPlayer) == 0;
}

namespace {

// GObjStack[idx] of `save`, the struct_mObject element: null when the save object, the field or the index does not
// resolve.
uint8_t* StackSlotOf(void* save, int32_t idx) {
    if (!save || idx < 0) return nullptr;
    if (CachedOffset(g_offGObjStack, R::ClassOf(save), L"GObjStack") < 0) return nullptr;
    const SR::Arr stack = SR::ReadArr(save, g_offGObjStack);
    if (idx >= stack.num) return nullptr;
    return const_cast<uint8_t*>(stack.data) + static_cast<size_t>(idx) * SR::kMxStride;
}

// The same in the live save.
uint8_t* StackSlotAt(int32_t idx) { return idx < 0 ? nullptr : StackSlotOf(ue_wrap::inventory::ResolveSaveSlot(), idx); }

}  // namespace

bool StackIndexOf(void* inventory, int32_t& index) {
    index = -1;
    if (!inventory || CachedOffset(g_offInvIndex, R::ClassOf(inventory), L"Index") < 0) return false;
    index = ReadAt<int32_t>(inventory, g_offInvIndex);
    return true;
}

uint8_t* ContentsSlot(void* inventory) {
    int32_t index = -1;
    return StackIndexOf(inventory, index) ? StackSlotAt(index) : nullptr;
}

bool ReadStackCount(int32_t stackIndex, int32_t& count) {
    count = 0;
    uint8_t* const slot = StackSlotAt(stackIndex);
    if (!slot) return false;
    count = SR::ReadArr(slot, 0).num;   // struct_mObject.obj @ +0
    return true;
}

bool ContainerStackIndex(const SR::SaveRecord& r, int32_t& index) {
    if (!IsContainerRecord(r)) return false;
    index = !r.ints.empty() && !r.ints[0].empty() ? r.ints[0][0] : 0;
    return true;
}

namespace {

// A bitfield bool of an object's class, read by byte and mask. Containers are several classes (a barrel, a crate, a
// bin), so a few classes are kept; a class not kept is asked of reflection once and takes the oldest place.
struct BoolField {
    void* cls = nullptr;
    int32_t off = -1;
    uint8_t mask = 0;
};
struct BoolFields {
    static constexpr size_t kKept = 8;
    BoolField kept[kKept];
    size_t next = 0;
};

bool ReadBool(BoolFields& fields, void* obj, const wchar_t* name, bool& out) {
    void* const cls = R::ClassOf(obj);
    BoolField* f = nullptr;
    for (BoolField& k : fields.kept)
        if (k.cls == cls) { f = &k; break; }
    if (!f) {
        f = &fields.kept[fields.next++ % BoolFields::kKept];
        *f = BoolField{cls, -1, 0};
        if (!R::FindBoolProperty(cls, name, f->off, f->mask)) f->off = -1;
    }
    if (f->off < 0 || f->mask == 0) return false;
    out = (*(static_cast<const uint8_t*>(obj) + f->off) & f->mask) != 0;
    return true;
}

}  // namespace

bool ReadPutTerms(void* container, PutTerms& out) {
    static BoolFields sInfinite, sLocked;
    static int32_t sMaxVol = -2;
    static ue_wrap::CachedObjRef sMailbox;   // the mailbox class, asked of the object index until it is found
    out = PutTerms{};
    void* const inv = InventoryOf(container);
    if (!inv || CachedOffset(sMaxVol, R::ClassOf(inv), L"maxVol") < 0) return false;
    PutTerms t{};
    t.maxVol = ReadAt<float>(inv, sMaxVol);
    if (!CurrentVolume(inv, t.currVol) || !ReadBool(sInfinite, inv, L"infinite", t.infinite) ||
        !ReadBool(sLocked, container, L"locked", t.locked))
        return false;
    if (!sMailbox.Alive()) sMailbox.Set(ue_wrap::object_index::ClassByName(L"prop_mailbox_C"));
    t.ownerIsMailbox = sMailbox.Alive() && ue_wrap::prop::WalksToBase(R::ClassOf(container), sMailbox.Raw());
    out = t;
    return true;
}

bool FilterHolds(void* inventory, void* cls, bool& holds) {
    static int32_t sFilter = -2;
    holds = false;
    if (!inventory || !cls || CachedOffset(sFilter, R::ClassOf(inventory), L"filter") < 0) return false;
    const SR::Arr filter = SR::ReadArr(inventory, sFilter);
    for (int32_t i = 0; i < filter.num; ++i)
        if (ReadAt<void*>(filter.data, i * static_cast<int32_t>(sizeof(void*))) == cls) { holds = true; break; }
    return true;
}

namespace {

// A struct_mObject element's records, read whole; nothing is read past `maxRecords`.
bool ReadSlotRecords(const uint8_t* slot, std::vector<SR::SaveRecord>& out, size_t maxRecords, int32_t* countOut) {
    const SR::Arr objs = SR::ReadArr(slot, 0);  // struct_mObject.obj @ +0
    if (countOut) *countOut = objs.num;
    if (static_cast<size_t>(objs.num) > maxRecords) return false;
    out.clear();
    out.reserve(static_cast<size_t>(objs.num));
    for (int32_t i = 0; i < objs.num; ++i) {
        SR::SaveRecord r;
        SR::ReadSaveRecord(objs.data + static_cast<size_t>(i) * SR::kSaveStride, r);
        out.push_back(std::move(r));
    }
    return true;
}

}  // namespace

bool ReadContents(void* inventory, std::vector<SR::SaveRecord>& out, size_t maxRecords,
                  int32_t* countOut) {
    if (countOut) *countOut = -1;
    uint8_t* slot = ContentsSlot(inventory);
    return slot && ReadSlotRecords(slot, out, maxRecords, countOut);
}

bool ReadStack(int32_t stackIndex, std::vector<SR::SaveRecord>& out, size_t maxRecords, int32_t& arrayLength) {
    arrayLength = -1;
    void* save = ue_wrap::inventory::ResolveSaveSlot();
    if (!save || CachedOffset(g_offGObjStack, R::ClassOf(save), L"GObjStack") < 0) return false;
    arrayLength = SR::ReadArr(save, g_offGObjStack).num;
    uint8_t* const slot = StackSlotAt(stackIndex);
    return slot && ReadSlotRecords(slot, out, maxRecords, nullptr);
}

// Lookup only: the classes a record names are resolved, and loaded when this peer has not loaded them, by the write
// path (save_record::ClassesReady) before a received record is judged here, so a class that is still absent is not a
// container this peer holds.
bool IsContainerRecord(const SR::SaveRecord& r) {
    if (r.className.empty()) return false;
    void* const base = ContainerClass();
    if (!base) return false;
    void* const cls = ue_wrap::class_resolve::ResolveClass(r.className.c_str(), ue_wrap::class_resolve::AnyFamily(),
                                                           ue_wrap::class_resolve::Load::LookupOnly).cls;
    return cls && ue_wrap::prop::WalksToBase(cls, base);
}

bool ResolveContainerRecord(const SR::SaveRecord& r) {
    namespace CR = ue_wrap::class_resolve;
    // Immediate: the conversion of a stored profile judges every record in one pass and writes it once. A name neither
    // loaded nor a known asset is not asked for: there is nothing to load for it.
    if (!r.className.empty() && !ue_wrap::object_index::ClassByName(r.className.c_str()) &&
        CR::KnownAsset(r.className.c_str()))
        CR::ResolveClass(r.className.c_str(), kContainerFamily, CR::Load::Immediate);
    return IsContainerRecord(r);
}

bool CarriesInventoryIndex(const SR::SaveRecord& r) {
    return !r.ints.empty() && !r.ints[0].empty() && r.ints[0][0] != -1;
}

void ClearInventoryIndex(SR::SaveRecord& r) {
    if (r.ints.empty()) r.ints.resize(1);
    if (r.ints[0].empty()) r.ints[0].resize(1);
    r.ints[0][0] = -1;
}

namespace {

constexpr int32_t kMaxNestedRecords = 512;   // a slot past this many records is not carried

// One line for each class of container whose contents are left behind; `what` is handed back.
NestRead NotCarried(const SR::SaveRecord& r, const char* why, NestRead what) {
    static std::unordered_set<std::wstring> s_said;
    if (s_said.insert(r.className).second)
        UE_LOGW("container_inventory: the contents of a '%ls' are not carried: %s", r.className.c_str(), why);
    return what;
}

NestRead AttachAt(SR::SaveRecord& r, int depth) {
    if (!IsContainerRecord(r)) return NestRead::Whole;
    // An empty array reads as index 0 in the game, but such a record was never set up: it names no slot.
    const int32_t idx = !r.ints.empty() && !r.ints[0].empty() ? r.ints[0][0] : -1;
    ClearInventoryIndex(r);
    r.nested.clear();
    r.nestedCarried = false;
    if (idx < 0) return NotCarried(r, "it names no slot", NestRead::Whole);
    if (idx < kPersonalSlots) return NotCarried(r, "it names a player's own slot", NestRead::Whole);
    const uint8_t* const slot = StackSlotAt(idx);
    if (!slot) return NotCarried(r, "its slot is past the array", NestRead::Whole);
    const SR::Arr objs = SR::ReadArr(slot, 0);   // struct_mObject.obj @ +0
    if (objs.num < 0) return NotCarried(r, "its slot does not read", NestRead::Whole);
    // At the depth limit an empty one is still carried as empty: left uncarried, its init would fill it.
    if (depth >= kMaxNestDepth && objs.num > 0) return NotCarried(r, "it lies too deep", NestRead::TooDeep);
    if (objs.num > kMaxNestedRecords) return NotCarried(r, "it holds too many records", NestRead::TooMany);
    r.nested.reserve(static_cast<size_t>(objs.num));
    NestRead met = NestRead::Whole;
    for (int32_t i = 0; i < objs.num; ++i) {
        SR::SaveRecord child;
        SR::ReadSaveRecord(objs.data + static_cast<size_t>(i) * SR::kSaveStride, child);
        const NestRead below = AttachAt(child, depth + 1);
        if (met == NestRead::Whole) met = below;
        r.nested.push_back(std::move(child));
    }
    r.nestedCarried = true;
    return met;
}

// The slots given to carried containers, by key, in one save object: a container that arrives again reuses its slot
// rather than growing the array with every publication.
ue_wrap::CachedObjRef g_placedSave;
std::unordered_map<std::wstring, int32_t> g_placed;

// GObjStack grown by one zeroed struct_mObject, as Array_Add grows it: the elements move bitwise (what they point to
// stays), into the array's own slack when its Max holds one more, else into a new engine buffer, and the replaced buffer is
// released through the engine's allocator, which owns it (ReplaceArray). No slot pointer is held across a placement.
int32_t AppendStackSlot(void* save) {
    const SR::Arr stack = SR::ReadArr(save, g_offGObjStack);
    if (stack.num < 0) return -1;
    const size_t n = static_cast<size_t>(stack.num);
    const size_t stride = static_cast<size_t>(SR::kMxStride);
    std::vector<uint8_t> grown((n + 1) * stride, 0);
    if (n > 0 && stack.data) std::memcpy(grown.data(), stack.data, n * stride);
    if (!SR::ReplaceArray(save, g_offGObjStack, grown.data(), static_cast<int32_t>(n + 1), stride)) return -1;
    return static_cast<int32_t>(n);
}
}  // namespace

NestRead AttachNested(SR::SaveRecord& r) { return AttachAt(r, 0); }

bool PlaceNested(void* save, SR::SaveRecord& r, SR::ClassLoad load, std::unordered_set<int32_t>* given) {
    if (!r.nestedCarried) return false;
    if (!save || CachedOffset(g_offGObjStack, R::ClassOf(save), L"GObjStack") < 0) return false;
    if (!g_placedSave.Is(save)) {
        g_placedSave.Set(save);
        g_placed.clear();
    }
    // The nested containers' own contents first: each placement can grow GObjStack, which moves every slot, so no
    // slot is held across one. They are then written flat, naming the slots they were given.
    std::vector<SR::SaveRecord> children = std::move(r.nested);   // consumed: the caller wrote a copy of its own
    r.nested.clear();
    bool whole = true;
    for (auto& c : children) {
        if (c.nestedCarried && !PlaceNested(save, c, load, given)) whole = false;
        c.nestedCarried = false;
        c.nested.clear();
    }
    const bool keyed = !r.key.empty() && r.key != L"None";
    int32_t idx = -1;
    if (keyed) {
        const auto it = g_placed.find(r.key);
        const bool stands = it != g_placed.end() && StackSlotOf(save, it->second);
        if (stands && !(given && given->count(it->second))) idx = it->second;
    }
    if (idx < 0) idx = AppendStackSlot(save);
    if (idx < 0) return false;
    const size_t n = children.size();
    void* buf = n ? SR::AllocZeroed(n, static_cast<size_t>(SR::kSaveStride)) : nullptr;
    if (n && !buf) return false;
    for (size_t i = 0; i < n; ++i)
        SR::WriteSaveRecord(static_cast<uint8_t*>(buf) + i * static_cast<size_t>(SR::kSaveStride), children[i], load);
    uint8_t* const slot = StackSlotOf(save, idx);   // taken now, after every placement
    if (!slot) return false;
    SR::WriteArrHeader(slot, 0, buf, static_cast<int32_t>(n));
    if (r.ints.empty()) r.ints.resize(1);
    if (r.ints[0].empty()) r.ints[0].resize(1);
    r.ints[0][0] = idx;
    if (keyed) g_placed[r.key] = idx;
    if (given) given->insert(idx);
    return whole;
}

// updateVolumesAndMass calls only Get Volume; the ejector checkObjectsVolume (which calls takeObj) is
// not called. Each verb is looked up on the instance's own class through the memoised dispatch
// lookup, which climbs to the class that declares it -- updateVolumesAndMass is declared only on
// Aprop_container_C, and every real container is a subclass -- and holds its answer by the class's
// slot and serial, so no function of a class that is gone is called.
void RederiveShownState(void* container, void* inventory) {
    void* const updateVol =
        container ? R::FindDispatchFunctionCached(R::ClassOf(container), L"updateVolumesAndMass") : nullptr;
    void* const recalcNames =
        inventory ? R::FindDispatchFunctionCached(R::ClassOf(inventory), L"recalculateNames") : nullptr;
    if ((container && !updateVol) || (inventory && !recalcNames)) {
        static bool s_said = false;
        if (!s_said) {
            s_said = true;
            UE_LOGW("container_inventory: re-derive verb MISSING (updateVolumesAndMass=%p recalculateNames=%p) "
                    "-- applied contents will show a STALE currVol / names", updateVol, recalcNames);
        }
    }
    // The volume sum reads the names array that recalculateNames rebuilds from the records,
    // so the names come first.
    if (recalcNames) ue_wrap::component_calls::CallParamless(inventory, recalcNames);
    if (updateVol)   ue_wrap::component_calls::CallParamless(container, updateVol);
}

bool SkipInit(void* actor) {
    if (!IsContainer(actor)) return true;
    void* const inv = InventoryOf(actor);
    if (!inv || CachedOffset(g_offInvObj, R::ClassOf(inv), L"obj") < 0) return false;
    void* const have = ReadAt<void*>(inv, g_offInvObj);
    if (have && R::IsLive(have)) return true;
    void* const mesh = ue_wrap::prop::GetStaticMesh(actor);
    if (!mesh || !R::IsLive(mesh)) return false;
    std::memcpy(reinterpret_cast<uint8_t*>(inv) + g_offInvObj, &mesh, sizeof(mesh));
    return true;
}

bool CurrentVolume(void* inventory, float& out) {
    out = 0.f;
    if (!inventory || CachedOffset(g_offCurrVol, R::ClassOf(inventory), L"currVol") < 0) return false;
    out = ReadAt<float>(inventory, g_offCurrVol);
    return true;
}

bool ReadNameCount(void* container, int32_t& count) {
    count = 0;
    if (!container || !R::IsLive(container) || CachedOffset(g_offNameData, R::ClassOf(container), L"nameData") < 0)
        return false;
    count = SR::ReadArr(container, g_offNameData).num;
    return true;
}

bool MaxVolume(void* inventory, float& out) {
    out = 0.f;
    if (!inventory || CachedOffset(g_offMaxVol, R::ClassOf(inventory), L"maxVol") < 0) return false;
    out = ReadAt<float>(inventory, g_offMaxVol);
    return true;
}

bool SetMaxVolume(void* inventory, float value) {
    if (!inventory || CachedOffset(g_offMaxVol, R::ClassOf(inventory), L"maxVol") < 0) return false;
    std::memcpy(reinterpret_cast<uint8_t*>(inventory) + g_offMaxVol, &value, sizeof(value));
    return true;
}

bool ClearLoot(void* inventory) {
    if (!inventory) return false;
    void* const cls = R::ClassOf(inventory);
    if (CachedOffset(g_offLootEntry, cls, L"lootTableEntry") < 0 || CachedOffset(g_offLootList, cls, L"randomLoot") < 0)
        return false;
    uint8_t* const at = reinterpret_cast<uint8_t*>(inventory);
    const R::FName none{0, 0};
    std::memcpy(at + g_offLootEntry, &none, sizeof(none));
    // The count alone: the elements own no memory, and the array frees its buffer with the component.
    const int32_t zero = 0;
    std::memcpy(at + g_offLootList + ue_wrap::profile::off::TArray_Num, &zero, sizeof(zero));
    return true;
}

// The host's world-settle edge: propInventory.init sets `obj` on its first line and nothing clears it,
// so a live `obj` is the mark that a container's inventory has run its init.
bool InventoryInitialized(void* container) {
    void* const inv = InventoryOf(container);
    if (!inv || CachedOffset(g_offInvObj, R::ClassOf(inv), L"obj") < 0) return false;
    void* const obj = ReadAt<void*>(inv, g_offInvObj);
    return obj && R::IsLive(obj);
}

bool AllContainersResolved(void* gamemode) {
    return gamemode && CachedOffset(g_offAllContainers, R::ClassOf(gamemode), L"allContainers") >= 0;
}

// The gamemode's allContainers (each container adds itself at BeginPlay and leaves at its end): the
// registry the host's world-settle edge counts against. Null and non-live entries are skipped.
size_t AllContainers(void* gamemode, void** out, size_t cap) {
    if (!gamemode || !out || cap == 0) return 0;
    if (CachedOffset(g_offAllContainers, R::ClassOf(gamemode), L"allContainers") < 0) return 0;
    const SR::Arr arr = SR::ReadArr(gamemode, g_offAllContainers);
    size_t n = 0;
    for (int32_t i = 0; i < arr.num && n < cap; ++i) {
        void* const c = ReadAt<void*>(arr.data, i * static_cast<int32_t>(sizeof(void*)));
        if (c && R::IsLive(c)) out[n++] = c;
    }
    return n;
}

}  // namespace ue_wrap::container_inventory
