// coop/dev/access_drill_internal.h -- [dev] what the access drill's two halves share: the two passwords the run types
// and dials with, the commands the host sends, and each half's entry. A command names a password by its letter, so no
// signal file and no log line holds one.

#pragma once

namespace coop::dev::access_drill::detail {

// Typed into the window and dialled with. Plain letters and digits, since they are posted a character at a time.
inline constexpr const char* kFirst = "quartz47";   // P
inline constexpr const char* kSecond = "walnut93";  // G

inline constexpr const char* kCmdWorld = "world";         // ok once this peer stands in the host's world
inline constexpr const char* kCmdLeave = "leave";         // ok once back at the menu
inline constexpr const char* kCmdJoinSecond = "join g";   // dial with G
inline constexpr const char* kCmdJoinNone = "join none";  // dial with no password
inline constexpr const char* kCmdHoldSecond = "hold g";   // dial with G and hold the proof back
inline constexpr const char* kCmdRelease = "release";     // let the held proof go

// A dial's answer when the host admitted it; a refusal answers the reason's id.
inline constexpr const char* kIn = "in";

void RunHost();
void RunGuest();

}  // namespace coop::dev::access_drill::detail
