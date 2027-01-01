// coop/world/light_string_rules.h -- the string-of-lights lane's limits, refusals, counts and red arms: what its halves and
// the lane on top of them (coop/world/light_string_sync.h) all read, so it stands below them and uses none of them.

#pragma once

#include <cstddef>
#include <cstdint>

namespace coop::light_string_sync {

// The most points the host takes in a guest's string. A guest's lay is taken while its player has fewer than kMaxShare
// strings standing and fewer than kMaxStrings stand in all. The game bounds none of these (it warns at the tenth point);
// the host's own strings are held to the wire's bound alone.
inline constexpr size_t kMaxGuestPoints = 128;
inline constexpr size_t kMaxShare = 32;
inline constexpr size_t kMaxStrings = 256;

// Why the host did not take a guest's ask.
enum class Refusal : uint8_t {
    Budget, TooMany, Step, NotHeld, Reach, NoIdentity, Share, Full, KeyTaken, KeyUnread, NotMade, NotEnded, Malformed, kCount
};
const char* RefusalName(Refusal why);

// This session's counts: the host's of the asks and of its answers, and `given`, the items this guest got back.
struct Counters {
    uint32_t laid = 0;             // guests' strings the host made
    uint32_t taken = 0;            // strings the host took down for a guest
    uint32_t given = 0;            // items this guest got from the host's word
    uint32_t kept = 0;             // strings a joiner was told to keep its save's copy of
    uint32_t ended = 0;            // strings whose end the host heard
    uint32_t answersSent = 0;
    uint32_t answersDropped = 0;   // past a slot's outbox
    uint32_t owed = 0;             // answers waiting to be sent
    uint32_t refused[static_cast<size_t>(Refusal::kCount)] = {};
};
namespace dev {

// The row light_string_red's arms: each takes one rule of the lane away so that the drill can be seen to fail.
enum class Red : uint8_t { Off, Silent, Held, Reach, Step, Share, Key, Pending, Budget, Keep, Drain };
bool RedIs(Red red);

}  // namespace dev

}  // namespace coop::light_string_sync
