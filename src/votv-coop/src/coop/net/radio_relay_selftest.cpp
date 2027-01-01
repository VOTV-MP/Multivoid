// coop/net/radio_relay_selftest.cpp -- see coop/net/radio_relay.h, RunRadioRelaySelftest.

#include "coop/net/radio_relay.h"

#include "ue_wrap/core/log.h"

#include <mutex>

namespace coop::net {
namespace {

VoiceFramePayload Frame(uint8_t flags, uint16_t opusLen) {
    VoiceFramePayload p{};
    p.flags = flags;
    p.opusLen = opusLen;
    return p;
}

bool RunBody() {
    int pass = 0, total = 0;
    auto check = [&](bool ok, const char* what) {
        ++total;
        if (ok) { ++pass; return; }
        UE_LOGE("radio_relay selftest FAIL: %s", what);
    };
    using Pass = RadioRelay::Pass;

    RadioRelay relay;
    VoiceFramePayload f = Frame(kVoiceFlagRadio, 10);
    check(relay.Take(f) == Pass::AsSent && f.flags == kVoiceFlagRadio && relay.Unflagged() == 0,
          "with the rule on a radio frame passes as it came");

    relay.SetReachAll(false);
    check(relay.Take(f) == Pass::Cleared && f.flags == 0 && relay.Unflagged() == 1, "with the rule off the radio flag is cleared");
    f = Frame(kVoiceFlagRadio | kVoiceFlagWhisper, 10);
    check(relay.Take(f) == Pass::Cleared && f.flags == kVoiceFlagWhisper, "a whisper stays a whisper");
    f = Frame(kVoiceFlagRadio | kVoiceFlagStop, 0);
    check(relay.Take(f) == Pass::AsSent && f.flags == (kVoiceFlagRadio | kVoiceFlagStop) && relay.Unflagged() == 2,
          "a frame with no audio passes untouched");
    f = Frame(0, 10);
    check(relay.Take(f) == Pass::AsSent && relay.Unflagged() == 2, "a normal voice passes uncounted");

    relay.SetCount(1);
    f = Frame(kVoiceFlagRadio, 10);
    check(relay.Take(f) == Pass::Cleared && relay.Dropped() == 0, "with the rule off a jam finds no radio to drop");
    relay.SetReachAll(true);
    f = Frame(kVoiceFlagRadio, 10);
    check(relay.Take(f) == Pass::Drop && relay.Dropped() == 1, "a jam drops a radio frame");
    f = Frame(kVoiceFlagWhisper, 10);
    check(relay.Take(f) == Pass::AsSent && relay.Dropped() == 1, "a jam passes a whisper");
    relay.SetJamClears(true);
    f = Frame(kVoiceFlagRadio, 10);
    check(relay.Take(f) == Pass::Cleared && f.flags == 0 && relay.Dropped() == 1, "a jam leaves a walkie-talkie's voice, off the radio");
    relay.SetJamClears(false);
    relay.SetDropsAll(true);
    f = Frame(0, 10);
    check(relay.Take(f) == Pass::Drop && relay.Dropped() == 2, "the drops-all red drops a normal voice");
    relay.SetCount(0);
    f = Frame(kVoiceFlagRadio, 10);
    check(relay.Take(f) == Pass::AsSent && relay.Count() == 0 && relay.Dropped() == 2, "no jam at a count of zero");

    if (pass == total) {
        UE_LOGI("radio_relay selftest: ALL PASS (%d checks)", total);
        return true;
    }
    return false;
}

}  // namespace

bool RunRadioRelaySelftest() {
    static std::once_flag ran;
    static bool verdict = false;
    std::call_once(ran, [] { verdict = RunBody(); });
    return verdict;
}

}  // namespace coop::net
