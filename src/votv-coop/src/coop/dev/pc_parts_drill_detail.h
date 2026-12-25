// coop/dev/pc_parts_drill_detail.h -- what the files of coop/dev/pc_parts_drill share: the arm, the marker words, the
// reading of the five parts, a peer's one act on a part and the verdict. Private to the drill's sources. Game thread.

#pragma once

#include "coop/dev/drill_ground.h"
#include "coop/session/rig_verdict.h"

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/devices/laptop.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace coop::net { class Session; }
namespace coop::director { struct BackgroundWalk; class AimedGrab; }

namespace coop::dev::pc_parts_drill::detail {

enum class Arm : uint8_t { Off, Run, Resets, Late, Pairs, Rest, Held, Alone, Woken, Gone };
Arm ArmNow();
inline constexpr int kResetRounds = 8;  // the resets arm: the case moved and the computer reset this many times
inline constexpr int kRestRounds = 4;   // the rest arm: each round puts parts down and throws one far off, then resets
bool MissRed();  // [dev] pc_parts_red=miss: this joiner never names the speaker
bool PairsRed();  // [dev] pc_parts_red=pairs: a body switched on keeps its old contact pairs
bool HandRed();   // [dev] pc_parts_red=hand: the host judges its reset with the part in the guest's hand too

// The run arm's steps in their order, then the late arm's one, the woken arm's one and the gone arm's three.
enum class Step : uint8_t {
    Measure = 1, ClientCarries, HostCarries, ClientThrows, HostCase, ClientResets, ClientRemoves, HostResets,
    GuestLeaves, AloneResets, Late, HostWakes,
    GoneBefore, GoneNow, GoneBin,
};
const char* NameOf(Step s);

// The parts, in ue_wrap::laptop's order.
inline constexpr int kParts = ue_wrap::laptop::kPartCount;
inline constexpr int kCase = 0, kKeyboard = 1, kMouse = 2, kSpeaker = 3, kZip = 4;
constexpr uint32_t Bit(int i) { return 1u << i; }
inline constexpr float kHomeCm = 20.f;  // a part is home within this of where it stood at the measure

// A phase's wait, past which the run is INVALID, and the wait for the five to stand still after the first step. The run and
// rest arms let a part go past its cable's reach, where the cable draws it in, 9 cm in 10 s seen, until it hangs slack; the
// alone arm waits as long. A silent phase's bound stays under the rig's own limit for a silent run (--stall-limit 200), so the
// drill names what did not come.
inline bool Patient() { return ArmNow() == Arm::Run || ArmNow() == Arm::Rest || ArmNow() == Arm::Alone; }
inline uint64_t BoundMs() { return Patient() ? 190000 : 115000; }
inline uint64_t RestMs() { return Patient() ? 240000 : 30000; }   // a wait for a rest says where the parts stand each 10 s
inline uint64_t PeerMs() { return BoundMs() + RestMs(); }  // the host's wait for a client that acts and rests: past both of its own

// Judge's argument, the rest arm after a reset: the host's rows of the five had closed, so the client's five are to be held
// at rest. Without it they are held under their rows.
inline constexpr uint32_t kRowsClosedBit = 0x100;

// A marker's token: the word in the top byte, its argument below.
enum class Word : uint32_t {
    // client to host
    Ready = 1,  // joined, its world announced
    Acted,      // arg: the step whose act it has made, its own copies at rest unless it holds one
    Judged,     // arg: the step in bits 1-8, bit 0 set when its copies are the host's
    // host to client
    Act,        // arg: the step
    Judge,      // arg: the step; behind the host's copies
    Leave,      // end this session, what is in the hand with it
    Speakers,   // arg: the live actors of the speaker's row the host counts
    Key0 = 10,  // Key0 + part: the low 24 bits of its key's hash
    Eid0 = 20,  // Eid0 + part: its element id
    Pose0 = 40, // Pose0 + part * 3 + axis: the place in mm, 24 bits signed
};
// From a client to the host, from the host to slot 1.
void SendWord(coop::net::Session& s, uint32_t word, uint32_t arg);
inline void SendWord(coop::net::Session& s, Word word, uint32_t arg) { SendWord(s, static_cast<uint32_t>(word), arg); }

// The run's verdict, said once; nothing of the drill runs after it.
void Finish(coop::rig_verdict::Outcome outcome, const char* fmt, ...);

// ---- the parts (pc_parts_drill_parts.cpp) ----
struct Part {
    void*            actor = nullptr;
    std::wstring     key;
    uint32_t         eid = 0xFFFFFFFFu;  // element::kInvalidId
    ue_wrap::FVector at{};
};
bool ReadPart(int i, Part& out);                // false when the computer, the part or its place does not read
uint32_t KeyTag(const std::wstring& key);       // the low 24 bits of one of our keys' hash, 0 for any other key
uint32_t AnyKeyTag(const std::wstring& key);    // the same bits of any key's hash
bool PartEnded(int i);                          // the computer reads and the part's component holds no live actor
void SayMeasure(const char* who);               // one line for each part
uint32_t SpeakerCount();                        // the live actors of the speaker's class and row
float Cm(const ue_wrap::FVector& a, const ue_wrap::FVector& b);
// What each part still turns and flies by, one line each: the game's reset stops the flight of a part and not its turn.
void SaySpeeds(const char* when);
// True when every part but `skip` stands home; `why` names the first that does not. A part off home is also given out in
// `part` and `cm`, which a part that does not read leaves as they were.
bool Home(const ue_wrap::FVector (&home)[kParts], uint32_t skip, char* why, size_t n, int* part = nullptr, float* cm = nullptr);

// The five at rest: each live and in its place for a while. An open drive is no sign of movement: a part that leans on
// another one stands still and never falls asleep, and the host's drive of it stays open as long.
class Rest {
public:
    void Restart();
    bool Tick();
private:
    coop::dev::drill_ground::Settle s_[kParts];
    int ticks_ = 0;  // since the restart: a wait that lasts names the part that does not rest
};

// The host's copies, sent behind their rest (Judge follows them on the same ordered stream).
bool SendView(coop::net::Session& s);
void TakeView(uint32_t word, uint32_t arg);  // client: one word of the view
void ForgetView();
// Client: how far each of its parts stands from the view's, one `DRIFT <part> <cm>` line each.
void SayDrift();
// Both, the resets arm: one line at each change of the ZIP slot or the case (driven, awake, the slot's place on the case by a
// centimetre), since the slot stands on the case.
void WatchStack();
// Both, the rest arm: one line at each change of a part's body between awake and asleep, or of its park.
void WatchWakes();
// Client: this peer's copies against the view; a part of `skipMask` is left out. `why` gets the first difference.
bool SameAsView(uint32_t skipMask, char* why, size_t n);
uint32_t ViewEid(int i);
uint32_t ViewKey(int i);
uint32_t ViewSpeakers();

// ---- one act on a part by this peer's player (pc_parts_drill_act.cpp) ----
class Act {
public:
    enum class Kind : uint8_t { None, Carry, Throw, Hold, HoldClear };
    enum class State : uint8_t { Idle, Working, Done, Failed };
    Act();
    ~Act();
    // The stand is the one nearest the case; the rest arm throws from the one nearest the player, wherever that leaves the part.
    // Every grab is the use key's (AimedGrab::ByUseKey), so a part a player could not take is not taken.
    // Carry: walk to the part, grab it, walk with it to the stand about the computer farthest from it, let go.
    // Throw: the same walk with it, then the fire key: from where it stood it flies into the desk or the chair.
    // Hold: walk, grab, keep it where it stood. HoldClear: walk with it as Carry does and keep it: a mouse held over the
    // desk knocks on it and never rests.
    void Begin(Kind kind, int part);
    State Tick();
    const char* Why() const { return why_; }
    bool AtGrab() const { return phase_ == Phase::Grab; }   // the walk is done, the grab is under way
    // The act Failed with the trace on the part and the part not in the hand (an aim never found is not this).
    bool GrabMissed() const { return grabMissed_; }
    // The act Failed since no place about the part shows it: something stands before it on every side.
    bool Hidden() const { return hidden_; }
    int PartIndex() const { return part_; }
    const ue_wrap::FVector& From() const { return from_; }  // where the part stood when the act began
    void Reset();                                           // ends a walk in flight and forgets the act
private:
    enum class Phase : uint8_t { Start, Walk, Grab, CarryWalk, InHand };
    State Fail(const char* why);
    bool WalkToAnotherSide(void* player, const Part& part);  // false when no side is left to aim from
    State Grabbed(void* player, void* part);
    void CarryOn(void* part);  // walks the part to the next of carryTo_
    Kind kind_ = Kind::None;
    Phase phase_ = Phase::Start;
    int part_ = 0;
    ue_wrap::FVector from_{};
    const char* why_ = "";
    std::vector<ue_wrap::FVector> sides_;  // the stands about the part, filled at the first aim that found none
    size_t side_ = 0;
    std::vector<ue_wrap::FVector> carryTo_;  // the stands to carry the part to, the best first
    size_t carry_ = 0;
    bool sidesAsked_ = false;
    bool grabMissed_ = false;
    bool hidden_ = false;
    coop::dev::drill_ground::Settle hand_;  // the carried part's own rest in the hand
    std::shared_ptr<coop::director::BackgroundWalk> walk_;
    std::unique_ptr<coop::director::AimedGrab> grab_;
};

namespace host {
void Tick(coop::net::Session& s);  // the run arm
void OnWord(Word word, uint32_t arg);
}  // namespace host

namespace late {
void Tick(coop::net::Session& s);  // the late arm's host
void OnWord(Word word, uint32_t arg);
}  // namespace late

namespace gone {
void Tick(coop::net::Session& s);  // the gone arm's host
void OnWord(Word word, uint32_t arg);
}  // namespace gone

namespace pairs {
void Tick();  // the pairs arm: a host alone
}  // namespace pairs

namespace alone {
void Tick();  // the alone arm: a host alone
}  // namespace alone

namespace client {
void Tick(coop::net::Session& s);  // both arms
void OnWord(uint32_t word, uint32_t arg);
void Reset();
}  // namespace client

}  // namespace coop::dev::pc_parts_drill::detail
