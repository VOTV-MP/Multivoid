// coop/player/hit_judge.h -- the host's judge of a swing a peer says it made, for any lane that turns such a claim into
// damage (a client's hit on a creature; a player's hit on a player is the next caller).
//
// A held tool's swing is one line trace from the player's arm as long as the held item's list_weapons row says, and
// deals the row's damage (ue_wrap/world/weapon_catalog). The judge asks whether the slot's puppet holds an item that
// swings and has reach data and is alive (its streamed health above 0); whether the struck point lies within that
// reach of the eye the host holds for the slot (plus the pose's latency) and in front of the swinger's aim; whether nothing
// static stands between the eye and the point (a block within the slack of the point is not cover); and whether the point
// lies on the target, by the caller's test (a creature or a prop: near its origin, or near its body when it is taller
// than that rule, as a basalt pillar; a building piece or a building's own prop: the swing's own line trace, since the
// origin can lie far from the point struck). It cuts the damage to what the item can deal and knows no target kind.
// Source takes the swing's origin from the server's own eye, never the client's
// (reference/source-sdk-2013/src/game/shared/baseplayer_shared.cpp:817); MTA bounds a claimed origin to its copy of
// the player (reference/mtasa-blue/Server/mods/deathmatch/logic/packets/CBulletsyncPacket.cpp:167-191). This takes the
// origin from the host's eye (Source) and bounds the claimed struck point against it (the MTA shape). Game thread.

#pragma once

#include "ue_wrap/core/types.h"

namespace ue_wrap::weapon_catalog { struct Swing; }

