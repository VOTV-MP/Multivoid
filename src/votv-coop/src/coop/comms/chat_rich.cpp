// coop/comms/chat_rich.cpp -- see coop/comms/chat_rich.h.

#include "coop/comms/chat_rich.h"

namespace coop::chat_rich {
namespace {

char LowerAscii(char c) { return (c >= 'A' && c <= 'Z') ? static_cast<char>(c + ('a' - 'A')) : c; }

bool EqNoCase(std::string_view a, std::string_view b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i)
        if (LowerAscii(a[i]) != LowerAscii(b[i])) return false;
    return true;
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
    const bool hasNick = (nickLen > 0 && nickBegin + nickLen <= n);
    const size_t nickEnd = hasNick ? (nickBegin + nickLen) : 0;

    bool shake = false;
    bool rainbow = false;
    size_t i = 0;

    while (i < n) {
        const bool inNick = hasNick && i >= nickBegin && i < nickEnd;
        const size_t bound = inNick ? nickEnd : (hasNick && i < nickBegin ? nickBegin : n);

        // Keep the nick span literal (never strip tags or parse emotes inside a player's name).
        if (!inNick) {
            if (line[i] == '[') {
                const size_t close = line.find(']', i + 1);
                if (close != std::string_view::npos && close < bound) {
                    const std::string_view tag = line.substr(i + 1, close - (i + 1));
                    if (EqNoCase(tag, "shake")) { shake = true; i = close + 1; continue; }
                    if (EqNoCase(tag, "/shake")) { shake = false; i = close + 1; continue; }
                    if (EqNoCase(tag, "rainbow")) { rainbow = true; i = close + 1; continue; }
                    if (EqNoCase(tag, "/rainbow")) { rainbow = false; i = close + 1; continue; }
                }
            }

            if (line[i] == ':' && hasEmote) {
                size_t j = i + 1;
                while (j < bound && (j - (i + 1)) < 32 && IsEmoteChar(line[j])) ++j;
                if (j > i + 1 && j < bound && line[j] == ':') {
                    const std::string_view name = line.substr(i + 1, j - (i + 1));
                    if (hasEmote(name, user)) {
                        EmoteEffect eff = EmoteEffect::None;
                        size_t nextPos = j + 1;
                        size_t m = nextPos;
                        while (m < bound && IsEmoteChar(line[m])) ++m;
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
                        continue;
                    }
                }
            }
        }

        // Emit plain byte (advancing until next potential tag/emote/nick boundary).
        size_t next = i + 1;
        while (next < bound && (inNick || (line[next] != '[' && line[next] != ':'))) ++next;
        PushText(out, line.substr(i, next - i), inNick, inNick ? false : shake, inNick ? false : rainbow);
        i = next;
    }

    return out;
}

}  // namespace coop::chat_rich
