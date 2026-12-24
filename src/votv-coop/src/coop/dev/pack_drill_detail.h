// coop/dev/pack_drill_detail.h -- what the backpack hand-over drill's two files share: the arms, the chat lines both
// halves say and hear, the verdict, and the reads of where a pack of one key stands. A private header of
// coop/dev/pack_drill*.cpp (src tree, not include/).

#pragma once

#include "coop/dev/pack_drill.h"
#include "coop/session/rig_verdict.h"
#include "ue_wrap/actors/inventory.h"
#include "ue_wrap/actors/save_record.h"

#include <cstdint>
#include <string>

namespace coop::net { class Session; }

namespace coop::dev::pack_drill::detail {

Arm ArmNow();
const char* ArmName();
bool SecondLife();

inline constexpr uint64_t kStepBoundMs   = 90000;    // each wait on the other peer or the game: past it, INVALID
inline constexpr uint64_t kSettleBoundMs = 300000;   // a peer joining and its world settling: past it, INVALID
inline constexpr uint64_t kCheckEveryMs  = 250;

// A line of the drill's own in the lobby chat, logged too; `fmt` is printf-style, "PACK-DRILL " is put before it.
void Say(const char* fmt, ...);
// Whether a line "PACK-DRILL <line>..." has been seen this session.
bool Heard(const char* line);
// The rest of the last line "PACK-DRILL <head>...".
bool HeardRest(const char* head, std::string* rest);

// The drill's verdict, the arm named; this peer's steps end with it.
void Verdict(coop::rig_verdict::Outcome outcome, const char* fmt, ...);
bool Ended();

// What a guest reports of one use of the pack, on the line "out <slot> ..." ("out2" for the second hand-over).
struct Out {
    char code = '?';   // w worn, l in the list, a granted, g gone, r refused, n taken unasked, e copy ended before the use
    int reason = 0;    // the refusal's ContainerActReason
    int count = 0;     // packs of the key in this guest's lists
    int fill = 0;      // that pack holds the whole fill
    int alive = 0;     // the guest's copy of the actor still stands
    int line = 0;      // a refusal line was said
};

// What one peer's lists, or a stored profile, hold of the pack.
struct Held {
    int worn = 0;
    int list = 0;
    int hand = 0;
    int packs = 0;       // backpacks of any key
    bool whole = false;  // the first pack of the key found holds the whole fill
    int Total() const { return worn + list + hand; }
};
Held CountIn(const ue_wrap::inventory::PlayerInventory& items, const std::wstring& key);

// Whether the pack's record holds one drive and one gem box of three floppies. A record that carries no contents is read
// from this peer's GObjStack.
bool WholeRecord(const ue_wrap::save_record::SaveRecord& r);

// The backpack actors with the key standing on this peer, and the first of them.
int WorldCount(const std::wstring& key);
void* WorldPack(const std::wstring& key);

// The host's steps (pack_drill.cpp) and the client's (pack_drill_client.cpp).
void HostTick(coop::net::Session* s);
void HostReset();
void ClientTick(coop::net::Session* s);
void ClientReset();

}  // namespace coop::dev::pack_drill::detail
