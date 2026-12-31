// coop/session/player_prefs_wire.h -- the exact receive check of the player-choice packets (SkinChange, NameplateChange,
// NickColorChange, NickChange), of the prefs flags byte the Join and the roster row carry, of the roster row's tail, and the one
// judge of the skin record. Pure: bytes in, a verdict out, no engine and no session, so the handlers and the boot
// selftest read the same rules.
//
// CONTRIBUTING rule 4: a packet is checked before it is read -- the exact payload size, the sender's slot field and every
// field with a limited range. Each check returns a short static reason, or nullptr when the bytes are good. Whether the
// slot field names the SENDER is the host handler's guard, not a byte rule; this checks that it names a slot at all.

#pragma once

#include "coop/net/skin_record.h"
#include "coop/player/slot_count.h"

#include <cstddef>
#include <cstdint>

namespace coop::player_prefs_wire {

// The prefs flags byte after the skin field of the Join and the roster row: the bit layout is the wire contract,
// extended with new bits, never re-ordered. Bit 1 rides the Join alone (the sender keeps its name out of the server list;
// set means HIDE, so a client from before the bit reads as showing its name). Bit 2 rides the row alone: the host
// muted this player, which only the host may say.
inline constexpr uint8_t kPrefNameplateVisible = 0x01;
inline constexpr uint8_t kPrefHideName = 0x02;
inline constexpr uint8_t kRowMuted = 0x04;
inline constexpr uint8_t kJoinPrefsBits = kPrefNameplateVisible | kPrefHideName;
inline constexpr uint8_t kRowPrefsBits = kPrefNameplateVisible | kRowMuted;

inline constexpr size_t kNameplateBytes = 2;   // [u8 slot][u8 visible]
inline constexpr size_t kNickColorBytes = 5;   // [u8 slot][u8 has][u8 r][u8 g][u8 b]

// Exact is the rule. Legacy is the old tolerance, kept for the drill's red arm alone (dev.prefs_check_legacy): a size
// at or above the minimum, any nonzero flag, no prefs-bit check. The roster row's tail has no Legacy: its reader walks
// the tail unchecked, so the row is always checked exactly.
enum class Mode : uint8_t { Exact, Legacy };

// NameplateChange: exactly two bytes, a slot below kMaxPeers, a flag of 0 or 1.
// Reasons: "size", "slot", "flag".
const char* CheckNameplate(const uint8_t* p, size_t n, Mode mode = Mode::Exact);

// NickColorChange: exactly five bytes, a slot below kMaxPeers, a `has` flag of 0 or 1.
// Reasons: "size", "slot", "flag".
const char* CheckNickColor(const uint8_t* p, size_t n, Mode mode = Mode::Exact);

// NickChange: [u8 slot][u8 len][len bytes], a slot below kMaxPeers, a length of 1 to coop::text::kNickMaxBytes and nothing
// after the name. Whether the bytes are text is the handler's strict decode.
// Reasons: "size", "slot", "length".
const char* CheckNick(const uint8_t* p, size_t n, Mode mode = Mode::Exact);

// SkinChange's frame: [u8 slot][skin record], a slot below kMaxPeers, a record of a true layout and nothing after it.
// What the record says is then JudgeSkinRecord's.
// Reasons: "size", "slot", "record".
const char* CheckSkin(const uint8_t* p, size_t n, Mode mode = Mode::Exact);

// The one judge of a received skin record, for the host's Join and SkinChange and for a client's roster row and
// SkinChange. FalseLayout: the bytes are not a record. FalseContent: the value of a pak record is no skin name, a
// shipped one's, or a skin file's. A server skin's id is bytes and no name is judged in it. A number this build does not
// know is Good: it is another mod version's.
enum class SkinVerdict : uint8_t { Good, FalseLayout, FalseContent };

// Reads a record at the front of `p` and judges it. `used` is the bytes it took, 0 with FalseLayout, so a reader goes
// on behind a FalseContent record; `out` is then "nothing said".
SkinVerdict JudgeSkinRecord(const uint8_t* p, size_t n, coop::net::SkinRecord* out, size_t* used);

// A received record as it is taken: a server skin is the host's alone, to say of itself, so a record of tag 2 that
// describes any slot but 0 counts as a skin of the player's own (tag 3). Pure.
coop::net::SkinRecord AsTaken(coop::net::SkinRecord record, int describedSlot);

// How many received records this process's judge has refused, for a drill; the selftest sets it back after its own
// refused cases. Any thread.
uint32_t RefusedSkinRecords();
void SetRefusedSkinRecords(uint32_t n);

// The Join's prefs flags byte: no bit past kJoinPrefsBits. Reason: "unknown bits".
const char* CheckJoinPrefsByte(uint8_t b, Mode mode = Mode::Exact);

// A roster row's prefs flags byte: no bit past kRowPrefsBits, always exact. Reason: "unknown bits".
const char* CheckRowPrefsByte(uint8_t b);

// The colour field's `has` byte, in the Join and the roster row (kind 88 checks its own through CheckNickColor): 0 or 1.
// Reason: "flag".
const char* CheckColorHas(uint8_t b, Mode mode = Mode::Exact);

// The build mark byte of a roster row's prefix: one of coop::roster_ledger::BuildMark's three values. Reason: "build".
const char* CheckBuildMark(uint8_t b);

// Where the fields of a checked roster row's tail stand, from the tail's start.
struct RosterTail {
    size_t recordAt = 0;  // the skin record
    size_t prefsAt = 0;   // the prefs byte, the colour field behind it
};

// A roster row's tail from its nick field on: [u8 nicklen][nick][skin record][u8 prefs][u8 has][r][g][b], and nothing
// after it. The row is a fixed layout its one builder always writes in full, so a short, a long or a lying length or a
// record of a false layout is refused whole, before any field is applied, and so is a prefs byte with an unknown bit or
// a `has` over 1. `found` is written when the tail is good. Reasons: "size", "record", "unknown bits", "flag".
const char* CheckRosterTail(const uint8_t* p, size_t n, RosterTail* found = nullptr);

// The boot selftest over the checks above (once per process, pinned inputs): logs `player_prefs_wire selftest: N/N PASS`
// or the first failing case. Returns the verdict.
bool RunSelftest();

}  // namespace coop::player_prefs_wire
