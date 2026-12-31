// coop/dev/kerfur_colour_drill_detail.h -- what the colour drill's files share: the words on the drill marker, the
// legs, the verdict, the acts both peers make and the reads of a kerfur. Impl-private: nothing outside coop/dev
// includes it. Game thread.

#pragma once

#include "ue_wrap/core/types.h"

#include <cstdint>
#include <string>
#include <vector>

namespace coop::net { class Session; }

namespace coop::dev::kerfur_colour_drill::detail {

// One marker a word, all under one tag: the word in the low byte, its value above it (24 bits). The words ride the
// reliable lane the states and the looks ride, so a word is behind everything its sender sent before it: a value the
// host has sent is on the guest's copy when the word that asks about it arrives, unless it waits for the copy's bind.
enum class Word : uint32_t {
    // host to guest: what the next judge speaks of
    kEid = 1,  // the element id
    kHsvHi,    // the colour's packing (coop/creatures/creature_look), its high 16 bits
    kHsvLo,    // and its low 16
    kPaint,    // the paint, 8 bits each of red, green and blue
    kLooks,    // the creature's looks, packed (the bits below)
    kJudge,    // compare that object with the words above; the value is the Leg
    // host to guest: the guest's acts, each on an element id
    kBrain,    // this Omega's copy refused its BeginPlay
    kGamer,    // this gamer creature's paint moves
    kPick,     // pick your colour on this box
    kPickBad,  // pick one out of bounds on this box
    kPickFar,  // pick on this box from too far
    kEnd,      // that copy's end: no face left
    kGone,     // this creature's copy is gone
    kLeave,    // leave, to join again
    kShow,     // show arm: look at this creature and stay
    kDone,     // the host said its verdict
    // host to guest, held arm: what the next judge speaks of
    kKerfur,   // the element id of the kerfur the next words are about
    kPlaceX,   // where the host's kerfur stands, in cm, each above kPlaceZero
    kPlaceY,
    // held arm: the guest's acts and judges, the prop being the one of kEid
    kShown,      // the copy holds that prop
    kMoved,      // once the copy is at the place, it holds it as before
    kJoined,     // after the rejoin the copy holds it, once
    kTakenBack,  // the copy holds it no more
    kFollow,     // tell the kerfur to follow you
    kStage,      // take an item into your hand; the value is the Item
    kPress,      // press "take the object" on the copy
    kTook,       // the copy holds that prop and your hand is empty
    kReturned,   // that prop came back into your hand
    kPocketed,   // that prop went into your inventory; the value is the Item
    kEnding,     // note the discs that stand
    kEnded,      // one disc was born since, that prop
    // host to guest, strike arm
    kAim,        // take the axe and look at this kerfur's copy
    kSwing,      // strike it once
    kPiece,      // the element id of a piece the blow left
    kBlown,      // every piece stands here and this kerfur's copy is gone
    // guest to host
    kReady = 64,  // the first life's world is up
    kBack,        // the second life's world is up
    kOk,          // the leg held; the value is the Leg
    kPicked,      // the pick is asked, the guest's own box untouched
    kRefused,     // a pick of the guest's was refused; the value is the reason
    kStop,        // the guest said its verdict
    kInvalid,     // a Why
};

enum class Leg : uint8_t {
    Brain, HostPick, Creature, Gamer, GuestPick, Looks, JoinedCreature, JoinedBox, JoinedLooks, OffBox, End, Gone,
    // the held arm
    Shown, Moved, Rejoined, TakenBack, Staged, Took, Returned, Noted, Ended, Pocketed,
    Struck,  // the strike arm
    RobotHostPick, RobotGuestPick, JoinedRobot,  // the coloured Kerfus, in the on arm
    Count
};

// What a guest could not do, for the host's verdict line.
enum class Why : uint32_t { NoDispatch, NoHand, NoFace, NoHit };

// What the guest takes into its hand in the held arm.
enum class Item : uint32_t { MarkedDisc, Disc, Box, Food };

// A creature's looks as one value: the flags, `type` in bits 8..15, its face actor's `type` in 16..23 (255 none).
inline constexpr uint32_t kSentientBit = 1, kSpookyBit = 2, kKillBit = 4, kKillMeshBit = 8, kGlowBit = 16,
                          kCameraBit = 32;

// The picks: saturation and value under 1, so a lost fraction shows.
inline constexpr ue_wrap::FLinearColor kHostColour{0.2f, 0.3f, 0.7f, 1.f};
inline constexpr ue_wrap::FLinearColor kGuestColour{0.6f, 0.25f, 0.15f, 1.f};

inline constexpr const wchar_t* kColBox        = L"prop_kerfurOmega_col_C";
inline constexpr const wchar_t* kColCreature   = L"kerfurOmega_col_C";
inline constexpr const wchar_t* kGamerBox      = L"prop_kerfurOmega_col_gamer_C";
inline constexpr const wchar_t* kGamerCreature = L"kerfurOmega_col_gamer_C";
inline constexpr const wchar_t* kOmega         = L"kerfurOmega_C";
inline constexpr const wchar_t* kRobot         = L"p_kerfus_col_C";
inline constexpr const wchar_t* kDisc          = L"prop_floppyDisc_R_C";
inline constexpr const wchar_t* kFood          = L"prop_food_cheese_C";
inline constexpr const wchar_t* kFaceClass     = L"kerfusFace_C";
inline constexpr const wchar_t* kMark          = L"kcol_held_mark";  // the data of the guest's disc

inline constexpr uint32_t kPlaceZero = 1u << 23;  // kPlaceX and kPlaceY carry a coordinate above this

// ---- the session, the words and the verdict (kerfur_colour_drill.cpp) ----

coop::net::Session* Sess();
void Send(Word w, uint32_t value = 0);    // to the host from the guest, to the guest from the host
bool NextWord(Word& w, uint32_t& value);  // false while none waits
const char* LegName(Leg leg);

// Said once; the other peer is told to stop and nothing runs after it.
void Pass(const char* fmt, ...);
void Fail(const char* fmt, ...);
void Invalid(const char* fmt, ...);
bool Ended();
void Stop();  // the other peer said its verdict

// ---- what both peers read and do (kerfur_colour_drill.cpp) ----

bool AwardWatchLive();  // the box's achievement is cancelled here
bool SecondLife();      // the guest the rig restarted
bool ShowArm();         // the drill ends at the live looks, for a picture
bool HeldArm();         // the drill judges what a kerfur holds and nothing else
bool StrikeArm();       // the drill judges a guest's blow at a kerfur and nothing else
bool AloneArm();        // the drill judges a host with no guest and nothing else
void StandForPicture(void* kerfur);  // this player looks at it, says so and does nothing more
void* Me();  // this peer's player, live and at the controls, or null
// The game's press on a box, by this machine's player: actionOptionIndex at the turn-on action.
bool PressTurnOn(void* box);
// The menu's colour pick on a box: intComs_applyColor.
bool PickColour(void* box, const ue_wrap::FLinearColor& colour);
std::vector<void*> Live(const wchar_t* className);  // the live instances of exactly that class
std::vector<void*> LiveOfKind(const wchar_t* base);  // and of that class or any below it
void* ObjectAt(uint32_t eid);  // the object this peer holds under that element id (a guest's is a mirror), or null
void* ObjectField(void* object, const wchar_t* name);  // a live object in that property, or null
// A new `className` beside the player, taken into its hand by the game's own pickup; `marked` gives a disc the drill's
// mark first.
bool HoldNew(void* me, const wchar_t* className, bool marked = false);

// ---- the reads of a kerfur, of a box and of a held thing (kerfur_colour_drill_read.cpp) ----

// The `color` the mesh's material holds (a creature's Mesh, a box's StaticMesh, a Kerfus' SkeletalMesh); ReadColour also
// gives the `hsv` packed. False while it does not read.
bool ReadPaint(void* actor, ue_wrap::FLinearColor& paint);
bool ReadColour(void* actor, uint32_t& hsv, ue_wrap::FLinearColor& paint);
uint32_t PackPaint(const ue_wrap::FLinearColor& colour);
bool SameColour(uint32_t hsvA, uint32_t paintA, uint32_t hsvB, uint32_t paintB);  // within a packing step
bool ReadLooks(void* creature, uint32_t& looks);
std::string ColourText(uint32_t hsv, uint32_t paint);
std::string LooksText(uint32_t looks);
bool IsMarked(void* disc);  // its data holds the drill's mark
bool OnPlayer(void* actor);  // attached to a player: a hand's item or the display of one
// The live instances of `className` that are not in `before` and are on no player.
std::vector<void*> NewLoose(const wchar_t* className, const std::vector<void*>& before);
float Apart(const ue_wrap::FVector& a, const ue_wrap::FVector& b);
// `prop`'s place from `kerfur` in the frame of the kerfur's mesh, which is what turns. False while it does not read.
bool OffsetInKerfur(void* kerfur, void* prop, ue_wrap::FVector& off);

// ---- the held arm (kerfur_colour_drill_held_host.cpp, kerfur_colour_drill_held_guest.cpp) ----

void HeldBegin(void* omega);             // host: the arm, from the kerfur it spawned
void HeldGuestReady();                   // guest: notes the looks of what is held as they are written
bool HeldWord(Word w, uint32_t value);   // guest: true when the word was the held arm's
void HeldGuestTick();                    // guest: the job that waits
void ResetHeldGuest();

// ---- the strike arm (kerfur_colour_drill_strike.cpp) ----

void StrikeBegin(void* omega);             // host: the arm, from the kerfur it spawned
bool StrikeWord(Word w, uint32_t value);   // guest: true when the word was the strike arm's
void StrikeGuestTick();                    // guest: the job that waits
void ResetStrikeGuest();

// ---- the alone arm (kerfur_colour_drill_alone.cpp) ----

void AloneBegin();  // host, each tick until the verdict

// ---- the peers (kerfur_colour_drill_host.cpp, kerfur_colour_drill_guest.cpp) ----

void InstallHost();  // the host listens to the looks it sends
void HostTick();
void ResetHost();
void GuestTick();
void ResetGuest();

}  // namespace coop::dev::kerfur_colour_drill::detail
