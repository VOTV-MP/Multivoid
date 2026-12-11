// coop/comms/chat_rich.cpp -- see coop/comms/chat_rich.h.

#include "coop/comms/chat_rich.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"

#include <algorithm>
#include <utility>

namespace coop::chat_rich {
namespace {

constexpr size_t kMaxTagLen = 8;      // "/rainbow", the longest tag name
constexpr size_t kMaxEmoteName = 32;  // a shortcode longer than this is not one
constexpr size_t kMaxSuffix = 6;      // one longer than "shake" and "pulse": a longer word is not a suffix

// Dev red (chat_rich_nocap): no cap on what is parsed, so a long line's effect runs to its end.
bool NoCap() {
    static const bool v = coop::config::ResolveFlag(::coop::config_registry::rows::chat_rich_nocap);
    return v;
}

char LowerAscii(char c) { return (c >= 'A' && c <= 'Z') ? static_cast<char>(c + ('a' - 'A')) : c; }

bool EqNoCase(std::string_view a, std::string_view b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i)
        if (LowerAscii(a[i]) != LowerAscii(b[i])) return false;
    return true;
}

bool IsContinuation(char c) { return (static_cast<unsigned char>(c) & 0xC0) == 0x80; }

// The largest position at or before `pos` where a UTF-8 character begins (or the line ends).
size_t CharBoundary(std::string_view s, size_t pos) {
    while (pos > 0 && pos < s.size() && IsContinuation(s[pos])) --pos;
    return pos;
}

void PushText(std::vector<Segment>& out, std::string_view sv, bool isNick, bool shake, bool rainbow) {
    if (sv.empty()) return;
    if (!out.empty() && out.back().kind == Segment::Kind::Text &&
        out.back().isNick == isNick && out.back().shake == shake && out.back().rainbow == rainbow) {
        out.back().text.append(sv);
        return;
    }
    Segment s;
    s.kind = Segment::Kind::Text;
    s.text.assign(sv);
    s.isNick = isNick;
    s.shake = shake;
    s.rainbow = rainbow;
    out.push_back(std::move(s));
}

}  // namespace

bool IsEmoteChar(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
           (c >= '0' && c <= '9') || c == '_' || c == '-';
}

std::vector<Segment> Parse(std::string_view line,
                           size_t nickBegin,
                           size_t nickLen,
                           EmoteCheckFn hasEmote,
                           void* user) {
    std::vector<Segment> out;
    const size_t n = line.size();
    const bool hasNick = nickLen > 0 && nickLen <= n && nickBegin <= n - nickLen;
    const size_t nickEnd = hasNick ? (nickBegin + nickLen) : 0;
    const bool capped = !NoCap();

    // Bytes outside the nick that tags and emotes may still take; spent as the line is read.
    size_t budget = capped ? kMaxEffectBytes : n;
    bool shake = false;
    bool rainbow = false;
    size_t i = 0;

    while (i < n) {
        const bool inNick = hasNick && i >= nickBegin && i < nickEnd;
        const size_t bound = inNick ? nickEnd : (hasNick && i < nickBegin ? nickBegin : n);

        // The nick span stays literal: a player's name never has its tags stripped or its emotes parsed.
        if (inNick) {
            PushText(out, line.substr(i, bound - i), true, false, false);
            i = bound;
            continue;
        }

        // Past the cap on bytes or on segments, the rest of the stretch is plain text.
        if (budget == 0 || (capped && out.size() >= kMaxSegments)) {
            PushText(out, line.substr(i, bound - i), false, false, false);
            i = bound;
            continue;
        }

        // Tags and emotes must end inside `limit`: the stretch, and what the budget leaves.
        const size_t limit = std::min(bound, i + std::min(budget, n - i));
        const size_t start = i;

        if (line[i] == '[') {
            size_t close = std::string_view::npos;
            const size_t scanEnd = std::min(limit, i + 1 + kMaxTagLen + 1);
            for (size_t k = i + 1; k < scanEnd; ++k) {
                if (line[k] == ']') { close = k; break; }
            }
            if (close != std::string_view::npos) {
                const std::string_view tag = line.substr(i + 1, close - (i + 1));
                bool known = true;
                if (EqNoCase(tag, "shake")) shake = true;
                else if (EqNoCase(tag, "/shake")) shake = false;
                else if (EqNoCase(tag, "rainbow")) rainbow = true;
                else if (EqNoCase(tag, "/rainbow")) rainbow = false;
                else known = false;
                if (known) {
                    i = close + 1;
                    budget -= std::min(budget, i - start);
                    continue;
                }
            }
        }

        if (line[i] == ':' && hasEmote) {
            size_t j = i + 1;
            while (j < limit && (j - (i + 1)) < kMaxEmoteName && IsEmoteChar(line[j])) ++j;
            if (j > i + 1 && j < limit && line[j] == ':') {
                const std::string_view name = line.substr(i + 1, j - (i + 1));
                if (hasEmote(name, user)) {
                    EmoteEffect eff = EmoteEffect::None;
                    size_t nextPos = j + 1;
                    size_t m = nextPos;
                    while (m < limit && (m - nextPos) < kMaxSuffix && IsEmoteChar(line[m])) ++m;
                    if (m > nextPos) {
                        const std::string_view mod = line.substr(nextPos, m - nextPos);
                        if (EqNoCase(mod, "spin")) { eff = EmoteEffect::Spin; nextPos = m; }
                        else if (EqNoCase(mod, "shake")) { eff = EmoteEffect::Shake; nextPos = m; }
                        else if (EqNoCase(mod, "pulse")) { eff = EmoteEffect::Pulse; nextPos = m; }
                    }
                    if (eff == EmoteEffect::None && shake) eff = EmoteEffect::Shake;
                    Segment s;
                    s.kind = Segment::Kind::Emote;
                    s.text.assign(name);
                    s.emoteEffect = eff;
                    out.push_back(std::move(s));
                    i = nextPos;
                    budget -= std::min(budget, i - start);
                    continue;
                }
            }
        }

        // Plain text up to the next byte a tag or emote could begin at, or to the cap; a cut never
        // lands inside a UTF-8 character.
        size_t next = i + 1;
        while (next < limit && line[next] != '[' && line[next] != ':') ++next;
        if (next == limit && limit < bound) {
            next = CharBoundary(line, next);
            if (next <= i) {
                next = i + 1;
                while (next < bound && IsContinuation(line[next])) ++next;
            }
        }
        PushText(out, line.substr(i, next - i), false, shake, rainbow);
        i = next;
        budget -= std::min(budget, i - start);
    }

    return out;
}

}  // namespace coop::chat_rich
