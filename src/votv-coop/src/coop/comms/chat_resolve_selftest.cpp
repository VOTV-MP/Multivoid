// coop/comms/chat_resolve_selftest.cpp -- the selftest of where a typed line goes (coop/comms/chat_resolve.h): the
// signs, the lines that stay plain, the commands and a channel's own tab. No drill types most of them.

#include "coop/comms/chat_resolve.h"

#include "ue_wrap/core/log.h"

#include <cstdint>
#include <string_view>

namespace coop::chat_resolve {

bool RunSelftest() {
    using coop::chat_channels::Table;
    using coop::chat_channels::Word;
    constexpr uint16_t kNearby = 5, kEveryone = 7, kOoc = 9;
    Table table;
    table.rows.push_back({.id = kNearby, .word = Word::Nearby, .metres = 15});
    table.rows.push_back({.id = kEveryone, .word = Word::Everyone, .sign = '!'});
    table.rows.push_back({.id = kOoc, .word = Word::OutOfCharacter, .tab = true});

    int pass = 0, total = 0;
    auto check = [&](bool ok, const char* what) {
        ++total;
        if (ok) { ++pass; return; }
        UE_LOGE("chat-resolve selftest FAIL: %s", what);
    };
    // A line typed in the tab `tab` goes to `channel` and says `said`.
    auto goes = [&table](std::string_view line, uint16_t tab, uint16_t channel, std::string_view said) {
        const Target t = Resolve(table, line, tab);
        return !t.command && t.channel == channel && t.text == said;
    };

    check(goes("! hello", kNearby, kEveryone, "hello"), "a sign and a space send what follows to the sign's channel");
    check(goes(" !hello", kNearby, kEveryone, "hello"), "a sign after leading spaces counts");
    check(goes("!!!", kNearby, kNearby, "!!!"), "signs alone are a plain line");
    check(goes("!", kNearby, kNearby, "!"), "a lone sign is a plain line");
    check(goes("! ", kNearby, kNearby, "! "), "a sign with only a space behind it is a plain line");
    check(goes("!!a", kNearby, kEveryone, "!a"), "one sign is taken off, the next is said");
    check(goes("hello", kNearby, kNearby, "hello"), "a plain line goes to the main channel");
    check(goes("  hello", kNearby, kNearby, "  hello"), "a plain line goes as typed");
    check(goes("hi!", kNearby, kNearby, "hi!"), "a sign past the start is text");
    check(goes("#hello", kNearby, kNearby, "#hello"), "a sign no channel has is text");
    check(goes("\xD0\xBF\xD1\x80", kNearby, kNearby, "\xD0\xBF\xD1\x80"), "a multi-byte first letter is text");
    check(goes("!\xD0\xBF", kNearby, kEveryone, "\xD0\xBF"), "a multi-byte letter may follow a sign");
    check(goes("", kNearby, kNearby, ""), "an empty line goes to the main channel");
    check(goes("! hello", 0, kEveryone, "hello"), "a tab the table lacks is the main tab");
    check(goes("! hello", kOoc, kOoc, "! hello"), "a channel's own tab sends every line to it as typed");
    check(goes(" /x", kNearby, kNearby, " /x"), "a slash after a space is a plain line");
    check(Resolve(table, "/x", kNearby).command && Resolve(table, "/x", kOoc).command &&
              Resolve(table, "/x", kOoc).channel == 0,
          "a line that starts with a slash is a command in every tab");

    if (pass == total) {
        UE_LOGI("chat-resolve selftest: ALL PASS (%d checks)", total);
        return true;
    }
    UE_LOGE("chat-resolve selftest: %d/%d checks passed", pass, total);
    return false;
}

}  // namespace coop::chat_resolve