namespace coop::hit_judge {

// Not judged. A creature is not lag compensated: Source rewinds PLAYER targets only (the rewind is
// reference/source-sdk-2013/src/game/server/player_lagcompensation.cpp:345-437, its loop over players at :418-436,
// sized by the measured latency at :382-399), and the flat slacks below stand in for it, as MTA's flat origin bound
// does; neither scales with the measured round trip. The tool is not on the wire: it is read from the slot's HandItem
// stream when the intent is served, so an item equipped an instant before a swing can read as the previous one. MTA
// carries the weapon in its bulletsync packet and checks it against the server's copy
// (reference/mtasa-blue/Server/mods/deathmatch/logic/packets/CBulletsyncPacket.cpp:194-195); ours would carry the
// tool the same way when friendly fire reopens the message. Friendly fire reuses this judge and revisits both: a
// player target's rewind and a body-sized radius, and the attacker and tool the intent does not carry.
//
// How far past the held item's reach a struck point may lie from the eye, for the pose the host holds trailing the
// player's own, how far a struck point may lie from the target's location (a creature's body is wider than its
// origin), and how far short of the struck point a blocker may stand before the line counts as blocked (the remover's
// own slack, kBlockedSlackCm in coop/props/toolgun_limits.h: a point on a surface sits in that surface's own trace).
inline constexpr float kReachSlackCm   = 100.f;
inline constexpr float kTargetRadiusCm = 300.f;
inline constexpr float kBlockedSlackCm = 25.f;

// The least cosine, in 3-D, between the swinger's aim (the puppet's newest streamed aim, captured with the eye when the
// intent arrived) and the direction from the eye to the struck point: cos 60 degrees. Source's "sort of facing" bound
// of a melee hit is 0.70721 (EyeVectors dotted with the direction to the target entity's origin,
// reference/source-sdk-2013/src/game/shared/hl2mp/weapon_hl2mpbasebasebludgeon.cpp:298, :310-331), there on a server
// that owns the aim and only in the hull-trace fallback after the line trace missed. Ours is always on, since the host
// has no trace of its own to fall back from, takes the struck point, not the entity's origin, and is wider: the aim
// reaches the host after the stream's latency, and the swinger's client has already shown the hit, so a bound as tight
// as the server-authoritative one would refuse swings made on screen. The reach check carries a slack for the same lag.
inline constexpr float kFacingCosine = 0.5f;

// A struck point this close to the eye (cm) has no direction to test and passes the facing bound.
inline constexpr float kFacingMinCm = 1.f;

// The cosine, in 3-D, between the unit vector `aim` and the direction from `eye` to `hitLoc`: what JudgeHit bounds by
// kFacingCosine, exposed so a caller can log the margin. 1 when `hitLoc` lies within kFacingMinCm of `eye`. NaN when
// an input is, so a caller written `!(c >= bound)` refuses it. Any thread.
float FacingCosine(const ue_wrap::FVector& aim, const ue_wrap::FVector& eye, const ue_wrap::FVector& hitLoc);

// `slot`'s puppet is readable and alive (its streamed health above 0). False with `why` "puppet unreadable" or "dead".
// Game thread.
bool SlotAlive(int slot, const char*& why);

// No static world geometry stands between `from` and `to` (a block within kBlockedSlackCm of `to` is not cover, and
// `target` blocking is not a block): one line trace for {WorldStatic, WorldDynamic}, with the slot's puppet as the
// trace's world context and ignored as its own actor. False with `why` "sight unreadable" (the trace failed, or the slot
// has no puppet body) or "no sight". A NaN blocks.
// Game thread.
bool LineOfSight(int slot, const ue_wrap::FVector& from, const ue_wrap::FVector& to, void* target, const char*& why);

// The same line over WorldStatic alone, nothing exempt but the slack at `to`: the test of a point a shot is made from (a
// hosted shot's origin from the puppet's eye), where a prop or the held item on the line is no cover. `why` as LineOfSight's.
// Game thread.
bool StaticSight(int slot, const ue_wrap::FVector& from, const ue_wrap::FVector& to, const char*& why);

// `hitLoc` lies within `radiusCm` of `target`'s location. False with `why` "target unreadable" or "not on target". A
// NaN fails. Game thread.
bool TargetNear(int slot, void* target, const ue_wrap::FVector& hitLoc, float radiusCm, const char*& why);

// The test a target's struck point must pass to count as on it: `slot`'s eye, the claimed point, the target. False with `why`
// a static string ("target unreadable", "not on target", "sight unreadable").
using OnTargetFn = bool (*)(int slot, const ue_wrap::FVector& eye, const ue_wrap::FVector& hitLoc, void* target,
                            const char*& why);

// A creature's, and a prop's, test: TargetNear at kTargetRadiusCm from the target's origin. Game thread.
bool NearOrigin(int slot, const ue_wrap::FVector& eye, const ue_wrap::FVector& hitLoc, void* target, const char*& why);

// A tall target's test (a basalt pillar, which grows to 20 m from its origin at the foot): `hitLoc` lies within
// kTargetRadiusCm of the box of the target's colliding components, a point inside it being 0 away. False with `why`
// "target unreadable" (no bounds, or nothing colliding) or "not on target". A NaN fails. Game thread.
bool NearBody(int slot, const ue_wrap::FVector& eye, const ue_wrap::FVector& hitLoc, void* target, const char*& why);

// A building piece's test, and a building's own prop's: the origin of a wide wall can lie far from the point struck, and a
// point merely near a door can be named through a wall, so the host replays the swing's own line. A line trace on the
// Visibility channel (the one mainPlayer_C::attack traces) runs from `eye` to a point kPieceBeyondCm past `hitLoc` along the
// line, ignoring `slot`'s puppet and the item in its hand; the point is on the piece when the first blocking hit's actor is
// `target` (any of its components) and the impact lies within kPieceOnCm of `hitLoc`.
// A point in the air, or on a face the eye cannot see, is "not on target" (the first such refusal per slot and cause logs
// what blocked and how far); a trace that did not run, or a slot with no puppet body, is "sight unreadable". A NaN fails.
// Game thread.
inline constexpr float kPieceBeyondCm = 10.f;
inline constexpr float kPieceOnCm = 25.f;
bool OnPiece(int slot, const ue_wrap::FVector& eye, const ue_wrap::FVector& hitLoc, void* target, const char*& why);

// The judge's tests that need no target: the item in the hand of `slot`'s puppet swings and has reach data, and the slot is
// alive. For a caller whose target is dear to find. `out` holds the item's swing on a pass; false with `why` JudgeHit's own
// string. Game thread.
bool SwingReady(int slot, ue_wrap::weapon_catalog::Swing& out, const char*& why);

// Judge a swing `slot` claims to have landed on `target` at `hitLoc`, from the eye `eye` and the unit aim vector `aim`
// the host captured for it together, with `onTarget` the target's own test of the point. True on a pass, with `outDamage`
// the claim cut to the held item's most (`min(claimedDamage, maxDamage)`). False with `outReason` a static string naming
// the check that stopped it: "weapon table unreadable", "no swinging item", "no reach data", "puppet unreadable", "dead",
// "out of reach", "not facing", "sight unreadable", "no sight", "target unreadable", "not on target" or "bad damage" (a
// claim that is not finite or not above 0, refused before the cap, for every target). A NaN fails every distance and
// facing check.
// Game thread.
bool JudgeHit(int slot, const ue_wrap::FVector& eye, const ue_wrap::FVector& aim, const ue_wrap::FVector& hitLoc,
              void* target, OnTargetFn onTarget, float claimedDamage, float& outDamage, const char*& outReason);

}  // namespace coop::hit_judge
