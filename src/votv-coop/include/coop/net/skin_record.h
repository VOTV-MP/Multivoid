// coop/net/skin_record.h -- the skin record the Join, the roster row and the SkinChange carry: the skin a player wears
// and the shipped skin shown in its place where it cannot be. Pure bytes, one writer and one reader, in the net
// library, so the load peer's Join is read by the same rules. Which values a peer may send is judged by
// coop::player_prefs_wire::JudgeSkinRecord; what a number stands for is coop/player/skin_registry.h.
//
// The bytes: [u8 backup][u8 tag][u8 len][value].
//   nothing said yet   00 00 00
//   a shipped skin     n  00 00            n is its number
//   a pak skin         n  01 len value     len 1..48, n the number of the backup
//   the server's skin  n  02 20 value      the 32 bytes of the file's SHA-256, never a name
//   an own skin file   n  03 00            a file of the player's own: nothing of it crosses

#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace coop::net {

inline constexpr size_t kSkinValueMaxBytes = 48;  // a pak skin's name on the wire
inline constexpr size_t kSkinRecordMinBytes = 3;  // a record without a value
inline constexpr size_t kSkinIdBytes = 32;        // a server skin's value: the file's SHA-256

inline constexpr uint8_t kSkinTagShipped = 0;  // the player wears the shipped skin `backup`
inline constexpr uint8_t kSkinTagPak = 1;      // the pak skin named `value`
inline constexpr uint8_t kSkinTagServer = 2;   // the skin file the server gives out, `value` its id
inline constexpr uint8_t kSkinTagOwn = 3;      // a skin file of their own, which nobody else has

// What WornName answers for kSkinTagOwn. No skin has this name: a name is letters, digits, `_` and `-`.
inline constexpr const char* kSkinOwnWorn = "(own)";

// The default-made record is "nothing said yet".
struct SkinRecord {
    uint8_t backup = 0;  // a shipped skin's number; 0 (with tag 0 and no value) = nothing said
    uint8_t tag = 0;     // one of kSkinTag*
    std::string value;   // tag 1: the pak skin's name; tag 2: the 32 raw bytes of an id

    bool operator==(const SkinRecord&) const = default;
};

// Appends the record's bytes. A value goes with tags 1 and 2 alone, cut at kSkinValueMaxBytes.
void AppendSkinRecord(std::vector<uint8_t>& out, const SkinRecord& record);

// Reads one record from the front of `p`; returns the bytes consumed, 0 when the layout is false (a byte missing, a tag
// over 3, a value with tag 0 or 3, none or over 48 with tag 1, other than 32 with tag 2, backup 0 with a tag but 0),
// `out` then untouched.
size_t ReadSkinRecord(const uint8_t* p, size_t n, SkinRecord* out);

// The name the record says its player wears: the shipped name of the backup number with tag 0, the value with tag 1,
// what `serverNameOf` makes of the id with tag 2, kSkinOwnWorn with tag 3, "" when nothing was said. `shippedNameOf`
// answers a name for every number.
std::string WornName(const SkinRecord& record, const char* (*shippedNameOf)(uint8_t),
                     std::string (*serverNameOf)(std::span<const uint8_t>));

}  // namespace coop::net
