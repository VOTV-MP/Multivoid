// coop/shots/shot_effect.h -- the effect rows (shot_rows.h, HostedMode::Effect): an item whose left use's whole effect is a change
// of the world, which only the host makes. The cookinator cooks what it hits, the zero-g gun adds its floating component to a
// body, the disintegrator adds its dissolving one. One mechanism reads every row's EffectSpec; a new item is a new row.
//
// CLIENT: the item's own body runs (its sound, its arm, its aim) and is reported at its start. The effect it would have is refused
// by what the call MEANS, never undone after: while the body runs the native pre hook on Actor.AddComponent refuses an add made from
// a frame of the row's item whose template class is the row's component (the template found as the engine finds it, by the call's
// template name in its context's Blueprint class, ue_wrap/engine/component_template), and a script-gate watch on the cookinator's
// `fired` cancels it. Every refusal is counted per row.
// HOST: the judge (shot_judge.h) judges the report as it judges a cancel row; Make then traces from the report's origin along its
// aim with the row's trace, ignoring the shooter, passes the hit through the row's gate and does what the Blueprint's nodes do. The
// host's own item fires natively and no window is ever open there. Game thread.

#pragma once

#include <cstdint>

namespace coop::net {
class Session;
struct ShotEffectPayload;
}  // namespace coop::net

namespace coop::shots {
struct Row;
}  // namespace coop::shots

namespace coop::shots::effect {

// Resolve Actor.AddComponent, install the native pre hook disarmed on it, and register the watch on the cookinator's `fired`.
// Idempotent. The pre hook is installed from the ready of the Actor class group; the watch is registered once. Both roles.
void Install(coop::net::Session* s);

// Whether the native pre hook and the `fired` watch are both in place.
bool Ready();

// CLIENT: whether the hook that refuses `row`'s effect is live (the native pre hook for an add row, the `fired` watch for the cook).
// When it is not, the fire body cancels the use at its PRE, since nothing could refuse the effect, and says so with NoteCancelled: it
// counts effectUnheld and logs an error once per row. A client in a session never runs a world-changing effect itself; only single
// player runs the body as the game made it.
bool CanRefuse(const Row& row);
void NoteCancelled(const Row& row);

// CLIENT: why a body of an effect row that runs with its hook live reported nothing to the host (a static string): the host cannot
// judge yet, no peer was ready or the aim unread, or not every effect hook is live. The effect is refused all the same.
const char* HeldWhy(bool hostCanJudge, bool viewRead);

// CLIENT: a body of an effect row's item opens the window its effect is refused in: `bodyFunction` is the body's function, so a body
// that ended without its post (an aborted one) is told from one still running. The windows are a small stack, nested bodies each with
// their own; Close(bodyFunction) ends that body's. `heldWhy` is null when the body's shot was reported to the host, else the reason
// none could be (a static string): the effect is refused all the same and counted as held. A window whose refusing hook is not live
// is not opened (the fire body cancels a client's use before it gets here); one past the stack's depth is not opened and is counted.
// Tick, every tick, closes the windows whose body is no longer running
// and counts them, and deactivates the looks (OnLook) that have run their span. Game thread.
void Open(const Row& row, void* bodyFunction, const char* heldWhy);
void Close(void* bodyFunction);
void Tick();

// HOST: the host's own item fires natively and nothing of it is refused, but its look must reach the copies too. OpenHost opens, for
// a row with a look, a window around the item's body in which the native pre hook answers Run and records the actor the item's own
// add of the row's component was made on; CloseHost ends it and, when such an add ran, tells the near watchers of that actor as a
// client's shot's effect is told (shot `seq` of `slot`, at `origin`). Close ends a host window without telling anyone.
void OpenHost(const Row& row, void* bodyFunction);
void CloseHost(void* bodyFunction, uint8_t slot, uint16_t seq, const float origin[3]);

// HOST: make the effect of the judged report `seq` of `slot` (its puppet `puppet`) of `row`: trace from `origin` along the unit `dir`,
// gate the hit, do the effect. Null when the shot was dealt with: `made` says whether an effect was made, false when the shot found
// nothing for its gate to take, the gate refused or could not be answered, or the red skipped it (each counted in the lane's
// counters, as the Blueprint's own body returns on a miss); else the refusal's reason, a static string. Game thread.
const char* Make(uint8_t slot, uint16_t seq, void* puppet, const Row& row, const float origin[3], const float dir[3], bool& made);

// HOST: prop_cookingFood_C::cookItem on `actor`, all the cookinator's `fired` does to what it hit and all the toolgun's food
// cooker does (coop/props/remover_request). Null when it ran, else the reason, a static string.
const char* CookEffect(void* actor);

// CLIENT: the host's look of the effect it made on the prop `p.targetEid`: the receiver's own tests (the prop is here, of a class
// the row applies to, and carries no look of this row yet), then the look is added to the copy -- the row's emitter attached to the
// copy's root, never the component, which a copy that follows the host's stream must not carry. A look the tests drop is counted
// (effectLookDropped, its reason in effectLookDropWhy) and is no refusal: null. The refusal's reason (a static string) only for a
// message naming no look.
const char* OnLook(const coop::net::ShotEffectPayload& p);

// The [dev] reds (config_registry_rows_dev_shots.inc): a client's refused effect runs, the host makes no effect.
bool RefuseOff();
bool ApplyOff();

// A world's change and a session's end: the windows are closed, the looks end, and the item classes found are forgotten.
void OnDisconnect();

}  // namespace coop::shots::effect
