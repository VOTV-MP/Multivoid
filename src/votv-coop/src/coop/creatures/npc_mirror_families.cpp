// coop/creatures/npc_mirror_families.cpp -- the rows of coop/creatures/npc_mirror_families.h: each family's graph, the
// entries of it that run on a marked mirror, those a lane replays on one, what is set up for the mirror and what its
// install parks. An entry is a cooked byte offset into the class's ubergraph, so a game update moves it; every other
// entry of the graph is refused, and an entry the loaded graph lacks is refused with them. Each list says what its
// entries do and why this machine may run them: they show the creature, or act on this machine's own player.

#include "npc_mirror_families.h"  // src-local: the row type and the lookups
#include "npc_mirror_omega.h"       // the Omega rows' set-up and end
#include "npc_mirror_omega_rows.h"  // and their entries

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/creatures/npc_mirror_brain.h"  // AdoptedKickSkips, defined here beside its count
#include "coop/element/mirror_managers.h"     // NpcMirrors
#include "coop/dev/erie_red.h"
#include "coop/element/npc.h"
#include "coop/net/protocol.h"              // kCreatureShowLooks
#include "coop/player/players_registry.h"  // kMaxPeers

#include "ue_wrap/actors/antibreather.h"
#include "ue_wrap/actors/arir_follower.h"
#include "ue_wrap/actors/creature_body.h"   // Present sets up what a row says of the mesh and `anim`
#include "ue_wrap/actors/creature_voice.h"
#include "ue_wrap/actors/fossilhound.h"
#include "ue_wrap/actors/funguy.h"
#include "ue_wrap/actors/gore_slither.h"
#include "ue_wrap/actors/krampus.h"
#include "ue_wrap/actors/puppet.h"
#include "ue_wrap/actors/wisp.h"
#include "ue_wrap/actors/zombie.h"
#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/component_calls.h"
#include "ue_wrap/core/field_io.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_component.h"
#include "ue_wrap/engine/engine_timeline.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/world/world_singleton.h"

#include <cstddef>
#include <cstdint>
#include <cwchar>
#include <iterator>

