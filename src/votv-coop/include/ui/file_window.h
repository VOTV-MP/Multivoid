// ui/file_window.h -- Windows' own window for choosing files or a folder. It stands on a thread of its own with the game's
// window as its owner, so the game goes on running under it, and what was chosen comes back on the game thread. One window
// at a time. Game thread.

#pragma once

#include <functional>
#include <string>
#include <vector>

namespace ui::file_window {

struct Spec {
    std::string title;        // UTF-8; empty leaves Windows' own word
    std::string filterName;   // UTF-8, what the one kind of file is called
    std::string pattern;      // of that kind: "*.ext"
    bool many = false;        // several files may be chosen
    bool folders = false;     // one folder is chosen instead of files; filterName, pattern and many are unused
};

// Full paths; none when the window was closed without a choice, or could not be shown (the log says why).
using DoneFn = std::function<void(std::vector<std::wstring> paths)>;

// Shows the window; `done` is called once, on the game thread. While a window stands, another Ask only brings that one to
// the front and its `done` is never called. At the process's end nothing is answered.
void Ask(Spec spec, DoneFn done);

// Dev: the next Ask is answered with `paths`, with no window.
void DevAnswer(std::vector<std::wstring> paths);

}  // namespace ui::file_window
