// coop/dev/cremator_fuel_drill_detail.h -- IMPLEMENTATION-PRIVATE (src tree, not include/): what the cremator fuel drill's files
// share. cremator_fuel_drill.cpp holds the arm, the verdict, the words and the tick; cremator_fuel_drill_host.cpp the host's fixture
// and judgements; cremator_fuel_drill_client.cpp the client's walk, press and judgements. Game thread only.

#pragma once

#include <cstdint>
#include <string>

namespace coop::net { class Session; }

namespace coop::dev::cremator_fuel_drill::detail {

inline constexpr const char* kTag = "cremfuel";

enum class Arm : uint8_t { Off, Valve, Fill, Burn, Join, CanGate };
// The words of the DevDrillMarker lane (tag kCrematorFuel). The host's first word of a life names the machine (a hash of its lane
// key with kKeyBit set) or, in the can arms, the can (its element id). Control words are below kControlMax; a data word has the
// high bit set.
inline constexpr uint32_t kEnded = 1;      // either peer: it said its verdict, the other stops
inline constexpr uint32_t kReady = 2;      // host to client: the fixture stands, go on
inline constexpr uint32_t kPressed = 3;    // client to host: the valve press ran and its ask is sent
inline constexpr uint32_t kCanSeen = 4;    // client to host: this client holds a mirror of the can
inline constexpr uint32_t kForged = 5;     // client to host: both forged records are sent
inline constexpr uint32_t kLegsDone = 6;   // client to host: the join arm's first life is done
inline constexpr uint32_t kControlMax = 16;
inline constexpr uint32_t kData = 0x80000000u;   // data word: kData | pouring << 30 | nozzle << 29 | tenths (20 bits)
inline constexpr uint32_t kPouringBit = 1u << 30;
inline constexpr uint32_t kNozzleBit = 1u << 29;
inline constexpr uint32_t kTenthsMask = 0xFFFFFu;
inline constexpr uint32_t kKeyBit = 0x10000000u;   // a machine's word carries it; a can's element id does not

// The fixtures. The machine's fuel for the valve arm; the can a fill reaches; the number the cangate arm's can holds.
inline constexpr float kValveGas = 50.f;
inline constexpr float kFillGas = 30.f;
inline constexpr float kFillStop = 3.f;       // the pour stops once the can holds this much (pourRate is 1 a step)
inline constexpr int kBurnCoals = 8;            // the burn arm: coal is the densest fuel the machine knows (calcFlamability: coal 1.0 and 0.5)
inline constexpr float kBurnRestDz = -55.f;       // the coals' rest height against the `burning` component's centre (measured: they rested 53 to 66 cm below it)
inline constexpr float kBurnMinRise = 0.2f;       // the host's word carries tenths: a smaller rise cannot be told from none
inline constexpr float kBurnSame = 0.06f;         // the end-of-burn mark sends the exact fuel, so the copy holds the word's tenths
inline constexpr uint64_t kBurnBoundMs = 300000;  // a burn that does not end in this says INVALID, with its last sample
inline constexpr float kCanHeld = 40.f;       // the cangate arm's can
inline constexpr float kForgedLow = 0.f;
inline constexpr float kForgedHigh = 100.f;
inline constexpr float kSameFuel = 0.51f;     // a told number is within the step the lane sends at (0.5) of the host's
inline constexpr float kReachCm = 250.f;      // the client walks to within this of the handle
inline constexpr int kWalkDeadlineS = 240;
inline constexpr uint64_t kBoundMs = 60000;   // every wait that ends on no event says INVALID after this
inline constexpr uint64_t kWalkBoundMs = static_cast<uint64_t>(kWalkDeadlineS) * 1000 + 30000;

Arm CurrentArm();
bool On();
bool IsHostRole();
void Fact(const char* fmt, ...);
// The verdicts: said once, the other peer told (`kEnded`), nothing after them runs.
void Invalid(const char* fmt, ...);
void Fail(const char* fmt, ...);
void Pass(const char* why);
void EndedByPeer();
bool Ended();
void MarkBase();
void NewLife();
uint32_t MarkersSince();
uint32_t MarkerToken(uint32_t k);
uint64_t Now();
bool PeerEnded();
// True once the other peer has sent `word` in this life.
bool PeerSaid(uint32_t word);

// A data word and its parts.
uint32_t DataWord(bool pouring, bool nozzle, float amount);
bool PouringOf(uint32_t word);
bool NozzleOf(uint32_t word);
float AmountOf(uint32_t word);
// The machine's identity word: a hash of its lane key with kKeyBit set and no data bit.
uint32_t KeyWord(const std::wstring& key);
bool IsKeyWord(uint32_t word);

// One cremator's fields as this peer holds them. False when the machine does not read.
struct MachineView {
    float gas = 0.f;
    bool pouring = false;
    bool nozzle = false;
};
bool ReadMachine(void* cremator, MachineView& out);
// The cremator of this world whose key hashes to `word`; null when none does.
void* MachineOfWord(uint32_t word);

void HostTick(coop::net::Session& s);
void HostOnDisconnect();
void ClientTick(coop::net::Session& s);
void ClientOnDisconnect();

}  // namespace coop::dev::cremator_fuel_drill::detail
