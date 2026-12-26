// ui/skins_screen/skins_dev.h -- [dev] the names by which the drill of the Skins screen asks for a widget or a line of it
// (ui/skins_screen/skins_screen.h, namespace dev). Names alone, so the screen's own files may answer by them.

#pragma once

namespace ui::skins_screen::dev {

enum class Part { Entry, Wear, WearRow, WornBox, Rename, Delete, Save, Cancel, Back };
enum class Line { Name, File, State, Later };

}  // namespace ui::skins_screen::dev
