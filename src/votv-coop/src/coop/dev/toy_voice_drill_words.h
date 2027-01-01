// coop/dev/toy_voice_drill_words.h -- [dev] the messages of the repeater toy voice drill between its peers, and the half of a
// peer that every one of them runs, the host too: the speech it says, the sound it keeps from its speakers, the toys as it sees
// them and the meters that read its voice channels. Private to the drill's files in coop/dev.

#pragma once

#include "coop/voice/voice_channel.h"

#include <cstdint>
#include <string>

namespace coop::net {
class Session;
struct ToyVoiceStatePayload;
}

namespace coop::dev::toy_voice_drill {

// The drill's toys: A's main one, the host's, A's second (streams and records) and the one A puts in its pocket.
enum Toy : int { kMain = 0, kHosts = 1, kSecond = 2, kPocket = 3, kToys = 4 };
inline constexpr int kNoToy = 7;
inline constexpr int kSlotA = 1, kSlotB = 2;
inline constexpr int kNobodySlot = 15;
inline constexpr uint8_t kRecord = 5, kPlay = 8, kClear = 11, kStream = 13;  // the toy's action numbers

// A marker is a word in the top byte and its value below it.
enum class Word : uint8_t {
    // the host to a guest
    Toy = 1,     // (toy << 16) | element id
    Press,       // (toy << 8) | action
    Talk,        // frames of speech
    Arm,         // a meter, as PackArm lays it
    End,         // meters that may end: a bit per id
    Drop,        // the meters go, unread
    MuteSelf,    // 1 or 0
    Volume,      // (slot << 8) | 1 or 0: "Mute for me"
    Away,        // go to the base's bed by the game's own teleport
    Pocket,      // toy
    Fence,       // toy: answer with the state of it that this peer holds now
    Leave,       // 0 to come back, 1 for good
    // a guest to the host
    Hello = 40,  // what keeps this peer silent and its microphone shut, a bit each (kSafe*)
    State,       // toy (3) | mode (3) | speaker (4) | streamer (4) | presser (4) | reason (5)
    Length,      // (toy << 16) | the entry's length in tenths, sent ahead of its State
    Refusal,     // toy: the words of this peer's refused press are in its log
    Talked,      // the speech is said
    MFrames, MLevel, MPlace, MGain, MExtra, MDone,  // a meter's result: (id << 16) | value
    There,       // metres from the main toy
    Pocketed,    // toy
    Fenced,      // as State
    Started,     // a toy's stream start reached this peer's capture guard
    Stuck        // this peer cannot go on
};

inline uint32_t Token(Word word, uint32_t value) { return (static_cast<uint32_t>(word) << 24) | (value & 0xFFFFFFu); }

inline constexpr uint32_t kSafeGuard = 1, kSafeSource = 2, kSafeBlank = 4, kSafeThrough = 8, kSafeAll = 15;
inline const char* SafeLack(uint32_t have) {
    if (!(have & kSafeGuard)) return "the start guard or a watch on the toy's buttons is not live";
    if (!(have & kSafeSource)) return "the capture has not taken the drill's source";
    if (!(have & kSafeBlank)) return "the game's output is not blanked yet";
    return "voice is not played through the game, or has no microphone";
}

struct Seen {  // one toy as a state told it
    int mode = 0, speaker = kNobodySlot, streamer = kNobodySlot, presser = kNobodySlot, reason = 0, length = 0;
};
inline uint32_t PackState(int toy, const Seen& s) {
    return (static_cast<uint32_t>(toy) << 20) | (static_cast<uint32_t>(s.mode) << 17) | (static_cast<uint32_t>(s.speaker) << 13) |
           (static_cast<uint32_t>(s.streamer) << 9) | (static_cast<uint32_t>(s.presser) << 5) | static_cast<uint32_t>(s.reason);
}
inline int UnpackState(uint32_t v, Seen& s) {
    s.mode = (v >> 17) & 7;
    s.speaker = (v >> 13) & 15;
    s.streamer = (v >> 9) & 15;
    s.presser = (v >> 5) & 15;
    s.reason = v & 31;
    return (v >> 20) & 7;
}

// A meter on one voice channel of this peer. Heard: the frames said arrive, over the level, at the toy. Cut: a play ends by an
// act while it runs, and nothing follows. Hush: the frames arrive and this peer's engine voice stands at its floor.
enum class Kind : uint8_t { Heard, Cut, Hush };
struct MeterSpec {
    Kind kind = Kind::Heard;
    int  channel = 0;
    int  toy = kNoToy;  // the toy whose place a toy channel is judged by and whose state ends a Cut
    int  need = 0;      // frames said
};
struct MeterResult {
    bool  ok = false;
    int   frames = 0;
    float levelDb = -100.f;
    int   placeCm = -1;
    int   gainMilli = 0;
    int   extra = 0;  // Cut: the frames that came after the end
};
// id (4) | kind (2) | channel (5) | toy (3) | need (10): the 24 bits of a value.
static_assert(coop::voice::kGhostChannel <= 32);   // the players' channels
inline uint32_t PackArm(int id, const MeterSpec& m) {
    return (static_cast<uint32_t>(id) << 20) | (static_cast<uint32_t>(m.kind) << 18) | (static_cast<uint32_t>(m.channel) << 13) |
           (static_cast<uint32_t>(m.toy) << 10) | static_cast<uint32_t>(m.need);
}
inline int UnpackArm(uint32_t v, MeterSpec& m) {
    m.kind = static_cast<Kind>((v >> 18) & 3u);
    m.channel = static_cast<int>((v >> 13) & 31u);
    m.toy = static_cast<int>((v >> 10) & 7u);
    m.need = static_cast<int>(v & 1023u);
    return static_cast<int>((v >> 20) & 15u);
}

// ---- what every peer does (coop/dev/toy_voice_drill_guest.cpp). Game thread. ----
namespace peer {
// The speech file is read and the source that says it goes to the capture in a microphone's place.
bool Load(std::string& why);
// The drill's watch that cancels actions 5 and 13 on every toy. False when the gate refused it.
bool Watch();
// What is missing for this peer to be silent and to have its microphone shut, as kSafe* bits present. Blanks the output.
uint32_t Safe();
// The toy's class, loaded when no toy of this world has loaded it; null when it does not load.
void* ToyClass();
void Talk(int frames);  // says the first `frames` frames of the speech as if the talk key were held
bool TalkDone();
void SetToy(int toy, uint32_t eid);
void* ToyActor(int toy);
uint32_t ToyEid(int toy);
void Arm(int id, const MeterSpec& spec);
void End(uint32_t mask);
void Drop(uint32_t mask);
// Runs the meters; `playing` says whether a toy's entry is a play on this peer now.
void TickMeters(bool (*playing)(int toy));
bool Take(int id, MeterResult& out);  // one finished meter, once
int  Frames(int id);                  // a running meter's frames so far
int  ChannelFrames(int channel);      // this peer's count on a channel, over the process
}  // namespace peer

// A guest's own tick, and a state told to this peer, the host's own included (after coop/voice/toy_voice_client took it).
void GuestTick(coop::net::Session& session);
void GuestState(const coop::net::ToyVoiceStatePayload& state);
// HOST: how many states have answered a press of its own on a toy, and the last one's reason.
struct Answered {
    uint32_t count = 0;
    int      reason = 0;
};
Answered HostAnswered(uint32_t eid);
namespace host {
uint32_t StartsStopped();  // this peer's stream starts that the guard stopped, a guest's too (toy_voice_drill_host.cpp)
}

}  // namespace coop::dev::toy_voice_drill
