// coop/building/building_laid_ask_detail.h -- IMPLEMENTATION-PRIVATE (src tree, not include/): what building_laid_ask.cpp (the
// wire, the seams and the client's side) and building_laid_judge.cpp (the host's judge) share. Game thread only.

#pragma once

#include "coop/building/building_laid.h"
#include "coop/building/building_laid_ask.h"
#include "ue_wrap/actors/save_record.h"
#include "ue_wrap/core/types.h"

#include <cstdint>
#include <vector>

namespace coop::building_laid_ask::detail {

enum class Op : uint8_t { Ask = 1, Done = 2 };
// A spool's click lays one light (Lay) on the string the host lays for the sender; its right click finishes it (Finish).
enum class Act : uint8_t { Put = 1, Take = 2, Lay = 3, Finish = 4 };

// Why a host refused: counted by reason, said once per sender per interval, and sent in the answer.
enum class Why : uint8_t { Dead = 1, QueueFull, OutOfReach, NoTarget, NoPiece, NotLaid, NoGrant, BadRecord, NotLaidHere, NotHeld };
const char* WhyName(Why w);

// One ask or done off the wire, bounded.
struct Message {
    Op op = Op::Ask;
    uint32_t seq = 0;
    Act act = Act::Put;
    coop::building_laid::Kind kind = coop::building_laid::Kind::None;
    ue_wrap::FVector place{};  // an ask's put, lay or finish
    uint32_t eid = 0;          // an ask's take: the piece's building element id
    bool laid = false;         // a done's put: the body laid a piece, whose record follows
    ue_wrap::save_record::SaveRecord rec;
};

bool Encode(const Message& m, std::vector<uint8_t>& out);
// The receive edge's judge: the op, act and kind in range, the place finite and in the world, the eid non-zero, a put's
// record of the kind's class with a finite transform and a key a piece can carry, and no byte left over.
bool Decode(const std::vector<uint8_t>& blob, Message& out, const char*& why);

// Whether a laid class name is the kind's (rug_C or rug_c_C for a rug).
bool ClassOfKind(const std::wstring& cls, coop::building_laid::Kind kind);

// HOST: the queued asks and the dones; per tick and per message.
void HostServe();
void HostPush(uint8_t slot, Message&& m);
void HostDone(uint8_t slot, const Message& m);
void HostClear();
void* LastLaidPiece();

// The lane's counts, written by both halves.
Counts& Mutable();

// The drill's reds, read once.
bool AskOff();     // CLIENT: a put or take runs here and asks nothing
bool CommitOff();  // HOST: a granted done lays or ends nothing
bool ReachOff();   // HOST: the sender's reach is not measured
bool GrantOff();   // HOST: a put's done is laid with no grant to match

}  // namespace coop::building_laid_ask::detail
