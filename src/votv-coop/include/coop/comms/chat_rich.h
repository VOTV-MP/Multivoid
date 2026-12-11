// coop/comms/chat_rich.h -- inline tag and emote parser for chat lines.
//
// Engine-free (no ue_wrap or ImGui includes). Splits a UTF-8 line into styled text runs and
// emote tokens while preserving the speaker nick byte span.

#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace coop::chat_rich {

enum class EmoteEffect : uint8_t { None, Spin, Shake, Pulse };

struct Segment {
    enum class Kind : uint8_t { Text, Emote };
    Kind        kind = Kind::Text;
    std::string text;          // UTF-8 text (for Text) or emote shortcode without colons (for Emote)
    bool        isNick = false;
    bool        shake = false;
    bool        rainbow = false;
    EmoteEffect emoteEffect = EmoteEffect::None;
};

using EmoteCheckFn = bool (*)(std::string_view name, void* user);

// Whether `c` may appear in an emote shortcode (letters, digits, '_' and '-').
bool IsEmoteChar(char c);

// Parse `line` into inline segments. `nickBegin`/`nickLen` mark the speaker's nick span inside
// `line`. Shortcodes `:name:` are turned into Emote segments only when `hasEmote(name, user)`
// returns true. Supported tags: [shake]...[/shake], [rainbow]...[/rainbow], and emote suffixes
// :name:spin, :name:shake, :name:pulse.
std::vector<Segment> Parse(std::string_view line,
                           size_t nickBegin,
                           size_t nickLen,
                           EmoteCheckFn hasEmote,
                           void* user);

}  // namespace coop::chat_rich
