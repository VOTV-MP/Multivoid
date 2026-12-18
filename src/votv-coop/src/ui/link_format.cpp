// ui/link_format.cpp -- see ui/link_format.h.

#include "ui/link_format.h"

#include "coop/dev/connwords_drill.h"  // RedList: the drill's red arm
#include "l10n/l10n.h"

#include <cstdio>

namespace ui::link_format {

using coop::net::LinkKind;

const char* LinkLabel(LinkKind kind) {
    switch (kind) {
        case LinkKind::Local:   return l10n::T("n/a");  // the host -- no link exists to describe
        // The drill's red arm reads the old raw word here, to prove its word table can fail.
        case LinkKind::Lan:     return coop::dev::connwords_drill::RedList() ? "LAN" : l10n::T("Local network");
        case LinkKind::Direct:  return l10n::T("Direct");
        case LinkKind::Relayed: return l10n::T("Relayed");
        case LinkKind::Unknown: break;
    }
    return l10n::T("measuring...");  // no measurement has landed yet
}

void FormatPing(int pingMs, LinkKind kind, char* out, int outLen) {
    if (!out || outLen <= 0) return;
    if (kind == LinkKind::Local)  { l10n::Fmt(out, static_cast<size_t>(outLen), "%s", l10n::T("n/a")); return; }
    if (pingMs > 0)  std::snprintf(out, static_cast<size_t>(outLen), "%dms", pingMs);
    else if (pingMs == 0) std::snprintf(out, static_cast<size_t>(outLen), "<1ms");  // sub-ms LAN
    else std::snprintf(out, static_cast<size_t>(outLen), "--");
}

}  // namespace ui::link_format
