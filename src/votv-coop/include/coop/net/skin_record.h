// coop/net/skin_record.h -- the skin record the Join, the roster row and the SkinChange carry: the skin a player wears
// and the shipped skin shown in its place where it cannot be. Pure bytes, one writer and one reader, in the net
// library, so the load peer's Join is read by the same rules. Which values a peer may send is judged by
// coop::player_prefs_wire::JudgeSkinRecord; what a number stands for is coop/player/skin_registry.h.
//
// The bytes: [u8 backup][u8 tag][u8 len][value].
//   nothing said yet   00 00 00
//   a shipped skin     n  00 00            n is its number
//   a pak skin         n  01 len value     len 1..48, n the number of the backup

#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace coop::net {

inline constexpr size_t kSkinValueMaxBytes = 48;  // a pak skin's name on the wire
inline constexpr size_t kSkinRecordMinBytes = 3;  // a record without a value

// The default-made record is "nothing said yet".
struct SkinRecord {
    uint8_t backup = 0;  // a shipped skin's number; 0 (with tag 0 and no value) = nothing said
    uint8_t tag = 0;     // 0: the player wears the shipped skin `backup`; 1: they wear the pak skin named `value`
    std::string value;

    bool operator==(const SkinRecord&) const = default;
};

// Appends the record's bytes. A value goes with tag 1 alone, cut at kSkinValueMaxBytes.
void AppendSkinRecord(std::vector<uint8_t>& out, const SkinRecord& record);

// Reads one record from the front of `p`; returns the bytes consumed, 0 when the layout is false (a byte missing, a tag
// over 1, a value with tag 0, none or over 48 with tag 1, backup 0 with tag 1), `out` then untouched.
size_t ReadSkinRecord(const uint8_t* p, size_t n, SkinRecord* out);

// The name the record says its player wears: the shipped name of the backup number with tag 0, the value with tag 1,
// "" when nothing was said. `shippedNameOf` answers a name for every number.
std::string WornName(const SkinRecord& record, const char* (*shippedNameOf)(uint8_t));

}  // namespace coop::net
