// ui/data_place_window.h -- the window where the player says which folder a sort of the mod's files is kept in: the
// mod's folder, beside the game's saves, or another. It only orders: coop/mod_data/data_place makes the change at the
// next start. Game thread.

#pragma once

#include "coop/mod_data/place_state.h"
#include "coop/subscription/subscriber_list.h"

#include <string>

namespace ui::data_place_window {

// Called after an order or a cancel that was taken, so a screen that shows the folders reads them again.
extern coop::subscription::SubscriberList<> ordered;

// Opens the window for `group`, on the ordered choice, else the one in force, or on `suggest` when it is not empty.
void Open(coop::data_place::Group group, const std::wstring& suggest = {});
void Close(const char* why);

// Dev, for the drill: the window's widgets, null when it is not up. `line` says where the files will lie or why they
// cannot; `status` what an order got.
struct Parts {
    void* modBox = nullptr;
    void* savesBox = nullptr;
    void* otherBox = nullptr;
    void* field = nullptr;
    void* browse = nullptr;
    void* cancel = nullptr;
    void* cancelChange = nullptr;  // null when nothing is ordered
    void* order = nullptr;
    void* line = nullptr;
    void* foot = nullptr;
    void* status = nullptr;
};
const Parts* DevParts();
// Dev: the order button answers a press now.
bool DevOrderLive();

}  // namespace ui::data_place_window
