// ui/host_tools/host_tools_event_list.h -- the Events tab's left pane and its search box: the game's events this player is
// offered, under a folding header for each kind, searched by name, kind, time and description, with the picked one marked.
// Its owner hears a pick. Game thread only.

#pragma once

#include "coop/dev/event_trigger.h"
#include "ui/host_tools/host_tools_list_entry.h"
#include "ui/native_row_list.h"

#include <array>
#include <string>
#include <vector>

namespace ui::native_text_field { struct Field; }

namespace ui::host_tools {

class EventList final : public ui::native_row_list::Owner {
public:
    // A row was clicked: the picked event may be new.
    using PickedFn = void (*)();

    // The search box into `head` and the list into `column`, both VerticalBoxes; `barDonor` as ui/native_row_list takes it.
    bool Build(void* head, void* column, void* barDonor, PickedFn picked);
    // The rows for the host (every event) or a guest (those the host's judge allows a player), as the search and the folds
    // keep them.
    void Load(bool authority);
    // The pane came up again, and it went away.
    void Shown() { list_.OnShown(); }
    void Blur();
    // The widgets are going or gone: drops every pointer, the search and the pick, touching no widget. Idempotent.
    void Forget();

    const coop::dev::event_trigger::EventInfo* Picked() const { return picked_; }
    // The rank of an event's row, -1 when it is not shown.
    int RankOf(const char* name) const;
    ui::native_row_list::List& Rows() { return list_; }
    const ui::native_text_field::Field* Search() const { return search_; }

    int Count() override { return static_cast<int>(rows_.size()); }
    bool BuildEntry(int entry, void* btn) override;
    void Bind(int entry, int rank) override;
    void Paint(int entry, int rank, bool hovered) override;
    std::string KeyOf(int rank) override;
    void OnClick(int rank, bool doubled) override;

    // From the search box's change.
    void SearchChanged();

private:
    struct Row {
        const coop::dev::event_trigger::EventInfo* event = nullptr;   // null: the header of `kind`
        coop::dev::event_trigger::Category kind = coop::dev::event_trigger::Category::COUNT;
    };
    struct Entry {
        list_entry::Widgets widgets;
        Row row;              // what the texts hold
        int sign = -1;        // the fold sign a header shows, -1 never written
        int look = -1;        // the list_entry::Look painted, -1 never
    };

    bool Folded(coop::dev::event_trigger::Category kind) const;
    void Filter();

    ui::native_row_list::List list_;
    ui::native_text_field::Field* search_ = nullptr;
    PickedFn onPicked_ = nullptr;
    const coop::dev::event_trigger::EventInfo* picked_ = nullptr;
    std::vector<Row> rows_;
    std::vector<Entry> entries_;
    std::array<bool, static_cast<size_t>(coop::dev::event_trigger::Category::COUNT)> folded_{};
    std::string filter_;
    bool authority_ = false;
};

}  // namespace ui::host_tools