namespace coop::npc_mirror_brain {
namespace {

namespace P = ue_wrap::profile;
namespace R = ue_wrap::reflection;

using coop::element::NpcMirrors;  // canonical accessor (coop/element/mirror_managers.h)

// One row per class that OWNS an event graph. A class below one of these with no graph of its own runs its parent's
// graph, which that parent's row matches (the gate compares the class that owns the function).
UE_FACT_FN(kRowZombie, "npc_mirror_brain", L"npc_zombie_C", L"ExecuteUbergraph_npc_zombie", Declared);
UE_FACT_FN(kRowSummoner, "npc_mirror_brain", L"npc_zombie_alienSummoner_C",
           L"ExecuteUbergraph_npc_zombie_alienSummoner", Declared);
UE_FACT_FN(kRowCorpse, "npc_mirror_brain", L"npc_zombie_corpse_C", L"ExecuteUbergraph_npc_zombie_corpse", Declared);
UE_FACT_FN(kRowSkerfuro, "npc_mirror_brain", L"npc_zombie_skerfuro_C", L"ExecuteUbergraph_npc_zombie_skerfuro",
           Declared);
UE_FACT_FN(kRowHound, "npc_mirror_brain", L"fossilhound_C", L"ExecuteUbergraph_fossilhound", Declared);
UE_FACT_FN(kRowErie, "npc_mirror_brain", L"eriePlushLive_C", L"ExecuteUbergraph_eriePlushLive", Declared);
UE_FACT_FN(kRowKavotia, "npc_mirror_brain", L"kavotia_C", L"ExecuteUbergraph_kavotia", Declared);
UE_FACT_FN(kRowGeomOcta, "npc_mirror_brain", L"geomOcta_C", L"ExecuteUbergraph_geomOcta", Declared);
UE_FACT_FN(kRowWispW, "npc_mirror_brain", L"wisp_w_C", L"ExecuteUbergraph_wisp_w", Declared);
UE_FACT_FN(kRowWispBl, "npc_mirror_brain", L"wisp_bl_C", L"ExecuteUbergraph_wisp_bl", Declared);
UE_FACT_FN(kRowWispO, "npc_mirror_brain", L"wisp_o_C", L"ExecuteUbergraph_wisp_o", Declared);
UE_FACT_FN(kRowWispP, "npc_mirror_brain", L"wisp_p_C", L"ExecuteUbergraph_wisp_p", Declared);
UE_FACT_FN(kRowWispG, "npc_mirror_brain", L"wisp_g_C", L"ExecuteUbergraph_wisp_g", Declared);
UE_FACT_FN(kRowWispBlu, "npc_mirror_brain", L"wisp_blu_C", L"ExecuteUbergraph_wisp_blu", Declared);
UE_FACT_FN(kRowWispRed, "npc_mirror_brain", L"wisp_red_C", L"ExecuteUbergraph_wisp_red", Declared);
UE_FACT_FN(kRowWispB, "npc_mirror_brain", L"wisp_b_C", L"ExecuteUbergraph_wisp_b", Declared);
UE_FACT_FN(kRowEyer, "npc_mirror_brain", L"eyer_C", L"ExecuteUbergraph_eyer", Declared);
UE_FACT_FN(kRowKrampus, "npc_mirror_brain", L"npc_krampus_C", L"ExecuteUbergraph_npc_krampus", Declared);
UE_FACT_FN(kRowFunguy, "npc_mirror_brain", L"npc_funguy_C", L"ExecuteUbergraph_npc_funguy", Declared);
UE_FACT_FN(kRowGoreSlither, "npc_mirror_brain", L"npc_goreSlither_C", L"ExecuteUbergraph_npc_goreSlither",
           Declared);
UE_FACT_FN(kRowAntibreather, "npc_mirror_brain", L"antibreather_C", L"ExecuteUbergraph_antibreather", Declared);
UE_FACT_FN(kRowArirFollower, "npc_mirror_brain", L"npc_arirFollower_C", L"ExecuteUbergraph_npc_arirFollower", Declared);
UE_FACT_FN(kRowPigBeater, "npc_mirror_brain", L"npc_ariral_pigBeater_C", L"ExecuteUbergraph_npc_ariral_pigBeater",
           Declared);
UE_FACT_FN(kRowSlapper, "npc_mirror_brain", L"arirSlapper_C", L"ExecuteUbergraph_arirSlapper", Declared);
UE_FACT_FN(kRowGunStealer, "npc_mirror_brain", L"npc_arirGunStealer_C", L"ExecuteUbergraph_npc_arirGunStealer",
           Declared);
UE_FACT_FN(kRowMurderfur, "npc_mirror_brain", L"murderKerfur_C", L"ExecuteUbergraph_murderKerfur", Declared);
UE_FACT_FN(kRowWolfgang, "npc_mirror_brain", L"centipedeHead_C", L"ExecuteUbergraph_centipedeHead", Declared);
// The kerfur Omega's graphs; their entries are npc_mirror_omega_rows.h.
UE_FACT_FN(kRowOmega, "npc_mirror_brain", L"kerfurOmega_C", L"ExecuteUbergraph_kerfurOmega", Declared);
UE_FACT_FN(kRowOmegaMynet, "npc_mirror_brain", L"kerfurOmega_mynet_C", L"ExecuteUbergraph_kerfurOmega_mynet",
           Declared);
UE_FACT_FN(kRowOmegaAsmodena, "npc_mirror_brain", L"kerfurOmega_asmodena_C",
           L"ExecuteUbergraph_kerfurOmega_asmodena", Declared);
UE_FACT_FN(kRowOmegaCol, "npc_mirror_brain", L"kerfurOmega_col_C", L"ExecuteUbergraph_kerfurOmega_col", Declared);
UE_FACT_FN(kRowOmegaColGamer, "npc_mirror_brain", L"kerfurOmega_col_gamer_C",
           L"ExecuteUbergraph_kerfurOmega_col_gamer", Declared);

// murderKerfur_C, the murder kerfur, a prop. Refused with the rest: BeginPlay (its pawn, timers and pathfinding), the
// tick, the climb out, the attack, the stun, the overlaps and every timer's body.
constexpr int32_t kMurderfur[] = {
    // The updates of the spike's three timelines, and of the theme's and the light's: each only writes what its
    // timeline plays.
    26112, 30512, 30527, 10965, 6707,
    // ReceiveDestroyed: it gives back the event a twin's own BeginPlay counted, unless the relay took it back.
    24264,
};

// npc_zombie_C
constexpr int32_t kZombie[] = {
    // step: the walk's footstep notify reaches it through the animation-events interface. It calls the library's
    // step (a footstep sound and emitter) and the zombie's own empty `stepped`; it spawns nothing.
    19490,
    // riseTL's update: the mesh raised out of the ground by the timeline's place. The climb's look starts the copy's
    // own timeline; its finish, which makes the zombie solid and walking, stays refused.
    24548,
};

// npc_zombie_alienSummoner_C, npc_zombie_corpse_C and npc_zombie_skerfuro_C own a graph of their own and allow none
// of it: its entries are the landing, the destroy, the corpse's `died`, the summon timer and their resumes, and each
// spawns actors, starts a timer or moves the zombie (skerfuro's resume 30 starts a chain that ends in `doWalk`).

// The coloured wisps each own a graph. What runs on a mirror is what a viewer sees: `dir` (the fade's play or
// reverse) and the fade timeline's update, which the pose drive's landing replay starts. Refused everywhere: the
// contact of the Sphere with this machine's player (it moves, turns, quits or saves), the wander and its waits, the
// door opener, the water and the sight of a pawn, the timeline's finish (it destroys the actor, the host's to do) and
// BeginPlay. A mirror's copy runs its own graph only for the listed entries; every other one stays refused.

// wisp_w_C, the white wisp: the fade, its scene timeline's update (the view, the post-process and the camera turned
// to the light; only the contact starts it) and the tick, which after the landing only turns the player's head while
// the wisp has taken him.
constexpr int32_t kWispW[] = {3787, 7347, 7138, 3806};
// wisp_bl_C, the black wisp.
constexpr int32_t kWispBl[] = {1758, 2678};
// wisp_o_C and wisp_p_C, the orange and purple wisps, whose entries share their offsets.
constexpr int32_t kWispOP[] = {1747, 2926};
// wisp_g_C, the green wisp.
constexpr int32_t kWispG[] = {1743, 2663};
// wisp_blu_C, the blue wisp: the fade, and the contact sphere's begin and end, which lift and drop the body inside
// its field (coop/creatures/wisp_field says who that body may be).
constexpr int32_t kWispBlu[] = {932, 2111, 2659, 3079};
// wisp_red_C, the red wisp.
constexpr int32_t kWispRed[] = {1549, 2469};
// wisp_b_C, the fire wisp: the fade, the tick (the landing, the bob, and the fade-out once the sun is up), the
// OnLanded that shows the body, and the player's own action on it with its 0.2 s resume (his hand lets go, a pain
// sound, a turn of his view). Refused with the rest: the scan that sets things alight, which only BeginPlay starts.
constexpr int32_t kWispB[] = {2844, 3928, 2924, 4282, 4388, 1949};

// fossilhound_C
constexpr int32_t kFossilhound[] = {
    // step: the footstep notify. A trace, a physical-material sound, a sound, and every fourth step the voice.
    8427,
    // the per-viewer loop: the camera-distance test and its event count, re-entering itself on a 0.25 s delay. Our
    // setup starts it (ue_wrap::fossilhound), and each client counts its own view, as the class does.
    ue_wrap::fossilhound::kPerViewerEntry,
    // ReceiveDestroyed: the `false` of the loop's `true` when the hound was in view, so the count comes back.
    10636,
};

// geomOcta_C
//
// Only the class's DECISIONS are refused; its BeginPlay, tick, timelines, montages and sounds run on the mirror, and
// coop/creatures/geom_octa_sync relays the host's decisions into it. The twelve entries refused, with what each does:
//   5538 move (the wander: a random point on this machine's navmesh) and 466 its Delay(1) resume;
//   2783 and 2659 the move-to proxy's success and fail, and 481 their 1-5 s wait's resume (the next move);
//   3766 minSphere's begin-overlap and 6252 propAggroSphere's (the target, rolled against this machine's pawns);
//   3592 aggro (the target write, the montage start);
//   6806 despawnAttempt (the leave decision) and 573 its Delay(60) resume (the destroy);
//   496 BeginPlay's Delay(300) resume (it only arms the despawn timer);
//   1092 the "fire" montage's finish notify (re-fire or close, from this machine's overlap).
// The twenty-five allowed are below, each presentation or the deterministic continuation of a relayed decision. As
// MTA's remote ped runs on relayed sync state while the game animates it, the Octa's output lock is the explosion
// lane's dissolve of its laser's blast (npc_mirror_brain.h's precedent paragraph cites MTA).
constexpr int32_t kGeomOcta[] = {
    // BeginPlay: the 3 s hum timer and the mesh attached to the spring arm. Its first move() and its Delay(300) land in
    // refused entries.
    5940,
    // ReceiveTick: the mesh turns toward the target's direction, and while charging the ring emitter and charge sound
    // spawn at the muzzle. `despawn` stays false on a mirror, so the climb branch never runs.
    4007,
    // sound: with no target, the hum at the actor.
    6082,
    // rotateTo, and the rotation timeline's update (rotA) and finish: the turn toward the target and back.
    5380, 5935, 6223,
    // charge: the beam loop, isCharge and the charge timeline played or reversed.
    5399,
    // The charge timeline's update (glow power and scale, the beam loop's volume and pitch) and its finish, which
    // ends the charge and calls fire().
    2906, 3761,
    // fire(): lastRot, isAnim, the "fire" montage section, charge(false) and the laser's deferred spawn. The laser's
    // blast is a host-side birth on a client, dissolved by the explosion lane; the host's arrives as its own.
    2911,
    // aggro's Delay(2) resume: the "open" montage section and isAnim, entered after a relayed aggro.
    30,
    // "open" montage's finish notify: the sphere's collision refreshed and charge(true).
    578,
    // "close" montage's finish notify: isAnim false and the sphere's collision refreshed. A begin-overlap that
    // refresh re-fires lands in a refused entry (3766).
    837,
    // The montage proxies' delegates but the finish notify, four for each of the three sections ("open", "close",
    // "fire"): completed, blend-out, interrupted and notify-end. Each only copies the notify's name into a
    // temporary and returns.
    725, 753, 781, 6224,
    809, 980, 1008, 1036,
    1064, 1826, 1854, 1882,
};

// centipedeHead_C, Wolfgang; its young run this graph too. Its body is some thirty actors of no lane, so
// each copy makes and pulls its own. Refused with the rest: the search for food and its paths, the doors it opens, the
// kick at what lies near, and the bite, which ends food and at the 35th bears its parent's egg timer.
constexpr int32_t kWolfgang[] = {
    // BeginPlay: the segments, and four timers whose bodies are refused. The young it bears where a
    // parentWolfgang_C stands (a saved marker that draws nothing) are creatures, so a guest's game refuses them and the
    // host's come as copies of their own.
    kWolfgangBegin,
    // ReceiveDestroyed: the segments go, and the event count is given back.
    kWolfgangEnd,
    // the per-viewer loop, every 0.25 s: this camera within 100 m counts the event, as the hound's does.
    15,
    // ReceiveTick: the segments follow the head by this machine's own ground. Its movement input moves nothing, since
    // the movement tick is parked.
    12984,
};

// The four below copy their creature's look and sound, and nothing they decide: what each shows beside these entries
// (a montage, a sound, an emitter, a hit on a player) the host's creature sends.

// npc_krampus_C. Refused with the rest: BeginPlay (it walks off, takes this machine's player as its owner, arms its
// timers and counts its event; the mesh's parent and the hint are set up for the copy), the hunt with its leap and
// fireballs, the stab sphere's overlap (the host's stabs a guest, coop/creatures/krampus_stab, delivered by
// coop/player/player_damage) and ReceiveDestroyed (it gives back a count a copy never took).
constexpr int32_t kKrampus[] = {
    // step: the footstep notify. It plays a sound at the creature and nothing more.
    8937,
};

// npc_funguy_C, the Duende. Refused with the rest: the event count's begin and end (10589, 10695) and
// ReceiveDestroyed (10796, which also bears mushroom spawners when nobody has seen it), all three, so no count is taken
// that is not given back; BeginPlay, the landing (it unhides him and bears spawners), the wake (`inGround` and the jump
// montage, which the look and the host's shows carry), the senses, the walk, the voice's timer and the knock-out
// sphere.
constexpr int32_t kFunguy[] = {
    // step: the footstep notify. It plays the floor's own step sound, which is in no list of the class, so the host
    // cannot send it, and counts `i` down, ending there above zero. At zero it bears a mushroom spawner, the host's to
    // bear: the copy's `i` is held at the most an int holds (ue_wrap::funguy), so it never gets there.
    4222,
};

// npc_goreSlither_C. Refused with the rest: BeginPlay (it starts the walk and the sight timer; the mesh's parent and
// the squirm's phase are set up for the copy), the senses, the walk, the jump and its landing, the bite, its own
// addDamage (a guest's swing is judged on the host) and the water.
constexpr int32_t kGoreSlither[] = {
    // ReceiveTick: the squirm, the spring arm swung and the mesh turned by the walking speed, which the pose drive
    // writes. Its other branches act on a movement this machine does not tick, or need `underwater`, which only a
    // refused entry sets.
    6594,
};

// antibreather_C. Refused with the rest: BeginPlay (the mesh's parent, `anim`, the check timer and the Halloween
// pumpkin are set up for the copy), the sight of a pawn, the wander and the dash, the punch, the boar's touch, the door
// and the mushroom roll (the look carries the mushroom).
constexpr int32_t kAntibreather[] = {
    // ReceiveTick: the feet turned along the way walked and the walk's blend on the animation instance. Its bite is for
    // a player near `player`, which only refused entries write.
    4489,
    // checkVisible, on the 0.25 s timer the set-up arms: this machine's camera within 10000 and the event count that
    // goes with it, each viewer's own, as the class counts it.
    11016,
    // ReceiveDestroyed: gives that count back when `rendered`, as the hound's.
    10320,
};

// npc_arirFollower_C, the following Ariral. npc_ariral_pigBeater_C and arirSlapper_C are its children and run this
// graph too, so these entries are theirs as well; their own graphs (BeginPlay, the boar hunt, the return of a stolen
// thing) are allowed nothing. Refused with the rest: BeginPlay (it walks off and counts its event; the montage on its
// hands is played for the copy), the rob, shove and eye loops, the pick-up with its timeline, the throw, the move
// results, the answer to a swing and ReceiveDestroyed (it gives back a count a copy never took).
constexpr int32_t kArirFollower[] = {
    // ReceiveTick: the arms' sway and the aim it would throw by.
    22437,
    // step: the footstep notify. A trace, a physical-material sound, a sound.
    27046,
    // The treehouse door's overlap: the body and the door stop hitting each other.
    27116,
    // reputationChanged: keeps the number.
    26784,
    // The montage proxies' delegates that only copy the notify's name into a temporary and return.
    16575, 16603, 16631, 17197, 17225, 17253, 17281, 17309, 17337, 17365, 17393, 19046, 22469, 22497,
    // The interface events the class leaves empty.
    17937, 17938, 17939, 17940, 17941, 17942, 17943, 17944, 17945, 17946, 17947, 17948, 17949, 17950, 17951, 17952,
    17953, 17954, 17955, 17956, 17957, 17958, 17959, 17960, 17961, 17962, 17963, 17964, 17965, 17966, 17967, 17968,
    17969, 17970, 17971, 17972, 17973, 17974, 17975, 17976, 17977, 17978, 17979, 17980, 17981, 17982, 17983, 17984,
    17985, 17986, 17987, 17988, 17989, 17990, 17991, 17992, 17993, 17994, 17995, 17996, 17997, 17998,
};

// npc_arirGunStealer_C, the Ariral that steals the gun. Refused with the rest: BeginPlay (it takes this machine's gun
// as its target, counts its event and arms its punching timer), the move results but the two that only copy a value,
// the walks, the pull of the gun, the destroys, the fists and ReceiveDestroyed (it gives back a count a copy never
// took).
constexpr int32_t kArirGunStealer[] = {
    // ReceiveTick: the footsteps, by the way walked.
    5131,
    // The wander's failed walk, which only copies its result.
    1402,
    // The montage proxies' delegates, which only copy the notify's name into a temporary and return.
    1262, 1290, 1318, 1346, 1374,
};

// The living Erie. Its evil and good forms have a small graph each (begin play calls the parent's; a one-second timer
// writes `rep`, which only refused entries read). stealTimeline's update alone runs on a copy: it sets the animation's
// `carrying` and moves the stolen thing to the hand, on the copy's own timeline that `isCarrying` starts. Everything
// else it does is the host's: the walking, the emotes, the splat, the stealing, its death.
constexpr int32_t kErie[] = {23212};

// The entries a lane replays on a mirror with a ScopedEntryPass, each in the graph of its row. geomOcta_C
// (coop/creatures/geom_octa_relay): `aggro` for a relayed aggro, "fire"'s finish notify for a relayed verdict.
constexpr int32_t kGeomOctaReplayed[] = {3592, 1092};
// The coloured wisps' touch of a guest (coop/creatures/wisp_touch), one entry each.
constexpr int32_t kWispWReplayed[] = {5259};
constexpr int32_t kWispBlReplayed[] = {2890};
constexpr int32_t kWispOPReplayed[] = {3433};
constexpr int32_t kWispGReplayed[] = {3021};

// eyer_C, the night eyes. Its copy is coop/creatures/owner_entity_sync's, no Npc element: that lane marks it and
// removes the mark. The eye is judged on its owner's machine, so a copy runs only what shows it. Refused with the rest:
// the tick, the look and anger bodies (they turn it angry at this machine's player, start the event music and the
// dash), `del` and `despawn` (they end it by day or near this player), the kill sphere and the landing.
constexpr int32_t kEyer[] = {
    // BeginPlay: it keeps the gamemode, starts the blink, the 300 s despawn and the 1 s look timers, takes the teeth's
    // animation instance and binds the photo delegate. Of what those later enter, only the blink is listed.
    4389,
    // BeginPlay's 1 s resume: the eyes' particles start when they are not on screen, and the 0.5 s `del` timer, whose
    // body is refused.
    85,
    // blink: the eyes' particles hidden, for 0.25-0.5 s.
    5003,
    // blink's resume: the eyes' particles shown again.
    16,
};

// What the zombie family shows that each machine would pick for itself or never learn, in the order of writing: the
// skin (the construction script picks one of `randomZombieSkin` on every machine), the gait the animation walks with,
// the animation's `rise` and the climb out of the ground (before the hidden row, so the mesh is down when the copy
// shows), whether it is solid and whether it is hidden (it waits in the ground until it rises), and the armour a
// helmeted zombie takes its hits on, which only its refused addDamage lowers, so without the host's value a copy keeps
// its helmet and answers its player's every hit with the helmet's clang. An asset that is in no list of the class (a
// child's fixed skin) sends no row.
constexpr int32_t kLastAsset = 32767;
constexpr Look kZombieLooks[] = {
    {Look::Where::Mesh, L"SkeletalMesh", Look::Kind::Asset, 0, kLastAsset, nullptr,
     coop::creature_show_table::AssetKind::SkeletalMesh},
    {Look::Where::Anim, L"walk_blend", Look::Kind::Asset, 0, kLastAsset, nullptr,
     coop::creature_show_table::AssetKind::BlendSpace},
    {Look::Where::Anim, L"rise", Look::Kind::Bool, 0, 1, nullptr},
    {Look::Where::Actor, L"riseTL", Look::Kind::Timeline, -1, kTimelineMaxMs, nullptr},
    {Look::Where::Actor, nullptr, Look::Kind::ActorSolid, 0, 1, nullptr},
    {Look::Where::Actor, nullptr, Look::Kind::ActorHidden, 0, 1, nullptr},
    {Look::Where::Actor, L"headArmor", Look::Kind::Float, 0, 1000, L"updHeadArmor"},
};

// The hound waits under the ground, hidden and not solid, until its landing digs it out.
constexpr Look kHoundLooks[] = {
    {Look::Where::Actor, nullptr, Look::Kind::ActorSolid, 0, 1, nullptr},
    {Look::Where::Actor, nullptr, Look::Kind::ActorHidden, 0, 1, nullptr},
};

// The Duende waits in the ground, hidden and `inGround`, until its landing and its wake; the pose is written before
// the hidden flag, so it is right when the copy shows. The antibreather's mouth mushroom, -1 for none, is rolled on a
// timer; updShroom sets its mesh.
constexpr Look kFunguyLooks[] = {
    {Look::Where::Anim, L"inGround", Look::Kind::Bool, 0, 1, nullptr},
    {Look::Where::Actor, nullptr, Look::Kind::ActorHidden, 0, 1, nullptr},
};
constexpr Look kAntibreatherLooks[] = {
    {Look::Where::Actor, L"mouthshroomType", Look::Kind::Int, -1, 7, L"updShroom"},
};

// The Erie's arms go up around what it stole on the copy's own timeline, which `isCarrying` starts forwards or back.
void ShownCarrying(void* actor, int32_t carrying) {
    if (coop::dev::erie_red::Is(coop::dev::erie_red::Red::NoCarry)) return;  // [dev] red nocarry
    void* const timeline = ue_wrap::creature_body::ComponentOf(actor, L"stealTimeline");
    if (carrying)
        ue_wrap::engine_timeline::Play(timeline);
    else
        ue_wrap::engine_timeline::Reverse(timeline);
}

// The Hole's guard. Refused with the rest: BeginPlay, the sight, the walk, the doors, the talk, the charge and its end
// (the shots), the lying down and addDamage, which a guest's hit reaches on the host.
constexpr int32_t kKavotia[] = {
    // ReceiveTick: the aim's place, written from where `lookingAt` stands, which the look carries.
    4950,
    // The charge timeline's update: the charging sound's pitch. The look starts the timeline.
    6787,
};
constexpr Look kKavotiaLooks[] = {
    {Look::Where::Anim, L"isLaying", Look::Kind::Bool, 0, 1, nullptr},
    {Look::Where::Actor, L"lookingAt", Look::Kind::Player, -1, coop::players::kMaxPeers - 1, nullptr},
    {Look::Where::Anim, L"isShooting", Look::Kind::Bool, 0, 1, nullptr},
    {Look::Where::Actor, L"Timeline_0", Look::Kind::Timeline, -1, kTimelineMaxMs, nullptr},
};

// What a viewer of the living Erie sees that its graph would have written, in the order of writing: whether it is solid;
// how far it lies splatted (the animation's `splatFall`); the food it holds up while it eats, as the list_props row whose
// mesh the component shows; and whether it carries, which its own timeline follows. What it stole is seen on no peer: the
// game looks for its row name in the record's strings, and a prop keeps it in the names.
constexpr Look kErieLooks[] = {
    {Look::Where::Actor, nullptr, Look::Kind::ActorSolid, 0, 1, nullptr},
    {Look::Where::Anim, L"splatFall", Look::Kind::Float, 0, 1, nullptr},
    {Look::Where::Actor, L"cheesecube", Look::Kind::PropMesh, INT32_MIN, INT32_MAX, nullptr},
    {Look::Where::Actor, L"isCarrying", Look::Kind::Bool, 0, 1, nullptr,
     coop::creature_show_table::AssetKind::None, &ShownCarrying},
};
constexpr const wchar_t* kErieAnimClass = L"erieLive_Skeleton_AnimBlueprint_C";

// The murder kerfur's three shapes, by `stage`, worn by the component `murderfur_st1`; the game's updStage sets them.
constexpr const wchar_t* kMurderfurShapes[] = {
    L"/Game/meshes/murderfur/murderfur_st1.murderfur_st1",
    L"/Game/meshes/murderfur/murderfur_st2.murderfur_st2",
    L"/Game/meshes/murderfur/murderfur_st3.murderfur_st3",
};

void ShownStage(void* actor, int32_t stage) {
    if (stage < 0 || stage >= static_cast<int32_t>(std::size(kMurderfurShapes))) return;
    void* const mesh = ue_wrap::asset_load::LoadObjectByPath(kMurderfurShapes[stage]);
    if (!mesh || !ue_wrap::engine::SetStaticMesh(ue_wrap::creature_body::ComponentOf(actor, L"murderfur_st1"), mesh))
        UE_LOGW("npc_mirror_brain: the murder kerfur copy did not take the shape of stage %d", stage);
}

// The light of its last shape, lit once and kept.
void ShownLight(void* actor, int32_t lit) {
    if (lit)
        ue_wrap::engine::SetComponentVisible(ue_wrap::creature_body::ComponentOf(actor, L"PointLight"), true, false);
}

// What a viewer of the murder kerfur sees that its graph would have written: its shape, where its spike points and how
// far each shape's spike has run, the light, the theme's fade and the wheel's roll.
constexpr Look kMurderfurLooks[] = {
    {Look::Where::Actor, L"stage", Look::Kind::Int, 0, 2, nullptr, coop::creature_show_table::AssetKind::None,
     &ShownStage},
    {Look::Where::Actor, L"Arrow", Look::Kind::Aim, 0, kAimMax, nullptr},
    {Look::Where::Actor, L"a", Look::Kind::Timeline, -1, kTimelineMaxMs, nullptr},
    {Look::Where::Actor, L"Timeline_0", Look::Kind::Timeline, -1, kTimelineMaxMs, nullptr},
    {Look::Where::Actor, L"Timeline_1", Look::Kind::Timeline, -1, kTimelineMaxMs, nullptr},
    {Look::Where::Actor, L"light", Look::Kind::Fade, 0, 1, nullptr, coop::creature_show_table::AssetKind::None,
     &ShownLight},
    {Look::Where::Actor, L"mus", Look::Kind::Fade, 0, 1, nullptr},
    {Look::Where::Actor, L"roll", Look::Kind::Pitch, 5, 15, nullptr},
};

// The Omega's looks, in the order a copy bound late is written them. The first kOmegaBaseLooks are every Omega's; the
// two coloured classes' rows take all of them, the colour last, so its setStyle paints over the earlier ones.
constexpr Look kOmegaLooks[] = {
    // The glow and the sentient voice: only the material a copy makes anew takes them.
    {Look::Where::Actor, L"sentient", Look::Kind::Bool, 0, 1, nullptr, coop::creature_show_table::AssetKind::None,
     &coop::npc_mirror_omega::ShownSentient},
    // Which face: the face actor is made again for it.
    {Look::Where::Actor, L"type", Look::Kind::Int, 0, 255, nullptr, coop::creature_show_table::AssetKind::None,
     &coop::npc_mirror_omega::ShownFaceType},
    // The spooky face.
    {Look::Where::Actor, L"isSpooky", Look::Kind::Bool, 0, 1, L"setFace"},
    // The murder mode.
    {Look::Where::Actor, L"kill", Look::Kind::Bool, 0, 1, nullptr, coop::creature_show_table::AssetKind::None,
     &coop::npc_mirror_omega::ShownKill},
    // What it holds, the element id of a prop the host owns.
    {Look::Where::Actor, L"holdObject", Look::Kind::Held, 0, static_cast<int32_t>(coop::element::kHostRangeSize) - 1,
     nullptr},
    // The colour of a coloured kerfur; setStyle paints it, and may be run again and again.
    {Look::Where::Actor, L"hsv", Look::Kind::Hue, INT32_MIN, INT32_MAX, L"setStyle"},
};
constexpr size_t kOmegaBaseLooks = std::size(kOmegaLooks) - 1;

// Where each BeginPlay hangs its mesh; the rules are KeepRelative but for the antibreather's location and scale,
// which are KeepWorld.
constexpr MeshParent kHoundMesh{L"SpringArm"};
constexpr MeshParent kKrampusMesh{L"lag"};
constexpr MeshParent kFunguyMesh{L"SpringArm"};
constexpr MeshParent kGoreSlitherMesh{L"SpringArm"};
constexpr MeshParent kGrayMesh{L"SpringArm"};
constexpr MeshParent kScoutBallMesh{L"SpringArm"};
constexpr const wchar_t* kScoutBallAnimClass = L"tentacleBall_prot_Skeleton_AnimBlueprint1_C";
constexpr MeshParent kAntibreatherMesh{L"SpringArm", {1, 0, 1}};

// [dev], for the drill alone: the per-viewer kicks left out for a twin whose own BeginPlay ran.
uint32_t g_adoptedKickSkips = 0;

bool SetUpFossilhound(void* actor, bool adopted) {
    // An adopted twin's own BeginPlay ran as the client's creature and already started the per-viewer loop.
    const bool ok = ue_wrap::fossilhound::ApplyBeginPlayPresentation(actor, adopted);
    if (adopted) ++g_adoptedKickSkips;
    return ok;
}

// A guest the Krampus meets is stabbed (the host's hit, delivered), so its arrival is said here too. He is not saved,
// so a joiner's copy is a spawned one and is warned as well, while he is there.
// Its mesh shows to its owner alone, whom the refused BeginPlay names: this machine's player, or nobody here sees it.
bool SetUpKrampus(void* actor, bool adopted) {
    static const bool ownerOff = coop::config::ResolveFlag(coop::config_registry::rows::krampus_owner_off);
    const bool shown = ownerOff || ue_wrap::krampus::ShowTo(actor, coop::players::Registry::Get().Local());
    return (adopted || ue_wrap::krampus::ShowArrivalHint(actor)) && shown;
}

// Every copy's: a twin's own count would bear a spawner as surely.
bool SetUpFunguy(void* actor, bool) { return ue_wrap::funguy::HoldStepCount(actor); }

// An adopted twin of either ran its own BeginPlay, which did both.
bool SetUpGoreSlither(void* actor, bool adopted) { return adopted || ue_wrap::gore_slither::SeedSquirmPhase(actor); }

bool SetUpAntibreather(void* actor, bool adopted) {
    return adopted || ue_wrap::antibreather::ApplyBeginPlayPresentation(actor);
}

// The Erie's BeginPlay turns its mesh with the actor and its graph hides the food once: a copy starts as that.
bool SetUpErie(void* actor, bool) {
    const bool turned = ue_wrap::creature_body::TurnMeshWithActor(actor);
    void* const food = ue_wrap::creature_body::ComponentOf(actor, L"cheesecube");
    return food && ue_wrap::engine::SetComponentVisible(food, false, false) && turned;
}

// The gamemode's list of every prop, which a prop's BeginPlay joins; -1 when it does not read.
int32_t AllPropsCount() {
    void* const gamemode = ue_wrap::world_singleton::Gamemode();
    return gamemode ? ue_wrap::field_io::ArrayPropertyNum(gamemode, L"allProps") : -1;
}

// The murder kerfur is a prop. A spawned copy's own BeginPlay is refused whole, so its parent's, the prop's, is run for
// it. A twin the client's save loaded ran its own: its theme, voice and roll are stopped, and `spikeMoved` is written
// true.
bool SetUpMurderfur(void* actor, bool adopted) {
    if (!adopted) {
        const int32_t before = AllPropsCount();
        const bool ran = ue_wrap::creature_body::RunParentBeginPlay(actor);
        UE_LOGI("npc_mirror_brain: murder kerfur copy, prop BeginPlay ran=%d, allProps %d -> %d", ran ? 1 : 0, before,
                AllPropsCount());
        return ran;
    }
    bool ran = true;
    for (const wchar_t* sound : {L"murderfurThemePlaceholder", L"murderfurVoice_cue", L"roll"}) {
        void* const audio = ue_wrap::creature_body::ComponentOf(actor, sound);
        ran = audio && ue_wrap::component_calls::SetActive(audio, false, false) && ran;
    }
    return ue_wrap::field_io::WriteBoolProperty(actor, L"spikeMoved", true) && ran;
}

// wisp_b's BeginPlay, refused on a mirror, leaves the body dark until it lands. An adopted twin ran its own, and
// its landing may already have lit it.
bool SetUpWispB(void* actor, bool adopted) { return adopted || ue_wrap::wisp::DarkenUnlandedWisp(actor); }

// BeginPlay, refused on a mirror, starts the montage on its hands. An adopted twin ran its own.
bool SetUpArirFollower(void* actor, bool adopted) { return adopted || ue_wrap::arir_follower::PlayHandsIdle(actor); }

// The pig beater's class gives it 1800 s of life, and a copy's own clock would end it alone, so the clock is taken off,
// an adopted twin's too; the host sends its end.
bool SetUpPigBeater(void* actor, bool adopted) {
    const bool played = SetUpArirFollower(actor, adopted);
    return ue_wrap::engine::SetActorLifeSpan(actor, 0.f) && played;
}

// The gun stealer's class gives it 600 s of life; a copy's clock is taken off, an adopted twin's too, and the host
// sends its end.
bool SetUpGunStealer(void* actor, bool) { return ue_wrap::engine::SetActorLifeSpan(actor, 0.f); }

// The wisps' landing replay: their landing gate reads a floor the parked movement never updates, so the pose drive
// replays that edge (the landing drive on the grounded edge) once the mirror is marked. A local shy despawn makes
// the host's later EntityDestroy a no-op.
void ArmWispLanding(coop::element::ElementId eid) {
    if (coop::element::Npc* el = NpcMirrors().Get(eid)) {
        el->MarkWispMirror();
    } else {
        // Unreachable after a successful install; a silent miss would be a mirror that never
        // fades in.
        UE_LOGW("npc-sync[client OnSpawn]: wisp mirror eid=%u not retrievable post-install -- "
                "landing drive NOT armed (mirror would stay faded-out)", eid);
    }
}

// The deer's floor: its ReceiveTick turns the mesh's SpringArm by the floor under it (CharacterMovement's
// CurrentFloor), which a parked movement tick never refreshes, so the pose drive asks the engine for it as the mirror
// moves.
void ArmDeerFloor(coop::element::ElementId eid) {
    if (coop::element::Npc* el = NpcMirrors().Get(eid)) {
        el->MarkFloorMirror();
    } else {
        // Unreachable after a successful install; a silent miss would be a mirror whose body keeps the lean of the
        // floor it spawned on.
        UE_LOGW("npc-sync[client OnSpawn]: deer mirror eid=%u not retrievable post-install -- floor refresh NOT armed",
                eid);
    }
}

// Each machine's own sounds, on its own waits, as the game rolls them. An adopted twin's are armed anew.
bool SetUpGray(void* actor, bool) { return ue_wrap::creature_voice::ArmGrayHum(actor); }
bool SetUpScoutBall(void* actor, bool) { return ue_wrap::creature_voice::ArmBallChatter(actor); }

// A Gray's and a scout ball's BeginPlay, tick and moves are refused by name on a client (coop/world/spawn_authority), so
// their brains need no park here; what that BeginPlay showed is their rows', set up once the mirror is installed.
void ArmPresentation(coop::element::ElementId eid) {
    // [dev] creature_present_off, the gray_ball_drill's red arm: the copy stays as the refused BeginPlay left it.
    static const bool s_off = coop::config::ResolveFlag(::coop::config_registry::rows::creature_present_off);
    coop::element::Npc* const el = NpcMirrors().Get(eid);
    void* const actor = el ? el->GetActor() : nullptr;
    const Family* const family = actor && R::IsLive(actor) ? FamilyOfClass(R::ClassOf(actor)) : nullptr;
    const bool all = family && !s_off && Present(*family, actor, /*adopted=*/false);
    UE_LOGI("npc-sync[client OnSpawn]: %ls mirror eid=%u presentation %s", family ? family->cls : L"<no row>", eid,
            all ? "set up" : s_off ? "left out ([dev] red arm)" : "incomplete");
}

}  // namespace

// The install parks every spawned mirror's movement tick (an ACharacter mirror whose movement ticks falls under gravity
// between pose packets) and its actor tick, unless the row keeps that one. The swarm wisp keeps its actor tick: its
// ReceiveTick is per-viewer cosmetics (fade-in, bob, the shy despawn), not AI. Of the coloured ones only the white
// (it turns the taken player's head) and the fire wisp (its bob and its fade at sunrise) need it; the fade timeline
// ticks on its own component. The Octa keeps it for its turn toward the target and
// its charge rings (its decisions are refused by its graph's list); it needs no landing replay, since the mirror spawns
// at the host's current pose and the pose stream carries it down. The deer keeps it for its dissolve (the camera's
// nearness, each viewer's own) and for the lean of its body on the floor; the floor the tick reads is the pose drive's
// to refresh. The following Ariral and its two children keep it for the arms' sway, the gun stealer for its footsteps.
constexpr Family kFamilies[] = {
    // class, graph, allowed, count, replayed, replayedCount, setUp, keepActorTick, onMirror, ownStates, looks,
    // lookCount, meshParent, animClass
    {P::name::NpcClass_Zombie, &kRowZombie, kZombie, std::size(kZombie), nullptr, 0, nullptr, false, nullptr,
     false, kZombieLooks, std::size(kZombieLooks), {}, ue_wrap::zombie::kAnimClass},
    {L"npc_zombie_alienSummoner_C", &kRowSummoner, nullptr, 0, nullptr, 0, nullptr, false, nullptr, false,
     kZombieLooks, std::size(kZombieLooks), {}, ue_wrap::zombie::kAnimClass},
    {L"npc_zombie_corpse_C", &kRowCorpse, nullptr, 0, nullptr, 0, nullptr, false, nullptr, false, kZombieLooks,
     std::size(kZombieLooks), {}, ue_wrap::zombie::kAnimClass},
    {L"npc_zombie_skerfuro_C", &kRowSkerfuro, nullptr, 0, nullptr, 0, nullptr, false, nullptr, false, kZombieLooks,
     std::size(kZombieLooks), {}, ue_wrap::zombie::kAnimClass},
    {P::name::NpcClass_Fossilhound, &kRowHound, kFossilhound, std::size(kFossilhound), nullptr, 0, &SetUpFossilhound,
     false, nullptr, false, kHoundLooks, std::size(kHoundLooks), kHoundMesh, ue_wrap::fossilhound::kAnimClass, true},
    {P::name::NpcClass_ErieLive, &kRowErie, kErie, std::size(kErie), nullptr, 0, &SetUpErie, false, nullptr, false,
     kErieLooks, std::size(kErieLooks), {}, kErieAnimClass, true, true},
    {P::name::NpcClass_Kavotia, &kRowKavotia, kKavotia, std::size(kKavotia), nullptr, 0, nullptr, true, nullptr, false,
     kKavotiaLooks, std::size(kKavotiaLooks), {L"SpringArm"}, L"kavotia_Skeleton_AnimBlueprint_C"},
    {P::name::NpcClass_GeomOcta, &kRowGeomOcta, kGeomOcta, std::size(kGeomOcta), kGeomOctaReplayed,
     std::size(kGeomOctaReplayed), nullptr, true, nullptr, true},
    {P::name::NpcClass_WispW, &kRowWispW, kWispW, std::size(kWispW), kWispWReplayed, std::size(kWispWReplayed), nullptr,
     true, &ArmWispLanding, true},
    {P::name::NpcClass_WispBl, &kRowWispBl, kWispBl, std::size(kWispBl), kWispBlReplayed, std::size(kWispBlReplayed),
     nullptr, false, &ArmWispLanding, true},
    {P::name::NpcClass_WispO, &kRowWispO, kWispOP, std::size(kWispOP), kWispOPReplayed, std::size(kWispOPReplayed),
     nullptr, false, &ArmWispLanding, true},
    {P::name::NpcClass_WispP, &kRowWispP, kWispOP, std::size(kWispOP), kWispOPReplayed, std::size(kWispOPReplayed),
     nullptr, false, &ArmWispLanding, true},
    {P::name::NpcClass_WispG, &kRowWispG, kWispG, std::size(kWispG), kWispGReplayed, std::size(kWispGReplayed), nullptr,
     false, &ArmWispLanding, true},
    {P::name::NpcClass_WispBlu, &kRowWispBlu, kWispBlu, std::size(kWispBlu), nullptr, 0, nullptr, false,
     &ArmWispLanding, true},
    {P::name::NpcClass_WispRed, &kRowWispRed, kWispRed, std::size(kWispRed), nullptr, 0, nullptr, false,
     &ArmWispLanding, true},
    {P::name::NpcClass_WispB, &kRowWispB, kWispB, std::size(kWispB), nullptr, 0, &SetUpWispB, true, &ArmWispLanding,
     true},
    {P::name::NpcClass_Wisp, nullptr, nullptr, 0, nullptr, 0, nullptr, true, &ArmWispLanding, true},
    {P::name::NpcClass_Deer, nullptr, nullptr, 0, nullptr, 0, nullptr, true, &ArmDeerFloor},
    {P::name::NpcClass_Eyer, &kRowEyer, kEyer, std::size(kEyer), nullptr, 0, nullptr, false, nullptr},
    {P::name::NpcClass_Krampus, &kRowKrampus, kKrampus, std::size(kKrampus), nullptr, 0, &SetUpKrampus, false, nullptr,
     false, nullptr, 0, kKrampusMesh},
    {P::name::NpcClass_Funguy, &kRowFunguy, kFunguy, std::size(kFunguy), nullptr, 0, &SetUpFunguy, false, nullptr,
     false, kFunguyLooks, std::size(kFunguyLooks), kFunguyMesh},
    {P::name::NpcClass_GoreSlither, &kRowGoreSlither, kGoreSlither, std::size(kGoreSlither), nullptr, 0,
     &SetUpGoreSlither, true, nullptr, false, nullptr, 0, kGoreSlitherMesh},
    {P::name::NpcClass_Antibreather, &kRowAntibreather, kAntibreather, std::size(kAntibreather), nullptr, 0,
     &SetUpAntibreather, true, nullptr, false, kAntibreatherLooks, std::size(kAntibreatherLooks), kAntibreatherMesh,
     ue_wrap::antibreather::kAnimClass},
    {P::name::NpcClass_ArirFollower, &kRowArirFollower, kArirFollower, std::size(kArirFollower), nullptr, 0,
     &SetUpArirFollower, true, nullptr},
    {P::name::NpcClass_AriralPigBeater, &kRowPigBeater, nullptr, 0, nullptr, 0, &SetUpPigBeater, true, nullptr},
    {P::name::NpcClass_ArirSlapper, &kRowSlapper, nullptr, 0, nullptr, 0, &SetUpArirFollower, true, nullptr},
    {P::name::NpcClass_ArirGunStealer, &kRowGunStealer, kArirGunStealer, std::size(kArirGunStealer), nullptr, 0,
     &SetUpGunStealer, true, nullptr},
    {P::name::NpcClass_Wolfgang, &kRowWolfgang, kWolfgang, std::size(kWolfgang), nullptr, 0, nullptr, true, nullptr},
    {P::name::PropClass_MurderKerfur, &kRowMurderfur, kMurderfur, std::size(kMurderfur), nullptr, 0, &SetUpMurderfur,
     false, nullptr, false, kMurderfurLooks, std::size(kMurderfurLooks)},
    {P::name::NpcClass_GrayTest, nullptr, nullptr, 0, nullptr, 0, &SetUpGray, false, &ArmPresentation, false, nullptr, 0,
     kGrayMesh},
    {P::name::NpcClass_TentacleBall, nullptr, nullptr, 0, nullptr, 0, &SetUpScoutBall, false, &ArmPresentation, false,
     nullptr, 0, kScoutBallMesh, kScoutBallAnimClass},
    // The kerfur Omega, one row per graph of its family. The gamer keeps its actor tick: its own entry runs on it.
    {P::name::NpcClass_KerfurOmega, &kRowOmega, kOmega, std::size(kOmega), nullptr, 0, &coop::npc_mirror_omega::SetUp,
     false, nullptr, false, kOmegaLooks, kOmegaBaseLooks, {}, P::name::AnimBPKerfurRegularClass, false, false,
     &coop::npc_mirror_omega::OnEnd},
    {L"kerfurOmega_mynet_C", &kRowOmegaMynet, kOmegaMynet, std::size(kOmegaMynet), nullptr, 0,
     &coop::npc_mirror_omega::SetUp, false, nullptr, false, kOmegaLooks, kOmegaBaseLooks, {},
     P::name::AnimBPKerfurRegularClass, false, false, &coop::npc_mirror_omega::OnEnd},
    {L"kerfurOmega_asmodena_C", &kRowOmegaAsmodena, kOmegaAsmodena, std::size(kOmegaAsmodena), nullptr, 0,
     &coop::npc_mirror_omega::SetUp, false, nullptr, false, kOmegaLooks, kOmegaBaseLooks, {},
     P::name::AnimBPKerfurRegularClass, false, false, &coop::npc_mirror_omega::OnEnd},
    {L"kerfurOmega_col_C", &kRowOmegaCol, nullptr, 0, nullptr, 0, &coop::npc_mirror_omega::SetUp, false, nullptr, false,
     kOmegaLooks, std::size(kOmegaLooks), {}, P::name::AnimBPKerfurRegularClass, false, false,
     &coop::npc_mirror_omega::OnEnd},
    {L"kerfurOmega_col_gamer_C", &kRowOmegaColGamer, kOmegaColGamer, std::size(kOmegaColGamer), nullptr, 0,
     &coop::npc_mirror_omega::SetUp, true, nullptr, false, kOmegaLooks, std::size(kOmegaLooks), {},
     P::name::AnimBPKerfurRegularClass, false, false, &coop::npc_mirror_omega::OnEnd},
};
static_assert(std::size(kFamilies) == kFamilyCount);

namespace {

constexpr bool LooksFit() {
    for (const Family& f : kFamilies)
        if (f.lookCount > coop::net::kCreatureShowLooks) return false;
    return true;
}
static_assert(LooksFit(), "a family holds more looks than CreatureShow has places for");

}  // namespace

namespace {

// Each row's class name as an engine FName, resolved once (the way creature_event_relay.cpp's IsPerViewer holds its
// classes): a class is told from a row by two integers, never by rendering its name.
R::FName g_names[kFamilyCount];
bool     g_namesResolved = false;
bool     g_unresolvedSaid = false;

bool Same(const R::FName& a, const R::FName& b) {
    return a.ComparisonIndex == b.ComparisonIndex && a.Number == b.Number;
}

bool NamesReady() {
    if (ResolveClassNames()) return true;
    if (!g_unresolvedSaid) {
        g_unresolvedSaid = true;
        UE_LOGW("npc_mirror_brain: the parked class names could not be made -- no class reads as parked");
    }
    return false;
}

}  // namespace

bool ResolveClassNames() {
    if (g_namesResolved) return true;
    for (size_t i = 0; i < kFamilyCount; ++i) {
        g_names[i] = ue_wrap::fname_utils::StringToFName(kFamilies[i].cls);
        if (g_names[i].ComparisonIndex == 0 && g_names[i].Number == 0) return false;
    }
    g_namesResolved = true;
    return true;
}

const Family* FamilyNamed(const wchar_t* className) {
    for (const Family& f : kFamilies)
        if (std::wcscmp(f.cls, className) == 0) return &f;
    return nullptr;
}

bool ChainHasFamily(void* cls, const Family& family) {
    if (!NamesReady()) return false;
    const R::FName& want = g_names[&family - kFamilies];
    int hops = 0;
    for (; cls && hops < 16; cls = R::SuperStructOf(cls), ++hops)
        if (Same(R::NameOf(cls), want)) return true;
    return false;
}

const Family* ParkedFamilyOf(void* cls) {
    if (!cls || !NamesReady()) return nullptr;
    int hops = 0;
    for (; cls && hops < 16; cls = R::SuperStructOf(cls), ++hops) {
        const R::FName& name = R::NameOf(cls);
        for (size_t i = 0; i < kFamilyCount; ++i)
            if (kFamilies[i].graph && Same(name, g_names[i])) return &kFamilies[i];
    }
    return nullptr;
}

bool MeshTurns(void* cls) {
    const Family* family = FamilyOfClass(cls);
    if (!family) family = ParkedFamilyOf(cls);
    return family && family->meshTurns;
}

const Family* FamilyOfClass(void* cls) {
    const R::FName& name = R::NameOf(cls);
    if (!ResolveClassNames()) {
        static bool said = false;
        if (!said) {
            said = true;
            UE_LOGW("npc-sync[client OnSpawn]: the tick table's class names could not be made -- a mirror is told by "
                    "its rendered name");
        }
        for (const Family& f : kFamilies)
            if (R::NameEquals(name, f.cls)) return &f;
        return nullptr;
    }
    for (size_t i = 0; i < kFamilyCount; ++i)
        if (Same(name, g_names[i])) return &kFamilies[i];
    return nullptr;
}

bool Present(const Family& family, void* actor, bool adopted) {
    bool ran = true;
    if (family.meshParent.component)
        ran = ue_wrap::creature_body::AttachMesh(actor, family.meshParent.component, family.meshParent.rules);
    if (family.animClass) ran = ue_wrap::creature_body::KeepAnim(actor, family.animClass) && ran;
    if (family.setUp) ran = family.setUp(actor, adopted) && ran;
    return ran;
}

void ParkMirror(void* actor, coop::element::ElementId eid) {
    // A class with no row of its own takes the nearest parked row up its chain, as the graph watch and the set-up do.
    void* const cls = R::ClassOf(actor);
    const Family* family = FamilyOfClass(cls);
    if (!family) family = ParkedFamilyOf(cls);
    if (family && family->keepActorTick)
        ue_wrap::puppet::DisableMovementTick(actor);
    else
        ue_wrap::puppet::DisableCharacterTicks(actor);
    if (family && family->onMirror) family->onMirror(eid);
    if (family && family->meshTurns)
        if (coop::element::Npc* const el = NpcMirrors().Get(eid)) el->MarkMeshTurns();
}

uint32_t AdoptedKickSkips() { return g_adoptedKickSkips; }

}  // namespace coop::npc_mirror_brain
