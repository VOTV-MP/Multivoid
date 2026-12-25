// ui/mod_settings/mod_settings_description.cpp -- a row's hover text (the slot's `description`, which the game reads when the
// pointer is on the row), written in one place so that a language change or a combo's new choice keeps the reason a closed row
// gives. A fact row's text comes with its value instead (mod_settings_section.cpp, FillInfo). Game thread.

#include "mod_settings_detail.h"

#include "coop/text/utf8_codec.h"
#include "l10n/l10n.h"
#include "ue_wrap/core/field_io.h"

#include <string>

namespace ui::mod_settings::detail {

bool DescribeRow(size_t i, const Entry& e) {
    const Section& sec = Sec();
    void* const row = sec.row[i].Get();
    if (!row) return false;
    std::wstring text;
    if (sec.why[i]) text = coop::text::FromUtf8Lossy(l10n::T(sec.why[i])) + L"\n\n";
    text += coop::text::FromUtf8Lossy(l10n::T(e.desc));
    text += sec.about[i];
    return ue_wrap::field_io::WriteTextProperty(row, L"description", text.c_str());
}

}  // namespace ui::mod_settings::detail
