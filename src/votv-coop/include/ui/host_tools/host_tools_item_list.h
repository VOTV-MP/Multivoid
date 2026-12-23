// ui/host_tools/host_tools_item_list.h -- the Items tab's left pane and its search box: the game's prop names a player is
// offered, searched and windowed, with the picked one marked. Its owner hears a pick. Game thread only.

#pragma once

#include "ui/host_tools/host_tools_list_entry.h"
#include "ui/native_row_list.h"

#include <memory>
#include <string>
#include <vector>

namespace ui::native_text_field { struct Field; }

namespace ui::host_tools {

class ItemList final : public ui::native_row_list::Owner {
public:
    // A row was clicked: the picked name may be new, `doubled` for a double click.
    using PickedFn = void (*)(bool doubled);

    // The search box into `head` and the list into `column`, both VerticalBoxes; `barDonor` as ui/native_row_list takes it.
    bool Build(void* head, void* column, void* barDonor, PickedFn picked);
    // The catalogue's names as they are now; a call with the list it already shows does nothing.
    void Load();
    // The pane came up again, and it went away.
    void Shown() { list_.OnShown(); }
    void Blur();
    // The widgets are going or gone: drops every pointer and the pick, touching no widget. Idempotent.
    void Forget();

    const std::string& Picked() const { return picked_; }
    bool Listed() const { return names_ != nullptr; }
    std::string NameAt(int rank) const;
    ui::native_row_list::List& Rows() { return list_; }
    // [dev] The search box, and whether it has the keyboard.
    void* DevSearchBox() const;
    bool DevSearchFocused() const;

    int Count() override { return static_cast<int>(index_.size()); }
    bool BuildEntry(int entry, void* btn) override;
    void Bind(int entry, int rank) override;
    void Paint(int entry, int rank, bool hovered) override;
    std::string KeyOf(int rank) override { return NameAt(rank); }
    void OnClick(int rank, bool doubled) override;

    // From the search box's change.
    void SearchChanged();

private:
    struct Entry {
        list_entry::Widgets widgets;
        std::string name;   // what the text holds
        int look = -1;      // 0 plain, 1 hovered, 2 picked; -1 never painted
    };

    void Filter();

    ui::native_row_list::List list_;
    ui::native_text_field::Field* search_ = nullptr;
    void* loading_ = nullptr;   // the sentence over a list the game has not filled yet
    PickedFn onPicked_ = nullptr;
    std::shared_ptr<const std::vector<std::string>> names_;   // held: a list freed under a pointer could return at it
    std::vector<int> offered_;   // the names this player is offered
    std::vector<int> index_;     // ... that the search keeps, in the order shown
    std::vector<Entry> entries_;
    std::string filter_;
    std::string picked_;
    bool loaded_ = false;        // the list has been read since the build
};

}  // namespace ui::host_tools
