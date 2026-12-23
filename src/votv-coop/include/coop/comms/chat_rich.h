// coop/comms/chat_rich.h -- inline tag and emote parser for chat lines.
//
// Engine-free (no ue_wrap or ImGui includes). Splits a UTF-8 line into styled text runs and
// emote tokens while preserving the speaker nick byte span.
//
// The line is a peer's: it arrives as typed, so the parser trusts nothing in it. Tags and emotes are
// read only in the first kMaxEffectBytes bytes outside the nick and only until kMaxSegments segments
// exist; the rest of the line is plain text. A tag or shortcode that does not parse is text, and
// every byte of the line is accounted for, tags aside.

#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace coop::chat_rich {

// The bytes of a line, nick excluded, that are read for tags and emotes. A chat line is at most 203
// bytes and a feed row 255, and nothing a player types needs effects past the first sentence.
inline constexpr size_t kMaxEffectBytes = 160;

// The segments the tags and emotes of one line may make; the plain text after them is one more. A line of emoji alone makes
// two for each, the emoji and the space after it, and this holds as many as kMaxEffectBytes does.
inline constexpr size_t kMaxSegments = 48;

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
// `line`; a span that does not fit the line is ignored. Shortcodes `:name:` are turned into Emote
// segments only when `hasEmote(name, user)` returns true. Supported tags: [shake]...[/shake],
// [rainbow]...[/rainbow], and emote suffixes :name:spin, :name:shake, :name:pulse.
std::vector<Segment> Parse(std::string_view line,
                           size_t nickBegin,
                           size_t nickLen,
                           EmoteCheckFn hasEmote,
                           void* user);

// The parser's pure selftest, from the subsystem install pump, which runs every tick: the checks run on the
// first call, once per process, and later calls return that answer without output. Logs
// `chat_rich selftest: ALL PASS (N checks)` or one `chat_rich selftest FAIL: <case>` per failure.
bool RunSelftest();

}  // namespace coop::chat_rich
