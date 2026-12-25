// ui/services_turn_on.h -- the "Turn on" button's press, shared by the server list and the Join by code window: the Online services
// row (net.online_services) is written on where the player needs it. The press is the consent, so the text beside each button says
// what it switches on. Each screen takes the change as an event (coop::net::online_services::OnChange). Game thread only.

#pragma once

namespace ui::services_turn_on {

// Writes the row on. Returns the msgid the screen says about the write, or null when it was saved.
const char* Press();

}  // namespace ui::services_turn_on
