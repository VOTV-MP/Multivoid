// ui/host_tools/host_tools_tab.h -- what one tab of the host tools window is to the window: it says who it is offered to and
// how its body stands, builds its widgets into three boxes of its own, reads them when it comes up and when a right changed,
// and forgets them with the window. The window owns the boxes and shows or collapses them. Game thread only.

#pragma once

#include <string>

namespace ui::host_tools {

struct TabParts {
    void* head = nullptr;         // VerticalBox under the tab strip, this tab's own
    void* list = nullptr;         // VerticalBox in the left pane
    void* detail = nullptr;       // VerticalBox in the right pane, which takes the whole width without two panes
    void* barDonor = nullptr;     // the game's scroll box whose bar a list wears
    void* buttonDonor = nullptr;  // the game's button a small button wears
    // Puts a sentence of the tab up in the status line in place of the last request's; empty lifts it.
    void (*statusNote)(const std::string& utf8) = nullptr;
};

class Tab {
public:
    virtual const char* Name() const = 0;     // the label's msgid, marked for extraction
    virtual bool Offered() const = 0;         // this player has the tab, by the rights as they are now
    virtual bool TwoPane() const = 0;
    virtual bool Build(const TabParts& parts) = 0;
    virtual void Show() = 0;                  // it came up, or a right changed while it was up: read what it shows
    virtual void Hide() = 0;                  // another tab came up; its widgets stay
    virtual void Tick() = 0;                  // every frame while it is up
    virtual void Forget() = 0;                // the widgets are going or gone: drop every pointer and touch none; idempotent

protected:
    ~Tab() = default;
};

}  // namespace ui::host_tools
