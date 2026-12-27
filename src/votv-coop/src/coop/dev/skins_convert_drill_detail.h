// coop/dev/skins_convert_drill_detail.h -- what the arms of the drill of the tab "Convert a model" share: the steps
// (skins_convert_drill.cpp) and the pictures and window arms (skins_convert_drill_arms.cpp). Presses, waits, files and
// settings are the Skins screen drill's (skins_screen_drill_detail.h).

#pragma once

#include "skins_screen_drill_detail.h"

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace coop::dev::skins_convert_drill::detail {

// The files of a run, in its temporary folder: a model, its textures' file and a file that is no model.
struct Models {
    std::filesystem::path dir, good, textures, broken;
};

size_t RowCount();                       // of ui::convert_list, read on the game thread
uint32_t RowId(size_t i);                // 0 past the last
bool AllAnswered();                      // no row waits for its order. Game thread.
// `paths` chosen in the file window: the answer set, the button pressed, the list at `rows` rows or the drill over.
bool Choose(const std::vector<std::wstring>& paths, size_t rows);
bool PressRow(uint32_t id);
bool OpenTab();                          // the menu's line, then the tab's button

bool PictureSteps(const Models& models);
bool WindowSteps();

}  // namespace coop::dev::skins_convert_drill::detail
