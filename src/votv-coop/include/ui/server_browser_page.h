// ui/server_browser_page.h -- what the browser's own parts ask of the browser's page: its footer buttons and the input windows
// reached from it. The browser (`ui/server_browser_native`) owns them and builds them, so it is the one that reaches down; a
// part that must open, close or ask about the page it sits in goes through this handle, which the browser fills in when its
// screen is first driven. Without it a part would call back up into the browser and the two would use each other in a circle.
// Safe from the game thread only, as the page is.

#pragma once

namespace ui::server_browser_page {

// The browser's own entry points a part may call. Any may be null: a part asking before the browser is installed finds no
// page on show.
struct Ops {
    void (*open)();       // show the browser (deferred to the next menu tick)
    void (*close)();      // hide it (deferred)
    bool (*closeNow)();   // hide it now so a sibling screen can take the switcher; true while that hide is still held
    bool (*isOpen)();     // whether it is the screen on show
};

// Called by the browser on its first menu tick.
void Install(const Ops& ops);

void Open();
void Close();
bool CloseNow();   // false with no page installed: nothing is up to hand over
bool IsOpen();     // false with no page installed

}  // namespace ui::server_browser_page
