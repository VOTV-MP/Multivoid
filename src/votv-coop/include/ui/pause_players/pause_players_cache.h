// ui/pause_players/pause_players_cache.h -- the Players page writes a widget field only when its value moved. A page part keeps beside its
// widgets what they hold now (an optional text, a colour, a visibility), and these helpers compare before they dispatch: a ping
// tick on one row then costs the ping text and nothing else. The held value is unset until the first write. Game thread only.

#pragma once

#include "ue_wrap/engine/engine_widget.h"

#include <cstdint>
#include <optional>
#include <string>

namespace ui::pause_players::cache {

inline bool SameColor(const ue_wrap::FLinearColor& a, const ue_wrap::FLinearColor& b) {
    return a.R == b.R && a.G == b.G && a.B == b.B && a.A == b.A;
}

inline void PutText(void* widget, std::optional<std::wstring>& held, const std::wstring& text) {
    if (held && *held == text) return;
    ue_wrap::engine::SetWidgetText(widget, text.c_str());
    held = text;
}

inline void PutColor(void* widget, std::optional<ue_wrap::FLinearColor>& held, const ue_wrap::FLinearColor& color) {
    if (held && SameColor(*held, color)) return;
    ue_wrap::engine::SetTextBlockColorDispatch(widget, color);
    held = color;
}

// `held` is the visibility last written (-1 = none yet); `vis` is an ESlateVisibility byte.
inline void PutVisible(void* widget, int& held, int vis) {
    if (held == vis) return;
    ue_wrap::engine::SetWidgetVisibility(widget, static_cast<uint8_t>(vis));
    held = vis;
}

}  // namespace ui::pause_players::cache
