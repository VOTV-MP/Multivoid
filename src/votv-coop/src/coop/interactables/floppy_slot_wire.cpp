// coop/interactables/floppy_slot_wire.cpp -- see coop/interactables/floppy_slot_wire.h.

#include "floppy_slot_wire.h"

namespace coop::floppy_slot_sync::detail {

void PackSlot(std::vector<uint8_t>& b, const Slot& s) {
    PutU32(b, static_cast<uint32_t>(s.st.floppyType));
    if (s.st.floppyType < 0) return;
    PutU32(b, static_cast<uint32_t>(s.st.readWrites));
    b.push_back(s.st.zip ? 1 : 0);
    PutStr32(b, s.c.nametype);
    PutStr32(b, s.c.objectData);
    // The count and the rows that follow it are the same number or the reader desyncs, so the
    // clamp binds both.
    const size_t rows = s.c.data.size() < 0xFFFF ? s.c.data.size() : 0xFFFF;
    PutU16(b, static_cast<uint16_t>(rows));
    for (size_t i = 0; i < rows; ++i) PutStr32(b, s.c.data[i]);
}

bool ParseSlot(Reader& r, Slot& out) {
    out.st.floppyType = static_cast<int32_t>(r.U32());
    if (!r.ok) return false;
    if (out.st.floppyType < 0) return true;  // empty: the type is the whole body
    out.st.readWrites = static_cast<int32_t>(r.U32());
    out.st.zip        = r.U8() != 0;
    out.c.nametype    = r.Str32();
    out.c.objectData  = r.Str32();
    const uint16_t rows = r.U16();
    for (uint16_t i = 0; i < rows && r.ok; ++i) out.c.data.push_back(r.Str32());
    return r.ok;
}

}  // namespace coop::floppy_slot_sync::detail
