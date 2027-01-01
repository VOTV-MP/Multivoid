// coop/voice/toy_voice_table.h -- the rules of the repeater toy's voice, pure: whose press it is (the game's,
// or ours), what a press or a speaker's word makes of a toy's entry, and what a leaver, a mute and a toy's end
// leave. No engine, no session, no clock: state in, state and reason out. The host's lane holds the one table
// that decides (coop/voice/toy_voice_host); every machine keeps a copy of it (coop/voice/toy_voice_client).
#pragma once

#include "coop/net/intent_bucket.h"

#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

namespace coop::voice::toy {

// Where a toy's voice stands; the wire carries it, and Empty ends the entry.
enum class Mode : uint8_t { Empty = 0, Held = 1, Recording = 2, Playing = 3, Streaming = 4 };

// An ask's operation: the game's action numbers for a press, and the speaker's machine's words.
enum class Op : uint8_t { Done = 1, Ended = 2, Nothing = 3, Record = 5, Play = 8, Clear = 11, Stream = 13 };
constexpr bool IsPress(Op op) { return op == Op::Record || op == Op::Play || op == Op::Clear || op == Op::Stream; }

// Why a press is refused, or what its answer asks for (SayDone: the speaker's machine says Done). The wire
// carries the number; the words are coop/voice/toy_voice_words.
enum class Reason : uint8_t {
    None, SayDone, HostUsing, OnlyHostHears, Quicker, TooFar, WhileStreaming, WhileBusy, SpeakerMuted, YouAreMuted,
    VoiceElsewhere, NothingRecorded,
    NotTaken,  // the host's: a press past the pace, or one that names no toy; no words
    VoiceOff, NoMicrophone, MutedSelf,  // the presser's own machine says these; nothing is sent
    Count
};

inline constexpr uint8_t  kNobody = 0xFF;    // no speaker, no streamer
inline constexpr uint16_t kMaxTenths = 600;  // a recording's longest, 60 s
inline constexpr coop::net::IntentBudget kPressBudget{4.0f, 4.0f};  // a sender's presses, as a toggle's

struct Entry {
    Mode     mode = Mode::Empty;
    uint8_t  speaker = kNobody;   // whose recording it holds or is making (a peer slot)
    uint8_t  streamer = kNobody;  // who streams to it
    uint16_t length = 0;          // the recording's, tenths of a second
    uint32_t serial = 0;          // the session's count at the entry's last change; 0 = no entry
};

using Changed = std::vector<uint32_t>;  // the element ids whose entry an operation changed

// The toys that have an entry, by element id. A toy with none reads as Empty.
class Table {
public:
    Entry Of(uint32_t eid) const;
    // The entry's new state under the session's next serial (Empty takes it away); `eid` is added to `out`.
    void Put(uint32_t eid, Entry e, Changed& out);
    void Copy(uint32_t eid, const Entry& e);  // a copy's table: the entry as the host gave it
    // Whether `slot`'s voice sounds on a toy other than `except`: a recording of theirs plays, or they stream.
    bool VoiceOn(uint8_t slot, uint32_t except) const;
    const std::vector<std::pair<uint32_t, Entry>>& Rows() const { return rows_; }
    void Clear() { rows_.clear(); lastSerial_ = 0; }

private:
    std::vector<std::pair<uint32_t, Entry>> rows_;  // no Empty row is kept
    uint32_t lastSerial_ = 0;
};

// The host's machine judges whose a press is, from its own copy of the toy.
enum class Taker : uint8_t { Game, Ours, Refused };
struct Facts {
    bool byHost = false;        // the press is the host's own
    bool guests = false;        // somebody besides the host is in the session
    bool gameRuns = false;      // the game's capture, playback or stream runs on the toy
    bool gameRecorded = false;  // the game's recording lies there
};
struct Whose {
    Taker  taker = Taker::Ours;
    Reason reason = Reason::None;
    bool   emptiesGame = false;  // ours, and the game's recording goes, as its own record or clear would
};
Whose TakerOf(Op op, Mode mode, const Facts& facts);  // `mode`: the toy's entry's, Empty with none

// A press that is ours. `mutedSlots` has a bit per player the host has muted. The changed toys go to `out`.
Reason Press(Table& t, uint32_t eid, Op op, uint8_t presser, uint32_t serialSeen, uint32_t mutedSlots, Changed& out);
// A word of the speaker's machine: obeyed only from the entry's speaker, with its present serial.
void Word(Table& t, uint32_t eid, Op op, uint8_t from, uint32_t serial, uint16_t length, Changed& out);
void Gone(Table& t, uint8_t slot, Changed& out);    // the player left
void Muted(Table& t, uint8_t slot, Changed& out);   // the host muted the player
void Ended(Table& t, uint32_t eid, Changed& out);   // the toy ended

// The boot selftest of the rules above and of the press pace.
bool RunSelftest();

}  // namespace coop::voice::toy
