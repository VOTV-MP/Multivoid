// coop/comms/chat_sync.cpp -- see coop/comms/chat_sync.h.

#include "coop/comms/chat_sync.h"

#include "coop/text/name_filter.h"
#include "coop/text/utf8_codec.h"

#include "coop/comms/chat_bubbles.h"
#include "coop/comms/chat_channels.h"
#include "coop/comms/chat_circle.h"
#include "coop/comms/chat_feed.h"
#include "coop/comms/chat_log.h"
#include "coop/comms/chat_nick_color.h"
#include "coop/comms/chat_rate.h"
#include "coop/comms/chat_table.h"
#include "coop/comms/chat_tabs.h"
#include "coop/comms/chat_words.h"
#include "coop/comms/novelty_ledger.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/moderation/mute.h"
#include "coop/net/net_clock.h"
#include "coop/net/protocol.h"
#include "coop/net/refusal_tally.h"
#include "coop/net/session.h"
#include "coop/session/player_handshake.h"

#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"

#include <atomic>
#include <cstdio>
#include <cstring>
#include <string>
#include <string_view>
#include <utility>

namespace coop::chat_sync {
namespace {

namespace GT = ue_wrap::game_thread;

std::atomic<coop::net::Session*> g_session{nullptr};

// The table's revision at the host's last broadcast, or at the session's start: a broadcast that finds it moved says the
// change on the host's screen.
std::atomic<uint32_t> g_sentRevision{0};

// The dev injection, the must-fail control for the repeat filter: set, no line counts as seen.
// Read once: every received line asks.
bool RepeatFilterOff() {
    static const bool v =
        coop::config::ResolveFlag(::coop::config_registry::rows::chat_repeat_filter_off);
    return v;
}

// The line numbers a client has applied lately, so a line that arrives again (a seed sent twice) is shown once. A ring,
// not a range and not a high-water mark: a seed delivers lines older than ones already held, and the numbers one peer is
// given need not be consecutive. A seed sent again may hold a quiet channel's lines from long before the ring's reach, so
// a line the feed still holds is a repeat too (chat_feed::HoldsWire); one held by neither is past its tab's cap, and goes
// in by its number's order to be evicted. Zero numbers no line, so it marks an empty place; a line with no number is
// never asked of the ring nor noted in it. Cleared by the same Reset as the record.
struct SeenLines {
    static constexpr uint32_t kSize = 2u * static_cast<uint32_t>(coop::chat_feed::kMaxRetained);
    uint32_t numbers[kSize] = {};
    uint32_t next = 0;

