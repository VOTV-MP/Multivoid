// ui/open_in_windows.h -- hands a web page or a file to Windows. The open runs on a thread of its own, since a browser or
// Explorer can take a moment to start and the click that asked must not wait for it. One open of each kind at a time: a second
// press while the first starts opens nothing more. Any thread.

#pragma once

#include <string>

namespace ui::open_in_windows {

// The page in the player's browser. `url` is ASCII.
void Url(const std::string& url);
// The folder that holds `path`, in Explorer, with the file selected.
void ShowInFolder(const std::wstring& path);

}  // namespace ui::open_in_windows
