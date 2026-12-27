// ui/data_place_dialogs.h -- what a start has to tell about the folder of the player's files. Game thread, Init included.

#pragma once

namespace ui::data_place_dialogs {

inline constexpr const char* kLostTag = "data_place_lost";
inline constexpr const char* kFailedTag = "data_place_failed";

// Owes the player the start's news at the main menu: that the folder of his files is not available, once a start and
// again after each host or join refused for it; or that an ordered change of folder failed, once.
void Init();

}  // namespace ui::data_place_dialogs
