// ui/boot_warning_dialog.cpp -- see ui/boot_warning_dialog.h.

#include "ui/boot_warning_dialog.h"

#include "l10n/l10n.h"
#include "ui/native_dialog.h"

#include <string>
#include <utility>

namespace ui::boot_warning_dialog {
namespace {

namespace ND = ui::native_dialog;

void Show(std::vector<std::string> lines, std::string title, std::string tag) {
    ND::Spec spec;
    spec.tag = tag;
    spec.title = title.empty() ? l10n::T("Mod install problem") : l10n::T(title.c_str());
    for (const std::string& line : lines) spec.body.push_back({l10n::T(line.c_str()), ND::Tone::Body});
    ND::Button ok;
    ok.label = l10n::Tc("hud", "OK");
    spec.buttons.push_back(std::move(ok));
    // A warning stays until it is answered: a travel that takes the dialog away brings it back. A dialog the kit
    // could not show is not opened again (the kit logged it): the same failure would come back at once.
    spec.onDropped = [lines, title, tag](ND::Dropped why) {
        if (why == ND::Dropped::Taken) Show(lines, title, tag);
    };
    ND::Open(std::move(spec));
}

}  // namespace

void Arm(const std::vector<const char*>& lines, const char* title, const char* tag) {
    std::vector<std::string> copy;
    for (const char* line : lines)
        if (line && *line) copy.emplace_back(line);
    if (copy.empty()) return;
    Show(std::move(copy), title ? title : "", tag);
}

}  // namespace ui::boot_warning_dialog
