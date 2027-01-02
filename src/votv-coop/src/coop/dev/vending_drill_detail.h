// coop/dev/vending_drill_detail.h -- IMPLEMENTATION-PRIVATE (src tree, not include/): what the vending drill's files share.
// vending_drill.cpp holds the arm, the verdict, the machine reads and the tick; vending_drill_host.cpp the host's fixture and
// words; vending_drill_client.cpp the client's walk, hold, use and judgement. Game thread only.

#pragma once

#include "ue_wrap/core/types.h"

#include <cstdint>

namespace coop::net { class Session; }

namespace coop::dev::vending_drill::detail {

inline constexpr const char* kTag = "vending";

enum class Arm : uint8_t { Off, Coin, Buy, Join, Refused, RecordGate, Staged };

// The words of the DevDrillMarker lane (tag kVending). The host's first word of a life is the machine's element id, its second the
// coin's; every other word is a control below, or (high bit set) data. An element id is above every control.
inline constexpr uint32_t kGrantWithheld = 1;  // host to client: it raised the balance and answered the coin as refused (the red)
inline constexpr uint32_t kLegsDone = 4;       // client to host: the legs of this life are done (the join arm's life 1)
inline constexpr uint32_t kEnded = 5;          // either peer: it said its verdict, the other stops
inline constexpr uint32_t kRefusedNoRise = 6;  // host to client: it refused the coin because the machine's own verb gave no balance
inline constexpr uint32_t kRefusedOther = 7;   // host to client: it refused the ask by one of its other checks
inline constexpr uint32_t kPlaced = 8;         // host to client, second word of the join arm: the machine named is one the level places
inline constexpr uint32_t kRecordGate = 9;    // host to client, second word of the recordgate arm: forge a record of the machine now
inline constexpr uint32_t kForged = 10;        // client to host: the forged record was sent
inline constexpr uint32_t kRefusedUncounted = 11;  // host to client: it refused the coin, counting none of that name for the asker
inline constexpr uint32_t kCountFell = 12;     // host to client, coin and buy: its count of the coin fell by one with the payment
inline constexpr uint32_t kCountKept = 13;     // host to client, coin and buy: it did not
inline constexpr uint32_t kControlMax = 16;
inline constexpr uint32_t kData = 0x80000000u;  // data word: kData | balance << 8 | the item's stock

// The fixture: one item, its stock and its price. A coin of one buys it exactly.
inline constexpr int32_t kItem = 0;
inline constexpr int32_t kStock = 3;
inline constexpr int32_t kPrice = 1;
inline constexpr int32_t kCoinValue = 1;   // pmoney_c_1
inline constexpr int32_t kForgedBalance = 999;   // the recordgate arm's forged balance and price (the price is the field only the gate protects)
inline constexpr int32_t kForgedPrice = 999;
inline constexpr const wchar_t* kJoinCoin = L"pmoney_c_5";   // the join arm's change after the joiner's cut: the host's own coin, worth 5
inline constexpr const wchar_t* kCoin = L"pmoney_c_1";
inline constexpr const wchar_t* kBadCoin = L"pmoney_c_16";   // a list_props row the machine's getMoneyFromName lacks: the hand holds it, its verb gives no balance

inline constexpr float kNearCm = 100.f;          // the coin lies this far from the machine
inline constexpr float kWalkReachCm = 250.f;     // the client walks to within this of the coin
inline constexpr int kWalkDeadlineS = 120;
inline constexpr uint64_t kBoundMs = 60000;      // every wait that ends on no event says INVALID after this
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

// One machine's fields as this peer holds them. False when the machine's arrays do not read.
struct MachineView {
    int32_t balance = 0;
    int32_t items = 0;     // the item list's length
    int32_t stock = 0;     // `kItem`'s stock, -1 when the list is shorter
    int32_t price = 0;     // `kItem`'s price, -1 likewise
};
bool ReadMachine(void* machine, MachineView& out);

void HostTick(coop::net::Session& s);
void HostOnDisconnect();
void HostNoteCaptured(int peerSlot);
void ClientTick(coop::net::Session& s);
void ClientOnDisconnect();

}  // namespace coop::dev::vending_drill::detail
