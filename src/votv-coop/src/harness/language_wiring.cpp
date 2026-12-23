// harness/language_wiring.cpp -- see harness/language_wiring.h.

#include "harness/language_wiring.h"

#include "coop/language/language_choice.h"
#include "ui/multiplayer_menu.h"

namespace harness::language_wiring {

void Install() {
    namespace LC = coop::language_choice;
    LC::OnChange(&coop::multiplayer_menu::OnLanguageChanged);
}

}  // namespace harness::language_wiring
