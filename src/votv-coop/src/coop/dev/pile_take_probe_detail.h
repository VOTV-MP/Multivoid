// coop/dev/pile_take_probe_detail.h -- IMPLEMENTATION-PRIVATE (src tree, not include/): what the pile take probe's files share.
// pile_take_probe.cpp holds the row, the tick and the notes; _reads.cpp what is read off a pile, a piece and the hands, and
// the game's verbs; _guest.cpp the takes from piles; _brick.cpp the host-born brick and the times; _host.cpp what the host
// prints and spawns. Game thread only.

#pragma once

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/types.h"

#include <cstdint>
#include <string>
#include <vector>

namespace coop::net {
class Session;
struct PropSpawnPayload;
struct PropDestroyPayload;
struct TrashPileStatePayload;
}  // namespace coop::net

namespace coop::dev::pile_take_probe::detail {

// The host's brick reaches the guest under this list_props row.
inline constexpr const wchar_t* kBrickRow = L"brick";

// ---- pile_take_probe.cpp ----
void Say(const char* fmt, ...);   // one line, `pile_take: ` in front
void Invalid(const char* leg, const char* fmt, ...);   // the verdict INVALID with the leg's name; this peer's half stops
bool Stopped();
uint64_t NowMs();    // a steady clock, for spans on this peer
uint64_t WallMs();   // the wall clock, comparable between two peers of one machine

// ---- pile_take_probe_reads.cpp ----
// A pile's key as the wire carries it (31 characters at most); empty for none.
std::wstring PileKey(void* pile);
std::wstring ClassOrNone(void* obj);
// `class=<cls> name=<row> simulates=<0|1>` of a live actor, or `none`.
std::wstring PieceText(void* actor);
uint32_t EidOf(void* actor);              // 0 for none
std::wstring EidText(uint32_t eid);       // `eid=<n> (host range|peer range)` or `eid=none`
std::wstring ProbeWireText(const char* data, int len, int cap);

// The actors born between the two calls, as the object index announces births: those still live, and the class names of
// those that ended before the second call. False when the index could not be drained.
bool BeginBirths();
void EndBirths(std::vector<ue_wrap::CachedObjRef>& out, std::vector<std::wstring>& gone);

struct Hands {
    void* grab = nullptr;   // grabbing_actor, live or null
    void* hold = nullptr;   // holding_actor, live or null
    float grabLen = 0.f;
};
bool ReadHands(void* player, Hands& out);
ue_wrap::FVector CameraPoint(float aheadCm);   // that far ahead of the view camera
// The actor's distance to the point the grab holds at (the camera plus its forward times grabLen), or -1 when unread.
float HoldGap(void* player, void* actor);

// Sets the player's isLookingAt, as a press on an aimed thing finds it: without it the game's pickupObject names the piece in
// grabbing_actor and returns before its grip. False when the field cannot be found.
bool SetLooking(void* player);

// The game's own verbs, by reflection; false when the call could not run.
bool CallPlayerGrabbed(void* pile, void* player, const ue_wrap::FVector& at);
bool CallVacuumed(void* pile);
bool CallPickupDirect(void* player, void* actor);

// What lets go of what the hands hold: dropGrabObject for grabbing_actor, throwHoldingProp for holding_actor.
void ReleaseHands(void* player);

// ---- pile_take_probe_guest.cpp, pile_take_probe_brick.cpp ----
void GuestTick(coop::net::Session& s);
void GuestReset();
void GuestNoteHostKey(const std::wstring& key);
void GuestNoteSpawn(const coop::net::PropSpawnPayload& p);

struct TakeTimes {
    bool     called = false;
    uint64_t callMs = 0;
    bool     grabbed = false;
    uint64_t grabbedMs = 0;
    int      pingMs = -1;
};
const TakeTimes& HandTimes();

// One release of the hands for the leg named: true once both fields read empty; INVALID after its bound. Call each tick.
bool HandsReleased(const char* leg, void* player);

// The brick legs: BrickPoll notes the host's give and the copy's arrival whichever leg runs; BrickStep is the leg after the
// piles, true when it and the times have been printed.
void BrickPoll(coop::net::Session& s);
bool BrickStep(void* me);
void BrickReset();

// ---- pile_take_probe_host.cpp ----
void HostTick(coop::net::Session& s);
void HostReset();
void HostNoteSpawn(const coop::net::PropSpawnPayload& p, int senderSlot);
void HostNoteDestroy(const coop::net::PropDestroyPayload& p, int senderSlot);
void HostNotePileState(const coop::net::TrashPileStatePayload& p, int senderSlot);

}  // namespace coop::dev::pile_take_probe::detail
