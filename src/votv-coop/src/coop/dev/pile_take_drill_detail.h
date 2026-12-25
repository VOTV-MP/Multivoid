// coop/dev/pile_take_drill_detail.h -- IMPLEMENTATION-PRIVATE (src tree, not include/): what the pile take drill's files
// share. pile_take_drill.cpp holds the row, the tick, the verdict and the peers' words; _reads.cpp what is read off the
// world and the hands, and the game's verbs; _host.cpp the host's script; _pick.cpp what it picks to act on; _judge.cpp its
// verdicts; _guest.cpp the guest's arms; _take.cpp the guest's watch of a piece given into its hand; _stand.cpp where a
// taker stands and looks; _alone.cpp a host alone with the cover. Game thread only.

#pragma once

#include "coop/session/rig_verdict.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/types.h"

#include <cstdint>
#include <string>
#include <vector>

namespace coop::net {
class Session;
struct PropSpawnPayload;
}  // namespace coop::net

namespace coop::dev::pile_take_drill::detail {

using Outcome = coop::rig_verdict::Outcome;

enum class Arm { Off, Alone, Hand, Vacuum, Last, Away, Join, Broom, Brick, Plate, PlateAlone };

// ---- pile_take_drill.cpp ----
Arm TheArm();
void Say(const char* fmt, ...);   // one line, `pile_take: <arm> ` in front
void Verdict(Outcome o, const char* fmt, ...);   // the arm's PASS, FAIL or INVALID line and the run's verdict; this half stops
bool Stopped();
uint64_t NowMs();   // a steady clock, for the bounds that say INVALID

// The words the peers say to each other over the drill marker. A word's values are 24 bits each.
enum class Word : uint8_t { Ready = 1, Pile, Staged, Act, Report, Check };
struct Msg {
    int slot = 0;   // the guest that said it; 0 for the host
    std::vector<uint32_t> args;
};
void SendToHost(coop::net::Session& s, Word w, const std::vector<uint32_t>& args = {});
void SendToGuest(coop::net::Session& s, int slot, Word w, const std::vector<uint32_t>& args = {});
bool TakeMsg(Word w, Msg& out, int slot = -1);   // the oldest unread of that word (from that slot when named)
uint32_t Cm(float v);      // a coordinate as a value
float FromCm(uint32_t v);

// ---- pile_take_drill_reads.cpp ----
uint32_t EidOf(void* actor);          // 0 for none
void* LiveProp(uint32_t eid);         // the live prop of that element id, or null
bool IsHostEid(uint32_t eid);
float Dist(const ue_wrap::FVector& a, const ue_wrap::FVector& b);
std::vector<void*> LivePiles();
void* PileNear(const ue_wrap::FVector& at, float cm);   // the nearest live pile within cm, or null
bool ReadIntOf(void* obj, const wchar_t* name, int& out);

// The actors born between the two calls, as the object index announces births. False when the index could not be drained.
bool BeginBirths();
void EndBirths(std::vector<ue_wrap::CachedObjRef>& out);

struct Hands {
    void* grab = nullptr;   // grabbing_actor, live or null
    float grabLen = 0.f;
};
bool ReadHands(void* player, Hands& out);
// How far the actor's centre of mass, which the game's grip holds a body by, is from the point the grab holds at (the camera
// plus its forward times grabLen), or -1 when unread. `ofOrigin` is the same for the actor's origin, which can lie well off it.
float HoldGap(void* player, void* actor, float& ofOrigin);

// The host's refusals this guest has had, marked before a verb so a later one is told apart.
struct Refusals {
    uint32_t answered = 0;   // prop_act replies that granted nothing
    uint32_t act[7] = {};    // per PropActReason
    uint32_t cover[7] = {};  // per CoverReason, the plate's asks
};
Refusals MarkRefusals();
// The reason of a refusal of this arm's ask since `at`, or null when there was none.
const char* RefusedSince(const Refusals& at);

// The game's own verbs, by reflection; false when the call could not run.
// The game names a piece in the hand before it grips it: gripped is the held component being the piece's root.
bool Gripped(void* player, void* piece);
bool SetLooking(void* player);                    // the player looks at something, as when a person presses
bool CallPlayerGrabbed(void* pile, void* player);   // a press on a pile, the player looking at it
bool CallBroomed(void* pile, const ue_wrap::FVector& at);
bool PressE(void* target, void* player);   // actionOptionIndex, action 4, as the use key runs it
bool SetDeskLook(void* desk, int plate);   // the plate the player looks at, as an aim finds it

// ---- pile_take_drill_pick.cpp ----
bool PileTotal(void* pile, int& total);   // the pile's two counts summed
// The nearest shared pile to `from` holding at least `least` bits, other than `skip`; null for none. `stand`: only one a guest
// can be put beside with a clear line to it, as the three picks below always ask (PickPair of its first pile alone).
void* NearestPile(const ue_wrap::FVector& from, int least, void* skip, bool stand);
// The nearest pile of at least `least` bits whose key the host replaced, since the level's piles share it; null for none.
void* NearestRekeyedPile(const ue_wrap::FVector& from, int least);
// The nearest pile to `from` with another within 150 cm, both holding a bit; that other into `mate`.
void* PickPair(const ue_wrap::FVector& from, void*& mate);
// A brick stack with two or more bricks near `from`; one is spawned there when the world has none that fits.
void* StackNear(const ue_wrap::FVector& from);
void* SpawnBrick(const ue_wrap::FVector& at);
std::string NoPick(const char* what);   // `what`, and how many piles and stacks had no stand
void PickReset();

// ---- pile_take_drill_judge.cpp ----
// The arm's verdict from the guests' reports, the host's target (a pile or a stack; null once ended) and the vacuum's bits.
void Judge(const std::vector<Msg>& reports, void* target, uint32_t bits);

// ---- pile_take_drill_host.cpp ----
void HostTick(coop::net::Session& s);
void HostReset();

// ---- pile_take_drill_guest.cpp ----
void GuestTick(coop::net::Session& s);
void GuestReset();
void GuestNoteSpawn(const coop::net::PropSpawnPayload& p);

// ---- pile_take_drill_stand.cpp ----
// Beside `thing` at `at` (null: only the place is known), on the first of the ring's four sides from `side` that sees it; two
// takers placed at one thing start at sides of their own. `only`: that side and no other, its line not asked.
bool Stage(void* me, const ue_wrap::FVector& at, void* thing, int side, bool only = false);
bool HasStand(void* me, const ue_wrap::FVector& at, void* thing);   // some side would do for Stage; moves nobody
// The side of the desk's back, where its covers are: from the user's side the desk stands between the hand and the cover.
constexpr int kDeskBackSide = 3;
bool Landed(void* me);   // the player stands where Stage put it
void Face(void* me, const ue_wrap::FVector& at);
// A held piece is this near the hold point at this frame, and still held at the last one.
constexpr int kNearFrame = 60;
constexpr int kHeldFrame = 120;
constexpr float kNearCm = 40.f;
// One line of where the held piece is at that frame; its centre of mass's distance to the hold point, or -1 when unread.
float SayHold(void* me, void* piece, int frame);
// One line for a hand that let the piece go unasked: the frame, where it is, and what the game drops a held thing for.
void SayLetGo(void* me, void* piece, int frame);

// ---- pile_take_drill_alone.cpp ----
void PlateAloneTick();
void PlateAloneReset();

// ---- pile_take_drill_take.cpp ----
// The guest's watch of one piece given into its hand (arms hand, brick, plate): the act, the give, the grip, 120 held
// frames, one use tap. TakeTick is true when every check passed and the report may be sent.
bool TakeStart(void* me, uint32_t targetEid);
bool TakeTick(coop::net::Session& s, void* me);
void TakeReset();

}  // namespace coop::dev::pile_take_drill::detail
