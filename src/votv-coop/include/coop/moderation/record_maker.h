// coop/moderation/record_maker.h -- who made a record of the host's mute or ban list, and who may change it. The
// maker is a guest's proved id; a record the host made has none, and that emptiness is the host's mark. No id is
// ever compared with the host's: who is the host is decided where a call comes from. Pure.

#pragma once

#include <cstdint>
#include <string_view>

namespace coop::moderation {

// What a write to a list did. Done: it was made. Nothing: there is no record to change, or the id is not one.
// HostsRecord: a record the host made stands on the player and the caller is a guest, so nothing changed.
enum class RecordWrite : uint8_t { Done, Nothing, HostsRecord };

// Whether a caller may replace or lift a record. `callerBy` empty is the host, who always may; a guest may only
// where the record's maker is a guest too.
inline bool MayChange(std::string_view recordBy, std::string_view callerBy) {
    return callerBy.empty() || !recordBy.empty();
}

// Whether a ban made by this caller holds the player's address too: the host's alone. A guest's ban of an
// address would lock out a friend who plays behind it.
inline bool KeepsAddress(std::string_view callerBy) { return callerBy.empty(); }

}  // namespace coop::moderation
