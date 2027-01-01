// coop/shots/shot_rows.h -- the guns of the shot mechanism, one constexpr row each, and the one owner of the classes
// their shots are made of. A row says how a gun fires (a trace in the gun, or a shot actor the gun spawns), how fast it
// may fire, how far its origin and its hits may lie from the shooter, and what its blast is. Every number is the game
// Blueprint's own default, read from the gun's class, never a claimed field. Engine reads only through the class
// predicates (IsShotActorClass, HasShowCopy). Game thread.

#pragma once

#include <cstddef>
#include <cstdint>
#include <cwchar>

namespace coop::shots {

inline constexpr uint8_t kRpgRow = 5;

// hitscan: the gun's own trace is the shot. spawn: a shot actor the gun spawns, whose hits are its own. launcher: a shot
// actor whose damage is its blast, which the explosion request lane carries. hosted: a shot only the host makes, from the
// origin and aim the report carries, once judged (coop/shots/shot_hosted.h): its actor's own begin play is its damage.
enum class Kind : uint8_t { Hitscan, Spawn, Launcher, Hosted };

// How a client's own hosted shot is kept from being made on its machine: cancel (its body is cancelled at the gate and
// the report is sent from its PRE), dissolve (its body runs and the shot actor born in it is held hidden until the host's confirm; a
// body that made none reports nothing), reach (its body runs with its world reach cut: the sonic gun's overlap finds
// nothing, and the host runs the push), effect (its body runs as the game made it, its sound and its aim; the EFFECT it would have
// on the world, a component added to what it hits or a cook, is refused on the client by what the call means and made by the
// host from the report, coop/shots/shot_effect.h). None for every other kind.
enum class HostedMode : uint8_t { None, Cancel, Dissolve, Reach, Effect };

// What an effect row does to what its trace hits.
enum class EffectKind : uint8_t { AddComponent, Cook };

// An effect row's whole behaviour as data: the trace the gun's own body makes (the Blueprint's: an object-type line or sphere), the
// gate the hit passes, and the effect, with the numbers the Blueprint's own nodes carry. One mechanism reads every row.
struct EffectSpec {
    bool           sphere;            // the trace: a sphere of radiusCm (SphereTraceSingleForObjects), else a line
    float          radiusCm;
    float          lengthCm;          // how far the trace reaches from the report's origin along its aim
    uint8_t        objectTypes[4];    // the EObjectTypeQuery set the trace asks for (0 WorldStatic, 1 WorldDynamic, 2 Pawn, 3 PhysicsBody)
    uint8_t        nObjectTypes;
    EffectKind     kind;
    // The gate. needsSimulating: the hit component simulates physics. rootTypes: a bitmask of the collision object types the hit
    // actor's root may have (0 asks nothing). hitClass: the hit actor's class or one below it (null asks nothing).
    bool           needsSimulating;
    uint16_t       rootTypes;
    const wchar_t* hitClass;
    // AddComponent: the template the gun's node names and the gun class whose default object is its context (the engine finds the
    // template in the context's Blueprint class), the class of the component it makes (what the gate and the client's refusal
    // read), whether the node defers its finish, and whether the gun writes its `force` before the finish.
    const wchar_t* templateName;
    const wchar_t* contextClass;
    const wchar_t* componentClass;
    bool           deferred;
    bool           writesForce;
    // The look of the effect on a copy that does not make it: the particle system the component attaches to its owner's root, as the
    // component's own Blueprint attaches it, never the component itself (a copy follows the host's stream, and a force on it would
    // fight that). Null: the row has no look and the host sends none. lookMs: how long the look lasts before it is deactivated.
    const wchar_t* lookEmitter;
    uint32_t       lookMs;
};

// How the host bounds a blast's place by the shot: none (no blast), flight (the rocket's speed times its flight time),
// fixed (a sticky bomb rides what it struck, so only the world bounds it).
enum class BlastModel : uint8_t { None, Flight, Fixed };

// A dissolve row's local body is held for the host's confirm and destroyed at its row's maxLifeMs when none comes (the host
// refused, and says nothing): one round trip at its worst plus the host's judge queue and slack. A bound on a product object.
inline constexpr uint32_t kHeldLifeMs = 2000;

// entryLifeMs of a row whose judged shot lives until its blast.
inline constexpr uint32_t kUntilBlast = UINT32_MAX;

struct Row {
    uint8_t        id;           // the wire value, fixed by hand
    const wchar_t* heldClass;    // the base class, matched as a class or any class below it (the rapid rpg is an rpg)
    bool           seat;         // the shooter sits in it instead of holding it: the witch car
    Kind           kind;
    bool           fungunRule;   // the gamemode's gun gate applies (a car is no gun)
    bool           heldIsGun;    // a gun with a muzzle: a hosted row's cue plays the shooter's flash, any other item's none
    float          bulletReload; // seconds between shots, the class default
    uint8_t        burst;        // shots a bucket holds, at most the magazine and 30
    float          reachCm;      // how far the origin may lie from the shooter (from the car for a seat row)
    float          rangeCm;      // hitscan: the trace length; spawn: the shot's whole flight
    float          coneDeg;      // hitscan: the spread over the trace length, plus 5 degrees of slack
    uint8_t        hitsPerShot;  // the most hits one shot may count in all; 0 for a launcher, whose damage is the blast
    float          damageCap;    // the most damage per counted hit; above it is clamped
    float          speedCmS;     // spawn and launcher: the firing Blueprint's speed, never the shot class's own
    uint32_t       entryLifeMs;  // how long a judged shot may be named by a hit or a blast
    uint32_t       maxLifeMs;    // how long a show copy lives; a dissolve row's held body, how long it waits for the confirm
    uint32_t       maxFlightMs;  // spawn: how long the shot actor flies and may still hit; 0 where no flight is judged
    const wchar_t* shotClass;    // the exact class the gun's body spawns, or null
    const wchar_t* shotClassAlt; // the same gun's second class (the crossbow's zeus bolt), or null
    uint8_t        blastSrc;     // the explosion request's srcClass: 1 rocket, 2 sticky bomb, 0 none
    BlastModel     blastModel;
    HostedMode     hosted;       // a hosted row's: how the client's own is kept from being made
    const wchar_t* hostFlag;     // a hosted shot actor's bool its item's own spawn sets true before the finish, or null
    const wchar_t* hostVelocity; // a hosted shot actor's velocity field its item's spawn writes (the aim times speedCmS)
    const EffectSpec* effect = nullptr;   // an effect row's trace, gate and effect (HostedMode::Effect)
    bool           beam = false; // its fire body draws a beam (eff_kavotiaShoot), drawn again where the body is cancelled

