// coop/dev/pyramid_drill_detail.h -- what the pyramid drill's files share (pyramid_drill.cpp, _host, _client). Dev only; see
// coop/dev/pyramid_drill.h.

#pragma once

#include <cstdint>
#include <string>

namespace coop::net { class Session; }

namespace coop::dev::pyramid_drill::detail {

inline constexpr const char* kPrefix = "pyr ";
inline constexpr uint64_t kBoundMs = 180000;        // a step that waits this long for its event says INVALID and stops
inline constexpr uint64_t kGatherBoundMs = 480000;  // the pyramid's walk to a ringed wisp and its commit, after the ring
inline constexpr uint64_t kClientBoundMs = 780000;  // the client's wait for the host's gather: the force, the birth and the walk

bool Armed();                                              // the arm is on (a latched enum read)

// ---- the log, the chat, the verdict and the bound ----
void Fact(const char* fmt, ...);
void Say(const std::string& line);
bool Seen(const std::string& line);
bool Rest(const std::string& prefix, std::string* rest);   // the text after `prefix` of the last chat line that starts with it
void Invalid(const char* why);
void Fail(const char* fmt, ...);                           // said here, and told to the other peer with its reason
void Pass(const char* why);
bool Ended();
void Go();                                                 // a step began: its bound starts again
bool Late(const char* why, uint64_t boundMs = kBoundMs);   // true when the step's bound ran out (it has said INVALID)

// ---- the connection and each peer's steps ----
bool HostMayStart(coop::net::Session& s);
bool ClientMayStart();
void HostTick(coop::net::Session& s);
void ClientTick(coop::net::Session& s);
void ResetHost();
void ResetClient();
void ArmFirstTick();
void ResetAll();

}  // namespace coop::dev::pyramid_drill::detail
