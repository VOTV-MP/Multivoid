// coop/dev/claims_drill_detail.h -- IMPLEMENTATION-PRIVATE (src tree, not include/): what the claims drill's files share.
// claims_drill.cpp holds the arm, the verdict, the markers and the observed events; claims_drill_host.cpp the host's judging;
// claims_drill_client.cpp the client's lane and steps. Game thread only.

#pragma once

#include "coop/interactables/device_occupancy.h"

#include <cstdint>
#include <string>

namespace coop::net { class Session; }

namespace coop::dev::claims_drill::detail {

inline constexpr const char* kTag = "claims";

enum class Leg : uint8_t { Off, Lane, End, Bound, Refuse, Classes, Flood };

// The words of the DevDrillMarker lane (tag kClaims).
inline constexpr uint32_t kReady = 1;      // host to client: its classes are registered, begin
inline constexpr uint32_t kClosed = 2;     // client to host: the screen closed and the lane alone holds the claim
inline constexpr uint32_t kDropNow = 3;    // host to client: the table still names you; let the lane go
inline constexpr uint32_t kDropped = 4;    // client to host: the lane lets go now (sent before its release)
inline constexpr uint32_t kEnded = 5;      // either peer: it said its verdict, the other stops
inline constexpr uint32_t kFloodDone = 6;  // host to client: the budget's verdict is said, release the flood's keys
inline constexpr uint32_t kRowPart = 7;    // host to client: the flood's rows are free, send the row-cap claims

// The keys. `laptop` is a real device's class; the others are the dev classes the host registers.
inline constexpr const wchar_t* kDevice = L"laptop";
inline constexpr const wchar_t* kNoClassKey = L"nokey_1";        // matches no class
inline constexpr const wchar_t* kCapKey1 = L"dcap_1";            // class dcap: one row a peer
inline constexpr const wchar_t* kCapKey2 = L"dcap_2";
inline constexpr const wchar_t* kAgeKey = L"dage_1";             // class dage: an age cap, a short bound and a cooldown
inline constexpr const wchar_t* kFloodPrefix = L"dflood_";       // class dflood: no cap
inline constexpr const wchar_t* kRowPrefix = L"drow_";           // class drow: no cap
inline constexpr uint32_t kAgeCapSec = 3;
inline constexpr uint32_t kAgeBoundSec = 3;
inline constexpr uint32_t kCooldownSec = 30;

inline constexpr int kFlood = 50;          // the claims of one tick
inline constexpr int kBurst = 8;           // the budget's burst: the most a tick's flood may be granted
inline constexpr uint64_t kFloodWindowMs = 100;
inline constexpr int kRowKeys = 20;        // the spaced claims, past the 16 rows a peer may hold
inline constexpr int kRowCap = 16;
inline constexpr uint64_t kRowGapMs = 150; // inside the budget's 8 a second

inline constexpr uint64_t kBoundMs = 60000;        // every wait that ends on no event says INVALID after this
inline constexpr uint64_t kStageBoundMs = 600000;  // the lane arm's walk to the laptop and its enter

Leg CurrentLeg();
bool On();
bool IsHostRole();
void Fact(const char* fmt, ...);
// The verdicts: said once, the other peer told (`kEnded`), nothing after them runs.
void Invalid(const char* fmt, ...);
void Fail(const char* fmt, ...);
void Pass(const char* fmt, ...);
void EndedByPeer();
bool Ended();
uint64_t Now();
// A session ended: the verdict, the queue and the marker base start afresh.
void NewLife();

// The markers received since this life began.
void MarkBase();
uint32_t MarkersSince();
uint32_t MarkerToken(uint32_t k);
bool PeerEnded();
bool PeerSaid(uint32_t word);
// True when `word` was among the first `stamp` markers received (an event's stamp: how many had come when it was observed).
bool PeerSaidBefore(uint32_t word, uint32_t stamp);
bool Send(coop::net::Session& s, int toSlot, uint32_t word);

// A change of the claim table, as the observer saw it: the event, and how many markers had arrived and when.
struct Ev {
    coop::device_occupancy::dev::Seen what;
    std::wstring key;
    uint8_t slot = 0xFF;
    uint8_t gen = 0;
    uint8_t reason = 0;
    uint32_t markers = 0;
    uint64_t ms = 0;
};
bool PopEvent(Ev& out);
bool HasPrefix(const std::wstring& key, const wchar_t* prefix);

void HostTick(coop::net::Session& s);
void HostOnDisconnect();
void ClientTick(coop::net::Session& s);
void ClientOnDisconnect();

}  // namespace coop::dev::claims_drill::detail
