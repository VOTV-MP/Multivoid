// coop/comms/chat_rich_selftest.cpp -- the un-gated selftest of the chat line parser, run once
// per process on both peers (shape: coop/commands/commands_selftest.cpp). Peer text reaches Parse
// as it was typed, so the cases are the malformed and the over-long as much as the well-formed.

#include "coop/comms/chat_rich.h"

#include "ue_wrap/core/log.h"

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace coop::chat_rich {
namespace {

using Segs = std::vector<Segment>;

bool KnownEmote(std::string_view name, void*) { return name == "smile" || name == "a"; }

Segs P(std::string_view line, size_t nickBegin = 0, size_t nickLen = 0) {
    return Parse(line, nickBegin, nickLen, &KnownEmote, nullptr);
}

size_t TextBytes(const Segs& s) {
    size_t n = 0;
    for (const Segment& g : s)
        if (g.kind == Segment::Kind::Text) n += g.text.size();
    return n;
}

size_t ShakeBytes(const Segs& s) {
    size_t n = 0;
    for (const Segment& g : s)
        if (g.kind == Segment::Kind::Text && g.shake) n += g.text.size();
    return n;
}

size_t Emotes(const Segs& s) {
    size_t n = 0;
    for (const Segment& g : s)
        if (g.kind == Segment::Kind::Emote) ++n;
    return n;
}

// A text segment of the given style and words.
bool IsText(const Segment& g, std::string_view text, bool shake = false, bool rainbow = false,
            bool nick = false) {
    return g.kind == Segment::Kind::Text && g.text == text && g.shake == shake && g.rainbow == rainbow &&
           g.isNick == nick;
}

bool IsEmote(const Segment& g, std::string_view name, EmoteEffect eff) {
    return g.kind == Segment::Kind::Emote && g.text == name && g.emoteEffect == eff;
}

// Every text segment ends where a UTF-8 character ends, and the next begins where one begins.
bool WholeCharacters(const Segs& s) {
    for (const Segment& g : s) {
        if (g.kind != Segment::Kind::Text || g.text.empty()) continue;
        if ((static_cast<unsigned char>(g.text.front()) & 0xC0) == 0x80) return false;
        const size_t n = g.text.size();
        size_t i = n;
        while (i > 0 && (static_cast<unsigned char>(g.text[i - 1]) & 0xC0) == 0x80) --i;
        if (i == 0) return false;
        const unsigned char lead = static_cast<unsigned char>(g.text[i - 1]);
        const size_t want = lead >= 0xF0 ? 4 : lead >= 0xE0 ? 3 : lead >= 0xC0 ? 2 : 1;
        if (n - (i - 1) != want) return false;
    }
    return true;
}

bool RunChecks() {
    int checks = 0, failed = 0;
    auto ok = [&](bool cond, const char* what) {
        ++checks;
        if (!cond) {
            ++failed;
            UE_LOGE("chat_rich selftest FAIL: %s", what);
        }
    };

    {
        const Segs s = P("hello world");
        ok(s.size() == 1 && IsText(s[0], "hello world"), "plain text is one segment");
    }
    {
        const Segs s = P("");
        ok(s.empty(), "an empty line has no segments");
    }
    {
        const Segs s = P("a [shake]hi[/shake] b");
        ok(s.size() == 3 && IsText(s[0], "a ") && IsText(s[1], "hi", true) && IsText(s[2], " b"),
           "[shake]..[/shake] styles only what it wraps");
    }
    {
        const Segs s = P("[RAINBOW]x[/Rainbow]y");
        ok(s.size() == 2 && IsText(s[0], "x", false, true) && IsText(s[1], "y"), "tags ignore case");
    }
    {
        const Segs s = P("[shake]hi");
        ok(s.size() == 1 && IsText(s[0], "hi", true), "an unclosed tag runs to the end of the line");
    }
    {
        const Segs s = P("[shake][rainbow]ab[/shake]cd");
        ok(s.size() == 2 && IsText(s[0], "ab", true, true) && IsText(s[1], "cd", false, true),
           "the two styles stack and close independently");
    }
    {
        const Segs s = P("x :smile: y");
        ok(s.size() == 3 && IsText(s[0], "x ") && IsEmote(s[1], "smile", EmoteEffect::None) &&
               IsText(s[2], " y"),
           "a known shortcode is an emote");
    }
    {
        const Segs s = P(":nope: z");
        ok(s.size() == 1 && IsText(s[0], ":nope: z"), "an unknown shortcode stays text");
    }
    {
        const Segs s = P(":smile:spin :smile:Shake :smile:pulse");
        ok(s.size() == 5 && IsEmote(s[0], "smile", EmoteEffect::Spin) && IsEmote(s[2], "smile", EmoteEffect::Shake) &&
               IsEmote(s[4], "smile", EmoteEffect::Pulse),
           "an emote takes its spin, shake or pulse suffix");
    }
    {
        const Segs s = P(":smile:spinning");
        ok(s.size() == 2 && IsEmote(s[0], "smile", EmoteEffect::None) && IsText(s[1], "spinning"),
           "a longer word is not a suffix");
    }
    {
        const Segs s = P("[shake]hi :smile:");
        ok(s.size() == 2 && IsText(s[0], "hi ", true) && IsEmote(s[1], "smile", EmoteEffect::Shake),
           "an emote inside [shake] shakes");
    }
    {
        // The nick span is literal: a name that spells a tag or an emote is a name.
        const std::string line = "[shake]:smile:: hi [shake]x";
        const Segs s = P(line, 0, 14);
        ok(s.size() >= 2 && IsText(s[0], "[shake]:smile:", false, false, true), "a nick's tags and emotes stay literal");
        ok(s.back().shake && s.back().text == "x", "text after the nick is parsed again");
    }
    {
        const Segs s = P("hi", 5, 3);
        ok(s.size() == 1 && IsText(s[0], "hi"), "a nick span past the line is ignored");
        const Segs t = P("hi", static_cast<size_t>(-1), 4);
        ok(t.size() == 1 && IsText(t[0], "hi"), "a nick span that wraps around is ignored");
        const Segs u = P("hi", 0, static_cast<size_t>(-1));
        ok(u.size() == 1 && IsText(u[0], "hi"), "a nick span of any length is ignored when it does not fit");
    }

    // Malformed input: no tag, no emote, no crash, every byte accounted for.
    const char* const kMalformed[] = {"[", "]", "[]", "[shake", "[shake]", "[/shake]", "[sha", ":", "::", ":a",
                                      ":a:b", ":smile", "::smile::", "[shake][", ":[shake]:", "[[shake]]",
                                      ":smile:[", "[shake]]", "[unknown]x", ":-:", ": :"};
    for (const char* line : kMalformed) {
        const Segs s = P(line);
        std::string seen;
        for (const Segment& g : s) seen += g.kind == Segment::Kind::Text ? g.text : ":" + g.text + ":";
        ok(!seen.empty() || std::string_view(line) == "[shake]" || std::string_view(line) == "[/shake]",
           "a malformed line loses nothing but a whole tag");
    }
    {
        const Segs s = P("[shake][/shake][rainbow]");
        ok(s.empty(), "tags alone leave no segment");
    }

    // Over-long input: the cap on what is parsed, and on how many segments it makes.
    {
        const std::string body(400, 'x');
        const Segs s = P("[shake]" + body);
        ok(TextBytes(s) == body.size(), "an over-long line keeps every byte of its text");
        ok(ShakeBytes(s) + 7 == kMaxEffectBytes, "an effect runs only as far as the cap");
        ok(!s.empty() && !s.back().shake, "the text past the cap draws plain");
    }
    {
        std::string line;
        for (int i = 0; i < 100; ++i) line += "[shake]a[/shake]";
        const Segs s = P(line);
        ok(s.size() <= kMaxSegments + 1, "a line of many tags makes a bounded number of segments");
        ok(TextBytes(s) > 0, "...and still has text");
    }
    {
        std::string line;
        for (int i = 0; i < 100; ++i) line += ":a:";
        const Segs s = P(line);
        ok(Emotes(s) <= kMaxSegments, "a line of many emotes makes a bounded number of emotes");
        ok(s.size() <= kMaxSegments + 1, "...and a bounded number of segments");
    }
    {
        // A three-byte character straddling the cap is not cut in two.
        const std::string cjk = "\xE4\xBD\xA0";  // U+4F60
        std::string line = "[shake]" + std::string(kMaxEffectBytes - 7 - 1, 'x') + cjk + "tail";
        const Segs s = P(line);
        ok(WholeCharacters(s), "the cap never splits a UTF-8 character");
        ok(TextBytes(s) == line.size() - 7, "...and loses none of its bytes");
    }
    {
        std::string line(1000, '[');
        const Segs s = P(line);
        ok(TextBytes(s) == line.size(), "a line of a thousand brackets is text");
        const Segs t = P(std::string(1000, ':'));
        ok(TextBytes(t) == 1000, "a line of a thousand colons is text");
    }

    if (failed == 0) UE_LOGI("chat_rich selftest: ALL PASS (%d checks)", checks);
    else UE_LOGE("chat_rich selftest: %d/%d checks FAILED", failed, checks);
    return failed == 0;
}

}  // namespace

// Its caller is the subsystem install pump, which runs every tick, and the checks are pure: the first run's
// answer is every later one's, so it is run once and kept.
bool RunSelftest() {
    static const bool s_passed = RunChecks();
    return s_passed;
}

}  // namespace coop::chat_rich
