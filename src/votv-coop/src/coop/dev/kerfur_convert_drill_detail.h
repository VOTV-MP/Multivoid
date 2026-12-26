// coop/dev/kerfur_convert_drill_detail.h -- what the conversion drill's files share: the arm and its kind, the words on
// the drill marker, the verdict, and the reads of a peer's kerfurs. Impl-private: nothing outside coop/dev includes it.
// Game thread.

#pragma once

#include <cstdint>
#include <vector>

namespace coop::element { class Element; }
namespace coop::net { class Session; }

namespace coop::dev::kerfur_convert_drill::detail {

enum class Arm : uint8_t { Off, Omega, Gamer, Col, Alone };

// The kerfur an arm works on: its creature class and its box's.
struct Kind {
    const wchar_t* creature;
    const wchar_t* box;
};

inline constexpr const wchar_t* kAsmodenaBox = L"prop_kerfurOmega_asmodena_C";

// One marker a step, all under one tag: the word in the low byte, its value above it (24 bits). The words ride the
// reliable lane the conversion's own messages ride, so a word is behind everything its sender sent before it.
enum class Word : uint32_t {
    // host to guest
    kMade = 1,    // the spawned creature's element id
    kJudge,       // the host has judged its converge: judge your mirrors
    kAsmo,        // the Asmodena box's element id: ask for its turn-on
    kDone,        // the verdict is said
    // guest to host
    kReady = 16,  // the guest's world is up
    kBoxSeen,     // the host's turn-off has its box mirror here
    kLegDone,     // the leg's mirrors held
    kHintSeen,    // the host's hint arrived
    kFail,        // a Why
    kInvalid,     // a Why
};

// What a guest found, for the host's verdict line.
enum class Why : uint32_t {
    CreatureRanHere, BoxRanHere, NotOneBox, NotOneCreature, LocalCreature, OwnDiscGone, CarriedDisc,
    NoCreatureMirror, NoGreenDisc, NoDispatch, BoxGone, NoRequest, Count
};
const char* Text(Why why);

Arm CurrentArm();
const Kind& CurrentKind();   // alone works on the gamer

// ---- the session, the words and the verdict (kerfur_convert_drill.cpp) ----

coop::net::Session* Sess();
void Send(Word w, uint32_t value = 0);       // to the host from the guest, to the guest from the host
bool NextWord(Word& w, uint32_t& value);     // false while none waits

// Said once; a guest is told to stop and nothing runs after it.
void Pass(const char* fmt, ...);
void Fail(const char* fmt, ...);
void Invalid(const char* fmt, ...);
bool Ended();

// ---- what both peers read and do (kerfur_convert_drill.cpp) ----

bool AwardWatchLive();                       // the box's achievement is cancelled here
void* Me();                                  // this peer's player, live and at the controls, or null
// The game's press on a box, by this machine's player: actionOptionIndex at the turn-on action.
bool PressTurnOn(void* box);
std::vector<void*> Live(const wchar_t* className);                       // the live instances of exactly that class
std::vector<coop::element::Element*> Mirrors(const wchar_t* className);  // and of those, the wire mirrors'
// Count the runs of actionOptionIndex's body on `box`, and whether the box stood as each returned.
void WatchBox(void* box);
uint32_t BoxRuns();
bool BoxStood();

// ---- the peers (kerfur_convert_drill_host.cpp, kerfur_convert_drill_guest.cpp) ----

void HostTick();
void AloneTick();
void ResetHost();
void GuestTick();
void ResetGuest();

}  // namespace coop::dev::kerfur_convert_drill::detail
