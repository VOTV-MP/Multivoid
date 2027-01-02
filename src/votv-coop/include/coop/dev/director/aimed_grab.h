// coop/dev/director/aimed_grab.h -- the director's grab of a loose prop, as a player's use key takes it. The camera
// turns through a fan round the prop until the player's own interaction trace strikes it (the trace runs on the
// player's tick, so each pose is held a few ticks), then the use key's grab chain runs in its order -- the prop's
// playerGrabbed_pre, the player's useAction, the prop's playerGrabbed -- and the grab is verified on the player's
// grabbing actor. ByUseKey presses the key's own events instead, for a grab that must fail where a player's would.
// DEV-ONLY, like the rest of the director; game thread.

#pragma once

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/types.h"

#include <string>
#include <vector>

namespace coop::director {

// The player's physics-grabbed actor, or null.
void* Grabbing(void* player);

// The grabbed prop thrown by the body of the fire key's grab branch (mainPlayer's input_fire with a
// grabbing_actor), called as its own functions in its order: traceThrow from the grab's centre of mass for the
// velocity, throwShit on the grab's component, the prop's thrown, and dropGrabObject, which releases the grab.
// The fire key's input stub does not run that body (a zeroed frame), and throwHoldingProp reads the hand's item,
// not the grab. False with `why` naming what did not run.
struct Throw {
    ue_wrap::FVector from{};       // the grab's centre of mass
    ue_wrap::FVector velocity{};   // traceThrow's velocity_fromCamera
    bool thrownCalled = false;     // the prop's own `thrown` ran
};
bool ThrowGrabbed(void* player, void* item, Throw& out, const char*& why);

// A reflected call of `fnName` on `obj` with the one parameter `player`, or with none; false when the function
// does not resolve or the call did not run.
bool CallWithPlayer(void* obj, const wchar_t* fnName, void* player);
bool CallOnPlayer(void* player, const wchar_t* fnName);

// Whether a player whose eye is at `eye` could look at `prop` in one of the fan's poses: a line on the channel of the
// player's own look strikes it first. Nobody turns or walks for the answer.
bool InSight(void* player, const ue_wrap::FVector& eye, void* prop);

enum class GrabState { Working, Grabbed, Failed };

// One grab, ticked once per game-thread tick from a drill's step until it says Grabbed or Failed. The player must
// already stand within the use key's reach of the prop (a director walk takes it there). Both are held by slot and
// serial, so one that dies between ticks fails the grab rather than being read.
class AimedGrab {
public:
    AimedGrab(void* player, void* prop) { player_.Set(player); prop_.Set(prop); }
    // A prop that names its own body component, for one whose bounds take in a component left elsewhere (a
    // glowstick's hook, at the world origin until it sticks): the aim is the actor's own location, and where the whole
    // fan finds none there (the origin sits on the floor) the centre of the body's bounds.
    AimedGrab(void* player, void* prop, void* body) { player_.Set(player); prop_.Set(prop); body_.Set(body); }
    GrabState Tick();
    // Take the prop by the use key's press event and, a tick later, its release event, and never by the chain: the game's
    // own look test then decides. A grab that left the prop out of the hand is pressed once more, since the game's
    // justDropped eats the first press after a drop.
    void ByUseKey() { useKey_ = true; }
    // Turn the camera only to poses whose line strikes the prop, five at most, in place of the whole fan. A prop hidden from
    // here fails with NoAim at once and the view stays where it was.
    void BySight() { bySight_ = true; }
    // The aim counts only on this component of the prop: a box's slots answer the player's look with a verb of their own, and
    // the use key then takes what lies in the slot and not the box.
    void OnlyOn(void* component) { only_.Set(component); }
    // Hold at the aim: once the trace takes the prop, Tick keeps answering Working without running the chain
    // until Fire. A race aims both peers first and fires them at one instant.
    void HoldAtAim() { holdAtAim_ = true; }
    void Fire() { holdAtAim_ = false; }
    bool Aimed() const { return aimed_; }
    // The trace left the prop while held: aim again from the fan's first pose.
    void Reaim() { aimed_ = false; looked_ = false; poses_ = 0; ticks_ = 0; firstActor_.clear(); firstComp_.clear(); }
    const char* Why() const { return why_; }  // the failure, once Failed
    // The failure was that no aim in the fan took the prop (a precondition of the grab, never reached): a drill says INVALID
    // for it. The chain that ran and left the prop out of the hand is a failure of the grab itself.
    bool NoAim() const { return noAim_; }
    int AimPoses() const { return poses_; }   // the fan poses tried before the trace took the prop
    // Whether each call of the grab chain ran: the prop's playerGrabbed_pre, the player's useAction, the prop's
    // playerGrabbed. All false until the aim is taken, and for a grab ByUseKey.
    bool ChainPre() const { return chainPre_; }
    bool ChainUse() const { return chainUse_; }
    bool ChainPost() const { return chainPost_; }
private:
    GrabState TickUseKey(void* player, void* prop);
    ue_wrap::CachedObjRef player_;
    ue_wrap::CachedObjRef prop_;
    ue_wrap::CachedObjRef body_;   // the prop's own body, when the caller names it
    ue_wrap::CachedObjRef only_;   // the one component the aim may strike, when the caller names it
    int pass_ = 0;                 // with a body: 0 aims at the actor's location, 1 at the body's bounds centre
    int ticks_ = 0;
    int poses_ = 0;
    bool aimed_ = false;
    int grabTicks_ = 0;
    bool chainPre_ = false, chainUse_ = false, chainPost_ = false;
    bool holdAtAim_ = false;
    bool useKey_ = false;
    bool pressedAgain_ = false;   // by the use key: the second press is under way
    bool noAim_ = false;
    bool bySight_ = false;
    bool looked_ = false;         // by sight: seen_ is filled
    std::vector<int> seen_;       // by sight: the fan's poses to try, by index
    std::wstring firstActor_, firstComp_;  // the classes the trace struck at the first pose of the pass
    const char* why_ = "";
};

}  // namespace coop::director
