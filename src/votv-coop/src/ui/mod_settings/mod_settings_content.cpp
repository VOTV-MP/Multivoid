// ui/mod_settings/mod_settings_content.cpp -- see mod_settings_content.h.

#include "mod_settings_content.h"

#include "coop/content_policy/offer.h"   // the words of a size
#include "coop/content_policy/policy.h"
#include "coop/content_policy/server_memory.h"
#include "coop/content_store/content_store.h"
#include "l10n/l10n.h"
#include "ui/mod_settings/mod_settings.h"
#include "ui/native_dialog.h"

#include <string>
#include <utility>

namespace ui::mod_settings {
namespace {
bool g_forgetNothing = false;   // the headers drill's red arm

// A dialog that only says something takes one button.
void AddOk(ui::native_dialog::Spec& spec) {
    ui::native_dialog::Button ok;
    ok.label = l10n::Tc("hud", "OK");
    spec.buttons.push_back(std::move(ok));
}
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
        AddOk(spec);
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

void AskClear() {
    namespace ND = ui::native_dialog;
    namespace Store = coop::content_store;
    ND::Spec spec;
    spec.tag = "content_clear";
    spec.title = l10n::T("Downloaded files");
    const Store::Now now = Store::Current();
    if (now.state == Store::State::Scanning) {
        spec.body.push_back({l10n::T("The files are still being counted. Try again in a moment."), ND::Tone::Body, {}});
        AddOk(spec);
    } else if (now.state != Store::State::On) {
        spec.body.push_back({l10n::T("Files cannot be kept on this PC now. The log says why."), ND::Tone::Body, {}});
        AddOk(spec);
    } else if (now.files == 0) {
        spec.body.push_back({l10n::T("Nothing is kept."), ND::Tone::Body, {}});
        AddOk(spec);
    } else {
        char line[300];
        const std::string size = coop::content_policy::offer::BytesText(now.bytes);
        l10n::Fmt(line, sizeof(line),
                  l10n::Tn("%1$d file, %2$s. It is downloaded again when a server shows it.",
                           "%1$d files, %2$s. They are downloaded again when a server shows them.", now.files),
                  static_cast<int>(now.files), size.c_str());
        spec.body.push_back({line, ND::Tone::Body, {}});
        // Deleting cannot be undone: a stray Enter must not do it. Escape keeps them.
        spec.enterAnswers = false;
        ND::Button keep;
        keep.label = l10n::T("Keep them");
        keep.role = ND::Role::Back;
        ND::Button clear;
        clear.label = l10n::Tc("downloaded files", "Clear");
        clear.role = ND::Role::Confirm;
        clear.onClick = [] { coop::content_store::Clear(); };
        spec.buttons.push_back(std::move(keep));
        spec.buttons.push_back(std::move(clear));
    }
    ND::Open(std::move(spec));
}

}  // namespace ui::mod_settings::detail::content
