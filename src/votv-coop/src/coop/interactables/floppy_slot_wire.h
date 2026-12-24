// coop/interactables/floppy_slot_wire.h -- the floppy slot lane's wire format: a slot as the lane holds it, and the bytes it
// travels as. Impl-private: nothing outside coop/interactables includes this. Game thread.
//
// head [u8 op][u8 deviceKind]; op 0=claim{[u32 id][slot]}, 1=canonical{[u32 generation][u16 n]{[u32 id][slot]}}
// The id names the device within its kind (DeviceKey, coop/interactables/floppy_device_key.h).
// The generation counts the host's changes of the laptop's occupancy (0 for the boxes): the laptop's file quad carries
// it too, so the two lanes agree which disc an edit belongs to.
// slot [i32 type][i32 rw][u8 zip][u32 nametypeLen][utf8][u32 jsonLen][utf8][u16 rows]{[u32 len][utf8]}
// nametype is empty for every class but the laptop's, and it is on the wire because the format
// claims to leave room for that device: a member the digest raises an edge on and the wire drops
// is a field the receiver would blank on every change.

#pragma once

#include "coop/text/utf8_codec.h"

#include "ue_wrap/devices/floppy_slot.h"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace coop::floppy_slot_sync::detail {

struct Slot {
    ue_wrap::floppy_slot::Scalars st;
    ue_wrap::floppy_slot::Content c;
};

inline constexpr uint8_t kOpClaim     = 0;
inline constexpr uint8_t kOpCanonical = 1;

inline void PutU16(std::vector<uint8_t>& b, uint16_t v) {
    b.push_back(static_cast<uint8_t>(v & 0xFF));
    b.push_back(static_cast<uint8_t>(v >> 8));
}
inline void PutU32(std::vector<uint8_t>& b, uint32_t v) {
    for (int i = 0; i < 4; ++i) b.push_back(static_cast<uint8_t>((v >> (i * 8)) & 0xFF));
}
// A row or a JSON can be long, so both take a 32-bit length; the reader bounds them against the
// blob it is reading out of.
inline void PutStr32(std::vector<uint8_t>& b, const std::wstring& w) {
    const std::string u = coop::text::ToUtf8Exact(w);
    PutU32(b, static_cast<uint32_t>(u.size()));
    b.insert(b.end(), u.begin(), u.end());
}

struct Reader {
    const uint8_t* p; size_t n; size_t off = 0;
    bool ok = true;
    uint8_t U8() { if (off + 1 > n) { ok = false; return 0; } return p[off++]; }
    uint16_t U16() { if (off + 2 > n) { ok = false; return 0; } uint16_t v = static_cast<uint16_t>(p[off] | (p[off + 1] << 8)); off += 2; return v; }
    uint32_t U32() { if (off + 4 > n) { ok = false; return 0; } uint32_t v = 0; std::memcpy(&v, p + off, 4); off += 4; return v; }
    std::wstring Str32() {
        const uint32_t len = U32();
        if (!ok || len > n - off) { ok = false; return std::wstring(); }
        std::wstring w;
        const bool wellFormed = coop::text::FromUtf8Strict(reinterpret_cast<const char*>(p + off), len, &w);
        off += len;
        if (!wellFormed) { ok = false; return std::wstring(); }
        return w;
    }
};

// An empty slot is a type and nothing else. What the device still holds in its other fields is
// residue its own eject left behind, so carrying it would put a stale disc's JSON on the wire for
// every empty box in the connect set.
void PackSlot(std::vector<uint8_t>& b, const Slot& s);
bool ParseSlot(Reader& r, Slot& out);

}  // namespace coop::floppy_slot_sync::detail
