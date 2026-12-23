// ui/mod_settings/mod_settings_content.cpp -- see mod_settings_content.h.

#include "mod_settings_content.h"

#include "coop/content_policy/policy.h"
#include "coop/content_policy/server_memory.h"
#include "l10n/l10n.h"
#include "ui/mod_settings/mod_settings.h"
#include "ui/native_dialog.h"

#include <utility>

namespace ui::mod_settings {
namespace {
bool g_forgetNothing = false;   // the headers drill's red arm
}  // namespace

void DevForgetNothing(bool on) { g_forgetNothing = on; }

}  // namespace ui::mod_settings

namespace ui::mod_settings::detail::content {

void AskForget() {
    namespace ND = ui::native_dialog;
    ND::Spec spec;
    spec.tag = "content_forget";
    spec.title = l10n::T("Remembered servers");
    const size_t n = coop::content_policy::server_memory::Count();
    if (n == 0) {
        spec.body.push_back({l10n::T("No server is remembered."), ND::Tone::Body, {}});
        ND::Button ok;
        ok.label = l10n::Tc("hud", "OK");
        spec.buttons.push_back(std::move(ok));
    } else {
        char line[200];
        l10n::Fmt(line, sizeof(line),
                  l10n::Tn("Forget your answer for %d server? It will ask you again.",
                           "Forget your answers for %d servers? Each will ask you again.", n),
                  static_cast<int>(n));
        spec.body.push_back({line, ND::Tone::Body, {}});
        // Forgetting cannot be undone: a stray Enter must not do it. Escape keeps them.
        spec.enterAnswers = false;
        ND::Button keep;
        keep.label = l10n::T("Keep them");
        keep.role = ND::Role::Back;
        ND::Button forget;
        forget.label = l10n::T("Forget");
        forget.role = ND::Role::Confirm;
        forget.onClick = [] {
            if (!g_forgetNothing) coop::content_policy::ForgetRemembered();
        };
        spec.buttons.push_back(std::move(keep));
        spec.buttons.push_back(std::move(forget));
    }
    ND::Open(std::move(spec));
}

}  // namespace ui::mod_settings::detail::content
