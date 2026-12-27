// ui/data_place_found.h -- the dialog about a chosen folder that already holds Multivoid files: what is in it, and
// whether to use it. Game thread.

#pragma once

#include <functional>
#include <string>

namespace ui::data_place_found {

inline constexpr const char* kTag = "data_place_found";

// `presentStays`: the player has files now, which are set aside, not deleted. `take` runs on "Use these", `leave` on Cancel;
// each with the dialog gone.
void Open(const std::wstring& folder, bool presentStays, std::function<void()> take, std::function<void()> leave);

}  // namespace ui::data_place_found