    bool Has(uint32_t seq) const {
        if (RepeatFilterOff()) return false;
        for (const uint32_t n : numbers)
            if (n == seq) return true;
        return false;
    }
    void Note(uint32_t seq) {
        numbers[next] = seq;
        next = (next + 1) % kSize;
    }
};
SeenLines g_seen;

// The speaker binding table on the client. A speaker message always immediately precedes its
// line on the same ordered lane, so this only has to stay valid across two consecutive
// messages. The speaker id is a per-burst index: a live line uses 0, a seed burst numbers its
// distinct speakers. No minting or eviction policy, since a later burst simply overwrites.
constexpr int kMaxSpeakers = 16;
struct Speaker {
    bool        valid = false;
    uint8_t     slot = 0;
    uint32_t    nickArgb = 0;
    std::string nick;
};
Speaker g_speakers[kMaxSpeakers];

// Which slots the host has already seeded. A slot receives live rows only after its seed has
// been sent, so the history arrives before anything said after it: otherwise a line authored
// before the seed reaches a joiner first and is shown ahead of the older talk. Relying on the
// pre-world send gate for this would break the moment a chat line became pre-world sendable.
bool g_seeded[coop::net::kMaxPeers] = {};

// The receipt's refusals before a line is read, the rate's two and a short payload on the host, and on a client the
// host's faults (a chat intent, a line or an answer that cannot be one): said at the first after a quiet spell and
// summed per window (coop/net/refusal_tally.h), so a sender at the edge's rate cannot make the log the cost.
// Deliberate divergence: Source logs nothing when CanPlayerTalk refuses (client.cpp:843-862); a host owner reading the
// log should see a flood was refused.
coop::net::RefusalTally g_refusals{"chat_sync"};

void Refuse(int slot, const char* why) {
    g_refusals.Note(static_cast<uint8_t>(slot), why, coop::net::RefusalTally::Clock::now());
}

// Trim is the only genuinely local part; the sanitising and the byte cap are coop/text's.
std::string TrimAndCap(const std::string& in) {
    size_t b = 0, e = in.size();
    while (b < e && (in[b] == ' ' || in[b] == '\t' || in[b] == '\r' || in[b] == '\n')) ++b;
    while (e > b && (in[e-1] == ' ' || in[e-1] == '\t' || in[e-1] == '\r' || in[e-1] == '\n')) --e;
    return coop::text::CapUtf8Bytes(in.substr(b, e - b),
                                    sizeof(coop::net::ChatMessagePayload{}.text));
}

// The receive boundary: well-formedness is established where we read, not where we wrote, and
// the boundary decodes strictly and refuses a whole ill-formed field rather than repairing it.
// Chat text is the one attacker-controlled string in the process, and a repaired line is a
// sentence nobody typed; the whole message is dropped and the refusal logged, so a drill can
// see it. Two admission questions, one funnel: well-formedness, and the novelty budget, since
// every codepoint in the repertoire is rasterised on demand from exactly this string, and a
// few hundred bytes of deliberately diverse text force thousands of rasterisations on every
// receiving peer inside one frame; the ledger caps how fast a peer may widen the alphabet,
// with the same refusal shape. At the boundary and not in a draw loop: three surfaces
// rasterise remote text (the feed rows, the overhead bubble, the Players page's nicks), so a
// draw-time cap would be a site list that misses two.
bool Admissible(uint8_t authorSlot, const char* p, size_t n) {
    std::wstring decoded;
    if (!coop::text::FromUtf8Strict(p, n, &decoded)) return false;
    return coop::novelty_ledger::AdmitRemoteText(authorSlot, decoded);
}

bool IsHost() {
    auto* s = g_session.load(std::memory_order_acquire);
    return s && s->role() == coop::net::Role::Host;
}

// The dev injection, the must-fail control for the join seed. Read once: with the environment
// variable unset, every read scans the ini on disk under the config mutex, and the seed runs at
// every join on the game thread.
bool SeedSuppressed() {
    static const bool v =
        coop::config::ResolveFlag(::coop::config_registry::rows::chat_seed_suppress);
    return v;
}

// The dev injections of the circle drill's two reds: every seated player hears a nearby line, and a nearby line is put
// in the lobby's record too. Read once each.
bool CircleOff() {
    static const bool v = coop::config::ResolveFlag(::coop::config_registry::rows::chat_circle_off);
    return v;
}
bool RecordNearby() {
    static const bool v = coop::config::ResolveFlag(::coop::config_registry::rows::chat_record_nearby);
    return v;
}

Committed g_committed;  // game thread

void SayChanged() {
    coop::chat_feed::Push(std::string(coop::chat_words::HostChangedText()), coop::chat_feed::Keep::Transient);
}

// Render one line into this peer's feed; seeded rows land retained, and a line with no number is a nearby one.
void ApplyRow(uint8_t slot, const std::string& nick, uint32_t custom, uint16_t channelId,
              const std::string& text, uint32_t lineSeq, bool seeded) {
    // This machine's own table says whether the channel's lines stand over the head. A table travels ahead of its lines
    // on one lane, so a channel it lacks is the host's fault: the line is shown as one of the main channel.
    const auto table = coop::chat_table::Current();
    const coop::chat_channels::Channel* channel = coop::chat_table::Find(*table, channelId);
    if (!channel) {
        Refuse(0, "a line names a channel the table lacks; shown in the main one");
        channel = &table->rows.front();
    }
    // The receiver resolves the colour, once, here: the wire carries the speaker's custom pick (or
    // 0 for none) and the per-slot fallback palette stays render-side. Then it is frozen onto the
    // line, since old history is a frozen history.
    const uint32_t argb = coop::nick_color::IsCustom(custom)
        ? custom
        : coop::chat_nick_color::PaletteFor(slot);
    const std::string line = nick + ": " + text;
    // A line of a channel that is not the main one carries its name, frozen with the line as the nick's colour is.
    const std::string tag = channel == &table->rows.front() ? std::string() : coop::chat_words::Name(*channel);
    coop::chat_feed::PushWireChat(line,
                                  static_cast<uint8_t>(nick.size() > 255 ? 255 : nick.size()),
                                  argb, lineSeq, seeded, channel->id, tag);
    if (!seeded) coop::chat_tabs::Born(channel->id);   // a joiner's history is never unread
    // The overhead bubble is a live-world effect. A seeded row must never reach it, structurally
    // rather than by a flag at the far end: replaying a joiner's whole history through it would
    // put bubbles over peers for conversations that happened before that player existed.
    if (!seeded && channel->overhead) coop::chat_bubbles::OnChatLine(slot, text.c_str());
    // One log line per applied row: the lobby's sequence number, whether the row came from the
    // join seed, and the byte length of the rendered line. It carries no text: a log is not where
    // a player's chat belongs.
    UE_LOGI("chat: applied line %u seeded=%d textBytes=%zu", lineSeq, seeded ? 1 : 0,
            line.size());
}

void SendSpeaker(coop::net::Session& s, int toSlot, uint16_t speakerId, uint8_t slot,
                 const std::string& nick, uint32_t custom) {
    coop::net::ChatSpeakerPayload sp{};
    sp.speakerId = speakerId;
    sp.slot      = slot;
    sp.nickArgb  = custom;
    const size_t n = nick.size() > sizeof(sp.nick) ? sizeof(sp.nick) : nick.size();
    sp.nickLen = static_cast<uint8_t>(n);
    std::memcpy(sp.nick, nick.data(), n);
    s.SendReliableToSlot(toSlot, coop::net::ReliableKind::ChatSpeaker, &sp, sizeof(sp));
}

void SendLine(coop::net::Session& s, int toSlot, uint32_t lineSeq, uint16_t speakerId, uint16_t channelId,
              const std::string& text, bool seeded) {
    coop::net::ChatLinePayload lp{};
    lp.lineSeq   = lineSeq;
    lp.speakerId = speakerId;
    lp.channel   = channelId;
    lp.flags     = static_cast<uint8_t>((seeded ? coop::net::kChatLineFlagSeed : 0u) |
                                        (lineSeq == 0 ? coop::net::kChatLineFlagUnrecorded : 0u));
    const size_t n = text.size() > sizeof(lp.text) ? sizeof(lp.text) : text.size();
    lp.len = static_cast<uint8_t>(n);
    std::memcpy(lp.text, text.data(), n);
    s.SendReliableToSlot(toSlot, coop::net::ReliableKind::ChatLine, &lp, sizeof(lp));
}

void SendTable(coop::net::Session& s, int toSlot) {
    const coop::net::ChatChannelsPayload p = coop::chat_table::Pack(*coop::chat_table::Current());
    s.SendReliableToSlot(toSlot, coop::net::ReliableKind::ChatChannels, &p, sizeof(p));
}

void ShowAnswer(coop::net::ChatAnswerReason reason, uint16_t metres) {
    coop::chat_feed::Push(coop::chat_words::AnswerText(reason, metres), coop::chat_feed::Keep::Transient);
}

// Host: answer the speaker in `slot`, its own screen for the host.
void Answer(coop::net::Session& s, uint8_t slot, coop::net::ChatAnswerReason reason, uint16_t metres) {
    if (slot == 0) {
        ShowAnswer(reason, metres);
        return;
    }
    coop::net::ChatAnswerPayload p{};
    p.reason = static_cast<uint8_t>(reason);
    p.metres = metres;
    s.SendReliableToSlot(slot, coop::net::ReliableKind::ChatAnswer, &p, sizeof(p));
}

// Host: take `raw` as spoken by `slot` to the channel `channelId`, send it to who hears it, and render it on the host's
// screen when the host hears it. A line everyone hears is committed to the record; a nearby one is committed nowhere.
//
// THE ONE GATE for the lobby's record: the host's own line (QueueSend) and a client's (OnReliable)
// both arrive here raw, and nothing is committed that did not pass ShapeChatLine. A line it
// refuses is refused here: no row, no lineSeq, no broadcast.
void AuthorAndBroadcast(uint8_t slot, uint16_t channelId, const std::string& raw) {
    auto* s = g_session.load(std::memory_order_acquire);
    if (!s || !s->running()) return;

    std::string text;
    if (!ShapeChatLine(raw, &text)) {
        // Refusal path only: which of ShapeChatLine's two refusals it was, named in the log so a
        // drill can tell them apart.
        std::wstring decoded;
        if (!coop::text::FromUtf8Strict(raw.data(), raw.size(), &decoded))
            UE_LOGW("chat: refused a line from slot %u (%zu byte(s)) -- ill-formed UTF-8",
                    static_cast<unsigned>(slot), raw.size());
        else
            UE_LOGI("chat: refused a line from slot %u (%zu byte(s)) -- nothing left after "
                    "sanitising and trimming", static_cast<unsigned>(slot), raw.size());
        return;
    }

    // The channel is judged after the text. 0 is the main channel, from any slot: a guest that holds no table yet was
    // promised nothing by a label.
    const auto table = coop::chat_table::Current();
    const coop::chat_channels::Channel* const channel =
        channelId == 0 ? &table->rows.front() : coop::chat_table::Find(*table, channelId);
    if (!channel) {
        UE_LOGI("chat: a line from slot %u names channel %u, which the table lacks -- answered and dropped",
                static_cast<unsigned>(slot), static_cast<unsigned>(channelId));
        Answer(*s, slot, coop::net::ChatAnswerReason::ChannelGone, 0);
        return;
    }

    // The nick is resolved once, here, and travels with the row forever: resolving at render time
    // on each peer answers who is in that slot now, and slots recycle, so a resident and a joiner
    // would hold different names for the same message.
    const uint8_t localSlot = 0;  // the host is always slot 0
    const std::wstring nickW = (slot == localSlot)
        ? coop::player_handshake::LocalNickname()
        : coop::player_handshake::NicknameForSlot(slot);
    const std::string nick = coop::text::ToUtf8(nickW);
    const uint32_t custom = coop::nick_color::PackedForSlot(slot);

    // Seated: the host and every slot that has had its seed.
    uint32_t seated = 1u;
    for (int to = 1; to < static_cast<int>(coop::net::kMaxPeers); ++to)
        if (s->IsSlotReady(to) && g_seeded[to]) seated |= 1u << to;

    const bool nearby = channel->metres != 0;
    uint32_t hears = seated;
    coop::chat_circle::Around around;
    if (nearby) {
        coop::chat_circle::Gather(seated | (1u << slot), &around);
        if (!CircleOff()) hears = coop::chat_circle::Hears(around.places, seated, slot, channel->metres);
    }
    // A nearby line has no number and is in no record.
    const uint32_t lineSeq = nearby ? 0 : coop::chat_log::Append(slot, nick, custom, channel->id, text);
    if (nearby && RecordNearby()) coop::chat_log::Append(slot, nick, custom, channel->id, text);
    // A speaker that has not had its seed is sent nothing yet. A nearby line of its own is then never on its screen,
    // since no seed brings it later; with no pose for it yet nobody gets the line, and the answer below tells it so.
    const uint32_t reached = hears & seated;
    for (int to = 1; to < static_cast<int>(coop::net::kMaxPeers); ++to) {
        if (!(reached & (1u << to))) continue;
        SendSpeaker(*s, to, 0, slot, nick, custom);
        SendLine(*s, to, lineSeq, 0, channel->id, text, /*seeded=*/false);
    }
    if (reached & 1u) ApplyRow(slot, nick, custom, channel->id, text, lineSeq, /*seeded=*/false);
    g_committed = {g_committed.count + 1, slot, reached, channel->id};

    char number[12] = "-";
    if (lineSeq != 0) std::snprintf(number, sizeof(number), "%u", lineSeq);
    UE_LOGI("chat: committed line %s from slot %u channel %u to 0x%x", number, static_cast<unsigned>(slot),
            static_cast<unsigned>(channel->id), reached);
    if (!nearby) return;
    // Slot numbers, reasons and metres: nothing of a person's.
    const std::string leftOut = coop::chat_circle::LeftOut(around, seated, hears, slot);
    UE_LOGI("chat: left out %s", leftOut.c_str());
    if (coop::chat_circle::NobodyNear(hears, seated, around.plateHidden, slot))
        Answer(*s, slot, coop::net::ChatAnswerReason::NobodyNear, channel->metres);
}

}  // namespace

Committed LastCommitted() { return g_committed; }

// The steps, in this order: decode strictly (SanitizeUtf8 requires well-formed input: dropping a
// byte from an ill-formed run can splice its neighbours into a separator), SANITIZE, then TRIM and
// cap. Trim comes after sanitize so a space between two dropped separators is edge whitespace and
// not text; trimmed first, it would survive as a one-space row every peer and later joiner renders.
bool ShapeChatLine(std::string_view raw, std::string* out) {
    out->clear();
    std::wstring decoded;
    if (!coop::text::FromUtf8Strict(raw.data(), raw.size(), &decoded)) return false;
    std::string text = TrimAndCap(coop::text::SanitizeUtf8(raw.data(), raw.size()));
    if (text.empty()) return false;
    *out = std::move(text);
    return true;
}

bool RunSeenLinesSelftest() {
    int pass = 0, total = 0;
    auto check = [&](bool ok, const char* what) {
        ++total;
        if (ok) { ++pass; return; }
        UE_LOGE("chat-seen selftest FAIL: %s", what);
    };

    SeenLines seen;
    check(!seen.Has(7), "an empty ring knows no line");
    seen.Note(7);
    check(seen.Has(7), "a noted line is a repeat");
    seen.Note(9);
    check(!seen.Has(8) && seen.Has(7) && seen.Has(9), "a hole stays unseen between two seen lines");
    check(!seen.Has(3), "a number below the first is not a repeat");
    seen.Note(3);
    check(seen.Has(3) && seen.Has(7) && seen.Has(9), "a number below the first is noted like any other");

    SeenLines full;
    for (uint32_t n = 1; n <= SeenLines::kSize; ++n) full.Note(n);
    check(full.Has(1) && full.Has(SeenLines::kSize), "a full ring still knows its first line");
    full.Note(SeenLines::kSize + 1);
    check(!full.Has(1) && full.Has(2) && full.Has(SeenLines::kSize + 1), "one more pushes out the first alone");

    if (pass == total) {
        UE_LOGI("chat-seen selftest: ALL PASS (%d checks)", total);
        return true;
    }
    UE_LOGE("chat-seen selftest: %d/%d checks passed", pass, total);
    return false;
}

void Install(coop::net::Session* session) {
    g_session.store(session, std::memory_order_release);
}

bool SessionActive() {
    // Chat exists for the whole coop session, not just while a peer link is up: a hosting session
    // with zero clients is not connected, yet a running host session is a live lobby, and typing
    // while alone is legitimate (the line shows locally; joiners were not there for it). A client
    // is in a session only while its link is connected.
    auto* s = g_session.load(std::memory_order_acquire);
    if (!s || !s->running()) return false;
    return s->role() == coop::net::Role::Host || s->connected();
}

uint16_t PlainChannel() {
    // A guest that holds no table of its host's yet was promised nothing by a label and names none.
    if (!IsHost() && !coop::chat_table::FromHost()) return 0;
    return coop::chat_table::Current()->rows.front().id;
}

void QueueSend(const std::string& utf8Text) { QueueSend(PlainChannel(), utf8Text); }

void QueueSend(uint16_t channelId, const std::string& utf8Text) {
    // Hop to the game thread: the send, the record and the feed are all game-thread paths, and a
    // caller may stand on another thread.
    GT::Post([channelId, utf8Text] {
        auto* s = g_session.load(std::memory_order_acquire);
        if (!s || !s->running()) return;  // session died between type + send
        if (s->role() == coop::net::Role::Host) {
            // The host is the authority and commits its own line immediately: a host alone in its
            // lobby has nobody to send to, and the line still belongs in the record so the next
            // joiner is seeded with it. The line goes in raw; the commit point shapes it. Deliberate
            // divergence: Source's listen host types through the same say and meets the same
            // CanPlayerTalk (client.cpp:843-851); ours is not counted, a bound being a client's, as
            // Source's server console says with no rate (client.cpp:854-861).
            AuthorAndBroadcast(0, channelId, utf8Text);
            return;
        }
        // The client shapes only what it puts on the wire: an empty intent is not sent and the
        // payload holds a bounded number of bytes. What the lobby records is the host's gate's.
        const std::string text = TrimAndCap(utf8Text);
        if (text.empty()) return;
        // A client sends an intent and waits for the host's authored row. No local echo: the row it
        // will receive is the one with a position in the order, and a second copy now would need
        // reconciling later.
        coop::net::ChatMessagePayload p{};
        p.channel = channelId;
        p.len = static_cast<uint8_t>(text.size());
        std::memcpy(p.text, text.data(), text.size());
        if (s->SendReliable(coop::net::ReliableKind::ChatMessage, &p, sizeof(p)))
            UE_LOGI("chat: sent intent, %u byte(s) -- awaiting the host's authored row",
                    static_cast<unsigned>(text.size()));
        else
            UE_LOGW("chat: intent send FAILED (%u byte(s)) -- the line is lost",
                    static_cast<unsigned>(text.size()));
    });
}

void OnReliable(const uint8_t* bytes, size_t len, int senderSlot) {
    if (!IsHost()) {
        // Nothing sends a chat message to a client; reaching here means a peer speaks a retired
        // protocol. Said through the tally, so a host that sends them cannot make the log the cost.
        Refuse(senderSlot, "a chat intent reached a client; chat is host-authored");
        return;
    }
    // Source's chat flood guard, FIRST: every message is an attempt, judged before its length, its
    // decode or its novelty charge, as Source's say meets CanPlayerTalk before Host_Say reads the text
    // (client.cpp:847-851; a blank say spends too, :186-199). A refused message costs a few float
    // operations and a tally note, and is dropped for good, with no answer.
    using coop::chat_rate::TalkVerdict;
    const TalkVerdict verdict =
        coop::chat_rate::AttemptLine(static_cast<uint8_t>(senderSlot), coop::net::NowMs());
    if (verdict != TalkVerdict::Talk) {
        Refuse(senderSlot, verdict == TalkVerdict::Interval ? "inside 0.66 s of its last line"
                                                            : "past the chat bucket");
        return;
    }
    // A muted player's line is refused before it is read. After the rate, so they are told at most once per line
    // the rate let through.
    if (auto* s = g_session.load(std::memory_order_acquire);
        s && coop::moderation::mute::RefuseLine(*s, senderSlot)) {
        Refuse(senderSlot, "muted on this server");
        return;
    }
    coop::net::ChatMessagePayload payload{};
    if (len < sizeof(payload)) {
        Refuse(senderSlot, "payload too short");
        return;
    }
    std::memcpy(&payload, bytes, sizeof(payload));
    uint8_t n = payload.len;
    if (n == 0) return;
    if (n > sizeof(payload.text)) n = sizeof(payload.text);
    // Decoded before anything renders it or enters it into the lobby's permanent record: an
    // ill-formed field is refused whole (see Admissible). The gate matters more under host
    // authoring than under the relay, since an ill-formed line committed here would be re-emitted
    // to every future joiner for the life of the lobby. Its line is paced by the rate above.
    if (!Admissible(static_cast<uint8_t>(senderSlot), payload.text, n)) {
        UE_LOGW("chat: refused a message from slot %d (%u byte(s)) -- ill-formed UTF-8 "
                "or past the novelty budget", senderSlot, static_cast<unsigned>(n));
        return;
    }
    AuthorAndBroadcast(static_cast<uint8_t>(senderSlot), payload.channel, std::string(payload.text, n));
}

void Tick() {
    g_refusals.Flush(coop::net::RefusalTally::Clock::now());
    coop::chat_table::Tick();
}

void OnTable(const uint8_t* bytes, size_t len) {
    const bool had = coop::chat_table::FromHost();
    const uint32_t before = coop::chat_table::Revision();
    if (coop::chat_table::OnWire(bytes, len) && had && coop::chat_table::Revision() != before) SayChanged();
}

void OnChatSpeaker(const coop::net::ChatSpeakerPayload& payload) {
    if (payload.speakerId >= kMaxSpeakers) {
        UE_LOGW("chat: ChatSpeaker id %u out of range -- dropping",
                static_cast<unsigned>(payload.speakerId));
        return;
    }
    uint8_t n = payload.nickLen;
    if (n > sizeof(payload.nick)) n = sizeof(payload.nick);
    if (!Admissible(payload.slot, payload.nick, n)) {
        UE_LOGW("chat: refused a speaker nick (%u byte(s)) -- ill-formed or past budget",
                static_cast<unsigned>(n));
        return;
    }
    Speaker& sp = g_speakers[payload.speakerId];
    sp.valid    = true;
    sp.slot     = payload.slot;
    sp.nickArgb = payload.nickArgb;
    // A speaker's name is a NAME: the name filter, not the chat text's list. `Admissible` already
    // refused an ill-formed nick, so the strict decode succeeds here.
    std::wstring wide;
    sp.nick     = coop::text::FromUtf8Strict(payload.nick, n, &wide)
                      ? coop::text::ToUtf8(coop::text::FilterNameChars(wide))
                      : std::string();
}

void OnChatLine(const coop::net::ChatLinePayload& payload) {
    if (payload.speakerId >= kMaxSpeakers || !g_speakers[payload.speakerId].valid) {
        UE_LOGW("chat: ChatLine %u names speaker %u, which has no binding -- dropping",
                payload.lineSeq, static_cast<unsigned>(payload.speakerId));
        return;
    }
    const bool seeded = (payload.flags & coop::net::kChatLineFlagSeed) != 0;
    const bool unrecorded = (payload.flags & coop::net::kChatLineFlagUnrecorded) != 0;
    if (payload.flags & ~(coop::net::kChatLineFlagSeed | coop::net::kChatLineFlagUnrecorded)) {
        Refuse(0, "a chat line with an unknown flag");
        return;
    }
    // A number and the flag say the same thing from two sides: an unrecorded line has none and is in no seed.
    if (unrecorded ? (payload.lineSeq != 0 || seeded) : payload.lineSeq == 0) {
        Refuse(0, "a chat line whose number and flags disagree");
        return;
    }
    uint8_t n = payload.len;
    if (n == 0) return;
    if (n > sizeof(payload.text)) n = sizeof(payload.text);
    if (!Admissible(g_speakers[payload.speakerId].slot, payload.text, n)) {
        UE_LOGW("chat: refused authored line %u (%u byte(s)) -- ill-formed or past budget",
                payload.lineSeq, static_cast<unsigned>(n));
        return;
    }

    const uint32_t seq = payload.lineSeq;
    // Already applied: its number is among the last ones, or the feed still holds its line.
    if (seq != 0 && !RepeatFilterOff() && (g_seen.Has(seq) || coop::chat_feed::HoldsWire(seq))) return;

    const Speaker& sp = g_speakers[payload.speakerId];
    ApplyRow(sp.slot, sp.nick, sp.nickArgb, payload.channel,
             coop::text::SanitizeUtf8(payload.text, n), seq, seeded);

    if (seq != 0) g_seen.Note(seq);
}

void OnChatAnswer(const uint8_t* bytes, size_t len) {
    coop::net::ChatAnswerPayload p{};
    if (len != sizeof(p)) {
        Refuse(0, "a chat answer of another size");
        return;
    }
    std::memcpy(&p, bytes, sizeof(p));
    using Reason = coop::net::ChatAnswerReason;
    const Reason reason = static_cast<Reason>(p.reason);
    const bool gone = reason == Reason::ChannelGone && p.metres == 0;
    const bool nobody = reason == Reason::NobodyNear && p.metres >= 1 && p.metres <= coop::chat_channels::kMaxMetres;
    if (!gone && !nobody) {
        Refuse(0, "a chat answer out of range");
        return;
    }
    ShowAnswer(reason, p.metres);
}

void BroadcastTable() {
    auto* s = g_session.load(std::memory_order_acquire);
    if (!s || !s->running() || s->role() != coop::net::Role::Host) return;
    for (int to = 1; to < static_cast<int>(coop::net::kMaxPeers); ++to)
        if (s->IsSlotReady(to) && g_seeded[to]) SendTable(*s, to);
    const uint32_t revision = coop::chat_table::Revision();
    if (g_sentRevision.exchange(revision) != revision) SayChanged();
    coop::chat_table::Changed();
}

void NoteSessionTable() { g_sentRevision.store(coop::chat_table::Revision()); }

void QueueConnectBroadcastForSlot(int slot) {
    auto* s = g_session.load(std::memory_order_acquire);
    if (!s || !s->running() || s->role() != coop::net::Role::Host) return;
    if (slot < 1 || slot >= static_cast<int>(coop::net::kMaxPeers)) return;
    // Set before the empty-record early return: an empty lobby still has to start receiving live
    // rows, and a gate that only opens when there was history to send stays shut for the first
    // conversation.
    g_seeded[slot] = true;
    // The table first, on the lane the lines take, so that every line behind it names a row the guest holds.
    SendTable(*s, slot);
    // With the dev injection set, the slot is opened for live traffic but the history is never
    // sent: an empty history with no error, which the chat drill's seed arm has to catch.
    if (SeedSuppressed()) {
        UE_LOGW("chat: [dev] connect-seed SUPPRESSED for slot %d (%d line(s) withheld)",
                slot, coop::chat_log::Count());
        return;
    }
    if (coop::chat_log::Count() <= 0) {
        UE_LOGI("chat: connect-seed -- no history yet; slot %d is now live", slot);
        return;
    }

    // The speaker bindings are deduped within this burst: the same handful of people said most of
    // it, and re-sending a binding per line would triple the seed. Across bursts nothing is
    // remembered; a global last-binding-sent is exactly what strands a joiner who never saw the
    // earlier one.
    struct Binding { uint8_t slot; uint32_t argb; std::string nick; };
    Binding bound[kMaxSpeakers];
    int nBound = 0;
    int sent = 0;

    const auto table = coop::chat_table::Current();
    coop::chat_log::ForEach([&](const coop::chat_log::Row& r) {
        if (!coop::chat_table::Find(*table, r.channel)) return;  // its channel is gone from the host's table
        int id = -1;
        for (int i = 0; i < nBound; ++i) {
            if (bound[i].slot == r.slot && bound[i].argb == r.nickArgb &&
                bound[i].nick == r.nick) { id = i; break; }
        }
        if (id < 0) {
            if (nBound >= kMaxSpeakers) {
                // More distinct speakers than the burst can index: re-bind from 0. Correctness over
                // compactness; the row still renders with the right name at the cost of another
                // binding.
                nBound = 0;
            }
            id = nBound++;
            bound[id] = {r.slot, r.nickArgb, r.nick};
            SendSpeaker(*s, slot, static_cast<uint16_t>(id), r.slot, r.nick, r.nickArgb);
        }
        SendLine(*s, slot, r.lineSeq, static_cast<uint16_t>(id), r.channel, r.text, /*seeded=*/true);
        ++sent;
    });
    UE_LOGI("chat: connect-seed -- sent %d history line(s) and %d speaker binding(s) "
            "to slot %d", sent, nBound, slot);
}

void OnSlotDisconnected(int slot) {
    // A slot that turns over must be re-seeded before it hears anything live: the next occupant has
    // none of the history, and live rows arriving before its seed would be shown ahead of it.
    if (slot >= 0 && slot < static_cast<int>(coop::net::kMaxPeers)) g_seeded[slot] = false;
}

void Reset() {
    coop::chat_log::Reset();
    coop::chat_tabs::Reset();   // before the table's reset, so whoever sees that revision starts the tabs over
    coop::chat_table::Reset();
    NoteSessionTable();
    g_refusals.Clear();
    for (bool& b : g_seeded) b = false;
    g_seen = {};
    for (Speaker& sp : g_speakers) { sp.valid = false; sp.nick.clear(); }
}

void OnDisconnect() {
    g_session.store(nullptr, std::memory_order_release);
}

}  // namespace coop::chat_sync
