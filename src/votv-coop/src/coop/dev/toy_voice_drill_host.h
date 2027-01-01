// coop/dev/toy_voice_drill_host.h -- [dev] the host half of the toy voice drill, shared by its three files: the runner, what
// the peers said and the verdict (toy_voice_drill_host.cpp), what an act does (_acts.cpp), the stage and the steps
// (_steps.cpp). Private to those three. Game thread.

#pragma once

#include "toy_voice_drill_words.h"

#include <cstdint>
#include <functional>
#include <initializer_list>
#include <string>
#include <utility>
#include <vector>

namespace coop::dev::toy_voice_drill::host {

inline constexpr uint64_t kStepBoundMs = 90'000, kPeerBoundMs = 600'000;  // a bound says INVALID only
inline constexpr int kToyMeter = 0, kMouthMeter = 1;
inline constexpr int kNeed = 150, kFirst = 200;  // the frames of a take; the first take on the main toy is longer

enum class Held : int { Empty = 0, Held = 1, Recording = 2, Playing = 3, Streaming = 4 };

struct Peer {
    bool hello = false;
    Seen view[kToys];
    int lengths[kToys] = {};
    uint32_t answers[kToys] = {}, words[kToys] = {}, fenced[kToys] = {};
    int reason[kToys] = {};
    Seen fence[kToys];
    uint32_t talked = 0, pocketed = 0, theres = 0;
    int there = 0;
    MeterResult meter[2];
    bool got[2] = {};
};
extern Peer g_peer[3];      // the host's own meters in [0], then slots 1 and 2
extern uint32_t g_base;     // the count an act waits to see passed
extern std::string g_guidA;

// ---- the runner and the verdict (toy_voice_drill_host.cpp) -----------------------------------------------------------
void Armed(bool red, const std::string& loadWhy);  // at boot: which arm, and why the speech did not load (empty: it did)
void Tick(coop::net::Session& session);
void CountStart();  // a toy's stream start that the guard stopped
coop::net::Session& Net();
void Send(int slot, Word word, uint32_t value);
std::string Format(const char* fmt, ...);
void Add(const char* what, std::function<void()> go, std::function<bool()> done = [] { return true; },
         uint64_t bound = kStepBoundMs);
bool Lack(const char* why);  // an act's "not yet", with what it lacks; `why` lives as long as the program
void Invalid(const std::string& why);
void Pass(const std::string& why);
void Fail(const std::string& why);
// A check with its numbers. In the red a check that fails counts only when it is one of the red's two parts; a failed
// setup ends the red INVALID.
enum class Part { Must, Info, RedRefusal, RedHush };
void Judge(const char* part, bool held, const std::string& numbers, Part kind = Part::Must);
void RedVerdict();

// ---- what an act does (toy_voice_drill_acts.cpp) ---------------------------------------------------------------------
bool PlayingAtHost(int toy);
const Peer& Observer();  // the guest whose view of the toys the host reads: B's while B is here, else A's
std::function<bool(const Seen&)> Is(Held mode, int speaker = -1);
std::function<bool(const Seen&)> StreamingBy(int slot);
void Await(const char* what, int toy, std::function<bool(const Seen&)> pred);  // the observer's view of a toy
// A guest's press, ends on the state that answers it. Taken: a refusal is a FAIL there; Judged: the next act judges it.
enum class Answer { Taken, Judged };
void Press(int slot, int toy, uint8_t action, Answer wanted = Answer::Taken);
void HostPress(int toy, uint8_t action);
void ArmMeter(int slot, int id, Kind kind, int channel, int toy, int need);
void ArmToy(const char* what, std::initializer_list<int> slots, Kind kind, int toy, int need, int channel);
void Talk(int slot, int frames);       // ends when the speech is said
void TalkBegin(int slot, int frames);  // the speech goes on while the next acts run; Said waits for its end
void Said(int slot);
std::string Numbers(int slot, int id);
// Ends the listed meters (slot, id), waits for their results and judges them with `judge`.
void Results(const char* what, std::vector<std::pair<int, int>> wanted, std::function<void()> judge);
void Heard(const char* part, std::vector<std::pair<int, int>> wanted, Part kind = Part::Must);
void Progress();  // the host's running meter has heard enough that an act now cuts a play
void PlayHeard(const char* part, std::initializer_list<int> slots, int need);  // B plays the main toy
// B plays the main toy, `cut` cuts it once it is heard, and every peer says nothing more came.
void PlayCut(const char* part, std::function<void()> cut, Part kind);
void Mute(bool on);                             // the host's mute of A, ends when it took
void Record(int slot, int toy, int frames);     // ends on the recording held by that guest
void Summon(int slot);                          // a guest brought to the host by the game's own teleport
void NoEntry(const char* part, int slot, int toy);
void SendToys(int slot);

// ---- the stage and the steps (toy_voice_drill_steps.cpp) -------------------------------------------------------------
void Build(bool red);

}  // namespace coop::dev::toy_voice_drill::host
