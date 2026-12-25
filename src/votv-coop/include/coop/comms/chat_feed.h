// coop/comms/chat_feed.h -- the coop event and chat line store: the coop layer pushes lines into it (joins,
// disconnects, chat, notices) and the chat's view (ui/chat/chat_lines) reads them. No engine access. Two
// tiers: a line is born live and fades on its TTL; when it leaves the live set, by expiry or overflow, it
// either retires into the retained tier (the chat history the open chat shows) or is destroyed, decided by the
// Keep class its pusher named, since no predicate over the data can tell a lobby event from this player's own
// status notice. The class is a required parameter on the ambiguous entry points and fixed on the unambiguous
// ones. The feed is not the log: this store is one peer's view, mixing lobby chat with the player's own
// notices, while the lobby's chat record is host-owned (see coop/comms/chat_log.h), and the retained tier is
// what this peer saw, seeded from that record on join. Game thread throughout, except SetChatOpen and
// SetRetentionFrozen, which write atomics and are safe from any thread.

#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <string_view>

namespace coop::chat_feed {

// The most live lines shown at once; the oldest retires when a new line overflows.
inline constexpr int kMaxLines = 6;

// The most retained history lines of one tab (coop/comms/chat_tabs.h), so talk in one takes no
// history from another: chosen by product reference and bounded by measurement. One tab's store is
// a few tens of KB, and the join seed it implies is a small fraction of the reliable inbox cap.
inline constexpr int kMaxRetained = 100;

// Paging back through history freezes eviction, or the rows being read vanish as new ones
// arrive, so the held tier may legitimately exceed the retained cap while pinned. This is the
// one name for that allowance, and the ceiling below is derived from it.
inline constexpr int kRetentionFreezeFactor = 2;

// The most rows of one tab the retained tier can hold at once, pinned. With six tabs at the most, the
// tier is bounded at six times this.
inline constexpr int kMaxHeldLines = kMaxRetained * kRetentionFreezeFactor;

static_assert(kRetentionFreezeFactor >= 1,
              "a freeze factor below 1 would evict the rows the reader is paged back over");

// How long the chat's view ramps its history in and out, and for how long after a close the TTL
// clock still stands, so the two cannot disagree about when the history stops being read.
inline constexpr uint64_t kRevealMs = 220;

// Does this line belong to the chat history, or is it this peer's own passing notice? No data
// predicate decides it, so the pusher says. Transient lines live their TTL and are gone;
// History lines retire into the tier the open chat shows.
enum class Keep : uint8_t {
    Transient,  // this peer's own UI notice / debug line -- never enters history
    History,    // what happened in this lobby: chat, peer actions, join/leave
};

// Append an event line, which expires after the TTL like chat: a joined-the-game line is
// interesting for a moment, then clutter. The wide string is UTF-8-encoded on the way in.
void Push(const std::wstring& line, Keep keep);

// The same line already in UTF-8: a composed, translated sentence arrives this way, its arguments
// converted by the composer. Identical behaviour to the wide overload, which forwards here.
void Push(const std::string& utf8Line, Keep keep);

// Append a wire-authored chat line the host committed at `lineSeq`, the total order every peer
// sorts by; 0 is a line with no number (a nearby one), which sorts behind the newest numbered
// line and may not be seeded. The line starts with the speaker's nick; the byte length and the colour are
// resolved by the receiver at apply time. Seeded rows are a joiner's history: they land
// retained, never live, so arriving in a lobby does not replay a conversation across the
// screen. Applying a row also advances the local sort base, so a locally authored line pushed
// afterwards sorts after it. `channel` is the channel it was said in and `tag` that channel's name, empty for the main
// one; the tag is drawn before the line and is no part of its text. Always History. Game thread.
void PushWireChat(const std::string& utf8Line, uint8_t nickByteLen, uint32_t nickArgb,
                  uint32_t lineSeq, bool seeded, uint16_t channel, const std::string& tag);

// Append a peer-action line, the chat shape with the action flag set, so the HUD draws the
// predicate in the action colour. The nick is the span [nickBegin, nickBegin + nickByteLen) of the
// line, wherever its sentence puts it; a span the 255-byte cut does not keep whole is dropped and the
// line is drawn in one colour. Always History. Game thread.
void PushAction(const std::string& utf8Line, uint8_t nickBegin, uint8_t nickByteLen, uint32_t nickArgb);

// Append an event line after `delayMs`, promoted to the live feed by Tick once due; for the
// join announces, since a client reports world-ready before its join cover clears and an
// immediate line looks premature. The delay is wall clock: when the line appears, not how
// long it lives. Game thread.

// The UTF-8 form of the delayed push; the wide overload forwards here.
void PushDelayed(const std::string& utf8Line, uint64_t delayMs, Keep keep);

// Promote the delayed lines that are due and retire the expired ones; a cheap no-op when empty. From the
// periodic game-thread tick. Also advances the suspension accumulator (see SetChatOpen).
void Tick();

// One row of the store as a reader walking it sees it. `nick` is the speaker's or actor's name when
// the row has one (nickLen above 0), at byte `nickBegin` of the text. `line` is the row's text after
// the nick and its ": " separator when the nick begins the row, and the whole text when it begins
// later (a row with no nick: `nick` is empty and `line` is all of it). Both views borrow the store's
// strings and end with the callback; `retained` says which tier the row sits in.
struct RowView {
    unsigned long long key;
    std::string_view   nick;
    std::string_view   line;
    unsigned           nickBegin;
    bool               retained;
    uint16_t           channel;  // 0 for a line that is no chat line
    std::string_view   tag;      // its channel's name, empty for the main one
};

// Call `fn` for every row the store holds: the live tier, then the retained tier, each in store
// order. A reader judges presence, count and text, never arrival order: the retained tier sorts
// on insert and the two tiers are walked one after the other. Both tiers are walked whether the chat
// is open or not. Game thread only, the store's only thread; `fn` must not push to, tick or reset the
// feed.
void ForEachRow(const std::function<void(const RowView&)>& fn);

// One line the store holds, for a view that builds it. `text` is the whole line as it is drawn, UTF-8 and at most 255
// bytes (a longer composed line is cut at birth on a character boundary), and borrows the store's string until the
// callback ends. `key` is the entry's identity and the total order: the high 32 bits are the host's wire line number, the
// low 32 a local tiebreak, so a locally authored line sorts right after the newest wire line it could have followed; the
// birth time is not identity, since lines promoted in one tick share it. `nickArgb` is the nick's colour (0xAARRGGBB),
// frozen at birth and resolved once by the receiver when the line is composed (coop/comms/chat_nick_color.h);
// `nickBegin` and `nickLen` mark the nick's bytes -- at the start of a chat row, anywhere in a peer-action line, whose
// translated sentence may put the actor mid-line -- and nickLen 0 is an event line in one colour. `action` is a
// peer-action line, whose predicate is drawn in the action colour; `live` says which tier the line is in. `channel` and
// `tag` are a chat line's channel and that channel's name, empty for the main one; the tag borrows the store's string too.
// `passing` is a line to this player alone (Keep::Transient), which is never in the retained tier.
struct LineView {
    uint64_t         key;
    std::string_view text;
    uint8_t          nickBegin;
    uint8_t          nickLen;
    uint32_t         nickArgb;
    bool             action;
    bool             live;
    uint16_t         channel;
    std::string_view tag;
    bool             passing;
};

// The lines of the channel `from` go on under the channel `to`: a changed table gave the channel another id
// (coop/comms/chat_tabs.h). Each line keeps its own tag. Game thread.
void Rename(uint16_t from, uint16_t to);

// The tabs changed: each tab's history comes down to its cap now, not when the next line arrives. Game thread.
void Trim();

// Whether either tier holds the wire line numbered `lineSeq`. Game thread.
bool HoldsWire(uint32_t lineSeq);

// HoldsWire's rules on a store of made-up lines. Run at each session start; prints
// `chat-feed selftest: ALL PASS (N checks)` or one `FAIL` line per failing case.
bool RunSelftest();

// Moves with every change of what the store holds: a line born, retired or evicted, a row seeded, the store cleared. It
// never goes back, so a view compares it with the one it saw. Game thread.
uint32_t Revision();

// Moves at a Reset only, after which the keys start again at 1: a view that keeps rows by key drops them all. Game thread.
uint32_t Epoch();

// Call `fn` for every line held: the retained tier, ascending by key, then the live tier, in the order its lines were born.
// Two tiers and not one ascending run: a retained key is not always below every live one. Game thread; `fn` must not push
// to, tick or reset the feed.
void ForEachLine(const std::function<void(const LineView&)>& fn);

// The alpha of the live line `key` by its age, now (a short arrival ramp, full while held, fading over the tail); 0 when
// no live line has it. Game thread.
float LiveAlpha(uint64_t key);

// The chat's open and close edge, pushed in by the chat bar and by the chat drill, which restores it on every exit.
// Writes atomics only, never the line store. While the chat is open, and for kRevealMs after it closes, the TTL clock
// does not advance: a player reading history must not have messages expire under them. A suspended-time accumulator with
// a per-entry birth snapshot, so a line born mid-reveal is aged against the suspension accrued since its birth; without
// the snapshot the subtraction underflows and every new message pops one tick after it arrives.
void SetChatOpen(bool open);

// Freeze retained-tier eviction while the reader is paged back through history. Any thread.
// The hard ceiling at the freeze factor still wins: an unbounded store is not a scroll
// feature.
void SetRetentionFrozen(bool frozen);

// Clear all lines, live, retained and pending: on a fresh session start, and on the leave
// funnel, so one lobby's conversation cannot surface in another. Game thread.
void Reset();

// UTF-8-encode a wide string, surrogate pairs included, control characters stripped except
// tab. Shared with the peer-action feed.
std::string ToUtf8(const std::wstring& w);

}  // namespace coop::chat_feed
