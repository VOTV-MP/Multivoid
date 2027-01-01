// coop/voice/toy_voice_words.cpp -- see coop/voice/toy_voice_words.h.

#include "coop/voice/toy_voice_words.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/notice/hint_feed.h"
#include "coop/player/players_registry.h"
#include "coop/session/player_handshake.h"
#include "coop/text/utf8_codec.h"
#include "l10n/l10n.h"
#include <cstring>

namespace coop::voice::toy::words {
namespace {
using Kind = coop::hint_feed::Kind;
// By Reason; a %s is the name of the toy's speaker.
constexpr const char* kRefusals[] = {
    nullptr, nullptr, L10N_MARK("The host is using it"), L10N_MARK("Only the host can hear this recording"),
    L10N_MARK("Somebody was quicker"), L10N_MARK("Too far away"), L10N_MARK("Cannot record or play while streaming"),
    L10N_MARK("The toy is recording or playing"), L10N_MARK("%s is muted"), L10N_MARK("The host has muted you"),
    L10N_MARK("%s's voice is on another toy"), L10N_MARK("There is no recording"), nullptr,
    L10N_MARK("Voice chat is off"), L10N_MARK("No microphone"), L10N_MARK("Unmute yourself first")};
static_assert(sizeof(kRefusals) / sizeof(*kRefusals) == static_cast<size_t>(Reason::Count));

uint8_t Me() { return coop::players::Registry::Get().LocalPeerId(); }
std::string Name(uint8_t slot) {
    return coop::text::ToUtf8(slot == Me() ? coop::player_handshake::LocalNickname()
                                           : coop::player_handshake::NicknameForSlot(slot));
}
std::string Of(const char* msgid, uint8_t slot) { return l10n::With(l10n::T(msgid), Name(slot)); }

}  // namespace

void Refused(Reason why, const Entry& e) {
    const char* const msgid = why < Reason::Count ? kRefusals[static_cast<size_t>(why)] : nullptr;
    if (msgid)
        coop::hint_feed::Say(std::strstr(msgid, "%s") ? Of(msgid, e.speaker) : l10n::T(msgid), Kind::Refusal);
}

void Answered(Op pressed, uint8_t presser, const Entry& was, const Entry& now, Reason why) {
    if (why != Reason::None) return Refused(why, now);
    const uint8_t me = Me();
    const bool records = now.mode == Mode::Recording && now.speaker == me;
    char ended[160];
    const char* line = nullptr;
    Kind kind = Kind::Confirm;
    if (was.mode == Mode::Recording && was.speaker == me && !records) {
        l10n::Fmt(ended, sizeof(ended), l10n::T("Recorded, %d s. Anyone can play it"), (now.length + 9) / 10);
        line = now.mode == Mode::Empty ? l10n::T("Nothing was recorded") : ended;
    } else if (pressed == Op::Record && records) {
        const bool open = coop::config::ResolveEnum(coop::config_registry::rows::voice_mode) == "activation";
        line = open ? l10n::T("Recording. Everyone can play it later. Speak")
                    : l10n::T("Recording. Everyone can play it later. Hold your talk key and speak");
        kind = Kind::Notice;
    } else if (pressed == Op::Stream && now.mode == Mode::Streaming && now.streamer == me) {
        line = l10n::T("Streaming. Players near the toy hear you while you talk");
        kind = Kind::Notice;
    } else if (pressed == Op::Stream && was.mode == Mode::Streaming && was.streamer == me) {
        line = l10n::T("streaming finished");
    } else if (pressed == Op::Play && now.mode == Mode::Playing) {
        line = l10n::T("playing");
    } else if (pressed == Op::Clear && now.mode == Mode::Empty) {  // as the game, on an empty toy too
        line = l10n::T("clear");
    } else if (now.mode == Mode::Playing && was.mode != Mode::Playing && now.speaker == me && presser != me &&
               presser != kNobody) {
        // Here the %s is whoever pressed play, not the toy's speaker.
        coop::hint_feed::Say(Of(L10N_MARK("%s plays your recording"), presser), Kind::Notice);
    }
    if (line) coop::hint_feed::Say(line, kind);
}

std::wstring Label(const Entry& e) {
    char held[160];
    std::string line;
    if (e.mode == Mode::Held) {
        l10n::Fmt(held, sizeof(held), l10n::T("Recording by %1$s, %2$d s"), Name(e.speaker).c_str(),
                  (e.length + 9) / 10);
        line = held;
    } else if (e.mode == Mode::Recording) line = Of(L10N_MARK("%s is recording"), e.speaker);
    else if (e.mode == Mode::Playing) line = Of(L10N_MARK("Playing %s's recording"), e.speaker);
    else if (e.mode == Mode::Streaming) line = Of(L10N_MARK("%s is streaming"), e.streamer);
    else line = l10n::T("Only you can hear this recording");
    return coop::text::FromUtf8Lossy(line.c_str());
}

}  // namespace coop::voice::toy::words
