// coop/comms/chat_sync_selftest.cpp -- the selftest of the one shaping a chat line takes before the lobby records it
// (coop/comms/chat_sync.h's ShapeChatLine), on pinned lines.

#include "coop/comms/chat_sync.h"

#include "coop/net/protocol.h"
#include "coop/text/utf8_codec.h"

#include "ue_wrap/core/log.h"

#include <string>

namespace coop::chat_sync {

bool RunChatLineSelftest() {
    int pass = 0, total = 0;
    auto check = [&](bool ok, const char* what) {
        ++total;
        if (ok) { ++pass; return; }
        UE_LOGE("chat-line selftest FAIL: %s", what);
    };
    const size_t cap = sizeof(coop::net::ChatMessagePayload{}.text);
    std::string out;
    auto refused = [&](const std::string& in) { return !ShapeChatLine(in, &out) && out.empty(); };
    auto shaped = [&](const std::string& in, const std::string& want) {
        return ShapeChatLine(in, &out) && out == want;
    };

    check(cap == 203, "the payload cap is 203 bytes");
    check(refused("\xE2\x80\xA8"), "a line of only U+2028 is refused");
    check(refused("\x7F"), "a line of only DEL is refused");
    check(refused("\xE2\x80\xA8 \xE2\x80\xA8"),
          "U+2028, a space and U+2028 leave nothing: the space is edge whitespace");
    check(shaped("  hi  ", "hi"), "edge whitespace is trimmed");
    check(shaped("a\xE2\x80\xA8" "b", "ab"), "U+2028 inside a line is dropped");
    check(shaped("a\xC2\x85" "b", "ab"), "U+0085 inside a line is dropped");
    check(shaped("a\tb", "a\tb"), "an inner TAB is kept");
    check(refused(std::string("\xE2\x80\x01\xA8", 4)),
          "an ill-formed sequence is refused whole, not repaired into U+2028");
    {
        const std::string longLine(300, 'x');
        check(ShapeChatLine(longLine, &out) && out.size() == cap && out == longLine.substr(0, cap),
              "a 300-byte ASCII line is capped to the payload's bytes");
    }
    {
        // 202 ASCII bytes then sixteen 3-byte characters (U+20AC): 250 bytes, ending in a 3-byte
        // character, and the first of them spans bytes 202..204, across the 203-byte cap.
        std::string straddle(202, 'x');
        for (int i = 0; i < 16; ++i) straddle += "\xE2\x82\xAC";
        std::wstring wide;
        const bool ok = ShapeChatLine(straddle, &out);
        check(straddle.size() == 250 && ok && out.size() <= cap && out == std::string(202, 'x') &&
              coop::text::FromUtf8Strict(out.data(), out.size(), &wide),
              "a character straddling the cap is cut whole, leaving well-formed UTF-8");
    }

    if (pass == total) {
        UE_LOGI("chat-line selftest: ALL PASS (%d checks)", total);
        return true;
    }
    UE_LOGE("chat-line selftest: %d/%d checks passed", pass, total);
    return false;
}

}  // namespace coop::chat_sync