    // A bucket of `burst` shots refills 1.5 shots a reload: a gun fires 1 / reload shots a second, and the bucket
    // grants 1.5 times that, so a steady shooter never starves and an autoclicker still meets the class's pace.
    constexpr float RefillPerS() const { return 1.5f / bulletReload; }
};

// The effect rows' specs: each gun Blueprint's own trace (lib_obj's obj_statDynPhys is WorldStatic, WorldDynamic and PhysicsBody),
// gate and effect. The cookinator's left use traces 5000 cm and its `fired` cooks a prop_cookingFood_C (prop_inator.cpp,
// prop_cookinator.cpp); the zero-g gun traces 10000 cm and adds its component to a hit that simulates physics and holds none yet
// (prop_zerogun.cpp); the disintegrator sweeps a sphere of 1 cm over 5000 and counts a hit only when the hit actor's root is of
// collision object type 1 or 5, then adds its component deferred and finishes it (prop_arirDisint.cpp).
inline constexpr EffectSpec kEffectCook = {
    .sphere = false, .radiusCm = 0.f, .lengthCm = 5000.f, .objectTypes = {0, 1, 3}, .nObjectTypes = 3, .kind = EffectKind::Cook,
    .needsSimulating = false, .rootTypes = 0, .hitClass = L"prop_cookingFood_C",
    .templateName = nullptr, .contextClass = nullptr, .componentClass = nullptr, .deferred = false, .writesForce = false,
    .lookEmitter = nullptr, .lookMs = 0};
// The zero-g look's life is its emitter's in the component's Blueprint: BeginPlay spawns eff_zgrav, then `Delay(10)` and
// `eff->Deactivate()` (comp_zerog.cpp: ExecuteUbergraph_comp_zerog, Label_565 then Label_15), so a copy's emitter lives 10000 ms.
inline constexpr EffectSpec kEffectZeroGravity = {
    .sphere = false, .radiusCm = 0.f, .lengthCm = 10000.f, .objectTypes = {0, 1, 3}, .nObjectTypes = 3, .kind = EffectKind::AddComponent,
    .needsSimulating = true, .rootTypes = 0, .hitClass = nullptr,
    .templateName = L"NODE_AddzerogComponent-0", .contextClass = L"prop_zerogun_C", .componentClass = L"comp_zerog_C",
    .deferred = false, .writesForce = false, .lookEmitter = L"/Game/particles/eff_zgrav.eff_zgrav", .lookMs = 10000};
// The disintegrator has no look: its component destroys its owner from its own tick at about 2 s, and a Prop mirror the game
// itself destroys reaches no counted teardown (coop/element/death_seam.cpp records the end and only coop/props/bucket_sync.cpp subscribes
// for a Prop),
// so its component on a copy would race the host's destroy. The prop's own destroy and motion reach every copy by their lanes.
inline constexpr EffectSpec kEffectDisintegrate = {
    .sphere = true, .radiusCm = 1.f, .lengthCm = 5000.f, .objectTypes = {0, 1, 3}, .nObjectTypes = 3, .kind = EffectKind::AddComponent,
    .needsSimulating = false, .rootTypes = (1u << 1) | (1u << 5), .hitClass = nullptr,
    .templateName = L"NODE_Adddisintegrate-0", .contextClass = L"prop_arirDisint_C", .componentClass = L"comp_disintegrate_C",
    .deferred = true, .writesForce = true, .lookEmitter = nullptr, .lookMs = 0};

// Reload and burst are the class defaults: the pistol 0.05 s and a 16 round magazine, the shotgun 0.5 s and 2, the
// minigun 0.0333 s and 400 rounds capped at 30. The plain rpg reloads in 1 s and the rapid one in 0.5 s: one row covers
// both through the class-or-below match, so it takes the faster. The crossbow, the sticky launcher and the witch car
// carry a press floor where their Blueprint has no refire field of its own (the crossbow 1 s, the car 0.5 s). The madness
// event's fun gun reloads in 1 s on a magazine of 1 and takes a burst of 2; it has no spread, so its cone is 1. The
// automatic gun (0.06 s, 64 rounds capped at 30) spreads 750, 4.3 degrees, so 5.
//
// A cone is the gun's own spread over its 10000 cm trace, as an angle, plus 5 degrees: the pistol's 250 and the
// minigun's 1000 are atan(250 / 10000) = 1.4 and 5.7 degrees, the shotgun's 2000 is 11.3, so 2, 6 and 12.
//
// The crossbow's range is its bolt's speed times its 4 s of life, 15000 * 4 = 60000 cm, and its flight is those 4 s; the
// show copy lives as long (maxLifeMs), a separate number since a copy's life and a hit's window are two rules. The bolt's
// damage is
// |velocity| / 10000 * 50 * lerp(1, 5, temp), whose most is 375 at the top speed and the full charge.
inline constexpr Row kRows[] = {
    {.id = 1, .heldClass = L"prop_funGun_pistol_C", .seat = false, .kind = Kind::Hitscan, .fungunRule = true, .heldIsGun = true,
     .bulletReload = 0.05f, .burst = 16, .reachCm = 400.f, .rangeCm = 10000.f, .coneDeg = 2.f,
     .hitsPerShot = 1, .damageCap = 15.f, .speedCmS = 0.f, .entryLifeMs = 500, .maxLifeMs = 0,
     .maxFlightMs = 0,
     .shotClass = nullptr, .shotClassAlt = nullptr, .blastSrc = 0, .blastModel = BlastModel::None},
    // MTA CClientPlayer.cpp:285-289: a receiver takes at most 7 damage events of a shotgun packet. Ours is the 24 pellets the
    // gun's own Blueprint counts, since the host applies the damage the shooter's body counted and no receiver re-fires.
    {.id = 2, .heldClass = L"prop_funGun_shotgun_C", .seat = false, .kind = Kind::Hitscan, .fungunRule = true, .heldIsGun = true,
     .bulletReload = 0.5f, .burst = 2, .reachCm = 400.f, .rangeCm = 10000.f, .coneDeg = 12.f,
     .hitsPerShot = 24, .damageCap = 7.f, .speedCmS = 0.f, .entryLifeMs = 500, .maxLifeMs = 0,
     .maxFlightMs = 0,
     .shotClass = nullptr, .shotClassAlt = nullptr, .blastSrc = 0, .blastModel = BlastModel::None},
    {.id = 3, .heldClass = L"prop_funGun_minigun_C", .seat = false, .kind = Kind::Hitscan, .fungunRule = true, .heldIsGun = true,
     .bulletReload = 0.0333f, .burst = 30, .reachCm = 400.f, .rangeCm = 10000.f, .coneDeg = 6.f,
     .hitsPerShot = 1, .damageCap = 10.f, .speedCmS = 0.f, .entryLifeMs = 500, .maxLifeMs = 0,
     .maxFlightMs = 0,
     .shotClass = nullptr, .shotClassAlt = nullptr, .blastSrc = 0, .blastModel = BlastModel::None},
    {.id = 4, .heldClass = L"prop_funGun_crossbow_C", .seat = false, .kind = Kind::Spawn, .fungunRule = true, .heldIsGun = true,
     .bulletReload = 1.0f, .burst = 4, .reachCm = 400.f, .rangeCm = 60000.f, .coneDeg = 0.f,
     .hitsPerShot = 1, .damageCap = 375.f, .speedCmS = 15000.f, .entryLifeMs = 4000, .maxLifeMs = 4000,
     .maxFlightMs = 4000,
     .shotClass = L"crossbowBolt_C", .shotClassAlt = L"crossbowBolt_zeus_C", .blastSrc = 0,
     .blastModel = BlastModel::None},
    {.id = kRpgRow, .heldClass = L"prop_funGun_rpg_C", .seat = false, .kind = Kind::Launcher, .fungunRule = true, .heldIsGun = true,
     .bulletReload = 0.5f, .burst = 16, .reachCm = 400.f, .rangeCm = 0.f, .coneDeg = 0.f,
     .hitsPerShot = 0, .damageCap = 0.f, .speedCmS = 5000.f, .entryLifeMs = 32000, .maxLifeMs = 32000,
     .maxFlightMs = 0,
     .shotClass = L"prop_rocket_C", .shotClassAlt = nullptr, .blastSrc = 1, .blastModel = BlastModel::Flight},
    {.id = 6, .heldClass = L"prop_funGun_stickyLauncher_C", .seat = false, .kind = Kind::Launcher, .fungunRule = true, .heldIsGun = true,
     .bulletReload = 0.5f, .burst = 12, .reachCm = 400.f, .rangeCm = 0.f, .coneDeg = 0.f,
     .hitsPerShot = 0, .damageCap = 0.f, .speedCmS = 2500.f, .entryLifeMs = kUntilBlast, .maxLifeMs = 0,
     .maxFlightMs = 0,
     .shotClass = L"prop_stickybomb_C", .shotClassAlt = nullptr, .blastSrc = 2, .blastModel = BlastModel::Fixed},
    {.id = 7, .heldClass = L"car1_witch_C", .seat = true, .kind = Kind::Launcher, .fungunRule = false, .heldIsGun = false,
     .bulletReload = 0.5f, .burst = 4, .reachCm = 400.f, .rangeCm = 0.f, .coneDeg = 0.f,
     .hitsPerShot = 0, .damageCap = 0.f, .speedCmS = 10000.f, .entryLifeMs = 32000, .maxLifeMs = 32000,
     .maxFlightMs = 0,
     .shotClass = L"prop_rocket_C", .shotClassAlt = nullptr, .blastSrc = 1, .blastModel = BlastModel::Flight},
    // The fireball gun's fireball is the host's, as the plunger's projectile is: the client's own fireball (born at the camera
    // with Velocity set to the aim times 2500) is held until the host's confirm and dissolved, and the host makes a
    // fireball_C from the report's origin and aim, owned by the shooter's puppet, enrolled on the world-actor lane. Its own
    // begin play flies it as a physics sphere (it falls: 31 m in 2.5 s measured) and its own tick blasts at what it strikes,
    // a native explosion the host's capture carries to every peer. Its body overrides the base's and spawns a fireball_C.
    // Join: the fireball is a world actor, re-sent to a joiner in flight (world_actor_sync.h, QueueConnectBroadcastForSlot);
    // its mirror runs no begin play (spawn_authority) and no tick. A blast already made is an instant nothing replays.
    // Bucket, by the arc's formula (refill = 1.5 / max(reload, 0.1 s press floor), burst = min(magazine, 30)): the gun's base
    // class has reload 1 s and a magazine of 1 (prop_funGun.cpp:12,15), and the floor is the arc's for a press-gated row, so
    // an honest press is never refused by rate. Other fireball spawners (the krampus's, the asmodena's, the dev pawn's) run
    // their brains on the host only (a mirror's AI is off, npc_mirror.cpp), so their fireballs are the host's as this one is.
    {.id = 8, .heldClass = L"prop_funGun_fireballgun_C", .seat = false, .kind = Kind::Hosted, .fungunRule = true, .heldIsGun = true,
     .bulletReload = 0.1f, .burst = 1, .reachCm = 400.f, .rangeCm = 0.f, .coneDeg = 0.f,
     .hitsPerShot = 0, .damageCap = 0.f, .speedCmS = 2500.f, .entryLifeMs = 500, .maxLifeMs = kHeldLifeMs, .maxFlightMs = 0,
     .shotClass = L"fireball_C", .shotClassAlt = nullptr, .blastSrc = 0, .blastModel = BlastModel::None,
     .hosted = HostedMode::Dissolve, .hostFlag = nullptr, .hostVelocity = L"Velocity"},
    // The hosted rows. The kavotia gun's and the Igetis gun's shots trace 50000 cm from their actor and blast at what they
    // strike; the doohickey's laser shoots in its begin play. Each gun's body is its own override of the base's fire. Their
    // bulletReload is 0 (a shot a press, magazines of 100, 100 and 13): 0.5 s is a press floor, as the crossbow's is.
    // The judge bounds a hosted shot by Facing from its origin against the streamed aim and by the origin's sight from the
    // eye (shot_judge.cpp), so coneDeg and rangeCm stay 0 and mean nothing here.
    // Join: rows 9 and 10 are instants (the begin play traces, damages, blasts and ends), so there is nothing to replay; a
    // blast they make is the explosion lane's, which no joiner is sent either. Row 11's laser is a world actor on the
    // allowlist: the host's is enrolled when made, and a joiner is sent every enrolled actor; its mirror runs no begin play.
    {.id = 9, .heldClass = L"prop_funGun_kavotia_C", .seat = false, .kind = Kind::Hosted, .fungunRule = true, .heldIsGun = true,
     .bulletReload = 0.5f, .burst = 4, .reachCm = 400.f, .rangeCm = 0.f, .coneDeg = 0.f,
     .hitsPerShot = 0, .damageCap = 0.f, .speedCmS = 0.f, .entryLifeMs = 500, .maxLifeMs = 0, .maxFlightMs = 0,
     .shotClass = L"kavotiaShot_C", .shotClassAlt = nullptr, .blastSrc = 0, .blastModel = BlastModel::None,
     .hosted = HostedMode::Cancel, .beam = true},
    {.id = 10, .heldClass = L"prop_funGun_igetis_C", .seat = false, .kind = Kind::Hosted, .fungunRule = true, .heldIsGun = true,
     .bulletReload = 0.5f, .burst = 4, .reachCm = 400.f, .rangeCm = 0.f, .coneDeg = 0.f,
     .hitsPerShot = 0, .damageCap = 0.f, .speedCmS = 0.f, .entryLifeMs = 500, .maxLifeMs = 0, .maxFlightMs = 0,
     .shotClass = L"tentacleBallShot_C", .shotClassAlt = nullptr, .blastSrc = 0, .blastModel = BlastModel::None,
     .hosted = HostedMode::Cancel, .beam = true},
    {.id = 11, .heldClass = L"prop_funGun_doohickey_C", .seat = false, .kind = Kind::Hosted, .fungunRule = true, .heldIsGun = true,
     .bulletReload = 0.5f, .burst = 4, .reachCm = 400.f, .rangeCm = 0.f, .coneDeg = 0.f,
     .hitsPerShot = 0, .damageCap = 0.f, .speedCmS = 0.f, .entryLifeMs = 500, .maxLifeMs = 0, .maxFlightMs = 0,
     .shotClass = L"doohickeyLazer_C", .shotClassAlt = nullptr, .blastSrc = 0, .blastModel = BlastModel::None,
     .hosted = HostedMode::Cancel},
    // The sonic gun is no fun gun: its left use pushes and damages the physics props around its holder's camera. Its
    // holder's own wave, sound and knockback stay the holder's; the push is the host's. One blast a second at most.
    // Join: an instant on the host's props; where they went is the prop lane's, and there is no actor to replay.
    {.id = 12, .heldClass = L"prop_sonicGun_C", .seat = false, .kind = Kind::Hosted, .fungunRule = false, .heldIsGun = false,
     .bulletReload = 1.0f, .burst = 2, .reachCm = 400.f, .rangeCm = 0.f, .coneDeg = 0.f,
     .hitsPerShot = 0, .damageCap = 0.f, .speedCmS = 0.f, .entryLifeMs = 500, .maxLifeMs = 0, .maxFlightMs = 0,
     .shotClass = nullptr, .shotClassAlt = nullptr, .blastSrc = 0, .blastModel = BlastModel::None,
     .hosted = HostedMode::Reach},
    // The evil Erie hold's 100th hit drags it off: an erieDrag_C, a world actor, at the hold's place, and the hold is gone.
    // The host does not see the hold's hit count, so the bound is the holder check of the judge and this row's bucket.
    // Join: the drag-off is a world actor the host enrols; a joiner is sent every enrolled actor (world_actor_sync.h,
    // QueueConnectBroadcastForSlot), so one mid-flight or landed is mirrored for it.
    {.id = 13, .heldClass = L"prop_erieHold_evil_C", .seat = false, .kind = Kind::Hosted, .fungunRule = false, .heldIsGun = false,
     .bulletReload = 1.0f, .burst = 2, .reachCm = 400.f, .rangeCm = 0.f, .coneDeg = 0.f,
     .hitsPerShot = 0, .damageCap = 0.f, .speedCmS = 0.f, .entryLifeMs = 500, .maxLifeMs = kHeldLifeMs, .maxFlightMs = 0,
     .shotClass = L"erieDrag_C", .shotClassAlt = nullptr, .blastSrc = 0, .blastModel = BlastModel::None,
     .hosted = HostedMode::Dissolve, .hostFlag = L"followVelocity"},
    // A thrown plunger: its right use spawns a plungerProjectile_C at the plunger, leaving along the aim at 2500 cm/s (its
    // `vel`), and the plunger is gone from the hand; the projectile flies and, landed, leaves a frozen plunger where it
    // struck. The projectile is the host's, a world actor every peer mirrors; the frozen plunger is the host's prop.
    // Join: the projectile is enrolled when made and re-sent to a joiner with every enrolled world actor
    // (world_actor_sync.h, QueueConnectBroadcastForSlot); the plunger it leaves is a prop the join's snapshot carries.
    {.id = 15, .heldClass = L"prop_plunger_C", .seat = false, .kind = Kind::Hosted, .fungunRule = false, .heldIsGun = false,
     .bulletReload = 0.5f, .burst = 4, .reachCm = 400.f, .rangeCm = 0.f, .coneDeg = 0.f,
     .hitsPerShot = 0, .damageCap = 0.f, .speedCmS = 2500.f, .entryLifeMs = 500, .maxLifeMs = kHeldLifeMs, .maxFlightMs = 0,
     .shotClass = L"plungerProjectile_C", .shotClassAlt = nullptr, .blastSrc = 0, .blastModel = BlastModel::None,
     .hosted = HostedMode::Dissolve, .hostFlag = nullptr, .hostVelocity = L"vel"},
    // The effect rows (HostedMode::Effect, coop/shots/shot_effect.h): three items whose left use's whole effect is a change of the
    // world, which only the host makes. The item's own body runs on the client (its sound, its arm), and the effect it would have is
    // refused there by what the call means; the host traces from the report's origin along its aim and does what the Blueprint does.
    // None is a fun gun and none can hit a player: the traces exclude pawns and the disintegrator's root gate wants type 1 or 5.
    // Bucket: none of the three Blueprints has a cooldown or a magazine (the game's pace is the click), so bulletReload 0.5 and burst
    // 4 are a FLOOD BOUND of this lane, not a game rule: a held-down click is two uses a second at most and a quick run of four is
    // allowed, the press floor the crossbow and the car carry where their Blueprint has no refire field of its own. A bound of the
    // host's work (one trace and one add or cook per report), not a limit on how the item plays.
    // Join: a cook is an instant, the zero-g component's float lasts about 12 s (1 s up, Delay 10, 1 s down; its emitter 10 s) and a
    // disintegration about 2 s; a joiner takes the bodies' place, motion and existence from their own lanes.
    {.id = 16, .heldClass = L"prop_cookinator_C", .seat = false, .kind = Kind::Hosted, .fungunRule = false, .heldIsGun = false,
     .bulletReload = 0.5f, .burst = 4, .reachCm = 400.f, .rangeCm = 0.f, .coneDeg = 0.f,
     .hitsPerShot = 0, .damageCap = 0.f, .speedCmS = 0.f, .entryLifeMs = 500, .maxLifeMs = 0, .maxFlightMs = 0,
     .shotClass = nullptr, .shotClassAlt = nullptr, .blastSrc = 0, .blastModel = BlastModel::None,
     .hosted = HostedMode::Effect, .hostFlag = nullptr, .hostVelocity = nullptr, .effect = &kEffectCook},
    {.id = 17, .heldClass = L"prop_zerogun_C", .seat = false, .kind = Kind::Hosted, .fungunRule = false, .heldIsGun = false,
     .bulletReload = 0.5f, .burst = 4, .reachCm = 400.f, .rangeCm = 0.f, .coneDeg = 0.f,
     .hitsPerShot = 0, .damageCap = 0.f, .speedCmS = 0.f, .entryLifeMs = 500, .maxLifeMs = 0, .maxFlightMs = 0,
     .shotClass = nullptr, .shotClassAlt = nullptr, .blastSrc = 0, .blastModel = BlastModel::None,
     .hosted = HostedMode::Effect, .hostFlag = nullptr, .hostVelocity = nullptr, .effect = &kEffectZeroGravity},
    {.id = 18, .heldClass = L"prop_arirDisint_C", .seat = false, .kind = Kind::Hosted, .fungunRule = false, .heldIsGun = false,
     .bulletReload = 0.5f, .burst = 4, .reachCm = 400.f, .rangeCm = 0.f, .coneDeg = 0.f,
     .hitsPerShot = 0, .damageCap = 0.f, .speedCmS = 0.f, .entryLifeMs = 500, .maxLifeMs = 0, .maxFlightMs = 0,
     .shotClass = nullptr, .shotClassAlt = nullptr, .blastSrc = 0, .blastModel = BlastModel::None,
     .hosted = HostedMode::Effect, .hostFlag = nullptr, .hostVelocity = nullptr, .effect = &kEffectDisintegrate},
    // The madness event's fun gun, and the automatic gun with the event's own below it. The plain prop_funGun_C has no row:
    // a class-or-below match would make it the row of every gun.
    {.id = 19, .heldClass = L"prop_funGun_mc_C", .seat = false, .kind = Kind::Hitscan, .fungunRule = true, .heldIsGun = true,
     .bulletReload = 1.0f, .burst = 2, .reachCm = 400.f, .rangeCm = 10000.f, .coneDeg = 1.f,
     .hitsPerShot = 1, .damageCap = 51.f, .speedCmS = 0.f, .entryLifeMs = 500, .maxLifeMs = 0,
     .maxFlightMs = 0,
     .shotClass = nullptr, .shotClassAlt = nullptr, .blastSrc = 0, .blastModel = BlastModel::None},
    {.id = 20, .heldClass = L"prop_funGun_auto_C", .seat = false, .kind = Kind::Hitscan, .fungunRule = true, .heldIsGun = true,
     .bulletReload = 0.06f, .burst = 30, .reachCm = 400.f, .rangeCm = 10000.f, .coneDeg = 5.f,
     .hitsPerShot = 1, .damageCap = 5.f, .speedCmS = 0.f, .entryLifeMs = 500, .maxLifeMs = 0,
     .maxFlightMs = 0,
     .shotClass = nullptr, .shotClassAlt = nullptr, .blastSrc = 0, .blastModel = BlastModel::None},
};
inline constexpr size_t kRowCount = sizeof(kRows) / sizeof(kRows[0]);

// The row whose wire id is `id`, or null.
inline const Row* FindRow(uint8_t id) {
    for (const Row& row : kRows)
        if (row.id == id) return &row;
    return nullptr;
}

// The row's place in kRows, for a table kept per row.
inline size_t RowIndex(const Row& row) { return static_cast<size_t>(&row - kRows); }

// The three predicates below are a pointer compare against the class each row's name resolved to, once per index listing
// (shot_classes.cpp), as ue_wrap/world/explosion's ClassIdOf compares its resolved classes. None renders a name.
//
// Whether `cls` is the exact class a shot of `row` is made of, never a class-or-below test: prop_moabRocket_C derives
// from prop_rocket_C and belongs to the radar lane.
bool ShotClassMatches(const Row& row, void* cls);

// Whether `cls` is the exact class of the row's second shot class (the crossbow's zeus bolt).
bool ShotClassIsAlt(const Row& row, void* cls);

// Whether `cls` is the exact class of any row's shot actor: the rocket, the sticky bomb, the bolt and the zeus bolt. Every
// Blueprint deferred spawn of a session asks it, so it costs a few pointer compares; a class that is not a shot's is the
// common answer.
bool IsShotActorClass(void* cls);

// The classes a watcher shows a shot with: the rocket, the bolt and the zeus bolt. The sticky bomb has none in W0, as on
// main: it is invisible to a watcher in flight and once planted. Exact names, never a class-or-below test, since
// prop_moabRocket_C derives from prop_rocket_C and belongs to the radar lane.
inline constexpr const wchar_t* kShowCopyClasses[] = {L"prop_rocket_C", L"crossbowBolt_C", L"crossbowBolt_zeus_C"};

// Whether `cls` is the exact class of a shot that a watcher shows by a copy of it. The host's own real rocket is one: it
// reaches a client by its cue, never as a world prop (coop/props/host_spawn_watcher).
bool HasShowCopy(void* cls);

// Whether a shot of `row` is shown by a copy of its actor: the rocket rows and the crossbow, not the sticky launcher.
inline bool RowHasShowCopy(const Row& row) {
    if (!row.shotClass) return false;
    for (const wchar_t* shown : kShowCopyClasses)
        if (std::wcscmp(row.shotClass, shown) == 0) return true;
    return false;
}

}  // namespace coop::shots
