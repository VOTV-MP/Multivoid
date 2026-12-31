// coop/session/player_prefs_wire.cpp -- see coop/session/player_prefs_wire.h.

#include "coop/session/player_prefs_wire.h"

#include "coop/dev/backup_skin_red.h"  // [dev] the drill's red arm of the walk to the mute bit
#include "coop/dev/own_skin_red.h"     // [dev] the drill's red arm of the receive check
#include "coop/player/roster_ledger.h"  // BuildMark, the values a roster row's mark byte may hold
#include "coop/player/skin_registry.h"
#include "coop/text/utf8_codec.h"  // kNickMaxBytes

#include <atomic>
#include <utility>

namespace coop::player_prefs_wire {
namespace {

// The part every fixed-size player-choice packet shares: its length, then its slot byte. `flagAt` is the offset of the
// 0-or-1 flag byte.
const char* CheckFixed(const uint8_t* p, size_t n, size_t want, size_t flagAt, Mode mode) {
    if (mode == Mode::Legacy ? n < want : n != want) return "size";
    if (p[0] >= coop::players::kMaxPeers) return "slot";
    if (mode == Mode::Exact && p[flagAt] > 1) return "flag";
    return nullptr;
}

}  // namespace

const char* CheckNameplate(const uint8_t* p, size_t n, Mode mode) {
    return CheckFixed(p, n, kNameplateBytes, 1, mode);
}

const char* CheckNickColor(const uint8_t* p, size_t n, Mode mode) {
    return CheckFixed(p, n, kNickColorBytes, 1, mode);
}

const char* CheckNick(const uint8_t* p, size_t n, Mode mode) {
    if (n < 2) return "size";
    if (p[0] >= coop::players::kMaxPeers) return "slot";
    if (mode == Mode::Legacy) return nullptr;
    if (n != 2u + p[1]) return "size";
    if (p[1] == 0 || p[1] > coop::text::kNickMaxBytes) return "length";
    return nullptr;
}

const char* CheckSkin(const uint8_t* p, size_t n, Mode mode) {
    if (n < 1 + coop::net::kSkinRecordMinBytes) return "size";
    if (p[0] >= coop::players::kMaxPeers) return "slot";
    if (mode == Mode::Legacy) return nullptr;
    coop::net::SkinRecord record;
    const size_t used = coop::net::ReadSkinRecord(p + 1, n - 1, &record);
    if (used == 0) return "record";
    if (n != 1 + used) return "size";
    return nullptr;
}

namespace {

std::atomic<uint32_t> g_refusedSkins{0};

}  // namespace

uint32_t RefusedSkinRecords() { return g_refusedSkins.load(std::memory_order_relaxed); }

void SetRefusedSkinRecords(uint32_t n) { g_refusedSkins.store(n, std::memory_order_relaxed); }

SkinVerdict JudgeSkinRecord(const uint8_t* p, size_t n, coop::net::SkinRecord* out, size_t* used) {
    coop::net::SkinRecord record;
    *used = coop::net::ReadSkinRecord(p, n, &record);
    *out = {};
    if (*used == 0) {
        g_refusedSkins.fetch_add(1, std::memory_order_relaxed);
        return SkinVerdict::FalseLayout;
    }
    // A pak skin's name becomes a LoadObject package path component, a shipped skin is sent by its number, and neither
    // form of a skin file's name is ever sent.
    const bool pak = record.tag == coop::net::kSkinTagPak;
    if (pak && (!coop::skins::IsValidSkinName(record.value) || coop::skins::ShippedNumber(record.value) != 0 ||
                coop::skins::IsHostSkin(record.value) ||
                (coop::skins::IsFileSkin(record.value) &&
                 !coop::dev::own_skin_red::Is(coop::dev::own_skin_red::Arm::Judge)))) {
        g_refusedSkins.fetch_add(1, std::memory_order_relaxed);
        return SkinVerdict::FalseContent;
    }
    *out = std::move(record);
    return SkinVerdict::Good;
}

coop::net::SkinRecord AsTaken(coop::net::SkinRecord record, int describedSlot) {
    if (record.tag != coop::net::kSkinTagServer || describedSlot == 0) return record;
    record.tag = coop::net::kSkinTagOwn;
    record.value.clear();
    return record;
}

const char* CheckJoinPrefsByte(uint8_t b, Mode mode) {
    if (mode == Mode::Exact && (b & static_cast<uint8_t>(~kJoinPrefsBits)) != 0) return "unknown bits";
    return nullptr;
}

const char* CheckRowPrefsByte(uint8_t b) {
    return (b & static_cast<uint8_t>(~kRowPrefsBits)) != 0 ? "unknown bits" : nullptr;
}

const char* CheckColorHas(uint8_t b, Mode mode) {
    if (mode == Mode::Exact && b > 1) return "flag";
    return nullptr;
}

const char* CheckBuildMark(uint8_t b) {
    return b > static_cast<uint8_t>(coop::roster_ledger::BuildMark::Unsigned) ? "build" : nullptr;
}

const char* CheckRosterTail(const uint8_t* p, size_t n, RosterTail* found) {
    // [u8 len][nick]
    if (n < 1 || 1u + p[0] > n) return "size";
    const size_t recordAt = 1u + p[0];
    // [skin record]
    coop::net::SkinRecord record;
    const size_t used = coop::net::ReadSkinRecord(p + recordAt, n - recordAt, &record);
    if (used == 0) return "record";
    // [u8 prefs][u8 has][r][g][b]
    // [dev] the drill's red looks behind the record as behind a name: its first byte taken for a length.
    const bool oldWalk = coop::dev::backup_skin_red::Is(coop::dev::backup_skin_red::Arm::OldWalk);
    const size_t prefsAt = oldWalk ? recordAt + 1 + p[recordAt] : recordAt + used;
    constexpr size_t kTail = 1 + 4;
    if (prefsAt + kTail != n) return "size";
    if (const char* why = CheckRowPrefsByte(p[prefsAt])) return why;
    if (const char* why = CheckColorHas(p[prefsAt + 1])) return why;
    if (found) *found = {recordAt, prefsAt};
    return nullptr;
}

}  // namespace coop::player_prefs_wire
