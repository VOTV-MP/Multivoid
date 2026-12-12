// coop/interactables/floppy_slot_apply.cpp -- see coop/interactables/floppy_slot_internal.h. What writing a slot to a device
// takes: the shadow tables the sweep compares against, the rule for when two slots read equal, and the laptop's generation.
// floppy_slot_sync.cpp and floppy_slot_eject_back.cpp both stand on it, and it stands on neither.

#include "floppy_slot_internal.h"

#include "ue_wrap/devices/floppy_slot.h"

namespace coop::floppy_slot_sync::detail {
namespace {

void (*g_laptopOccupancyChanged)() = nullptr;
uint32_t g_laptopGen = 0;

// Every change of the laptop's occupancy this lane writes moves the disc's rows with it; the quad's shadow takes them there
// (floppy_slot_sync.cpp installs the call, since the quad is another lane's module).
void NoteLaptopWritten(FS::DeviceKind kind) {
    if (kind == FS::DeviceKind::Laptop && g_laptopOccupancyChanged) g_laptopOccupancyChanged();
}

}  // namespace

std::map<uint32_t, uint64_t> g_shadow;
std::map<uint32_t, std::wstring> g_shadowDisc;

void SetLaptopOccupancyHook(void (*fn)()) { g_laptopOccupancyChanged = fn; }

uint32_t LaptopGen() { return g_laptopGen; }
void SetLaptopGen(uint32_t gen) { g_laptopGen = gen; }

void ResetApplied() {
    g_shadow.clear();
    g_shadowDisc.clear();
    g_laptopGen = 0;
}

FS::DigestScope ScopeOf(FS::DeviceKind kind) {
    return kind == FS::DeviceKind::Laptop ? FS::DigestScope::Occupancy : FS::DigestScope::Whole;
}

bool ReadSlotOf(FS::DeviceKind kind, void* device, Slot& out) {
    return FS::ReadScalars(kind, device, out.st) && FS::ReadContent(kind, device, out.c);
}

void PrimeShadow(FS::DeviceKind kind, size_t index, void* device) {
    uint64_t d = 0;
    if (FS::ReadDigest(kind, device, d, ScopeOf(kind))) g_shadow[DeviceKey(kind, index)] = d;
}

void NoteShadowDisc(FS::DeviceKind kind, size_t index, const Slot& s) {
    g_shadowDisc[DeviceKey(kind, index)] = s.st.floppyType < 0 ? std::wstring() : DiscIdentity(s.c.objectData);
}

bool SlotEquals(FS::DeviceKind kind, const Slot& a, const Slot& b) {
    // Two empty slots are the same slot. What each still holds in floppyReadwrites and
    // floppyObjectData is residue its own eject left for a deferred spawn to read, not state, and
    // comparing it would make every peer rewrite an empty box it already agrees about.
    if (a.st.floppyType < 0 || b.st.floppyType < 0)
        return a.st.floppyType < 0 && b.st.floppyType < 0;
    const bool sameDisc = a.st.floppyType == b.st.floppyType && a.st.zip == b.st.zip &&
                          a.c.nametype == b.c.nametype && a.c.objectData == b.c.objectData;
    // The laptop holding the disc the canonical names is the canonical: its rows and read-writes are its quad's
    // until the disc changes, and a peer's own edits since its claim are in them.
    if (ScopeOf(kind) == FS::DigestScope::Occupancy) return sameDisc;
    return sameDisc && a.st.readWrites == b.st.readWrites && a.c.data == b.c.data;
}

bool ApplySlot(FS::DeviceKind kind, size_t index, void* device, const Slot& s) {
    // Two empty slots agree before either one's content is read, and at a join most of a base's
    // boxes are that case -- reading the rows and the JSON first would mint a stale disc's record
    // per box for a comparison that never looks at it.
    FS::Scalars curSt{};
    if (FS::ReadScalars(kind, device, curSt) && curSt.floppyType < 0 && s.st.floppyType < 0) {
        PrimeShadow(kind, index, device);
        NoteShadowDisc(kind, index, s);
        return false;
    }
    Slot cur;
    const bool read = ReadSlotOf(kind, device, cur);
    if (read && SlotEquals(kind, cur, s)) {
        PrimeShadow(kind, index, device);
        NoteShadowDisc(kind, index, s);
        return false;
    }
    if (s.st.floppyType < 0) FS::ClearSlot(kind, device);
    else                     FS::WriteSlot(kind, device, s.st, s.c);
    PrimeShadow(kind, index, device);
    NoteShadowDisc(kind, index, s);
    NoteLaptopWritten(kind);
    return true;
}

}  // namespace coop::floppy_slot_sync::detail
