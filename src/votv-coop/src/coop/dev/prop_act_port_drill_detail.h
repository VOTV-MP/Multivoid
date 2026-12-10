// coop/dev/prop_act_port_drill_detail.h -- IMPLEMENTATION-PRIVATE (src tree, not include/): what the ported families' drill files
// share. prop_act_port_drill.cpp holds the arms' registry, the words, the verdict and the tick; _host.cpp the host's props, seeds
// and judgement; _peers.cpp the asker's presses and the witness's copies; each family's own file (prop_act_port_drill_<family>.cpp)
// its arms' steps. Game thread only.

#pragma once

#include "coop/session/rig_verdict.h"

#include <cstddef>
#include <cstdint>

namespace coop::net { class Session; }

namespace coop::dev::prop_act_port_drill::detail {

// What an arm judges. Verbs: each step's verb asked by the asker, run on the host and taken by the witness's copy. Forged: its one
// step's ask names another player and must be refused by its family's judge. Tell: the host's own player presses its one step and
// the witness's copy takes it. Gate: the asker runs a host-only body on its copy, whose state must not move. Join: the host seeds the
// steps' states before the witness joins, and the joiner's snapshot must carry them.
enum class Kind : uint8_t { Off, Verbs, Forged, Tell, Gate, Join };
enum class Who : uint8_t { Host, Asker, Witness };

inline constexpr uint8_t kAskerSlot = 1, kWitnessSlot = 2;

// How the asker presses a step's prop: the game's own action menu (`action`), a function of its copy with no argument (`fn`), or
// the step's own press (`custom`, its family's drill file's).
enum class Press : uint8_t { Action, Call, Custom };

struct Step {
    const char* what;
    const wchar_t* cls;     // the class the host spawns; null for a step on no prop of the drill's (the car keys, a hand's food)
    uint8_t family;         // the PropActFamily byte the press asks
    bool commit;            // the host's event is the asker's commit (Apply::AtCommit), else its own run (Apply::HostRun)
    Press press;
    uint8_t action;
    const wchar_t* fn;      // Call: the function; Action: a bool of the asker's copy set before the press (null: none)
    const wchar_t* hold;    // a row taken into the hand before the press (null: none), and its class
    const wchar_t* holdCls;
    bool state;             // the witness's copy is judged against the host's state after the step
    // Custom: the press, on the presser's copy (null for a step on no prop), with the element id the host named for the step.
    bool (*custom)(void* copy, uint32_t eid) = nullptr;
    // HOST: what the step's prop is given before the press, past its class default (null: nothing). A seed that cannot land says
    // its verdict (SeedState does).
    void (*seed)(void* prop) = nullptr;
    // WITNESS: the flag bits its copy must hold as the host's state, and whether its value too. A state a copy's own tick moves on
    // (a candle's seconds) is judged by the bits that tick leaves alone.
    uint8_t judgeFlags = 0xFF;
    bool judgeValue = true;
    // JOINER (the join arm): the step's own test of the joiner's copy and the host's word for the step (its flags and its value, see
    // joinValue), for a prop whose look no state carries. The arm says PASS once it holds, and FAIL when it does not once the
    // joiner's snapshot is applied. Null: the copy's state is judged.
    bool (*joinHas)(void* copy, uint32_t hostWord) = nullptr;
    // ASKER: how many times its press is made in a row before the first answer; the count the copy holds must then move only by
    // the host's state, one spend per ask the host granted.
    uint8_t presses = 1;
    // HOST (the join arm): the value of the step's word at the judge, read off the host's prop then (16 bits), in place of its
    // state's value. Null: the state's value.
    int32_t (*joinValue)(void* prop) = nullptr;
    // ASKER: whether the step's copy shows what the press stands on, read each tick before the press (null: always). The press
    // waits for it, and the step's bound says INVALID when it never does.
    bool (*ready)(void* copy) = nullptr;
    // The host must refuse this step's ask by its family's judge (a proof the game's own body would refuse): a grant or a run is a
    // FAIL, and the host's prop must still satisfy `holds` after the refusal.
    bool refused = false;
    // What the step leaves true of its prop, read on the host's copy after the step ran (or was refused) and on the witness's copy
    // when it took the state (null: nothing beyond the state's own bytes). A state's value word keeps 16 bits, so a state's exact
    // meaning is read here.
    bool (*holds)(void* prop) = nullptr;
    // The step's ask names the asker's own player (a Self family verb), not the step's prop: the host's run of it is matched by its
    // family alone, the step's prop being what the press stands on.
    bool ownPlayer = false;
    // The step's ask follows its press by the game's own flow (a use's replay asks a verb of its own): the asker waits for it.
    bool askFollows = false;
    // What the step leaves in the world, counted (null: nothing). The host reads it at its seeds and again at the step's run, which
    // must have raised it; the witness's count must come to the host's.
    int32_t (*leftCount)() = nullptr;
    // The step's verdict is its prop's own outcome, not the ask's answer (the host's copy may run the same body for the asker's
    // puppet): the asker's press is its walk to the prop (a body entering a sphere the game raises its own verb for) and it asks
    // nothing more. HOST: the step passes its half once `outcome` holds of its copy, and every client is sent a word. EACH CLIENT: its
    // copy (the asker's and the witness's) must hold `outcome` when the word comes (after the host's state, on the one ordered
    // stream): else FAIL; the asker answers the host with kGranted, the witness with kTook.
    bool (*outcome)(void* prop) = nullptr;
    // EACH CLIENT, of an outcome step: how many times the game's own body ran on the client's copy, read every tick; any run is a FAIL at
    // once (a body that only the host runs, which a client's watch cancels or asks).
    uint32_t (*localRuns)() = nullptr;
    // ASKER, of an outcome step: its own press after the walk and the hand, a process of many ticks (an aim, a throw, a walk away).
    // Called every tick until it returns true, `fresh` on its first call of the arm; it may Finish. Null: the asker presses nothing.
    bool (*drive)(void* copy, uint32_t eid, bool fresh) = nullptr;
    // HOST: called every tick of the arm's run with the step's prop (`fresh` on the arm's first): an observer that logs and may send
    // words of what the host reads (kTensionFlag).
    void (*hostWatch)(coop::net::Session& s, void* prop, uint32_t step, bool fresh) = nullptr;
    // HOST: how far ahead of its own player the step's prop is spawned (0: kAheadCm), for a prop whose own overlap would run its body
    // for the host's player at the spawn.
    float aheadUU = 0.f;
};
inline constexpr uint8_t kBornFlag = 0x80;   // a data word's flags that name the host's count of what a step left (leftCount)
inline constexpr uint8_t kOutcomeFlag = 0x81;   // ... that say the host's copy of an outcome step holds its outcome
inline constexpr uint8_t kTensionFlag = 0x82;   // ... that carry the tension the host derives for a step's hook, in uu (the value word)

// An arm: its name in the drill's row (its verdict is rig: VERDICT actport-<name>), its kind and its steps, in the order the asker
// walks them. A family's drill file registers its arms at load; the join arms of every family run together as the one arm "join".
struct ArmDef {
    const char* name;
    Kind kind;
    const Step* steps;
    size_t n;
};
struct ArmRegistrar {
    explicit ArmRegistrar(const ArmDef& arm);
};
template <size_t N>
constexpr ArmDef MakeArm(const char* name, Kind kind, const Step (&steps)[N]) {
    return ArmDef{name, kind, steps, N};
}

// The running arm's steps; at most kMaxSteps.
inline constexpr size_t kMaxSteps = 6;
const Step* Steps(size_t& n);

// The words of the DevDrillMarker lane (tag kPropActPort). The host's first words are the steps' element ids, each two data words
// (EidWord: the low half, then the high half; 0 for a step on no prop), then kInit and each step's state before its press (a step
// of no state reads 0, 0). A control word is below kControlMax, its step in the low byte; a data word has the high bit:
// kData | step << 24 | flags << 16 | value & 0xFFFF. No element id is sent as a word of its own: its bits 8..11 would read as a
// control word.
inline constexpr uint32_t kGranted = 0x100;    // asker to host: the step's ask was answered granted (or its commit sent)
inline constexpr uint32_t kRefused = 0x200;    // asker to host: the step's ask was answered refused
inline constexpr uint32_t kNotAsked = 0x300;   // asker to host: the press sent no ask (its copy ran it alone)
inline constexpr uint32_t kTook = 0x400;       // witness to host: its copy took the step's state
inline constexpr uint32_t kHeld = 0x500;       // asker to host (gate): its copy did not move under the host-only body
inline constexpr uint32_t kMoved = 0x600;      // asker to host (gate): its copy moved under it
inline constexpr uint32_t kJudge = 0x700;      // host to joiner (join): the data words that follow are the snapshot to find
inline constexpr uint32_t kEnded = 0x800;      // either peer: the arm (its batch index in the low byte) said its verdict
inline constexpr uint32_t kArmReady = 0xA00;   // client to host (a batch): it moved on to the arm of the low byte
inline constexpr uint32_t kArmStart = 0xB00;   // host to all (a batch): the arm of the low byte starts; words before it are stale
inline constexpr uint32_t kInit = 0x900;       // host to all: the data words that follow are each step's state before its press
inline constexpr uint32_t kControlMax = 0x1000;   // a control word's kind is below this (bits 8..11)
// A batch's ready word: kArmReady, the arm in the low byte (kMaxArms at most), the client's slot (three bits) from kReadySlotShift.
inline constexpr uint32_t kReadySlotShift = 12;
inline constexpr size_t kMaxArms = 0xFF;
static_assert(kMaxArms <= 0xFF, "a batch index rides the low byte of the ready word");
inline constexpr uint32_t kData = 0x80000000u;

inline constexpr float kWalkReachCm = 150.f;
inline constexpr int kWalkDeadlineS = 120;
inline constexpr uint64_t kBoundMs = 90000;    // every wait that ends on no event says INVALID after this
inline constexpr uint64_t kNameBoundMs = 300000;   // a client's wait for the steps' names: the host waits for the second client
inline constexpr uint64_t kArmLimitMs = 200000;    // HOST: an arm of a batch that runs past this says INVALID and the next starts

constexpr uint32_t Data(uint32_t step, uint8_t flags, int32_t value) {
    return kData | ((step & 0x7Fu) << 24) | (static_cast<uint32_t>(flags) << 16) | (static_cast<uint32_t>(value) & 0xFFFFu);
}
// A step's element id as two data words, the flags byte naming the half (0 low, 1 high).
constexpr uint32_t EidWord(uint32_t step, uint32_t eid, bool high) {
    return Data(step, high ? 1 : 0, static_cast<int32_t>(high ? (eid >> 16) : (eid & 0xFFFFu)));
}
constexpr bool IsData(uint32_t w) { return (w & kData) != 0; }
constexpr uint32_t StepOf(uint32_t w) { return IsData(w) ? (w >> 24) & 0x7Fu : w & 0xFFu; }
constexpr uint32_t ControlOf(uint32_t w) { return w & 0xF00u; }
constexpr uint8_t FlagsOf(uint32_t w) { return static_cast<uint8_t>((w >> 16) & 0xFFu); }
constexpr int32_t ValueOf(uint32_t w) { return static_cast<int32_t>(w & 0xFFFFu); }

// ---- prop_act_port_drill.cpp ----
Kind CurrentKind();   // Off when no arm runs
size_t ArmIndex();   // the arm's place in the batch (VOTVCOOP_PROP_ACT_PORT_DRILL's comma list), 0 for one arm
Who WhoAmI();
uint64_t Now();
void Fact(const char* fmt, ...);
void Finish(coop::rig_verdict::Outcome outcome, const char* fmt, ...);   // said once; the other peers told; a bound says Invalid only
bool Ended();
bool NextWord(uint32_t& word);
void SendWord(coop::net::Session& s, uint32_t word);
void SendWordTo(coop::net::Session& s, int slot, uint32_t word);
uint32_t EidOf(void* prop);
// A state family's prop's state, as the drill compares it: the family's six bytes' flags and value (a prop_act_kit state), or a
// state of another shape's first byte as its flags. False for a prop of no state family.
bool ReadState(void* prop, uint8_t& flags, int32_t& value);
// HOST: the prop's family writes the flags and value onto the host's copy (its kind byte kept) and tells every client.
bool SeedState(void* prop, uint8_t flags, int32_t value);
// A bool property of `o` by name set (its byte and mask): what the press stands on that no state carries (a cord's power, the
// knob looked at). False when the class has none.
bool SetBoolField(void* o, const wchar_t* name, bool v);
// `o`'s function `fn` with no parameters run; false when it has none.
bool CallNoArgs(void* o, const wchar_t* fn);
// HOST: an obelisk made as the game's own birth leaves it: its walk sphere turned on, which the world obelisk's spawner does to each prop it
// makes (obelisk_C: walk->SetCollisionEnabled(1)); a fresh prop's sphere is off and nothing would overlap it. The collision before and
// after is said once. An arm's step seeds with it.
void ArmWalkSphere(void* obelisk);
// The step pressed on `copy` by this machine's own player: its action, its call or its own press.
bool PressStep(const Step& st, void* copy, uint32_t eid);

// ---- prop_act_port_drill_host.cpp ----
void HostTick(coop::net::Session& s);
void HostReset();
void HostArmReset();   // a batch's next arm: the host's steps start over from its peers
// ---- prop_act_port_drill_peers.cpp ----
// ASKER: the tension in uu the host last told for the step's hook (kTensionFlag), or -1 before its first word.
float HostTensionSeen();
void PeerTick(coop::net::Session& s, Who who);
void PeerReset();
void PeerArmReset();   // a batch's next arm: a client's steps start over

}  // namespace coop::dev::prop_act_port_drill::detail
