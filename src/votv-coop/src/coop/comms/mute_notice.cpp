// coop/comms/mute_notice.cpp -- see coop/comms/mute_notice.h.

#include "coop/comms/mute_notice.h"

#include "coop/comms/chat_feed.h"
#include "coop/net/protocol.h"
#include "coop/text/utf8_codec.h"
#include "l10n/l10n.h"
#include "ue_wrap/core/hot_path_guard.h"
#include "ue_wrap/core/log.h"

#include <cstring>
#include <mutex>

namespace coop::mute_notice {
namespace {

using coop::net::MuteNoticePayload;
using coop::net::MuteNoticeWhat;

// [dev] What was taken, by `what`. Game thread.
struct Taken {
    uint32_t count = 0;
    Notice   last;
};
Taken g_taken[static_cast<size_t>(MuteNoticeWhat::NameHeld) + 1];

std::string Words(TimeSpan span) {
    char text[64];
    const char* fmt = span.unit == Unit::Minutes ? l10n::Tn("%u min", "%u min", span.count)
                      : span.unit == Unit::Hours ? l10n::Tn("%u hour", "%u hours", span.count)
                                                 : l10n::Tn("%u day", "%u days", span.count);
    l10n::Fmt(text, sizeof(text), fmt, span.count);
    return text;
}

// The feed line a notice becomes.
std::string LineFor(const Notice& n) {
    const bool ends = n.secondsLeft != 0;
    const std::string span = ends ? Words(RoundUpSpan(n.secondsLeft)) : std::string();
    char line[384];
    line[0] = '\0';
    switch (n.what) {
    case MuteNoticeWhat::Muted:
        if (ends && !n.reason.empty())
            l10n::Fmt(line, sizeof(line), l10n::T("You are muted for %1$s: %2$s"), span.c_str(), n.reason.c_str());
        else if (ends)
            l10n::Fmt(line, sizeof(line), l10n::T("You are muted for %s."), span.c_str());
        else if (!n.reason.empty())
            l10n::Fmt(line, sizeof(line), l10n::T("You are muted until someone lifts it: %s"), n.reason.c_str());
        else
            return l10n::T("You are muted until someone lifts it.");
        break;
    case MuteNoticeWhat::LineRefused:
        if (!ends) return l10n::T("Your message was not sent: you are muted.");
        l10n::Fmt(line, sizeof(line), l10n::T("Your message was not sent: you are muted for another %s."),
                  span.c_str());
        break;
    case MuteNoticeWhat::Lifted:
        return l10n::T("You can talk again.");
    case MuteNoticeWhat::NameHeld:
        return l10n::T("The others will see your new name when the mute ends.");
    }
    return line;
}

bool RunBody() {
    int pass = 0, total = 0;
    auto check = [&](bool ok, const char* what) {
        ++total;
        if (ok) { ++pass; return; }
        UE_LOGE("mute_notice selftest FAIL: %s", what);
    };
    auto read = [](const MuteNoticePayload& p, Notice* out) {
        return Read(reinterpret_cast<const uint8_t*>(&p), sizeof(p), out);
    };

    // 1. The bytes there and back.
    {
        const MuteNoticePayload p = Make(MuteNoticeWhat::Muted, 3600, "spam");
        Notice n;
        check(p.reasonLen == 4 && read(p, &n) && n.what == MuteNoticeWhat::Muted && n.secondsLeft == 3600 &&
                  n.reason == "spam",
              "a muted notice reads back");
        const uint8_t* bytes = reinterpret_cast<const uint8_t*>(&p);
        uint8_t longer[sizeof(p) + 1] = {};
        std::memcpy(longer, bytes, sizeof(p));
        check(!Read(bytes, sizeof(p) - 1, &n) && !Read(longer, sizeof(longer), &n), "a byte short or long is refused");
    }
    // 2. A reason past the field is cut on a code point: 48 Cyrillic letters are 96 bytes, and 47 of them fit.
    {
        std::string letters;
        for (int i = 0; i < 48; ++i) letters += "\xD0\xB1";
        const MuteNoticePayload p = Make(MuteNoticeWhat::Muted, 0, letters);
        Notice n;
        check(p.reasonLen == 94 && read(p, &n) && n.reason == letters.substr(0, 94), "a long reason is cut whole");
    }
    // 3. What drops a notice whole, and what is stripped from a reason.
    {
        Notice n;
        MuteNoticePayload p = Make(MuteNoticeWhat::Lifted, 0, "");
        check(read(p, &n) && n.what == MuteNoticeWhat::Lifted && n.reason.empty(), "a lifted notice reads");
        p.what = 4;
        check(!read(p, &n), "an unknown what is refused");
        check(read(Make(MuteNoticeWhat::NameHeld, 0, ""), &n) && n.what == MuteNoticeWhat::NameHeld,
              "a held name's notice reads");
        p = Make(MuteNoticeWhat::LineRefused, 5, "");
        p.reasonLen = static_cast<uint8_t>(sizeof(p.reason) + 1);
        check(!read(p, &n), "a reason length past the field is refused");
        p = Make(MuteNoticeWhat::Muted, 5, "ab");
        p.reason[1] = static_cast<char>(0xFF);
        check(!read(p, &n), "an ill-formed reason is refused");
        check(read(Make(MuteNoticeWhat::Muted, 5, "a\nb"), &n) && n.reason == "ab",
              "a control character is stripped from a reason");
    }
    // 4. The edges of the time words.
    {
        auto is = [](uint32_t seconds, uint32_t count, Unit unit) {
            const TimeSpan s = RoundUpSpan(seconds);
            return s.count == count && s.unit == unit;
        };
        check(is(1, 1, Unit::Minutes) && is(60, 1, Unit::Minutes) && is(61, 2, Unit::Minutes) &&
                  is(119, 2, Unit::Minutes) && is(121, 3, Unit::Minutes),
              "seconds round up to whole minutes");
        check(is(5400, 90, Unit::Minutes) && is(5401, 2, Unit::Hours), "minutes end at 90");
        check(is(129600, 36, Unit::Hours) && is(129601, 2, Unit::Days), "hours end at 36");
        check(is(259200, 3, Unit::Days) && is(0xFFFFFFFFu, 49711, Unit::Days), "days round up and never overflow");
    }

    if (pass == total) {
        UE_LOGI("mute_notice selftest: ALL PASS (%d checks)", total);
        return true;
    }
    return false;
}

}  // namespace

MuteNoticePayload Make(MuteNoticeWhat what, uint32_t secondsLeft, std::string_view reason) {
    MuteNoticePayload p{};
    p.what = static_cast<uint8_t>(what);
    p.secondsLeft = secondsLeft;
    const std::string cut = coop::text::CapUtf8Bytes(std::string(reason), sizeof(p.reason));
    p.reasonLen = static_cast<uint8_t>(cut.size());
    std::memcpy(p.reason, cut.data(), cut.size());
    return p;
}

bool Read(const uint8_t* p, size_t n, Notice* out) {
    MuteNoticePayload m{};
    if (n != sizeof(m)) return false;
    std::memcpy(&m, p, sizeof(m));
    if (m.what > static_cast<uint8_t>(MuteNoticeWhat::NameHeld) || m.reasonLen > sizeof(m.reason)) return false;
    // The strict decode of the RAW bytes is the gate: stripping a control byte out of an ill-formed sequence
    // could splice its neighbours into a valid one, a repair nobody sent.
    std::wstring wide;
    if (!coop::text::FromUtf8Strict(m.reason, m.reasonLen, &wide)) return false;
    out->what = static_cast<MuteNoticeWhat>(m.what);
    out->secondsLeft = m.secondsLeft;
    out->reason = coop::text::SanitizeUtf8(m.reason, m.reasonLen);
    return true;
}

TimeSpan RoundUpSpan(uint32_t seconds) {
    constexpr uint32_t kMinute = 60, kHour = 60 * kMinute, kDay = 24 * kHour;
    const Unit unit = seconds <= 90 * kMinute ? Unit::Minutes : seconds <= 36 * kHour ? Unit::Hours : Unit::Days;
    const uint32_t size = unit == Unit::Minutes ? kMinute : unit == Unit::Hours ? kHour : kDay;
    return {seconds / size + (seconds % size != 0 ? 1u : 0u), unit};
}

void OnNotice(const uint8_t* p, size_t n) {
    UE_ASSERT_GAME_THREAD("mute_notice::OnNotice");
    Notice notice;
    if (!Read(p, n, &notice)) {
        UE_LOGW("mute_notice: an unreadable notice from the host (%zu bytes) -- dropping", n);
        return;
    }
    UE_LOGI("mute_notice: what=%u seconds=%u reason='%s'", static_cast<unsigned>(notice.what), notice.secondsLeft,
            ue_wrap::log::Text(notice.reason).c_str());
    Taken& taken = g_taken[static_cast<size_t>(notice.what)];
    ++taken.count;
    taken.last = notice;
    coop::chat_feed::Push(LineFor(notice), coop::chat_feed::Keep::Transient);
}

uint32_t DevReceived(MuteNoticeWhat what, Notice* last) {
    const Taken& taken = g_taken[static_cast<size_t>(what)];
    if (last && taken.count) *last = taken.last;
    return taken.count;
}

bool RunSelftest() {
    static std::once_flag ran;
    static bool verdict = false;
    std::call_once(ran, [] { verdict = RunBody(); });
    return verdict;
}

}  // namespace coop::mute_notice
