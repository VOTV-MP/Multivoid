// harness/language_wiring.cpp -- see harness/language_wiring.h.

#include "harness/language_wiring.h"

#include "coop/items/signal_module.h"
#include "coop/items/walkie_item.h"
#include "coop/language/language_choice.h"
#include "ui/browser_input_screens.h"
#include "ui/chat/chat_lines.h"
#include "ui/host_bar.h"
#include "ui/host_tools/spawn_menu_strip.h"
#include "ui/mod_settings/mod_settings.h"
#include "ui/multiplayer_menu.h"
#include "ui/pause_players/pause_players.h"
#include "ui/server_browser_native.h"
#include "ui/skins_screen/skins_screen.h"
#include "ui/thanks_roll.h"
#include "ui/voice_lines.h"

namespace harness::language_wiring {

void Install() {
    namespace LC = coop::language_choice;
    LC::OnChange(&coop::multiplayer_menu::OnLanguageChanged);
    LC::OnChange(&ui::mod_settings::OnLanguageChanged);
    LC::OnChange(&ui::server_browser_native::OnLanguageChanged);
    LC::OnChange(&ui::browser_input_screens::OnLanguageChanged);
    LC::OnChange(&ui::host_bar::OnLanguageChanged);
    LC::OnChange(&ui::thanks_roll::OnLanguageChanged);
    LC::OnChange(&ui::pause_players::OnLanguageChanged);
    LC::OnChange(&ui::host_tools::spawn_menu_strip::OnLanguageChanged);
    LC::OnChange(&ui::chat_lines::OnLanguageChanged);
    LC::OnChange(&ui::voice_lines::OnLanguageChanged);
    LC::OnChange(&ui::skins_screen::OnLanguageChanged);
    LC::OnChange(&coop::walkie_item::OnLanguageChanged);
    LC::OnChange(&coop::signal_module::OnLanguageChanged);
}

}  // namespace harness::language_wiring
