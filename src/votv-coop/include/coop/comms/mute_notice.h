// coop/comms/mute_notice.h -- what a player is told about their own mute on this server (MuteNotice, the host to
// that one client): muted, a line of theirs refused, lifted, or a new name held until the end.
//
// Stateless: a message becomes one line in that player's feed and nothing is kept. Who is muted is a fact of the
// roster row, so a lost or repeated notice changes no state.

#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace coop::net {
struct MuteNoticePayload;
enum class MuteNoticeWhat : uint8_t;
}  // namespace coop::net

namespace coop::mute_notice {

// The message's bytes. `secondsLeft` 0 means the mute has no end; `reason` is cut on a code point to the field.
coop::net::MuteNoticePayload Make(coop::net::MuteNoticeWhat what, uint32_t secondsLeft, std::string_view reason);

// The message as the receiver takes it.
struct Notice {
    coop::net::MuteNoticeWhat what{};
    uint32_t    secondsLeft = 0;
    std::string reason;  // UTF-8, control characters stripped
};

// False, leaving `out`, for anything but the exact payload with a known `what`, a reason length inside the field
// and a well-formed UTF-8 reason.
bool Read(const uint8_t* p, size_t n, Notice* out);

// A span of time as the notice words it, rounded UP: whole minutes to 90 minutes, whole hours to 36 hours, whole
// days past that.
enum class Unit : uint8_t { Minutes, Hours, Days };
struct TimeSpan {
    uint32_t count = 0;
    Unit     unit = Unit::Minutes;
};
TimeSpan RoundUpSpan(uint32_t seconds);

// Game thread: read the message and put its line, in this player's language, in the feed. A message Read refuses
// is dropped whole.
void OnNotice(const uint8_t* p, size_t n);

// [dev] For coop/dev/mute_drill: how many notices of `what` this process has taken, and the newest of them copied
// into `last` when one is given. Game thread.
uint32_t DevReceived(coop::net::MuteNoticeWhat what, Notice* last = nullptr);

// The bytes and the edges of the time words. Runs once per process; prints `mute_notice selftest: ALL PASS
// (%d checks)` or `mute_notice selftest FAIL: %s`.
bool RunSelftest();

}  // namespace coop::mute_notice
