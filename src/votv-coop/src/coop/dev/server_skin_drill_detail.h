// coop/dev/server_skin_drill_detail.h -- [dev] what the server skin drill's files share. A private header of
// coop/dev/server_skin_drill*.cpp. The fixtures and the body checks are the own skin drill's
// (own_skin_drill_detail.h). A verdict is coop/dev/drill_turns'.

#pragma once

#include <array>
#include <cstdint>
#include <string>

namespace coop::dev::server_skin_drill {

inline constexpr const char* kTag = "server-skin";
inline constexpr const char* kShipped = "kerfur_ariral";  // the shipped skin the host takes its file off for
inline constexpr const char* kTitleA = "server skin A";   // the two files, told apart by their titles
inline constexpr const char* kTitleB = "server skin B";

enum class Arm { Off, Yes, No, Folder, Adult, Private, Join };
Arm ArmNow();

// The file under the drill's name for `as`, its 32-byte id and its size; false when it cannot be read.
bool IdOfFile(const std::string& as, std::array<uint8_t, 32>& id, uint32_t& bytes);

void RunHost();    // the host's side of the arm: its steps and the verdict
void RunGuest();   // the guest's: the host's commands
void Restore();    // the settings as they stood at boot, and the drill's files taken out

}  // namespace coop::dev::server_skin_drill
