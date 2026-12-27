// ui/skins_screen/skins_dev.h -- [dev] the names by which the drills of the Skins screen ask for a widget or a line of it
// (ui/skins_screen/skins_screen.h, namespace dev). Names alone, so the screen's own files may answer by them.

#pragma once

namespace ui::skins_screen::dev {

// My skins' pane and the footer's Back, then the tab "Convert a model": the tabs' buttons, the file window's, the
// footer's Convert, and its pane. Then the tab "Model catalog": its button, the search field, the adult switch, and its
// pane.
enum class Part {
    Entry, Wear, WearRow, WornBox, Rename, Delete, Save, Cancel, Back,
    MineTab, ConvertTab, Choose, Convert, Mark, Remove, ModelWear, ModelWearRow, ModelWorn,
    CatalogTab, ShowAdult, DownloadWear, DownloadOnly, CancelDownload, CatalogWear, CatalogWearRow, CatalogWorn,
};
enum class Line { Name, File, State, Later, ModelState, Footer };

}  // namespace ui::skins_screen::dev
