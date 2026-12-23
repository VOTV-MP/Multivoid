// coop/dev/language_probe.cpp -- see coop/dev/language_probe.h. Read-only.

#include "coop/dev/language_probe.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "l10n/l10n.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/game_language.h"
#include "ue_wrap/engine/level_name.h"
#include "ue_wrap/engine/ui_menu.h"

namespace coop::dev::language_probe {
namespace {

namespace GT = ue_wrap::game_thread;
namespace GL = ue_wrap::game_language;

bool On() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::ui_language_probe);
    return s;
}

void Say(const char* where) { UE_LOGI("language_probe: %s %s", where, Values().c_str()); }

}  // namespace

std::string Values() {
    const char* const catalogue = l10n::ActiveLocale();
    return "language=" + GL::Current() + " locale=" + GL::Locale() + " culture=" + GL::Culture() +
           " windows=" + l10n::WindowsLanguage() + " catalogue=" + (*catalogue ? catalogue : "none");
}

void* MainMenu() {
    void* const menu = ue_wrap::ui_menu::GamemodeMenu();
    if (!menu || ue_wrap::ui_menu::IsPauseInstance(menu)) return nullptr;
    if (GT::TransparentBypassActive() || ue_wrap::engine::CurrentLevelName() != L"menu") return nullptr;
    return menu;
}

void AtBoot() {
    if (On()) GT::Post([] { Say("boot"); });
}

void OnFrameTail() {
    static bool s_said = false;
    if (s_said || !On() || !MainMenu()) return;
    s_said = true;
    Say("menu");
}

}  // namespace coop::dev::language_probe
