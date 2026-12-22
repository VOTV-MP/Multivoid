// ui/native_tabs.h -- one tab strip for the native screens: a row of the shell's buttons, 32 high with 8 between, the chosen
// one tinted as a picked card is (ui/native_screen CardPicked), the others keeping the button's own brushes, which draw their
// hover and press. The strip holds no choice and binds no click: its screen says which tab is chosen and binds each Button to
// its own handler. Widgets die with their menu, so the screen calls Forget then. Game thread only.

#pragma once

#include <string>
#include <vector>

namespace ui::native_tabs {

class Tabs {
public:
    // The tabs into `strip`, a HorizontalBox, one per label, each as wide as its label and styled from `donorBtn` (the game's
    // own button). None is painted yet. False when a widget did not spawn.
    bool Build(void* strip, void* donorBtn, const std::vector<std::wstring>& labels);
    // The widgets died with their menu: drops every pointer, and the event rows of the buttons. Idempotent.
    void Forget();

    // Tab `chosen` wears the picked tint, the rest their own; only a tab whose look changed is written.
    void Paint(int chosen);

    // The tab whose button is `widget`, or -1; tab `i`'s button, null for no such tab; how many there are.
    int   IndexOf(void* widget) const;
    void* Button(int i) const;
    int   Count() const { return static_cast<int>(tabs_.size()); }

private:
    struct Tab {
        void* btn = nullptr;      // the source of the tab's click
        int   look = -1;          // what it was last drawn as (1 chosen, 0 not), -1 never
    };
    std::vector<Tab> tabs_;
};

}  // namespace ui::native_tabs
