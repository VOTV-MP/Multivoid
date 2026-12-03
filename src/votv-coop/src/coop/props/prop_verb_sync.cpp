// coop/props/prop_verb_sync.cpp -- see coop/props/prop_verb_sync.h.
//
// 0.9.0n prop_treasureChest_C: its sphere's begin overlap with a prop_treasureKey_C destroys the key, sets `hasKey` and
// runs upd; actionOptionIndex action 4 opens it (`opened`, its sound and lid timeline) when it has the key and is shut,
// action 7 clears `hasGold`, runs upd and adds 5000 points with a hint. upd shows the gold and the key. The save keeps
// the three. prop_beebox_C: its tick, while it has bees, runs pollinate, which may fertilise a growing plant near it and
// half the time adds one to `honey`; past 100 `full` is set. playerUsedOn with bees in the hand (no bees yet) sets
// `hasBees`; with the empty jar and `full`, it destroys the jar, puts a honey jar in the player's inventory, empties
// `full` and `honey` and spawns a wasp swarm. upd paints it full or not and ticks it while it has bees.

#include "coop/props/prop_verb_sync.h"
#include "ue_wrap/world/world_singleton.h"
#include "coop/player/hit_intent.h"
#include "coop/player/hand_item.h"

#include "coop/element/element.h"
#include "coop/element/registry.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/class_resolve.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/actors/prop_use.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_attach.h"     // RootComponentOf: the flipped prop's body
#include "ue_wrap/engine/hit_result.h"        // ReadField: the spatula's target, as its player's trace holds it
#include "ue_wrap/engine/engine_audio.h"
#include "ue_wrap/engine/engine_component.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/world/economy.h"
#include "ue_wrap/world/votv_lib.h"
#include "ue_wrap/world/world_instances.h"

#include <windows.h>

#include <cmath>
#include <cstdint>
#include <cstring>
#include <iterator>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace coop::prop_verb_sync {
namespace {


namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace sg = ue_wrap::script_gate;
namespace EL = coop::element;
namespace CR = ue_wrap::class_resolve;

// Each listed instance of a class and of its subclasses, through the class list.
void EachOfKind(void* base, ue_wrap::object_index::InstanceFn fn, void* ctx) {
    static void* s_base;
    s_base = base;
    std::vector<void*> classes;
    ue_wrap::object_index::ForEachClass(
        [](void* c, void* cls, void*) {
            if (R::IsDescendantOfAny(cls, &s_base, 1, 16)) static_cast<std::vector<void*>*>(c)->push_back(cls);
        },
        &classes);
    for (void* cls : classes) ue_wrap::object_index::ForEachInstance(cls, fn, ctx);
}

UE_FACT_FN(kRowChestAction, "prop_verb_sync", L"prop_treasureChest_C", L"actionOptionIndex", Declared);
UE_FACT_FN(kRowChestKey, "prop_verb_sync", L"prop_treasureChest_C",
           L"BndEvt__prop_treasureChest_Sphere_K2Node_ComponentBoundEvent_0_ComponentBeginOverlapSignature__DelegateSignature",
           Declared);
UE_FACT_FN(kRowHiveRoll, "prop_verb_sync", L"prop_beebox_C", L"pollinate", Declared);
UE_FACT_FN(kRowHiveUse, "prop_verb_sync", L"prop_beebox_C", L"playerUsedOn", Declared);
UE_FACT_FN(kRowCrateUse, "prop_verb_sync", L"prop_arirContainer_v2_C", L"actionOptionIndex", Declared);
UE_FACT_FN(kRowLampUse, "prop_verb_sync", L"prop_arirLamp_C", L"actionOptionIndex", Declared);
UE_FACT_FN(kRowRuneUse, "prop_verb_sync", L"prop_rune_C", L"actionOptionIndex", Declared);
UE_FACT_FN(kRowObeliskWalk, "prop_verb_sync", L"prop_obelisk_C",
           L"BndEvt__obelisk_walk_K2Node_ComponentBoundEvent_0_ComponentBeginOverlapSignature__DelegateSignature", Declared);
UE_FACT_FN(kRowObeliskHook, "prop_verb_sync", L"prop_obelisk_C", L"hookTension", Declared);
UE_FACT_FN(kRowVaccineUse, "prop_verb_sync", L"prop_vaccine_C", L"actionOptionIndex", Declared);
UE_FACT_FN(kRowVaccineRmb, "prop_verb_sync", L"prop_vaccine_C", L"playerHandUse_RMB", Declared);
UE_FACT_FN(kRowSkyUse, "prop_verb_sync", L"prop_skypiece_C", L"actionOptionIndex", Declared);
UE_FACT_FN(kRowToyUse, "prop_verb_sync", L"prop_watoy_C", L"actionOptionIndex", Declared);
UE_FACT_FN(kRowSauceTick, "prop_verb_sync", L"prop_sauce_C", L"ReceiveTick", Declared);
UE_FACT_FN(kRowDucGraph, "prop_verb_sync", L"prop_duc_C", L"ExecuteUbergraph_prop_duc", Declared);
UE_FACT_FN(kRowDucTick, "prop_verb_sync", L"prop_duc_C", L"ReceiveTick", Declared);
UE_FACT_FN(kRowDucUse, "prop_verb_sync", L"prop_duc_C", L"actionOptionIndex", Declared);
UE_FACT_FN(kRowLlamaCheck, "prop_verb_sync", L"prop_llama_C", L"checkJump", Declared);
UE_FACT_FN(kRowDreamIn, "prop_verb_sync", L"prop_dreamplush_C",
           L"BndEvt__prop_dreamplush_dreamrad_K2Node_ComponentBoundEvent_0_ComponentBeginOverlapSignature__DelegateSignature",
           Declared);
UE_FACT_FN(kRowDreamOut, "prop_verb_sync", L"prop_dreamplush_C",
           L"BndEvt__prop_dreamplush_dreamrad_K2Node_ComponentBoundEvent_1_ComponentEndOverlapSignature__DelegateSignature",
           Declared);
UE_FACT_FN(kRowDreamFire, "prop_verb_sync", L"prop_dreamplush_C", L"fireDamage", Declared);
UE_FACT_FN(kRowDreamWater, "prop_verb_sync", L"prop_dreamplush_C", L"enteredTheWater", Declared);
UE_FACT_FN(kRowMotionSense, "prop_verb_sync", L"prop_motionLight_C", L"Overlap", Declared);
UE_FACT_FN(kRowArgmUse, "prop_verb_sync", L"prop_argm_C", L"actionOptionIndex", Declared);
UE_FACT_FN(kRowRadHit, "prop_verb_sync", L"prop_radArgem_C",
           L"BndEvt__StaticMesh_K2Node_ComponentBoundEvent_0_ComponentHitSignature__DelegateSignature", Declared);
UE_FACT_FN(kRowUnwiseHit, "prop_verb_sync", L"prop_unwiseArir_C",
           L"BndEvt__StaticMesh_K2Node_ComponentBoundEvent_0_ComponentHitSignature__DelegateSignature", Declared);
UE_FACT_FN(kRowPotDirt, "prop_verb_sync", L"prop_emptyFillablePot_C",
           L"BndEvt__prop_emptyFillablePot_dirtCollide_K2Node_ComponentBoundEvent_0_ComponentBeginOverlapSignature__DelegateSignature",
           Declared);
UE_FACT_FN(kRowPotBroken, "prop_verb_sync", L"prop_emptyFillablePot_C", L"broken", Declared);
UE_FACT_FN(kRowPotFire, "prop_verb_sync", L"prop_emptyFillablePot_C", L"broken_fire", Declared);
UE_FACT_FN(kRowKnifeUpd, "prop_verb_sync", L"prop_ritualKnife_C", L"upd", Declared);
UE_FACT_FN(kRowAltarCheck, "prop_verb_sync", L"altar_C", L"check", Declared);
UE_FACT_FN(kRowFurSlot1, "prop_verb_sync", L"prop_furfurPAltar_C",
           L"BndEvt__prop_furfurPaltar_1_K2Node_ComponentBoundEvent_0_ComponentBeginOverlapSignature__DelegateSignature",
           Declared);
UE_FACT_FN(kRowFurSlot2, "prop_verb_sync", L"prop_furfurPAltar_C",
           L"BndEvt__prop_furfurPaltar_2_K2Node_ComponentBoundEvent_1_ComponentBeginOverlapSignature__DelegateSignature",
           Declared);
UE_FACT_FN(kRowFurTick, "prop_verb_sync", L"prop_furfurPAltar_C", L"ReceiveTick", Declared);
// prop_pizza_C: actionOptionIndex action 10 or 11 flips `open` and plays its box's
// lid (whose notify sets `opened`); action 4, while `opened`, feeds the player, takes one from `health` (its slices),
// runs updSlices and, at none left, pizzaEaten. The save keeps `open` and `health`; loadData replays openAnim. A food's
// `slice` (the kitchen knife's left use calls it through int_objects) spawns what it cuts into (a raw steak's patties, a
// carrot's pieces) and destroys the food: declared by prop_cookingFood_C, the raw steak, the carrot, the fish, the cheese
// wedge, both cooked potatoes and the blood gib. prop_spatula_C: its right use, on a blocking hit, adds (0, 0, 300) cm/s to
// the hit component's velocity and its player's facing times 300 deg/s to its spin: a flip of what it hits.
UE_FACT_FN(kRowPizzaAction, "prop_verb_sync", L"prop_pizza_C", L"actionOptionIndex", Declared);
UE_FACT_FN(kRowSliceFood, "prop_verb_sync", L"prop_cookingFood_C", L"slice", Declared);
UE_FACT_FN(kRowSliceSteak, "prop_verb_sync", L"prop_cookingFood_rawSteak_C", L"slice", Declared);
UE_FACT_FN(kRowSliceCarrot, "prop_verb_sync", L"prop_carrot_C", L"slice", Declared);
UE_FACT_FN(kRowSliceFish, "prop_verb_sync", L"prop_fish_C", L"slice", Declared);
UE_FACT_FN(kRowSliceCheese, "prop_verb_sync", L"prop_food_cheese_c_C", L"slice", Declared);
UE_FACT_FN(kRowSlicePotato, "prop_verb_sync", L"prop_food_potatoCooked_C", L"slice", Declared);
UE_FACT_FN(kRowSlicePotatoH, "prop_verb_sync", L"prop_food_potatoCooked_h_C", L"slice", Declared);
UE_FACT_FN(kRowSliceGib, "prop_verb_sync", L"prop_bloodGib_C", L"slice", Declared);
UE_FACT_FN(kRowSpatulaFlip, "prop_verb_sync", L"prop_spatula_C", L"playerHandUse_RMB", Declared);
// prop_vidcamTripod_C: its turns (ActionName rotX+/-, rotY+/-, rotZ+/-, and the wheel while it is used) step `angle_x`, `angle_y`
// and `angle_z` and run setAngle, which clamps them (x to 45, y to 90, z round 360) and turns its `axis`, its camcorder with it.
UE_FACT_FN(kRowTripodAngle, "prop_verb_sync", L"prop_vidcamTripod_C", L"setAngle", Declared);
// prop_toiletPaperRoll_C: a poo striking it (its own hit event) destroys both and spawns an explosion; each copy struck its own
// poo, and a client's explosion is dissolved. Only the host's strike runs: its explosion and both ends reach every player.
// A banana's `eaten` spawns its husk (prop_bananaHusk_C) where it was; a food box's spawns the empty box (prop_C, `g_foodbox`).
// Neither calls its parent's. It runs on the eater's machine: a client's leftover is the host's to make.
// prop_compostBucket_C: its freezed (each tick of the open container it is) eats the food inside by volume and builds `level` 0..5;
// every copy ate its own and built its own. Only the host's runs: the foods' ends cross and the sweep names the level.
UE_FACT_FN(kRowCompostFreeze, "prop_verb_sync", L"prop_compostBucket_C", L"freezed", Declared);
// prop_varg_C: lit, its song's end names it `coal` (and its init the coal's look); water names it `varg` again. Each
// copy changed its own. Only the host's change runs: the sweep names it. prop_shitlog_C (the Tio): each hit counts, and
// past 50 it gives a gift (6 a day). A client's own hit is asked of the host, whose copy counts it and gives the gift.
UE_FACT_FN(kRowVargCoal, "prop_verb_sync", L"prop_varg_C",
           L"BndEvt__prop_varg_joleMonkeMode_K2Node_ComponentBoundEvent_0_OnAudioFinished__DelegateSignature", Declared);
UE_FACT_FN(kRowVargWater, "prop_verb_sync", L"prop_varg_C", L"enteredTheWater", Declared);
UE_FACT_FN(kRowTioHit, "prop_verb_sync", L"prop_shitlog_C", L"addDamage", Declared);
// prop_goose_C: broken, it mints 100 Rufus (rufus_C, AI characters) in a ring around it. A client's break is asked of the host,
// whose copy runs its own `broken`; the host's Rufus are NPC mirrors on every peer (coop/creatures/npc_world_enum's source row).
UE_FACT_FN(kRowGooseBroken, "prop_verb_sync", L"prop_goose_C", L"broken", Declared);
// prop_dirtyjar_C: in water it replaces itself with a clean jar (replaceProp). Every copy entered the water, so each client made
// a jar of its own; a client refuses it and the host's clean jar and the dirty one's end cross.
UE_FACT_FN(kRowJarWater, "prop_verb_sync", L"prop_dirtyjar_C", L"enteredTheWater", Declared);
// prop_arg2_C: a shrimp's hit feeds it (a `shrimp_e`, its `size` up, at past 25 an egg). Whichever copy the shrimp struck ran
// it, so a client's copy fed alone; a client refuses the hit and the sweep names `size` (its own `upd`).
// prop_safe_C: cracked (its door's checkPass) or hacked, it unlocks and `opened` spawns its `objects` where it stands. A client's
// is asked of the host, whose copy unlocks and opens once; the loot is the host's births.
UE_FACT_FN(kRowSafeOpened, "prop_verb_sync", L"prop_safe_C", L"opened", Declared);
// prop_popcorn_C: a running microwave's wave pops it on every copy, a roll each. A client refuses it: the host's pops.
UE_FACT_FN(kRowPopcorn, "prop_verb_sync", L"prop_popcorn_C", L"microwave", Declared);
// prop_timeclock_C: its right use slows or speeds the whole world (setGlobalTimeDilation) on the user's machine alone.
UE_FACT_FN(kRowTimeclock, "prop_verb_sync", L"prop_timeclock_C", L"playerHandUse_RMB", Declared);
// prop_pumpkinpie_C and prop_food_shrimp_C: a take hands a slice or drops a shrimp and counts one off (`piecesLeft`,
// `shrimps`). A client's take runs here and its count's fall is asked of the host (op 26); the sweep names the count.
UE_FACT_FN(kRowPieTake, "prop_verb_sync", L"prop_pumpkinpie_C", L"actionOptionIndex", Declared);
UE_FACT_FN(kRowShrimpTake, "prop_verb_sync", L"prop_food_shrimp_C", L"actionOptionIndex", Declared);
// prop_lambert_C: its `healing` heals this machine's own player whenever any pawn stands within 250 cm, a puppet too, so a
// player anywhere healed while another stood at it. Every machine runs it only while its own player is there.
UE_FACT_FN(kRowLambertHeal, "prop_verb_sync", L"prop_lambert_C", L"healing", Declared);
// prop_igp_C and prop_gravgun_C: a running microwave's wave sets the one off and charges the other into a soft physgun on every
// copy; a client refuses both, so the host's blast or conversion is the one that crosses.
UE_FACT_FN(kRowIgpMicrowave, "prop_verb_sync", L"prop_igp_C", L"microwave", Declared);
UE_FACT_FN(kRowGravgunCharge, "prop_verb_sync", L"prop_gravgun_C", L"microwaveElec", Declared);
// prop_physgun_soft_C: its tick counts its time and at the end turns it into a gravity gun; a microwave's charge does too. A
// shared copy ran both on every machine (each made its own gravity gun); a client refuses them on its world copy (a copy in
// its own hand is its holder's).
UE_FACT_FN(kRowSoftTick, "prop_verb_sync", L"prop_physgun_soft_C", L"ReceiveTick", Declared);
UE_FACT_FN(kRowSoftCharge, "prop_verb_sync", L"prop_physgun_soft_C", L"microwaveElec", Declared);
// prop_firetankGastank_C: a gas can held to it is filled from its `fuel`. A client's fill runs here (the can is its hand's)
// and the fuel it took is asked of the host (op 29); the sweep names the tank's fuel.
UE_FACT_FN(kRowGastankUse, "prop_verb_sync", L"prop_firetankGastank_C", L"playerUsedOn", Declared);
// prop_cookinator_C: its shot cooks the cooking food it hits (its `fired`, the food's cookItem: the raw food's end and the
// cooked one's birth). A client's shot is refused here and its target asked of the host (op 30), whose cook crosses.
UE_FACT_FN(kRowCookinatorFired, "prop_verb_sync", L"prop_cookinator_C", L"fired", Declared);
// prop_arirGamerYogur_C: its first action 4 opens it (`open`, and a rolled `cap`), each later one is an eat that spends
// one of its `uses`. A client's open is asked (op 33, with its cap) and its fall of the count as a pie's slice is (op 26);
// the sweep names all three (kind 38), redrawn by its own `set`.
UE_FACT_FN(kRowYogurtEat, "prop_verb_sync", L"prop_arirGamerYogur_C", L"actionOptionIndex", Declared);
// prop_librarian_C: a light (its attemptIgnite) burns it four to five minutes (`lig`, `secs`). A client's light is asked of
// the host (op 31), and the sweep names whether it burns (kind 37), redrawn by its own `upd`.
UE_FACT_FN(kRowLibrarianIgnite, "prop_verb_sync", L"prop_librarian_C", L"attemptIgnite", Declared);
// ATV_C::alarm: the car keys' locator (its beeps and lights). A client's is asked of the host (op 32), which sounds its car
// and has every peer sound its own (EventCue 144).
UE_FACT_FN(kRowCarAlarm, "prop_verb_sync", L"ATV_C", L"alarm", Declared);
// prop_zerogun_C and prop_arirDisint_C: each shot adds a component to the physics prop it hits (comp_zerog_C, ten seconds
// of floating; comp_disintegrate_C, its dissolve along the shooter's forward and its end). On a client that ran on a copy the
// host's pose overwrote. A client's own component on a shared prop is removed and asked of the host (ops 34, 35), which adds
// it to its copy: the float and the end cross as the host's pose and destroy.
UE_FACT_FN(kRowZerogunShot, "prop_verb_sync", L"prop_zerogun_C", L"playerHandUse_LMB", Declared);
UE_FACT_FN(kRowDisintShot, "prop_verb_sync", L"prop_arirDisint_C", L"shoot", Declared);
// prop_discBox_C: a box of USB sticks, its `discs` a list of their kinds (at most 20), drawn by its own `gen`. Action 7 takes
// the last into the hand (the stick crosses as the player's birth); a held stick used on it goes in. A client's take and put
// run on its copy and are asked of the host (ops 36, 37); the sweep names the list (kind 39).
UE_FACT_FN(kRowDiscTake, "prop_verb_sync", L"prop_discBox_C", L"actionOptionIndex", Declared);
UE_FACT_FN(kRowDiscPut, "prop_verb_sync", L"prop_discBox_C", L"playerUsedOn", Declared);
// prop_easteregg_bunnyOwn_C: its last bite (`eaten`) starts the easter bunny's anger, a bunnySpawner_C, if none runs. A
// client's last bite is the eater's own, so its `eaten` is refused there and asked of the host (op 38), whose spawner mints
// the angry bunny every peer mirrors.
UE_FACT_FN(kRowBunnyEggEaten, "prop_verb_sync", L"prop_easteregg_bunnyOwn_C", L"eaten", Declared);
// prop_boarGray_C: its tick drives it at its machine's own camera and its sphere's touch punches any player; every copy ran
// both. A client refuses them: the host's boar moves (its pose crosses) and hits.
UE_FACT_FN(kRowBoarTick, "prop_verb_sync", L"prop_boarGray_C", L"ReceiveTick", Declared);
UE_FACT_FN(kRowBoarTouch, "prop_verb_sync", L"prop_boarGray_C",
           L"BndEvt__prop_boarGray_Sphere_K2Node_ComponentBoundEvent_0_ComponentBeginOverlapSignature__DelegateSignature", Declared);
// prop_spookyPumpkin_C: its take (action 4) counts a pumpkin on the gamemode's Halloween master and ends it. A client's is asked
// of the host (op 28), whose copy runs it with the asker's body.
UE_FACT_FN(kRowPumpkinTake, "prop_verb_sync", L"prop_spookyPumpkin_C", L"actionOptionIndex", Declared);
UE_FACT_FN(kRowArg2Hit, "prop_verb_sync", L"prop_arg2_C",
           L"BndEvt__StaticMesh_K2Node_ComponentBoundEvent_0_ComponentHitSignature__DelegateSignature", Declared);
UE_FACT_FN(kRowBananaEaten, "prop_verb_sync", L"prop_food_banana_C", L"eaten", Declared);
UE_FACT_FN(kRowFoodBoxEaten, "prop_verb_sync", L"prop_foodBox_C", L"eaten", Declared);
UE_FACT_FN(kRowRollHit, "prop_verb_sync", L"prop_toiletPaperRoll_C",
           L"BndEvt__prop_poo_physicsImpact_K2Node_ComponentBoundEvent_1_hitEvent__DelegateSignature", Declared);
constexpr int kTagChestAction = 0x50565301, kTagChestKey = 0x50565302, kTagHiveRoll = 0x50565303,
              kTagHiveUse = 0x50565304;   // 'PVS'
constexpr const wchar_t* kChest = L"prop_treasureChest_C";
constexpr const wchar_t* kHive = L"prop_beebox_C";
constexpr const wchar_t* kNest = L"prop_waspnest_C";
constexpr const wchar_t* kCrate = L"prop_arirContainer_v2_C";
constexpr int kTagCrateUse = 0x50565305, kTagLampUse = 0x50565306, kTagRuneUse = 0x50565307;
constexpr const wchar_t* kLamp = L"prop_arirLamp_C";
constexpr const wchar_t* kRune = L"prop_rune_C";
constexpr const wchar_t* kDodec = L"prop_dodec_C";
constexpr int kTagObeliskWalk = 0x50565308, kTagObeliskHook = 0x50565309, kTagVaccineUse = 0x5056530A,
              kTagVaccineRmb = 0x5056530B, kTagSkyUse = 0x5056530C, kTagToyUse = 0x5056530D, kTagSauceTick = 0x5056530E;
constexpr const wchar_t* kObelisk = L"prop_obelisk_C";
constexpr const wchar_t* kVaccine = L"prop_vaccine_C";
constexpr const wchar_t* kSky = L"prop_skypiece_C";
constexpr const wchar_t* kToy = L"prop_watoy_C";
constexpr const wchar_t* kSauce = L"prop_sauce_C";
constexpr int kTagDucGraph = 0x5056530F, kTagDucTick = 0x50565310, kTagDucUse = 0x50565311, kTagLlamaCheck = 0x50565312,
              kTagDreamIn = 0x50565313, kTagDreamOut = 0x50565314, kTagDreamFire = 0x50565315, kTagDreamWater = 0x50565316,
              kTagMotionSense = 0x50565317;
constexpr const wchar_t* kDuc = L"prop_duc_C";
constexpr const wchar_t* kLlama = L"prop_llama_C";
constexpr const wchar_t* kDream = L"prop_dreamplush_C";
constexpr const wchar_t* kMotion = L"prop_motionLight_C";
constexpr int kTagArgmUse = 0x50565318, kTagRadHit = 0x50565319, kTagUnwiseHit = 0x5056531A, kTagPotDirt = 0x5056531B,
              kTagPotBroken = 0x5056531C, kTagPotFire = 0x5056531D;
constexpr const wchar_t* kArgm = L"prop_argm_C";
constexpr const wchar_t* kRad = L"prop_radArgem_C";
constexpr const wchar_t* kUnwise = L"prop_unwiseArir_C";
constexpr int kTagKnifeUpd = 0x5056531E, kTagAltarCheck = 0x5056531F, kTagFurSlot1 = 0x50565320, kTagFurSlot2 = 0x50565321,
              kTagFurTick = 0x50565322, kTagPizzaAction = 0x50565323;
// One tag per class whose `slice` is watched, kTagSlice up to kTagSlice + 7.
constexpr int kTagSlice = 0x50565324, kTagSpatulaFlip = 0x5056532C, kTagTripodAngle = 0x5056532D, kTagRollHit = 0x5056532E, kTagBananaEaten = 0x5056532F, kTagFoodBoxEaten = 0x50565330, kTagCompostFreeze = 0x50565331,
              kTagVargCoal = 0x50565332, kTagVargWater = 0x50565333, kTagTioHit = 0x50565334, kTagGooseBroken = 0x50565335, kTagJarWater = 0x50565336, kTagArg2Hit = 0x50565337, kTagSafeOpened = 0x50565338, kTagPopcorn = 0x50565339, kTagTimeclock = 0x5056533A,
              kTagPieTake = 0x5056533B, kTagShrimpTake = 0x5056533C, kTagLambertHeal = 0x5056533D, kTagIgpMicrowave = 0x5056533E,
              kTagGravgunCharge = 0x5056533F, kTagBoarTick = 0x50565340, kTagBoarTouch = 0x50565341, kTagPumpkinTake = 0x50565342,
              kTagSoftTick = 0x50565343, kTagSoftCharge = 0x50565344, kTagGastankUse = 0x50565345, kTagCookinator = 0x50565346, kTagYogurtEat = 0x50565347,
              kTagLibrarianIgnite = 0x50565348, kTagCarAlarm = 0x50565349, kTagZerogun = 0x5056534A,
              kTagDisint = 0x5056534B, kTagDiscTake = 0x5056534C, kTagDiscPut = 0x5056534D,
              kTagBunnyEgg = 0x5056534E;
constexpr const wchar_t* kKnife = L"prop_ritualKnife_C";
constexpr const wchar_t* kFur = L"prop_furfurPAltar_C";
constexpr const wchar_t* kPizza = L"prop_pizza_C";
// A scuba mask's tank: `fuel` 0 or more while it holds one, -1 without; init shows the mask with or without it. A tank used
// on it (coop/props/prop_act_usedon) or taken off fills or empties it on the host, and the sweep names it.
constexpr const wchar_t* kScuba = L"prop_equipment_scuba_C";
constexpr const wchar_t* kTripod = L"prop_vidcamTripod_C";
// A brick stack's `bricks` and a toilet roll's `sheets`, which the host action family (coop/props/prop_act_hostact) counts.
constexpr const wchar_t* kStack = L"prop_container_brickstack_C";
constexpr const wchar_t* kRoll = L"prop_toiletPaperRoll_C";
constexpr const wchar_t* kCompost = L"prop_compostBucket_C";
constexpr const wchar_t* kVarg = L"prop_varg_C";
constexpr const wchar_t* kWire = L"prop_copperwire_C";
constexpr const wchar_t* kTio = L"prop_shitlog_C";
constexpr const wchar_t* kGoose = L"prop_goose_C";
constexpr const wchar_t* kArg2 = L"prop_arg2_C";
constexpr const wchar_t* kSafe = L"prop_safe_C";
constexpr const wchar_t* kSwitch = L"prop_wireComponent_switch_C";
constexpr const wchar_t* kOilLamp = L"prop_lamp_C";
constexpr const wchar_t* kGastank = L"prop_firetankGastank_C";
constexpr const wchar_t* kClock = L"prop_tableclock_C";
constexpr const wchar_t* kPumpkin = L"prop_spookyPumpkin_C";
constexpr const wchar_t* kPie = L"prop_pumpkinpie_C";
constexpr const wchar_t* kShrimp = L"prop_food_shrimp_C";
constexpr const wchar_t* kYogurt = L"prop_arirGamerYogur_C";
constexpr const wchar_t* kLibrarian = L"prop_librarian_C";
constexpr const wchar_t* kDiscBox = L"prop_discBox_C";
constexpr int32_t kMaxDiscs = 20;

// A disc box's `discs` (a TArray of int32 kinds).
struct IntArr {
    int32_t* data;
    int32_t num;
    int32_t max;
};
IntArr* Discs(void* o) {
    const int32_t off = o ? R::FindPropertyOffset(R::ClassOf(o), L"discs") : -1;
    return off >= 0 ? reinterpret_cast<IntArr*>(static_cast<char*>(o) + off) : nullptr;
}
// Its list as `n` kinds; a list that outgrows its buffer takes a new one of 20 (the old is left, as a rewrite of a save
// record leaves its buffers).
bool SetDiscs(void* o, const int32_t* kinds, int32_t n) {
    IntArr* const a = Discs(o);
    if (!a || n < 0 || n > kMaxDiscs) return false;
    if (n > a->max || !a->data) {
        auto* const buf = static_cast<int32_t*>(R::EngineAlloc(sizeof(int32_t) * kMaxDiscs, alignof(int32_t)));
        if (!buf) return false;
        for (int32_t i = 0; i < a->num && i < kMaxDiscs; ++i) buf[i] = a->data[i];
        a->data = buf;
        a->max = kMaxDiscs;
    }
    for (int32_t i = 0; i < n; ++i) a->data[i] = kinds[i];
    a->num = n;
    return true;
}
// The list in base 3 (each kind 0..2; 3^20 fits 32 bits), its count apart.
uint32_t PackDiscs(const IntArr* a) {
    uint32_t v = 0;
    for (int32_t i = (a ? a->num : 0) - 1; i >= 0; --i) v = v * 3u + static_cast<uint32_t>(a->data[i] < 0 ? 0 : a->data[i] > 2 ? 2 : a->data[i]);
    return v;
}
// The count a counted prop keeps.
const wchar_t* CountField(void* o);
// A table clock's alarm, packed as the wire carries it, and written back.
uint32_t PackClock(void* o);
void WriteClock(void* o, uint32_t v);
// The classes that declare a `slice` of their own; a class beneath one runs its parent's.
constexpr const wchar_t* kSliceable[] = {L"prop_cookingFood_C", L"prop_carrot_C", L"prop_fish_C", L"prop_food_cheese_c_C",
                                         L"prop_food_potatoCooked_C", L"prop_bloodGib_C"};
constexpr float kKnifeReachCm = 1000.f;
constexpr float kAltarReachCm = 3000.f;   // a rune altar a client's knife checks lies this near its player
constexpr const wchar_t* kPot = L"prop_emptyFillablePot_C";   // and its two smaller kinds, which add no script of theirs
constexpr uint8_t kOpOpen = 1, kOpGold = 2, kOpBees = 3, kOpHoney = 4, kOpAlarm = 5, kOpLamp = 6, kOpRune = 7,
                  kOpWake = 8, kOpPull = 9, kOpVaccine = 10, kOpSky = 11, kOpToy = 12, kOpQuack = 13, kOpArgm = 14, kOpBloody = 15, kOpAltar = 16, kOpLid = 17, kOpBite = 18, kOpSlice = 19, kOpFlip = 20, kOpTurn = 21, kOpLeftover = 22, kOpTioHit = 23, kOpGooseBreak = 24, kOpSafeOpen = 25, kOpCountDown = 26, kOpClock = 27, kOpPumpkin = 28, kOpDrain = 29, kOpCook = 30, kOpLibrarian = 31, kOpCarAlarm = 32, kOpYogurtOpen = 33, kOpZeroG = 34, kOpDisint = 35, kOpDiscTake = 36, kOpDiscPut = 37, kOpBunnyEgg = 38;
constexpr uint8_t kKindChest = 1, kKindHive = 2, kKindNest = 3, kKindCrate = 4, kKindLamp = 5, kKindRune = 6, kKindDodec = 7,
                  kKindObelisk = 8, kKindVaccine = 9, kKindSky = 10, kKindToy = 11, kKindSauce = 12, kKindDuc = 13,
                  kKindLlama = 14, kKindDream = 15, kKindMotion = 16, kKindArgm = 17, kKindRad = 18, kKindUnwise = 19,
                  kKindPot = 20, kKindKnife = 21, kKindFur = 22, kKindPizza = 23, kKindScuba = 24, kKindTripod = 25, kKindStack = 26, kKindRoll = 27, kKindCompost = 28, kKindVarg = 29, kKindWire = 30, kKindArg2 = 31, kKindSwitch = 32, kKindCount = 33, kKindLampFuel = 34, kKindClock = 35, kKindTankFuel = 36, kKindLibrarian = 37, kKindYogurt = 38, kKindDiscs = 39;
constexpr float kSlapCm = 200.f;   // an unwise arir's slap reaches a body this near
constexpr float kPullTension = 350.f;   // a hook's pull past this frees an obelisk
constexpr float kObeliskReachCm = 1500.f;
constexpr uint64_t kAlarmMs = 10000;   // an arir crate's alarm sounds this long
constexpr int32_t kGoldPoints = 5000;
constexpr float kReachCm = 400.f;
constexpr uint64_t kGapMs = 300, kSweepMs = 250;

N::Session* g_session = nullptr;
bool g_watched = false, g_settled = false;
uint64_t g_lastAt[N::kMaxPeers] = {};
bool g_ready[N::kMaxPeers] = {};
uint64_t g_nextSweep = 0;
std::unordered_map<uint32_t, uint64_t> g_told;   // HOST: prop eid -> its state as the clients were last told
bool g_hiveBees = false, g_hiveFull = false;      // CLIENT: the hive's state before its own use
uint32_t g_asked = 0, g_taken = 0, g_refused = 0, g_states = 0, g_applied = 0, g_rollsRefused = 0, g_keysRefused = 0;
std::unordered_set<uint32_t> g_loose;              // HOST: obelisks a hook freed
std::unordered_map<uint32_t, uint8_t> g_shots;     // HOST: a sky piece's captures, a duck's quacks; CLIENT: as last shown
std::unordered_map<uint32_t, bool> g_quacking;     // HOST: each duck's quack as the last sweep saw it
std::unordered_map<uint32_t, int32_t> g_slaps;     // HOST: an unwise arir's slaps; CLIENT: as last shown
uint8_t g_toldKind[32] = {}, g_tookKind[32] = {};   // each kind's first few states are logged
struct Flash { void* altar; uint64_t until; };
std::vector<Flash> g_flashes;                       // CLIENT: a woken furfur altar's light, while it shows
std::unordered_set<uint32_t> g_bloodAsked;          // CLIENT: knives whose blood it told the host
int32_t g_unwiseBefore = 0;                         // HOST: an unwise arir's `i` before the hit it is running
std::unordered_set<uint32_t> g_pullAsked;          // CLIENT: obelisks whose pull it asked of the host
uint32_t g_pours = 0, g_walksRefused = 0, g_hopsRefused = 0, g_dreamsRefused = 0;

bool IsHost() { return g_session && g_session->running() && g_session->role() == N::Role::Host; }
bool IsClient() { return g_session && g_session->running() && g_session->role() == N::Role::Client; }
// A class of this lane, or one of its subclasses: the store's pizzas, the runes, the Arir and argem kinds and the bee nest
// are data-only children whose verbs are their parent's, so they are the parent's here too.
bool IsKind(void* o, const wchar_t* cls);
bool IsClass(void* o, const wchar_t* cls) { return IsKind(o, cls); }

bool IsKind(void* o, const wchar_t* cls) {
    if (!o || !R::IsLive(o)) return false;
    for (void* c = R::ClassOf(o); c; c = R::SuperStructOf(c))
        if (R::NameEquals(R::NameOf(c), cls)) return true;
    return false;
}

bool* Bool(void* o, const wchar_t* name) {
    const int32_t off = o ? R::FindPropertyOffset(R::ClassOf(o), name) : -1;
    return off >= 0 ? reinterpret_cast<bool*>(static_cast<char*>(o) + off) : nullptr;
}
int32_t* Int(void* o, const wchar_t* name) {
    const int32_t off = o ? R::FindPropertyOffset(R::ClassOf(o), name) : -1;
    return off >= 0 ? reinterpret_cast<int32_t*>(static_cast<char*>(o) + off) : nullptr;
}
float* Float(void* o, const wchar_t* name) {
    const int32_t off = o ? R::FindPropertyOffset(R::ClassOf(o), name) : -1;
    return off >= 0 ? reinterpret_cast<float*>(static_cast<char*>(o) + off) : nullptr;
}
bool Get(void* o, const wchar_t* name) {
    const bool* const b = Bool(o, name);
    return b && *b;
}
uint8_t* Byte(void* o, const wchar_t* name) {
    const int32_t off = o ? R::FindPropertyOffset(R::ClassOf(o), name) : -1;
    return off >= 0 ? reinterpret_cast<uint8_t*>(static_cast<char*>(o) + off) : nullptr;
}
void Upd(void* o) {
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(o), L"upd"));
    if (f.valid()) ue_wrap::Call(o, f);
}

// The prop's row name (prop_C::name) is `want`.
bool PropNameIs(void* o, const wchar_t* want) {
    static R::InstanceOffset s_name(L"name");
    const int32_t off = o ? s_name.Of(o) : -1;
    return off >= 0 && R::ToString(*reinterpret_cast<const R::FName*>(static_cast<const char*>(o) + off)) == want;
}

void* Comp(void* o, const wchar_t* name) {
    const int32_t off = o ? R::FindPropertyOffset(R::ClassOf(o), name) : -1;
    void* const c = off >= 0 ? *reinterpret_cast<void**>(static_cast<char*>(o) + off) : nullptr;
    return c && R::IsLive(c) ? c : nullptr;
}
bool CompActive(void* o, const wchar_t* name) {
    void* const c = Comp(o, name);
    ue_wrap::ParamFrame f(c ? R::FindDispatchFunctionCached(R::ClassOf(c), L"IsActive") : nullptr);
    return f.valid() && ue_wrap::Call(c, f) && f.Get<bool>(L"ReturnValue");
}
bool CompVisible(void* o, const wchar_t* name) {
    void* const c = Comp(o, name);
    ue_wrap::ParamFrame f(c ? R::FindDispatchFunctionCached(R::ClassOf(c), L"IsVisible") : nullptr);
    return f.valid() && ue_wrap::Call(c, f) && f.Get<bool>(L"ReturnValue");
}
void SetVisible(void* o, const wchar_t* name, bool v) {
    void* const c = Comp(o, name);
    ue_wrap::ParamFrame f(c ? R::FindDispatchFunctionCached(R::ClassOf(c), L"SetVisibility") : nullptr);
    if (f.valid() && f.Set<bool>(L"bNewVisibility", v) && f.Set<bool>(L"bPropagateToChildren", true)) ue_wrap::Call(c, f);
}
void Run0(void* o, const wchar_t* fn) {
    ue_wrap::ParamFrame f(o ? R::FindDispatchFunctionCached(R::ClassOf(o), fn) : nullptr);
    if (f.valid()) ue_wrap::Call(o, f);
}
uint32_t EidOf(void* o) {
    const EL::ElementId eid = EL::Registry::Get().EidForActor(o);
    return eid == EL::kInvalidId ? 0u : static_cast<uint32_t>(eid);
}

// A tripod's three angles in 24 bits: x + 45 in 7, y + 90 in 8, z in 9; false when one is outside the game's clamp.
bool PackAngles(void* tripod, uint32_t& out) {
    const int32_t* const x = Int(tripod, L"angle_x");
    const int32_t* const y = Int(tripod, L"angle_y");
    const int32_t* const z = Int(tripod, L"angle_z");
    if (!x || !y || !z || *x < -45 || *x > 45 || *y < -90 || *y > 90 || *z < 0 || *z >= 360) return false;
    out = static_cast<uint32_t>(*x + 45) | (static_cast<uint32_t>(*y + 90) << 7) | (static_cast<uint32_t>(*z) << 15);
    return true;
}
bool UnpackAngles(uint32_t v, int32_t& x, int32_t& y, int32_t& z) {
    x = static_cast<int32_t>(v & 0x7F) - 45;
    y = static_cast<int32_t>((v >> 7) & 0xFF) - 90;
    z = static_cast<int32_t>((v >> 15) & 0x1FF);
    return v < (1u << 24) && x <= 45 && y <= 90 && z < 360;
}
N::PropVerbStatePayload StateOf(void* o, uint32_t eid) {
    N::PropVerbStatePayload p{};
    p.eid = eid;
    if (IsClass(o, kChest)) {
        p.kind = kKindChest;
        p.flags = static_cast<uint8_t>((Get(o, L"hasKey") ? 1 : 0) | (Get(o, L"opened") ? 2 : 0) | (Get(o, L"hasGold") ? 4 : 0));
    } else if (IsClass(o, kNest)) {
        p.kind = kKindNest;
        p.flags = Get(o, L"active") ? 1 : 0;
    } else if (IsClass(o, kCrate)) {
        p.kind = kKindCrate;
        p.flags = Get(o, L"alarm") ? 1 : 0;
    } else if (IsClass(o, kLamp)) {
        p.kind = kKindLamp;
        p.flags = Get(o, L"opened") ? 1 : 0;
    } else if (IsClass(o, kRune)) {
        p.kind = kKindRune;
        p.flags = Get(o, L"active") ? 1 : 0;
    } else if (IsClass(o, kDodec)) {
        p.kind = kKindDodec;
        p.flags = Get(o, L"isactive") ? 1 : 0;
    } else if (IsClass(o, kObelisk)) {
        p.kind = kKindObelisk;
        p.flags = static_cast<uint8_t>((CompActive(o, L"obelisk_loop") ? 1 : 0) | (g_loose.count(eid) ? 2 : 0));
    } else if (IsClass(o, kVaccine)) {
        p.kind = kKindVaccine;
        p.flags = Get(o, L"used") ? 1 : 0;
    } else if (IsClass(o, kSky)) {
        p.kind = kKindSky;
        const auto it = g_shots.find(eid);
        p.flags = it == g_shots.end() ? 0 : it->second;
    } else if (IsClass(o, kToy)) {
        p.kind = kKindToy;
        p.flags = Comp(o, L"a") ? 1 : 0;
    } else if (IsClass(o, kDuc)) {
        // Each quack the host's copy plays (its own, a use, a hop) is a count every peer follows.
        p.kind = kKindDuc;
        const bool on = CompActive(o, L"qwak");
        bool& was = g_quacking[eid];
        if (on && !was) ++g_shots[eid];
        was = on;
        p.flags = g_shots[eid];
    } else if (IsClass(o, kLlama)) {
        p.kind = kKindLlama;
        p.flags = Get(o, L"h") ? 1 : 0;
    } else if (IsClass(o, kDream)) {
        p.kind = kKindDream;
        p.flags = Get(o, L"isevil") ? 1 : 0;
    } else if (IsClass(o, kMotion)) {
        p.kind = kKindMotion;
        p.flags = CompVisible(o, L"pointlight") ? 1 : 0;
    } else if (IsClass(o, kArgm)) {
        p.kind = kKindArgm;
        p.flags = Get(o, L"taken") ? 1 : 0;
    } else if (IsClass(o, kRad)) {
        p.kind = kKindRad;
        const int32_t* const i = Int(o, L"i");
        // A hidden argem (prop_radArgem_3_C) shows once a hit reveals it (`b`, its `set`): bit 30 of the value, and the
        // top bit of the flags so the reveal is a change.
        const bool* const shown = Bool(o, L"b");
        const bool revealed = shown && *shown;
        p.value = (i ? *i : 0) | (revealed ? (1 << 30) : 0);
        p.flags = static_cast<uint8_t>(((i ? *i : 0) & 0x7F) | (revealed ? 0x80 : 0));
    } else if (IsClass(o, kUnwise)) {
        // Its feeds (a count kept here, its `i` falling back to none on a slap), then its slaps and its `i` packed.
        p.kind = kKindUnwise;
        const auto it = g_shots.find(eid);
        p.flags = it == g_shots.end() ? 0 : it->second;
        const auto sl = g_slaps.find(eid);
        const int32_t* const i = Int(o, L"i");
        p.value = ((sl == g_slaps.end() ? 0 : sl->second) << 16) | ((i ? *i : 0) & 0xFFFF);
    } else if (IsClass(o, kKnife)) {
        p.kind = kKindKnife;
        p.flags = Get(o, L"bloody") ? 1 : 0;
    } else if (IsClass(o, kFur)) {
        p.kind = kKindFur;
        p.flags = static_cast<uint8_t>((Get(o, L"has_1") ? 1 : 0) | (Get(o, L"has_2") ? 2 : 0) | (Get(o, L"activated") ? 4 : 0));
    } else if (IsKind(o, kPot)) {
        p.kind = kKindPot;
        const uint8_t* const d = Byte(o, L"dirtlevel");
        p.flags = d ? *d : 0;
    } else if (IsClass(o, kVarg)) {
        // Coal (1) or not.
        p.kind = kKindVarg;
        p.flags = PropNameIs(o, L"coal") ? 1 : 0;
    } else if (IsClass(o, kCompost)) {
        // Its level, and what it has gathered toward the next in thousandths.
        const int32_t* const lv = Int(o, L"level");
        const int32_t ao = R::FindPropertyOffset(R::ClassOf(o), L"accumulate");
        p.kind = kKindCompost;
        p.flags = static_cast<uint8_t>(lv ? *lv : 0);
        p.value = ao >= 0 ? static_cast<int32_t>(*reinterpret_cast<float*>(static_cast<char*>(o) + ao) * 1000.f) : 0;
    } else if (IsClass(o, kClock)) {
        p.kind = kKindClock;
        p.value = static_cast<int32_t>(PackClock(o));
        p.flags = static_cast<uint8_t>(((p.value >> 11) & 3) | ((p.value & 0x3F) << 2));
    } else if (IsClass(o, kDiscBox)) {
        p.kind = kKindDiscs;
        const IntArr* const a = Discs(o);
        p.flags = static_cast<uint8_t>(a ? (a->num > kMaxDiscs ? kMaxDiscs : a->num) : 0);
        p.value = static_cast<int32_t>(a && a->num <= kMaxDiscs ? PackDiscs(a) : 0u);
    } else if (IsClass(o, kYogurt)) {
        p.kind = kKindYogurt;
        const int32_t* const n = Int(o, L"uses");
        p.value = n ? *n : 0;
        p.flags = static_cast<uint8_t>((Get(o, L"open") ? 1 : 0) | (Get(o, L"cap") ? 2 : 0) | ((p.value & 0x3F) << 2));
    } else if (IsClass(o, kLibrarian)) {
        // Whether it burns, and its seconds left in half-minute steps (its own tick counts them down on every copy).
        p.kind = kKindLibrarian;
        const int32_t* const secs = Int(o, L"secs");
        p.value = secs ? *secs : 0;
        p.flags = static_cast<uint8_t>((Get(o, L"lig") ? 1 : 0) | ((p.value / 30) << 1));
    } else if (IsClass(o, kGastank)) {
        // A gas tank's fuel, as an oil lamp's: its bits, and a coarse step of it as the change.
        p.kind = kKindTankFuel;
        const float* const f = Float(o, L"fuel");
        const float v = f ? *f : 0.f;
        std::memcpy(&p.value, &v, sizeof(v));
        p.flags = static_cast<uint8_t>(v <= 0.f ? 0 : v >= 1270.f ? 255 : static_cast<int>(v / 5.f) + 1);
    } else if (IsClass(o, kOilLamp)) {
        // An oil lamp's fuel (its switch is prop_switch_sync's): a copy with none would refuse its user's light. Its bits,
        // and a coarse step of it as the change (its burn would make every frame one).
        p.kind = kKindLampFuel;
        const float* const f = Float(o, L"fuel");
        const float v = f ? *f : 0.f;
        std::memcpy(&p.value, &v, sizeof(v));
        p.flags = static_cast<uint8_t>(v <= 0.f ? 0 : v >= 254.f ? 255 : static_cast<int>(v / 5.f) + 1);
    } else if (IsClass(o, kSwitch)) {
        p.kind = kKindSwitch;
        p.flags = Get(o, L"active") ? 1 : 0;
    } else if (CountField(o)) {
        p.kind = kKindCount;
        const int32_t* const n = Int(o, CountField(o));
        p.value = n ? *n : 0;
        p.flags = static_cast<uint8_t>(p.value & 0xFF);
    } else if (IsClass(o, kArg2)) {
        // Its size, which its shrimps grow and its look shows.
        p.kind = kKindArg2;
        const int32_t* const n = Int(o, L"size");
        p.value = n ? *n : 0;
        p.flags = static_cast<uint8_t>(p.value & 0xFF);
    } else if (IsClass(o, kStack) || IsClass(o, kRoll) || IsClass(o, kWire)) {
        // Its count, the low byte its state.
        const int32_t* const n = Int(o, IsClass(o, kStack) ? L"bricks" : IsClass(o, kRoll) ? L"sheets" : L"uses");
        p.kind = IsClass(o, kStack) ? kKindStack : IsClass(o, kRoll) ? kKindRoll : kKindWire;
        p.value = n ? *n : 0;
        p.flags = static_cast<uint8_t>(p.value & 0xFF);
    } else if (IsClass(o, kTripod)) {
        // Its angles, packed.
        uint32_t packed = 0;
        p.kind = kKindTripod;
        p.value = PackAngles(o, packed) ? static_cast<int32_t>(packed) : -1;
    } else if (IsClass(o, kScuba)) {
        // Whether it holds a tank, and the tank's fuel in hundredths.
        const int32_t off = R::FindPropertyOffset(R::ClassOf(o), L"fuel");
        const float fuel = off >= 0 ? *reinterpret_cast<float*>(static_cast<char*>(o) + off) : -1.f;
        p.kind = kKindScuba;
        p.flags = fuel >= 0.f ? 1 : 0;
        p.value = fuel >= 0.f ? static_cast<int32_t>(fuel * 100.f) : -1;
    } else if (IsClass(o, kPizza)) {
        // Its lid, as `open` names it, and its slices left.
        p.kind = kKindPizza;
        p.flags = Get(o, L"open") ? 1 : 0;
        const int32_t* const h = Int(o, L"health");
        p.value = h ? *h : 0;
        p.flags = static_cast<uint8_t>(p.flags | ((p.value & 0x7F) << 1));
    } else if (IsClass(o, kSauce)) {
        // Each drop is named as it goes: the count's low byte is the state, the count itself its value.
        p.kind = kKindSauce;
        const int32_t* const d = Int(o, L"drops");
        p.value = d ? *d : 0;
        p.flags = static_cast<uint8_t>(p.value & 0xFF);
    } else {
        p.kind = kKindHive;
        p.flags = static_cast<uint8_t>((Get(o, L"hasBees") ? 1 : 0) | (Get(o, L"full") ? 2 : 0));
        const int32_t* const h = Int(o, L"honey");
        p.value = h ? *h : 0;
    }
    return p;
}

bool Ask(void* o, uint8_t op) {
    const EL::ElementId eid = op == kOpAltar ? EL::ElementId{} : EL::Registry::Get().EidForActor(o);
    if (op != kOpAltar && eid == EL::kInvalidId) return false;
    N::PropVerbAskPayload p{};
    p.eid = static_cast<uint32_t>(eid);
    p.op = op;
    const bool ok = g_session->SendReliable(N::ReliableKind::PropVerbAsk, &p, sizeof(p));
    if (ok && ++g_asked <= 6)
        UE_LOGI("prop_verb_sync: CLIENT %s at eid %u -- told the host",
                op == kOpOpen ? "a chest's open" : op == kOpGold ? "a chest's gold" : op == kOpBees ? "a hive's bees"
                : op == kOpAlarm ? "an arir crate's alarm" : op == kOpLamp ? "an arir lamp's switch"
                : op == kOpRune ? "a rune's grab" : op == kOpWake ? "an obelisk's waking" : op == kOpPull ? "an obelisk's pull"
                : op == kOpVaccine ? "a vaccine's use" : op == kOpSky ? "a sky piece's capture"
                : op == kOpToy ? "a water toy's start" : op == kOpQuack ? "a duck's quack"
                : op == kOpArgm ? "an argm's take" : op == kOpBloody ? "a ritual knife's blood"
                : op == kOpAltar ? "a rune altar's check" : op == kOpLid ? "a pizza box's lid"
                : op == kOpBite ? "a pizza's bite" : op == kOpSlice ? "a food's slice" : op == kOpFlip ? "a spatula's flip"
                : op == kOpGooseBreak ? "a goose's break" : op == kOpSafeOpen ? "a safe's opening"
                : op == kOpCountDown ? "a take's count" : op == kOpClock ? "a table clock's alarm"
                : op == kOpPumpkin ? "a spooky pumpkin's take" : op == kOpDrain ? "a gas tank's fill"
                : op == kOpCook ? "a cookinator's shot" : op == kOpLibrarian ? "a librarian's light" : "a hive's honey",
                p.eid);
    return ok;
}

bool Live() { return IsClient() && g_session->connected(); }

// HOST: the geese whose break and the safes whose opening a client asked, so a second ask makes nothing twice.
std::unordered_set<uint32_t> g_doneOnce;

// The live instances of `cls` (exactly, or with its subclasses), from the object index's per-class lists. The timed passes
// below read these: a FindObjectsByClass walks the whole object array, and three of those a second cost a host 7 ms each.
// None while the index is not seeded or the class not loaded (then it has no instances).
std::vector<void*>& InstancesOf(const wchar_t* cls, bool kind, std::vector<void*>& out) {
    out.clear();
    void* const c = ue_wrap::object_index::IsSeeded() ? ue_wrap::object_index::ClassByName(cls) : nullptr;
    if (!c) return out;
    const auto add = [](void* ctx, void* obj, int32_t) { static_cast<std::vector<void*>*>(ctx)->push_back(obj); };
    if (kind) EachOfKind(c, add, &out);
    else ue_wrap::object_index::ForEachInstance(c, add, &out);
    return out;
}

// EVERY PEER: a balloon with a nail's key and no nail is tied to the nail of that key by its own setNail, as the game's
// restore (processKeys) does on load: the host's copy of a client's tied balloon, and every client's copy of a host's. A nail not here
// yet is tried again, up to ten times a balloon.
void TieBalloons(uint64_t now) {
    static uint64_t s_next = 0;
    static std::unordered_map<void*, int> s_tries;
    if (now < s_next) return;
    s_next = now + 1000;
    static const wchar_t* const kBalloons[] = {L"prop_balloon_C", L"prop_balloon_b_C", L"prop_balloon_h_C"};
    static std::vector<void*> s_balloons, s_nails;
    for (const wchar_t* cls : kBalloons)
        for (void* b : InstancesOf(cls, false, s_balloons)) {
            if (!b || !R::IsLive(b) || R::NameStartsWith(R::NameOf(b), L"Default__")) continue;
            const int32_t no = R::FindPropertyOffset(R::ClassOf(b), L"nail");
            void* const* const nail = no >= 0 ? reinterpret_cast<void* const*>(static_cast<const char*>(b) + no) : nullptr;
            const int32_t ko = R::FindPropertyOffset(R::ClassOf(b), L"nailKey");
            if (!nail || *nail || ko < 0 ||
                R::ToString(*reinterpret_cast<const R::FName*>(static_cast<const char*>(b) + ko)) == L"None")
                continue;
            int& tries = s_tries[b];
            if (tries >= 10) continue;
            ++tries;
            // The nail by its key among this world's nails (a client's copy of the host's nail is not in its gamemode's key
            // map, where the game's own processKeys looks), then the balloon's own setNail with it.
            const std::wstring key = R::ToString(*reinterpret_cast<const R::FName*>(static_cast<const char*>(b) + ko));
            void* found = nullptr;
            for (void* n : InstancesOf(L"nail_C", true, s_nails)) {
                const int32_t nk = n && R::IsLive(n) ? R::FindPropertyOffset(R::ClassOf(n), L"Key") : -1;
                if (nk >= 0 && R::ToString(*reinterpret_cast<const R::FName*>(static_cast<const char*>(n) + nk)) == key)
                    found = n;
            }
            ue_wrap::ParamFrame f(found ? R::FindDispatchFunctionCached(R::ClassOf(b), L"setNail") : nullptr);
            const bool ran = f.valid() && f.Set<void*>(L"nail", found) && ue_wrap::Call(b, f);
            if (*nail) UE_LOGI("prop_verb_sync: a balloon tied to its nail here (try %d)", tries);
            else if (!ran || tries == 10) UE_LOGW("prop_verb_sync: a balloon's nail is not here (try %d, ran=%d)", tries, ran ? 1 : 0);
        }
}

// CLIENT: a chest's open and gold are the host's; a shut chest without its key, or one without its gold, runs here.
sg::Verdict OnChestActionPre(const sg::Call& c) {
    if (c.tag != kTagChestAction || !Live() || !IsClass(c.object, kChest) || !c.locals) return sg::Verdict::Run;
    const int32_t oa = R::FindPropertyOffset(c.function, L"action");
    if (oa < 0) return sg::Verdict::Run;
    const uint8_t action = c.locals[oa];
    if (action == 4 && Get(c.object, L"hasKey") && !Get(c.object, L"opened"))
        return Ask(c.object, kOpOpen) ? sg::Verdict::Cancel : sg::Verdict::Run;
    if (action == 7 && Get(c.object, L"hasGold")) {
        if (!Ask(c.object, kOpGold)) return sg::Verdict::Run;
        ue_wrap::votv_lib::AddHint(L"+5000 points", 0, c.object);
        return sg::Verdict::Cancel;
    }
    return sg::Verdict::Run;
}

// CLIENT: the key's touch is the host's.
sg::Verdict OnChestKeyPre(const sg::Call& c) {
    if (c.tag != kTagChestKey || !Live()) return sg::Verdict::Run;
    ++g_keysRefused;
    return sg::Verdict::Cancel;
}

// CLIENT: the hive's honey rolls are the host's.
sg::Verdict OnHiveRollPre(const sg::Call& c) {
    if (c.tag != kTagHiveRoll || !Live()) return sg::Verdict::Run;
    ++g_rollsRefused;
    return sg::Verdict::Cancel;
}

// CLIENT: its own use of the hive runs here; a change it made is told to the host.
sg::Verdict OnHiveUsePre(const sg::Call& c) {
    if (c.tag == kTagHiveUse && Live() && IsClass(c.object, kHive)) {
        g_hiveBees = Get(c.object, L"hasBees");
        g_hiveFull = Get(c.object, L"full");
    }
    return sg::Verdict::Run;
}
void OnHiveUsePost(const sg::Call& c) {
    if (c.tag != kTagHiveUse || !Live() || !IsClass(c.object, kHive)) return;
    if (!g_hiveBees && Get(c.object, L"hasBees")) Ask(c.object, kOpBees);
    else if (g_hiveFull && !Get(c.object, L"full")) Ask(c.object, kOpHoney);
}

// CLIENT: its own lid and bite run here (the bite feeds its own player); what they changed is told to the host, which
// does it on its copy and names the pizza to every player.
void* g_pizza = nullptr;
bool g_pizzaOpen = false;
int32_t g_pizzaHealth = 0;
sg::Verdict OnPizzaActionPre(const sg::Call& c) {
    if (c.tag == kTagPizzaAction && Live() && IsClass(c.object, kPizza)) {
        g_pizza = c.object;
        g_pizzaOpen = Get(c.object, L"open");
        const int32_t* const h = Int(c.object, L"health");
        g_pizzaHealth = h ? *h : 0;
    }
    return sg::Verdict::Run;
}
void OnPizzaActionPost(const sg::Call& c) {
    if (c.tag != kTagPizzaAction || !Live() || c.object != g_pizza || !IsClass(c.object, kPizza)) return;
    g_pizza = nullptr;
    if (Get(c.object, L"open") != g_pizzaOpen) Ask(c.object, kOpLid);
    const int32_t* const h = Int(c.object, L"health");
    if (h && *h < g_pizzaHealth) Ask(c.object, kOpBite);
}

// CLIENT: a food's slice is the host's: what it cuts into is born on the host and reaches every player, and the food's
// end is the host's destroy. Cut here, the pieces stood on this client alone while the food went for everyone.
sg::Verdict OnSlicePre(const sg::Call& c) {
    if (c.tag < kTagSlice || c.tag > kTagSlice + 7 || !Live() || !c.object || EL::Registry::Get().EidForActor(c.object) == EL::kInvalidId)
        return sg::Verdict::Run;
    return Ask(c.object, kOpSlice) ? sg::Verdict::Cancel : sg::Verdict::Run;
}

// CLIENT: a spatula's flip of a keyed prop is the host's: done here it moved this copy alone, which the rest sync then put
// back. The host flips its own copy with the asker's facing, and every copy follows the host's coast.
sg::Verdict OnSpatulaFlipPre(const sg::Call& c) {
    if (c.tag != kTagSpatulaFlip || !Live() || !c.locals) return sg::Verdict::Run;
    const int32_t po = R::FindPropertyOffset(c.function, L"player");
    void* const player = po >= 0 ? *reinterpret_cast<void* const*>(c.locals + po) : nullptr;
    ue_wrap::hit_result::Hit hit;
    if (!player || !ue_wrap::hit_result::ReadField(player, L"hitresult", &hit) || !hit.blocking || !hit.actor ||
        EL::Registry::Get().EidForActor(hit.actor) == EL::kInvalidId)
        return sg::Verdict::Run;
    return Ask(hit.actor, kOpFlip) ? sg::Verdict::Cancel : sg::Verdict::Run;
}

// Writes a tripod's angles and turns it, the game's own setAngle; `g_turning` keeps that call from being told again.
bool g_turning = false;
void TurnTo(void* tripod, int32_t x, int32_t y, int32_t z) {
    *Int(tripod, L"angle_x") = x;
    *Int(tripod, L"angle_y") = y;
    *Int(tripod, L"angle_z") = z;
    g_turning = true;
    Run0(tripod, L"setAngle");
    g_turning = false;
}

// CLIENT: its own turn of a keyed tripod ran here, and its angles are told to the host, which turns its own (the camcorder on it
// is the host's, driven from there); the host's sweep names the angles to every player.
std::unordered_map<uint32_t, uint32_t> g_turnTold;   // CLIENT: the angles last told per tripod
void OnTripodAnglePost(const sg::Call& c) {
    if (c.tag != kTagTripodAngle || g_turning || !Live() || !IsClass(c.object, kTripod)) return;
    const uint32_t eid = EidOf(c.object);
    uint32_t packed = 0;
    if (!eid || !PackAngles(c.object, packed)) return;
    auto it = g_turnTold.find(eid);
    if (it != g_turnTold.end() && it->second == packed) return;
    g_turnTold[eid] = packed;
    N::PropVerbAskPayload p{};
    p.eid = eid;
    p.op = kOpTurn;
    p._pad[0] = static_cast<uint8_t>(packed & 0xFF);
    p._pad[1] = static_cast<uint8_t>((packed >> 8) & 0xFF);
    p._pad[2] = static_cast<uint8_t>((packed >> 16) & 0xFF);
    if (g_session->SendReliable(N::ReliableKind::PropVerbAsk, &p, sizeof(p)) && ++g_asked <= 6)
        UE_LOGI("prop_verb_sync: CLIENT a tripod's turn at eid %u -- told the host", eid);
}

// CLIENT: a banana or food box eaten here leaves its leftover on the host, which spawns it where the food was (or at the eater,
// for a food eaten from the hand: its hand item is no world prop); the ask goes ahead of the eat's commit on the one lane.
sg::Verdict OnEatenPre(const sg::Call& c) {
    if ((c.tag != kTagBananaEaten && c.tag != kTagFoodBoxEaten) || !Live()) return sg::Verdict::Run;
    N::PropVerbAskPayload p{};
    p.eid = EidOf(c.object);
    p.op = kOpLeftover;
    p._pad[0] = c.tag == kTagBananaEaten ? 1 : 2;
    if (g_session->SendReliable(N::ReliableKind::PropVerbAsk, &p, sizeof(p)) && ++g_asked <= 6)
        UE_LOGI("prop_verb_sync: CLIENT a %s eaten (eid %u) -- its leftover asked of the host", p._pad[0] == 1 ? "banana" : "food box",
                p.eid);
    return sg::Verdict::Cancel;
}

const char* KindName(uint8_t k) {
    switch (k) {
    case kKindChest: return "chest";
    case kKindHive: return "hive";
    case kKindNest: return "wasp nest";
    case kKindCrate: return "arir crate";
    case kKindLamp: return "arir lamp";
    case kKindRune: return "rune";
    case kKindDodec: return "dodecahedron";
    case kKindObelisk: return "obelisk";
    case kKindVaccine: return "vaccine";
    case kKindSky: return "sky piece";
    case kKindToy: return "water toy";
    case kKindSauce: return "sauce";
    case kKindPizza: return "pizza";
    case kKindScuba: return "scuba mask";
    case kKindTripod: return "tripod";
    case kKindStack: return "brick stack";
    case kKindRoll: return "toilet roll";
    case kKindCompost: return "compost bucket";
    case kKindVarg: return "varg";
    case kKindWire: return "copper wire";
    case kKindArg2: return "arg2";
    case kKindSwitch: return "wire switch";
    case kKindLampFuel: return "oil lamp's fuel";
    case kKindTankFuel: return "gas tank's fuel";
    case kKindLibrarian: return "librarian's light";
    case kKindYogurt: return "yogurt";
    case kKindDiscs: return "disc box";
    case kKindClock: return "table clock's alarm";
    case kKindCount: return "counted take";
    case kKindDuc: return "duck";
    case kKindLlama: return "llama";
    case kKindDream: return "dream plush";
    case kKindMotion: return "motion light";
    case kKindArgm: return "argm";
    case kKindRad: return "radiant argem";
    case kKindUnwise: return "unwise arir";
    case kKindPot: return "fillable pot";
    case kKindKnife: return "ritual knife";
    case kKindFur: return "furfur altar";
    default: return "prop";
    }
}

// CLIENT: an arir crate's first use wakes its alarm, whose Ariral and sound are the host's: the copy is marked alarmed
// so its own use runs only its sparks, its jerk of this player's view and its punch, and the alarm is asked of the host.
sg::Verdict OnCrateUsePre(const sg::Call& c) {
    if (c.tag != kTagCrateUse || !Live() || !IsClass(c.object, kCrate) || Get(c.object, L"alarm")) return sg::Verdict::Run;
    if (bool* const a = Bool(c.object, L"alarm")) *a = true;
    Ask(c.object, kOpAlarm);
    return sg::Verdict::Run;
}

// CLIENT: an arir lamp's switch and a rune's grab are the host's (the rune's grab is what its altar listens for).
sg::Verdict OnLampUsePre(const sg::Call& c) {
    if (c.tag != kTagLampUse || !Live() || !IsClass(c.object, kLamp) || !c.locals) return sg::Verdict::Run;
    const int32_t oa = R::FindPropertyOffset(c.function, L"action");
    if (oa < 0 || c.locals[oa] != 4) return sg::Verdict::Run;
    return Ask(c.object, kOpLamp) ? sg::Verdict::Cancel : sg::Verdict::Run;
}
sg::Verdict OnRuneUsePre(const sg::Call& c) {
    if (c.tag != kTagRuneUse || !Live() || !IsClass(c.object, kRune)) return sg::Verdict::Run;
    return Ask(c.object, kOpRune) ? sg::Verdict::Cancel : sg::Verdict::Run;
}

void Sound(void* o, const wchar_t* name, bool on);
uint8_t ActionOf(const sg::Call& c) {
    const int32_t oa = c.locals ? R::FindPropertyOffset(c.function, L"action") : -1;
    return oa >= 0 ? static_cast<uint8_t>(c.locals[oa]) : 0;
}

// CLIENT: an obelisk's waking and its freeing are the host's. Its own player's step into `walk` is told to the host,
// whose copy wakes as that player's body; a hook's pull past 350 asks the host to free it, once.
sg::Verdict OnObeliskWalkPre(const sg::Call& c) {
    if (c.tag != kTagObeliskWalk || !Live() || !IsClass(c.object, kObelisk)) return sg::Verdict::Run;
    ++g_walksRefused;
    const int32_t oo = c.locals ? R::FindPropertyOffset(c.function, L"OtherActor") : -1;
    void* const other = oo >= 0 ? *reinterpret_cast<void* const*>(c.locals + oo) : nullptr;
    if (other && other == coop::players::Registry::Get().Local() && !CompActive(c.object, L"obelisk_loop"))
        Ask(c.object, kOpWake);
    return sg::Verdict::Cancel;
}
float TensionOf(const sg::Call& c) {
    const int32_t oh = c.locals ? R::FindPropertyOffset(c.function, L"hook") : -1;
    void* const hook = oh >= 0 ? *reinterpret_cast<void* const*>(c.locals + oh) : nullptr;
    const int32_t ot = hook && R::IsLive(hook) ? R::FindPropertyOffset(R::ClassOf(hook), L"tensionLinear") : -1;
    return ot >= 0 ? *reinterpret_cast<const float*>(static_cast<const char*>(hook) + ot) : 0.f;
}
sg::Verdict OnObeliskHookPre(const sg::Call& c) {
    if (c.tag != kTagObeliskHook || !IsClass(c.object, kObelisk)) return sg::Verdict::Run;
    const uint32_t eid = EidOf(c.object);
    if (IsHost()) {
        if (eid && TensionOf(c) > kPullTension) g_loose.insert(eid);
        return sg::Verdict::Run;
    }
    if (!Live()) return sg::Verdict::Run;
    if (eid && TensionOf(c) > kPullTension && g_pullAsked.insert(eid).second) Ask(c.object, kOpPull);
    return sg::Verdict::Cancel;
}

// CLIENT: a vaccine's shot is its user's (the effect and the hurt run here); its being used up is told to the host.
sg::Verdict OnVaccinePre(const sg::Call& c) {
    if ((c.tag != kTagVaccineUse && c.tag != kTagVaccineRmb) || !Live() || !IsClass(c.object, kVaccine))
        return sg::Verdict::Run;
    if (c.tag == kTagVaccineUse && ActionOf(c) != 4) return sg::Verdict::Run;
    if (!Get(c.object, L"used")) Ask(c.object, kOpVaccine);
    return sg::Verdict::Run;
}

// A sky piece's capture: the host counts each of its own; a client's is an ask the host runs. Every peer captures its
// copy when the count it was told moves.
sg::Verdict OnSkyPre(const sg::Call& c) {
    if (c.tag != kTagSkyUse || !IsClass(c.object, kSky) || ActionOf(c) != 4) return sg::Verdict::Run;
    if (IsHost()) {
        if (const uint32_t eid = EidOf(c.object)) ++g_shots[eid];
        return sg::Verdict::Run;
    }
    if (!Live()) return sg::Verdict::Run;
    return Ask(c.object, kOpSky) ? sg::Verdict::Cancel : sg::Verdict::Run;
}

// CLIENT: a water toy's start is the host's (its flight then crosses as the prop's motion).
sg::Verdict OnToyPre(const sg::Call& c) {
    if (c.tag != kTagToyUse || !Live() || !IsClass(c.object, kToy) || ActionOf(c) != 4) return sg::Verdict::Run;
    return Ask(c.object, kOpToy) ? sg::Verdict::Cancel : sg::Verdict::Run;
}

// CLIENT: a sauce's pour is the host's (its drops, and the ignite under it); a client's copy pours none of its own.
sg::Verdict OnSauceTickPre(const sg::Call& c) {
    if (c.tag != kTagSauceTick || !Live()) return sg::Verdict::Run;
    return sg::Verdict::Cancel;
}

// CLIENT: a duck's hops are the host's. Its begin play's loop comes back from each delay with no Blueprint frame calling
// (the latent resume), and its tick's fall-out teleport runs per frame: both refused, so only the host's copy hops (and
// crosses as the prop's motion). A use's quack is asked of the host, whose quacks every peer plays.
sg::Verdict OnDucGraphPre(const sg::Call& c) {
    if (c.tag != kTagDucGraph || !Live() || c.callerObject) return sg::Verdict::Run;
    ++g_hopsRefused;
    return sg::Verdict::Cancel;
}
sg::Verdict OnDucTickPre(const sg::Call& c) {
    if (c.tag != kTagDucTick || !Live()) return sg::Verdict::Run;
    return sg::Verdict::Cancel;
}
sg::Verdict OnDucUsePre(const sg::Call& c) {
    if (c.tag != kTagDucUse || !Live() || !IsClass(c.object, kDuc) || ActionOf(c) != 4) return sg::Verdict::Run;
    return Ask(c.object, kOpQuack) ? sg::Verdict::Cancel : sg::Verdict::Run;
}

// CLIENT: a llama's scare is the host's roll (its launch crosses as the prop's motion, its cry and light as its `h`);
// a dream plush's evil, and a motion light's light, are the host's.
sg::Verdict OnRefusePre(const sg::Call& c) {
    if ((c.tag != kTagLlamaCheck && c.tag != kTagDreamFire && c.tag != kTagDreamWater && c.tag != kTagMotionSense &&
         c.tag != kTagRollHit && c.tag != kTagCompostFreeze && c.tag != kTagVargCoal && c.tag != kTagVargWater && c.tag != kTagJarWater && c.tag != kTagArg2Hit &&
         c.tag != kTagPopcorn && c.tag != kTagTimeclock && c.tag != kTagIgpMicrowave && c.tag != kTagGravgunCharge &&
         c.tag != kTagBoarTick && c.tag != kTagBoarTouch) ||
        !Live())
        return sg::Verdict::Run;
    return sg::Verdict::Cancel;
}

// CLIENT: a Tio's hit is the host's to count. This machine's own player's swing plays its knock here and is asked of the
// host; every other hit on a client's copy is the host's copy's to see.
sg::Verdict OnTioHitPre(const sg::Call& c) {
    if (c.tag != kTagTioHit || !Live() || !IsClass(c.object, kTio)) return sg::Verdict::Run;
    coop::hit_intent::Swing swing;
    if (coop::hit_intent::ReadLocalSwing(c, swing)) {
        Sound(c.object, L"shitlog", true);
        Ask(c.object, kOpTioHit);
    }
    return sg::Verdict::Cancel;
}

// CLIENT: a goose's break is the host's: its copy runs `broken`, and the Rufus it mints reach every player.
sg::Verdict OnGooseBrokenPre(const sg::Call& c) {
    if (c.tag != kTagGooseBroken || !Live() || !IsClass(c.object, kGoose)) return sg::Verdict::Run;
    return Ask(c.object, kOpGooseBreak) ? sg::Verdict::Cancel : sg::Verdict::Run;
}

// CLIENT: a soft physgun in the world is the host's to tick and charge (a copy in this player's hand is its own).
sg::Verdict OnSoftPhysgunPre(const sg::Call& c) {
    if ((c.tag != kTagSoftTick && c.tag != kTagSoftCharge) || !Live() || !c.object) return sg::Verdict::Run;
    const EL::ElementId eid = EL::Registry::Get().EidForActor(c.object);
    const EL::Element* const el = eid != EL::kInvalidId ? EL::Registry::Get().Get(eid) : nullptr;
    return el && el->IsMirror() ? sg::Verdict::Cancel : sg::Verdict::Run;
}

// CLIENT: a spooky pumpkin's take is the host's count.
sg::Verdict OnPumpkinTakePre(const sg::Call& c) {
    if (c.tag != kTagPumpkinTake || !Live() || !IsClass(c.object, kPumpkin) || ActionOf(c) != 4) return sg::Verdict::Run;
    return Ask(c.object, kOpPumpkin) ? sg::Verdict::Cancel : sg::Verdict::Run;
}

// EVERY PEER: a Lambert heals this machine's own player only while that player stands at it.
sg::Verdict OnLambertHealPre(const sg::Call& c) {
    if (c.tag != kTagLambertHeal || !g_session || !g_session->running() || !c.object) return sg::Verdict::Run;
    void* const me = coop::players::Registry::Get().Local();
    ue_wrap::FVector a{}, b{};
    if (!me || !E::TryGetActorLocation(me, a) || !E::TryGetActorLocation(c.object, b)) return sg::Verdict::Cancel;
    const float dx = a.X - b.X, dy = a.Y - b.Y, dz = a.Z - b.Z;
    return dx * dx + dy * dy + dz * dz <= 290.f * 290.f ? sg::Verdict::Run : sg::Verdict::Cancel;   // its 250, and a body's half
}

// A table clock's alarm as the wire packs it: the hour (5 bits), the minute (6), the alarm set (1) and its ringing (1).
uint32_t PackClock(void* o) {
    const int32_t* const h = Int(o, L"alarmHour");
    const int32_t* const m = Int(o, L"alarmMin");
    return static_cast<uint32_t>((h ? *h : 0) & 31) | (static_cast<uint32_t>((m ? *m : 0) & 63) << 5) |
           (Get(o, L"alarm") ? 1u << 11 : 0u) | (Get(o, L"ringing") ? 1u << 12 : 0u);
}
void WriteClock(void* o, uint32_t v) {
    if (int32_t* const h = Int(o, L"alarmHour")) *h = static_cast<int32_t>(v & 31);
    if (int32_t* const m = Int(o, L"alarmMin")) *m = static_cast<int32_t>((v >> 5) & 63);
    if (bool* const a = Bool(o, L"alarm")) *a = ((v >> 11) & 1) != 0;
    if (bool* const r = Bool(o, L"ringing")) *r = ((v >> 12) & 1) != 0;
    Run0(o, L"setAlarmed");
}
// CLIENT: each table clock's alarm as the host last named it; a change here (its menu, its switch, a stop) is asked.
std::unordered_map<void*, uint32_t> g_clockKnown;
bool AskClock(void* o, uint32_t v) {
    const EL::ElementId eid = EL::Registry::Get().EidForActor(o);
    if (eid == EL::kInvalidId) return false;
    N::PropVerbAskPayload p{};
    p.eid = static_cast<uint32_t>(eid);
    p.op = kOpClock;
    p._pad[0] = static_cast<uint8_t>(v & 0xFF);
    p._pad[1] = static_cast<uint8_t>((v >> 8) & 0xFF);
    return g_session->SendReliable(N::ReliableKind::PropVerbAsk, &p, sizeof(p));
}
void ClientClocks(uint64_t now) {
    static uint64_t s_next = 0;
    if (now < s_next) return;
    s_next = now + 500;
    static std::vector<void*> s_clocks;
    for (void* o : InstancesOf(kClock, false, s_clocks)) {
        if (!o || !R::IsLive(o) || R::NameStartsWith(R::NameOf(o), L"Default__")) continue;
        const uint32_t v = PackClock(o);
        const auto it = g_clockKnown.find(o);
        if (it == g_clockKnown.end()) {
            g_clockKnown[o] = v;
            continue;
        }
        // The ringing starts on every copy by itself, at the same world time: only its stop is a change to tell.
        const uint32_t mask = (it->second & (1u << 12)) && !(v & (1u << 12)) ? 0x1FFFu : 0xFFFu;
        if ((v & mask) != (it->second & mask) && AskClock(o, v)) it->second = v;
    }
}

// CLIENT: a counted take (a pie's slice, a shrimp) runs here; a fall of its count is asked of the host.
void* g_counted = nullptr;
int32_t g_countBefore = 0;
bool g_openBefore = false;
const wchar_t* CountField(void* o) {
    return IsClass(o, kPie) ? L"piecesLeft" : IsClass(o, kShrimp) ? L"shrimps" : IsClass(o, kYogurt) ? L"uses" : nullptr;
}
// A counted prop's redraw: the yogurt's is its `set`, the others' their `upd`.
void UpdCount(void* o) {
    if (IsClass(o, kYogurt)) Run0(o, L"set");
    else Upd(o);
}
sg::Verdict OnCountTakePre(const sg::Call& c) {
    g_counted = nullptr;
    if ((c.tag != kTagPieTake && c.tag != kTagShrimpTake && c.tag != kTagYogurtEat) || !Live() || !CountField(c.object))
        return sg::Verdict::Run;
    const int32_t* const n = Int(c.object, CountField(c.object));
    g_counted = c.object;
    g_countBefore = n ? *n : 0;
    g_openBefore = Get(c.object, L"open");
    return sg::Verdict::Run;
}
void OnCountTakePost(const sg::Call& c) {
    if ((c.tag != kTagPieTake && c.tag != kTagShrimpTake && c.tag != kTagYogurtEat) || c.object != g_counted || !Live()) return;
    g_counted = nullptr;
    if (!R::IsLive(c.object)) return;   // its last: the end crosses as the prop's destroy
    const int32_t* const n = Int(c.object, CountField(c.object));
    if (n && *n < g_countBefore) Ask(c.object, kOpCountDown);
    if (IsClass(c.object, kYogurt) && !g_openBefore && Get(c.object, L"open")) {
        const EL::ElementId eid = EL::Registry::Get().EidForActor(c.object);
        N::PropVerbAskPayload p{};
        p.eid = static_cast<uint32_t>(eid);
        p.op = kOpYogurtOpen;
        p._pad[0] = Get(c.object, L"cap") ? 1 : 0;
        if (eid != EL::kInvalidId && g_session->SendReliable(N::ReliableKind::PropVerbAsk, &p, sizeof(p)) && ++g_asked <= 6)
            UE_LOGI("prop_verb_sync: CLIENT a yogurt's open at eid %u -- told the host", p.eid);
    }
}

// CLIENT: a gas tank's fill of the held can runs here; the fuel it took (hundredths, at most 100) is asked of the host.
void* g_tank = nullptr;
float g_tankBefore = 0.f;
sg::Verdict OnGastankUsePre(const sg::Call& c) {
    g_tank = nullptr;
    if (c.tag != kTagGastankUse || !Live() || !IsClass(c.object, kGastank)) return sg::Verdict::Run;
    const float* const f = Float(c.object, L"fuel");
    g_tank = c.object;
    g_tankBefore = f ? *f : 0.f;
    return sg::Verdict::Run;
}
void OnGastankUsePost(const sg::Call& c) {
    if (c.tag != kTagGastankUse || c.object != g_tank || !Live()) return;
    g_tank = nullptr;
    const float* const f = Float(c.object, L"fuel");
    const float took = f ? g_tankBefore - *f : 0.f;
    if (!(took > 0.f)) return;
    const EL::ElementId eid = EL::Registry::Get().EidForActor(c.object);
    if (eid == EL::kInvalidId) return;
    const uint32_t v = static_cast<uint32_t>(std::lround(std::fmin(took, 100.f) * 100.f));
    N::PropVerbAskPayload p{};
    p.eid = static_cast<uint32_t>(eid);
    p.op = kOpDrain;
    p._pad[0] = static_cast<uint8_t>(v & 0xFF);
    p._pad[1] = static_cast<uint8_t>((v >> 8) & 0xFF);
    if (g_session->SendReliable(N::ReliableKind::PropVerbAsk, &p, sizeof(p)) && ++g_asked <= 6)
        UE_LOGI("prop_verb_sync: CLIENT a gas tank's fill (%.2f fuel) at eid %u -- told the host", took, p.eid);
}

// CLIENT: a cookinator's shot at a shared cooking food is asked of the host, which cooks its own copy.
sg::Verdict OnCookinatorPre(const sg::Call& c) {
    if (c.tag != kTagCookinator || !Live() || !c.locals) return sg::Verdict::Run;
    const int32_t off = R::FindParamOffset(c.function, L"hit");
    ue_wrap::hit_result::Hit hit{};
    if (off < 0 || !ue_wrap::hit_result::Parse(c.locals + off, 0x100, &hit) || !hit.blocking || !hit.actor ||
        !IsKind(hit.actor, L"prop_cookingFood_C"))
        return sg::Verdict::Run;
    if (EL::Registry::Get().EidForActor(hit.actor) == EL::kInvalidId) return sg::Verdict::Run;   // its own, unshared
    Ask(hit.actor, kOpCook);
    return sg::Verdict::Cancel;
}

// CLIENT: a librarian's light is the host's: refused here and asked.
sg::Verdict OnLibrarianIgnitePre(const sg::Call& c) {
    if (c.tag != kTagLibrarianIgnite || !Live() || !IsClass(c.object, kLibrarian)) return sg::Verdict::Run;
    if (EL::Registry::Get().EidForActor(c.object) == EL::kInvalidId) return sg::Verdict::Run;   // its own, unshared
    Ask(c.object, kOpLibrarian);
    return sg::Verdict::Cancel;
}

// The car's alarm: a client's own press is asked of the host; the host's goes to every peer. A replay of the host's word
// is no press.
bool g_alarmReplay = false;
void* GamemodeCar() {
    for (void* g : R::FindObjectsByClass(L"mainGamemode_C")) {
        if (!g || !R::IsLive(g) || R::NameStartsWith(R::NameOf(g), L"Default__")) continue;
        const int32_t off = R::FindPropertyOffset(R::ClassOf(g), L"car");
        void* const car = off >= 0 ? *reinterpret_cast<void* const*>(static_cast<const char*>(g) + off) : nullptr;
        if (car && R::IsLive(car)) return car;
    }
    return nullptr;
}
void SendAlarmCue(int skipSlot) {
    void* const car = GamemodeCar();
    ue_wrap::FVector at{};
    if (car) E::TryGetActorLocation(car, at);
    N::EventCuePayload q{};
    q.cueId = kCueCarAlarm;
    q.x = at.X;
    q.y = at.Y;
    q.z = at.Z;
    for (int slot = 1; slot < static_cast<int>(N::kMaxPeers); ++slot)
        if (slot != skipSlot && g_session->IsSlotWorldReady(slot))
            g_session->SendReliableToSlot(slot, N::ReliableKind::EventCue, &q, sizeof(q));
}
void OnCarAlarmPost(const sg::Call& c) {
    if (c.tag != kTagCarAlarm || g_alarmReplay || !g_session || !g_session->connected() || c.object != GamemodeCar()) return;
    if (IsHost()) {
        SendAlarmCue(-1);
        return;
    }
    N::PropVerbAskPayload p{};
    p.op = kOpCarAlarm;
    if (g_session->SendReliable(N::ReliableKind::PropVerbAsk, &p, sizeof(p)) && ++g_asked <= 6)
        UE_LOGI("prop_verb_sync: CLIENT the car keys' alarm -- told the host");
}

// A gun's component on its target: the ones there before the shot, and the class its shot adds.
const wchar_t* ShotComp(int tag) { return tag == kTagZerogun ? L"comp_zerog_C" : L"comp_disintegrate_C"; }
std::unordered_set<void*> g_compsBefore;
void ListComps(const wchar_t* cls, std::unordered_set<void*>& out) {
    out.clear();
    for (void* o : R::FindObjectsByClass(cls))
        if (o && R::IsLive(o) && !R::NameStartsWith(R::NameOf(o), L"Default__")) out.insert(o);
}
bool DestroyComp(void* comp) {
    static void* s_fn = nullptr;
    if (!s_fn)
        if (void* const cls = R::FindClass(L"ActorComponent")) s_fn = R::FindFunction(cls, L"K2_DestroyComponent");
    ue_wrap::ParamFrame f(s_fn);
    return f.valid() && f.Set<void*>(L"Object", comp) && ue_wrap::Call(comp, f);
}
// The component of class `cls` added to `actor` as the gun's own node adds it.
void* AddComp(void* actor, const wchar_t* cls) {
    static void* s_fn = nullptr;
    if (!s_fn)
        if (void* const a = R::FindClass(L"Actor")) s_fn = R::FindFunction(a, L"AddComponentByClass");
    void* const c = ue_wrap::object_index::ClassByName(cls);
    ue_wrap::ParamFrame f(s_fn);
    struct Xf {
        float rot[4] = {0.f, 0.f, 0.f, 1.f};
        float loc[4] = {0.f, 0.f, 0.f, 0.f};
        float scale[4] = {1.f, 1.f, 1.f, 0.f};
    } xf;
    if (!c || !f.valid() || !f.Set<void*>(L"Class", c) || !f.Set<bool>(L"bManualAttachment", false) ||
        !f.SetRaw(L"RelativeTransform", &xf, sizeof(xf)) || !f.Set<bool>(L"bDeferredFinish", false) || !ue_wrap::Call(actor, f))
        return nullptr;
    return f.Get<void*>(L"ReturnValue");
}
sg::Verdict OnGunCompPre(const sg::Call& c) {
    if ((c.tag == kTagZerogun || c.tag == kTagDisint) && Live()) ListComps(ShotComp(c.tag), g_compsBefore);
    return sg::Verdict::Run;
}
// CLIENT: the component its shot added to a shared prop goes, and the shot is asked of the host.
void OnGunCompPost(const sg::Call& c) {
    if ((c.tag != kTagZerogun && c.tag != kTagDisint) || !Live()) return;
    std::unordered_set<void*> now;
    ListComps(ShotComp(c.tag), now);
    for (void* comp : now) {
        if (g_compsBefore.count(comp)) continue;
        void* const owner = R::OuterOf(comp);
        const EL::ElementId eid = owner ? EL::Registry::Get().EidForActor(owner) : EL::kInvalidId;
        if (eid == EL::kInvalidId) continue;   // a prop of its own: its float is its own
        N::PropVerbAskPayload p{};
        p.eid = static_cast<uint32_t>(eid);
        p.op = c.tag == kTagZerogun ? kOpZeroG : kOpDisint;
        if (c.tag == kTagDisint) {
            // Its push, the shooter's forward, as a yaw and a pitch in 256 steps each.
            const int32_t off = R::FindPropertyOffset(R::ClassOf(comp), L"force");
            ue_wrap::FVector v{};
            if (off >= 0) std::memcpy(&v, static_cast<const char*>(comp) + off, sizeof(v));
            const float yaw = std::atan2(v.Y, v.X), pitch = std::atan2(v.Z, std::sqrt(v.X * v.X + v.Y * v.Y));
            p._pad[0] = static_cast<uint8_t>(std::lround((yaw + 3.14159265f) / 6.2831853f * 255.f));
            p._pad[1] = static_cast<uint8_t>(std::lround((pitch + 1.5707963f) / 3.14159265f * 255.f));
        }
        DestroyComp(comp);
        if (g_session->SendReliable(N::ReliableKind::PropVerbAsk, &p, sizeof(p)) && ++g_asked <= 6)
            UE_LOGI("prop_verb_sync: CLIENT a %s at eid %u -- told the host", c.tag == kTagZerogun ? "zero-g shot" : "disintegrator shot",
                    p.eid);
    }
    g_compsBefore.clear();
}

// CLIENT: a bunny egg's last bite starts the bunny's anger on the host, not here.
sg::Verdict OnBunnyEggPre(const sg::Call& c) {
    if (c.tag != kTagBunnyEgg || !Live()) return sg::Verdict::Run;
    N::PropVerbAskPayload p{};
    p.op = kOpBunnyEgg;
    if (g_session->SendReliable(N::ReliableKind::PropVerbAsk, &p, sizeof(p)) && ++g_asked <= 6)
        UE_LOGI("prop_verb_sync: CLIENT a bunny egg eaten -- told the host");
    return sg::Verdict::Cancel;
}

// CLIENT: a disc box's take or put runs on its copy; the list's change is asked of the host.
int32_t g_discsBefore = -1;
sg::Verdict OnDiscPre(const sg::Call& c) {
    g_discsBefore = -1;
    if ((c.tag != kTagDiscTake && c.tag != kTagDiscPut) || !Live() || !IsClass(c.object, kDiscBox)) return sg::Verdict::Run;
    if (const IntArr* const a = Discs(c.object)) g_discsBefore = a->num;
    return sg::Verdict::Run;
}
void OnDiscPost(const sg::Call& c) {
    if ((c.tag != kTagDiscTake && c.tag != kTagDiscPut) || g_discsBefore < 0 || !Live() || !IsClass(c.object, kDiscBox)) return;
    const IntArr* const a = Discs(c.object);
    const int32_t before = g_discsBefore;
    g_discsBefore = -1;
    if (!a || a->num == before) return;
    const EL::ElementId eid = EL::Registry::Get().EidForActor(c.object);
    if (eid == EL::kInvalidId) return;
    N::PropVerbAskPayload p{};
    p.eid = static_cast<uint32_t>(eid);
    p.op = a->num < before ? kOpDiscTake : kOpDiscPut;
    if (p.op == kOpDiscPut && a->num > 0) p._pad[0] = static_cast<uint8_t>(a->data[a->num - 1] & 0xFF);
    if (g_session->SendReliable(N::ReliableKind::PropVerbAsk, &p, sizeof(p)) && ++g_asked <= 6)
        UE_LOGI("prop_verb_sync: CLIENT a disc box's %s at eid %u -- told the host", p.op == kOpDiscTake ? "take" : "put", p.eid);
}

// CLIENT: a safe's opening is the host's: its copy unlocks and spawns the loot once.
sg::Verdict OnSafeOpenedPre(const sg::Call& c) {
    if (c.tag != kTagSafeOpened || !Live() || !IsClass(c.object, kSafe)) return sg::Verdict::Run;
    return Ask(c.object, kOpSafeOpen) ? sg::Verdict::Cancel : sg::Verdict::Run;
}

// EVERY PEER: a dream plush's sphere sets this machine's dream odds for whoever enters it; only this machine's own
// player's entry and leaving count (another player's body sets its own machine's).
sg::Verdict OnDreamPre(const sg::Call& c) {
    if ((c.tag != kTagDreamIn && c.tag != kTagDreamOut) || !g_session || !g_session->running()) return sg::Verdict::Run;
    const int32_t oo = c.locals ? R::FindPropertyOffset(c.function, L"OtherActor") : -1;
    void* const other = oo >= 0 ? *reinterpret_cast<void* const*>(c.locals + oo) : nullptr;
    if (!other || other == coop::players::Registry::Get().Local()) return sg::Verdict::Run;
    ++g_dreamsRefused;
    return sg::Verdict::Cancel;
}

// prop_argm_C: any use sets its saved `taken`. CLIENT: an ask the host sets.
sg::Verdict OnArgmPre(const sg::Call& c) {
    if (c.tag != kTagArgmUse || !Live() || !IsClass(c.object, kArgm) || Get(c.object, L"taken")) return sg::Verdict::Run;
    return Ask(c.object, kOpArgm) ? sg::Verdict::Cancel : sg::Verdict::Run;
}

// prop_radArgem_C: a shrimp's hit eats it (raises `i`, ten eat sounds, a pulse of light `s`, an achievement at 69).
// prop_unwiseArir_C: a shrimp's hit eats it (`i` up, a `shrimp_e` born, and by `i`'s odds a slap: `i` to none, sound
// `s`, a punch of the main player within 2 m); a varg's hit ends the game. prop_emptyFillablePot_C: a dirt clump's touch
// fills `dirtlevel` (at 5 it turns to `replacepotwith`), and its break drops its clumps. CLIENT: each is the host's,
// whose copy alone sees the hit or the touch; the births, the destroys and the swap cross on the prop lanes.
sg::Verdict OnHitPre(const sg::Call& c) {
    if (c.tag == kTagUnwiseHit && IsHost() && IsClass(c.object, kUnwise)) {
        const int32_t* const i = Int(c.object, L"i");
        g_unwiseBefore = i ? *i : 0;
        return sg::Verdict::Run;
    }
    if ((c.tag != kTagRadHit && c.tag != kTagUnwiseHit && c.tag != kTagPotDirt && c.tag != kTagPotBroken &&
         c.tag != kTagPotFire) || !Live())
        return sg::Verdict::Run;
    return sg::Verdict::Cancel;
}
// HOST: the hit's eat and slap, as `i` moved: up one an eat, back to none an eat and a slap.
void OnUnwiseHitPost(const sg::Call& c) {
    if (c.tag != kTagUnwiseHit || !IsHost() || !IsClass(c.object, kUnwise)) return;
    const int32_t* const i = Int(c.object, L"i");
    const int32_t now = i ? *i : 0;
    const uint32_t eid = EidOf(c.object);
    if (!eid || now == g_unwiseBefore) return;
    ++g_shots[eid];
    if (now == 0) ++g_slaps[eid];
}

void* SoundAsset(const wchar_t* name) {
    static std::unordered_map<std::wstring, void*> cache;
    auto it = cache.find(name);
    if (it != cache.end() && it->second && R::IsLive(it->second)) return it->second;
    void* found = nullptr;
    for (const wchar_t* cls : {L"SoundCue", L"SoundWave"}) {
        for (void* o : R::FindObjectsByClass(cls))
            if (o && R::IsLive(o) && R::NameEquals(R::NameOf(o), name)) {
                found = o;
                break;
            }
        if (found) break;
    }
    cache[name] = found;
    return found;
}
void PlayAt(void* o, const wchar_t* sound) {
    void* const snd = SoundAsset(sound);
    ue_wrap::FVector at{};
    if (snd && E::TryGetActorLocation(o, at)) E::PlaySoundAtLocation(o, snd, at, nullptr);
}

// CLIENT: an unwise arir's slap of this player, as the host's copy punches the host's: its own body within 2 m.
void SlapMe(void* o) {
    void* const me = coop::players::Registry::Get().Local();
    void* const s = Comp(o, L"s");
    ue_wrap::FVector from{}, to{};
    if (!me || !s || !E::TryGetActorLocation(me, to)) return;
    if (!E::TryGetComponentLocation(s, from)) return;
    const float dx = to.X - from.X, dy = to.Y - from.Y, dz = to.Z - from.Z;
    const float len = std::sqrt(dx * dx + dy * dy + dz * dz);
    if (len <= 0.f || len >= kSlapCm) return;
    const ue_wrap::FVector push{dx / len * 500.f, dy / len * 500.f, dz / len * 500.f};
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(me), L"punch"));
    if (!f.valid()) return;
    f.Set<ue_wrap::FVector>(L"fullBody", push);
    f.Set<ue_wrap::FVector>(L"boneImp", push);
    f.Set<R::FName>(L"bn1", ue_wrap::fname_utils::StringToFName(L"chest"));
    ue_wrap::Call(me, f);
}

// prop_ritualKnife_C: its stab out (montageEvent `stabout`) bloodies it (`bloody`, upd's material); its stab in checks
// the `altar_C` beside its player (`check`: four runes of their kinds there mint a lambert). prop_furfurPAltar_C: its
// two slots take their pieces as they touch them aligned (`has_1`, `has_2`, the piece attached), and its tick, both in,
// upright and a burning blood gib in `sphere`, wakes it (`activated`, its light, a sound, a furfur plush).
// CLIENT: a knife's blood is told to the host; a rune altar's check is the host's, of its own altar; a furfur altar's
// slots and waking are the host's (its pieces' places and its plush cross on the prop lanes).
void OnKnifeUpdPost(const sg::Call& c) {
    if (c.tag != kTagKnifeUpd || !Live() || !IsClass(c.object, kKnife) || !Get(c.object, L"bloody")) return;
    if (const uint32_t eid = EidOf(c.object); eid && g_bloodAsked.insert(eid).second) Ask(c.object, kOpBloody);
}
sg::Verdict OnAltarCheckPre(const sg::Call& c) {
    if (c.tag != kTagAltarCheck || !Live()) return sg::Verdict::Run;
    Ask(c.object, kOpAltar);
    return sg::Verdict::Cancel;
}
sg::Verdict OnFurPre(const sg::Call& c) {
    if ((c.tag != kTagFurSlot1 && c.tag != kTagFurSlot2 && c.tag != kTagFurTick) || !Live()) return sg::Verdict::Run;
    return sg::Verdict::Cancel;
}
// HOST: the rune altar nearest the asking player's body, within reach.
void* AltarNear(void* body) {
    ue_wrap::FVector by{};
    if (!body || !E::TryGetActorLocation(body, by)) return nullptr;
    static void* found[16];
    const int n = ue_wrap::world_instances::Find(L"altar_C", found, 16);
    void* best = nullptr;
    float bestD = kAltarReachCm * kAltarReachCm;
    for (int i = 0; i < n; ++i) {
        ue_wrap::FVector at{};
        if (!found[i] || !R::IsLive(found[i]) || !E::TryGetActorLocation(found[i], at)) continue;
        const float d = (at.X - by.X) * (at.X - by.X) + (at.Y - by.Y) * (at.Y - by.Y) + (at.Z - by.Z) * (at.Z - by.Z);
        if (d < bestD) {
            bestD = d;
            best = found[i];
        }
    }
    return best;
}
void ClientFlashes(uint64_t now) {
    for (size_t i = 0; i < g_flashes.size();) {
        if (now < g_flashes[i].until) { ++i; continue; }
        if (R::IsLive(g_flashes[i].altar)) SetVisible(g_flashes[i].altar, L"pointlight", false);
        g_flashes.erase(g_flashes.begin() + static_cast<ptrdiff_t>(i));
    }
}

// HOST: an obelisk freed by a client's hook, as its own hookTension frees it.
void HostLoosen(void* o, uint32_t eid) {
    g_loose.insert(eid);
    Run0(o, L"setPropProps");
    Sound(o, L"obelisk_loop", false);
    Sound(o, L"obelisk_on", false);
    if (void* const b = Comp(o, L"billboard")) {
        ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(b), L"SetVisibility"));
        if (f.valid() && f.Set<bool>(L"bNewVisibility", false) && f.Set<bool>(L"bPropagateToChildren", true)) ue_wrap::Call(b, f);
    }
}

void Sound(void* o, const wchar_t* name, bool on) {
    const int32_t off = R::FindPropertyOffset(R::ClassOf(o), name);
    void* const c = off >= 0 ? *reinterpret_cast<void**>(static_cast<char*>(o) + off) : nullptr;
    if (!c || !R::IsLive(c)) return;
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(c), on ? L"Activate" : L"Deactivate"));
    if (!f.valid()) return;
    if (on) f.Set<bool>(L"bReset", true);
    ue_wrap::Call(c, f);
}

// HOST: a client's crate alarm, as the crate's own first use runs it without its player's parts: the treehouse's tank
// shooter, else an Ariral slapper 100 m off (both cross as NPCs), then its alarm for 10 s.
struct Alarm { void* crate; uint64_t until; };
std::vector<Alarm> g_alarms;
void HostAlarm(void* o) {
    *Bool(o, L"alarm") = true;
    const int32_t os = R::FindPropertyOffset(R::ClassOf(o), L"slapper");
    void** const slapper = os >= 0 ? reinterpret_cast<void**>(static_cast<char*>(o) + os) : nullptr;
    if (slapper && !(*slapper && R::IsLive(*slapper))) {
        void* shooter = nullptr;
        const int32_t og = R::FindPropertyOffset(R::ClassOf(o), L"gamemode");
        void* const gm = og >= 0 ? *reinterpret_cast<void**>(static_cast<char*>(o) + og) : nullptr;
        if (gm && R::IsLive(gm)) {
            ue_wrap::ParamFrame k(R::FindDispatchFunctionCached(R::ClassOf(gm), L"getObjectFromKey"));
            void* tree = nullptr;
            if (k.valid() && k.Set<R::FName>(L"key", ue_wrap::fname_utils::StringToFName(L"treehouse")) && ue_wrap::Call(gm, k))
                tree = k.Get<void*>(L"output");
            if (tree && R::IsLive(tree) && IsClass(tree, L"treehouse_C")) {
                ue_wrap::ParamFrame t(R::FindDispatchFunctionCached(R::ClassOf(tree), L"tryspawntankshooter"));
                if (t.valid() && ue_wrap::Call(tree, t)) shooter = t.Get<void*>(L"output_get");
            }
        }
        if (!(shooter && R::IsLive(shooter))) {
            ue_wrap::FVector at{};
            E::TryGetActorLocation(o, at);
            const float a = static_cast<float>(::GetTickCount64() % 360) * 3.14159265f / 180.f;
            const ue_wrap::FVector to{at.X + 10000.f * std::cos(a), at.Y + 10000.f * std::sin(a), at.Z + 2500.f};
            const CR::Resolved r = CR::ResolveClass(L"arirSlapper_C", CR::AnyFamily(), CR::Load::Immediate);
            if (r.state == CR::ClassState::Found && r.cls) *slapper = E::SpawnActor(r.cls, to);
        }
    }
    UE_LOGI("prop_verb_sync: HOST arir crate alarm -- its Ariral %ls", slapper && *slapper && R::IsLive(*slapper)
                                                                          ? R::ClassNameOf(*slapper).c_str() : L"(the treehouse's, or none)");
    g_alarms.push_back({o, ::GetTickCount64() + kAlarmMs});
    Sound(o, L"arircratealarm", true);
}
void HostAlarms(uint64_t now) {
    for (size_t i = 0; i < g_alarms.size();) {
        Alarm& a = g_alarms[i];
        if (now < a.until) { ++i; continue; }
        if (R::IsLive(a.crate)) {
            Sound(a.crate, L"arircratealarm", false);
            Sound(a.crate, L"arircratealarm_s", true);
            if (bool* const b = Bool(a.crate, L"alarm")) *b = false;
        }
        g_alarms.erase(g_alarms.begin() + static_cast<ptrdiff_t>(i));
    }
}

// HOST: each chest's and hive's state, named to every client when it changes and to a joiner.
void HostSweep(uint64_t now) {
    const bool on = g_session->connected();
    bool joiner[N::kMaxPeers] = {};
    bool any = false;
    for (int slot = 1; slot < static_cast<int>(N::kMaxPeers); ++slot) {
        const bool ready = on && g_session->IsSlotWorldReady(slot);
        if (ready && !g_ready[slot]) any = joiner[slot] = true;
        g_ready[slot] = ready;
    }
    if (!on || (now < g_nextSweep && !any)) return;
    g_nextSweep = now + kSweepMs;
    // The concrete classes of the swept kinds (each base and its subclasses, the pot's two smaller kinds among them), found
    // once per change of the index's class set: asking for each kind's instances walked every listed class, 40 times a
    // pass, four passes a second (about 6 ms each on a lived-in save).
    static const wchar_t* const kSwept[] = {kChest, kHive, kNest, kCrate, kLamp, kRune, kDodec, kObelisk, kVaccine, kSky, kToy, kSauce, kDuc, kLlama,
                               kDream, kMotion, kArgm, kRad, kUnwise, kPot, kKnife, kFur, kPizza, kScuba, kTripod, kStack, kRoll,
                               kCompost, kVarg, kWire, kArg2, kSwitch, kPie, kShrimp, kOilLamp, kClock, kGastank, kYogurt,
                               kLibrarian, kDiscBox};
    static uint64_t s_version = ~0ull;
    static void* s_bases[std::size(kSwept)] = {};
    static std::vector<void*> s_classes;
    bool rebuild = ue_wrap::object_index::ClassSetVersion() != s_version;
    for (size_t i = 0; i < std::size(kSwept); ++i) {
        void* const b = ue_wrap::object_index::ClassByName(kSwept[i]);
        rebuild = rebuild || b != s_bases[i];
        s_bases[i] = b;
    }
    if (rebuild) {
        s_version = ue_wrap::object_index::ClassSetVersion();
        s_classes.clear();
        ue_wrap::object_index::ForEachClass(
            [](void* ctx, void* cls, void*) {
                int hops = 0;
                for (void* c = cls; c && hops < 16; c = R::SuperStructOf(c), ++hops)
                    for (void* b : s_bases)
                        if (b && c == b) {
                            static_cast<std::vector<void*>*>(ctx)->push_back(cls);
                            return;
                        }
            },
            &s_classes);
    }
    {
        static std::vector<void*> found;
        found.clear();
        for (void* cls : s_classes)
            ue_wrap::object_index::ForEachInstance(
                cls, [](void* ctx, void* obj, int32_t) { static_cast<std::vector<void*>*>(ctx)->push_back(obj); }, &found);
        const int n = static_cast<int>(found.size());
        for (int i = 0; i < n; ++i) {
            if (!found[i] || !R::IsLive(found[i]) || R::NameStartsWith(R::NameOf(found[i]), L"Default__")) continue;
            const EL::ElementId eid = EL::Registry::Get().EidForActor(found[i]);
            if (eid == EL::kInvalidId) continue;
            const uint32_t id = static_cast<uint32_t>(eid);
            const N::PropVerbStatePayload p = StateOf(found[i], id);
            N::PropVerbStatePayload q = p;
            q.catchUp = 1;
            for (int slot = 1; slot < static_cast<int>(N::kMaxPeers); ++slot)
                if (joiner[slot]) g_session->SendReliableToSlot(slot, N::ReliableKind::PropVerbState, &q, sizeof(q));
            // The honey's count is sent only as it changes the hive's look: a roll each tick would be a message each tick.
            // A tripod's angles and a disc box's kinds are their state, so their value is part of what changes.
            const uint64_t sig = (static_cast<uint64_t>(p.kind) << 40) | (static_cast<uint64_t>(p.flags) << 32) |
                                 (p.kind == kKindTripod || p.kind == kKindDiscs ? static_cast<uint32_t>(p.value) : 0u);
            auto it = g_told.find(id);
            if (it == g_told.end()) {
                g_told[id] = sig;
                continue;
            }
            if (it->second == sig) continue;
            it->second = sig;
            if (g_session->SendReliable(N::ReliableKind::PropVerbState, &p, sizeof(p)) && ++g_states &&
                ++g_toldKind[p.kind & 31] <= 3)
                UE_LOGI("prop_verb_sync: HOST %s eid %u is %u -- named to every client",
                        KindName(p.kind), id, p.flags);
        }
    }
}

struct Watch {
    const ue_wrap::facts::Function* row;
    int tag;
    sg::PreFn pre;
    sg::PostFn post;
};
const Watch kWatches[] = {
    {&kRowChestAction, kTagChestAction, &OnChestActionPre, nullptr}, {&kRowChestKey, kTagChestKey, &OnChestKeyPre, nullptr},
    {&kRowHiveRoll, kTagHiveRoll, &OnHiveRollPre, nullptr},        {&kRowHiveUse, kTagHiveUse, &OnHiveUsePre, &OnHiveUsePost},
    {&kRowCrateUse, kTagCrateUse, &OnCrateUsePre, nullptr},        {&kRowLampUse, kTagLampUse, &OnLampUsePre, nullptr},
    {&kRowRuneUse, kTagRuneUse, &OnRuneUsePre, nullptr},           {&kRowObeliskWalk, kTagObeliskWalk, &OnObeliskWalkPre, nullptr},
    {&kRowObeliskHook, kTagObeliskHook, &OnObeliskHookPre, nullptr}, {&kRowVaccineUse, kTagVaccineUse, &OnVaccinePre, nullptr},
    {&kRowVaccineRmb, kTagVaccineRmb, &OnVaccinePre, nullptr},     {&kRowSkyUse, kTagSkyUse, &OnSkyPre, nullptr},
    {&kRowToyUse, kTagToyUse, &OnToyPre, nullptr},                 {&kRowSauceTick, kTagSauceTick, &OnSauceTickPre, nullptr},
    {&kRowDucGraph, kTagDucGraph, &OnDucGraphPre, nullptr},        {&kRowDucTick, kTagDucTick, &OnDucTickPre, nullptr},
    {&kRowDucUse, kTagDucUse, &OnDucUsePre, nullptr},              {&kRowLlamaCheck, kTagLlamaCheck, &OnRefusePre, nullptr},
    {&kRowDreamIn, kTagDreamIn, &OnDreamPre, nullptr},             {&kRowDreamOut, kTagDreamOut, &OnDreamPre, nullptr},
    {&kRowDreamFire, kTagDreamFire, &OnRefusePre, nullptr},        {&kRowDreamWater, kTagDreamWater, &OnRefusePre, nullptr},
    {&kRowMotionSense, kTagMotionSense, &OnRefusePre, nullptr},    {&kRowArgmUse, kTagArgmUse, &OnArgmPre, nullptr},
    {&kRowRadHit, kTagRadHit, &OnHitPre, nullptr},                 {&kRowUnwiseHit, kTagUnwiseHit, &OnHitPre, &OnUnwiseHitPost},
    {&kRowPotDirt, kTagPotDirt, &OnHitPre, nullptr},               {&kRowPotBroken, kTagPotBroken, &OnHitPre, nullptr},
    {&kRowPotFire, kTagPotFire, &OnHitPre, nullptr},               {&kRowKnifeUpd, kTagKnifeUpd, nullptr, &OnKnifeUpdPost},
    {&kRowAltarCheck, kTagAltarCheck, &OnAltarCheckPre, nullptr},  {&kRowFurSlot1, kTagFurSlot1, &OnFurPre, nullptr},
    {&kRowFurSlot2, kTagFurSlot2, &OnFurPre, nullptr},             {&kRowFurTick, kTagFurTick, &OnFurPre, nullptr},
    {&kRowPizzaAction, kTagPizzaAction, &OnPizzaActionPre, &OnPizzaActionPost},
    {&kRowSliceFood, kTagSlice, &OnSlicePre, nullptr},             {&kRowSliceSteak, kTagSlice + 1, &OnSlicePre, nullptr},
    {&kRowSliceCarrot, kTagSlice + 2, &OnSlicePre, nullptr},       {&kRowSliceFish, kTagSlice + 3, &OnSlicePre, nullptr},
    {&kRowSliceCheese, kTagSlice + 4, &OnSlicePre, nullptr},       {&kRowSlicePotato, kTagSlice + 5, &OnSlicePre, nullptr},
    {&kRowSlicePotatoH, kTagSlice + 6, &OnSlicePre, nullptr},      {&kRowSliceGib, kTagSlice + 7, &OnSlicePre, nullptr},
    {&kRowSpatulaFlip, kTagSpatulaFlip, &OnSpatulaFlipPre, nullptr},
    {&kRowTripodAngle, kTagTripodAngle, nullptr, &OnTripodAnglePost},
    {&kRowRollHit, kTagRollHit, &OnRefusePre, nullptr},
    {&kRowBananaEaten, kTagBananaEaten, &OnEatenPre, nullptr},
    {&kRowFoodBoxEaten, kTagFoodBoxEaten, &OnEatenPre, nullptr},
    {&kRowCompostFreeze, kTagCompostFreeze, &OnRefusePre, nullptr},
    {&kRowVargCoal, kTagVargCoal, &OnRefusePre, nullptr},
    {&kRowVargWater, kTagVargWater, &OnRefusePre, nullptr},
    {&kRowTioHit, kTagTioHit, &OnTioHitPre, nullptr},
    {&kRowGooseBroken, kTagGooseBroken, &OnGooseBrokenPre, nullptr},
    {&kRowJarWater, kTagJarWater, &OnRefusePre, nullptr},
    {&kRowArg2Hit, kTagArg2Hit, &OnRefusePre, nullptr},
    {&kRowSafeOpened, kTagSafeOpened, &OnSafeOpenedPre, nullptr},
    {&kRowPopcorn, kTagPopcorn, &OnRefusePre, nullptr},
    {&kRowTimeclock, kTagTimeclock, &OnRefusePre, nullptr},
    {&kRowPieTake, kTagPieTake, &OnCountTakePre, &OnCountTakePost},
    {&kRowShrimpTake, kTagShrimpTake, &OnCountTakePre, &OnCountTakePost},
    {&kRowLambertHeal, kTagLambertHeal, &OnLambertHealPre, nullptr},
    {&kRowIgpMicrowave, kTagIgpMicrowave, &OnRefusePre, nullptr},
    {&kRowGravgunCharge, kTagGravgunCharge, &OnRefusePre, nullptr},
    {&kRowBoarTick, kTagBoarTick, &OnRefusePre, nullptr},
    {&kRowBoarTouch, kTagBoarTouch, &OnRefusePre, nullptr},
    {&kRowPumpkinTake, kTagPumpkinTake, &OnPumpkinTakePre, nullptr},
    {&kRowSoftTick, kTagSoftTick, &OnSoftPhysgunPre, nullptr},
    {&kRowSoftCharge, kTagSoftCharge, &OnSoftPhysgunPre, nullptr},
    {&kRowGastankUse, kTagGastankUse, &OnGastankUsePre, &OnGastankUsePost},
    {&kRowCookinatorFired, kTagCookinator, &OnCookinatorPre, nullptr},
    {&kRowYogurtEat, kTagYogurtEat, &OnCountTakePre, &OnCountTakePost},
    {&kRowLibrarianIgnite, kTagLibrarianIgnite, &OnLibrarianIgnitePre, nullptr},
    {&kRowCarAlarm, kTagCarAlarm, nullptr, &OnCarAlarmPost},
    {&kRowZerogunShot, kTagZerogun, &OnGunCompPre, &OnGunCompPost},
    {&kRowDisintShot, kTagDisint, &OnGunCompPre, &OnGunCompPost},
    {&kRowDiscTake, kTagDiscTake, &OnDiscPre, &OnDiscPost},
    {&kRowDiscPut, kTagDiscPut, &OnDiscPre, &OnDiscPost},
    {&kRowBunnyEggEaten, kTagBunnyEgg, &OnBunnyEggPre, nullptr},
};

}  // namespace

bool OnCue(const coop::net::EventCuePayload& p) {
    if (p.cueId != kCueCarAlarm) return false;
    void* const car = GamemodeCar();
    if (!car || IsHost()) return true;
    g_alarmReplay = true;
    Run0(car, L"alarm");
    g_alarmReplay = false;
    static int s_said = 0;
    if (++s_said <= 6) UE_LOGI("prop_verb_sync: CLIENT the host's car alarm sounded on this copy");
    return true;
}

void Install(N::Session* session) {
    g_session = session;
    if (g_watched) return;
    g_watched = true;
    for (const Watch& w : kWatches)
        if (!sg::WatchName(*w.row, w.tag, w.pre, w.post))
            UE_LOGE("prop_verb_sync: the watch on %ls.%ls was refused", w.row->Class(), w.row->Name());
}

void Tick() {
    if (g_watched && !g_settled) {
        sg::ResolvePendingNames();
        bool settled = true, live = true;
        for (const Watch& w : kWatches) {
            settled = settled && sg::NameWatchSettled(*w.row, w.tag);
            live = live && sg::NameWatchLive(*w.row, w.tag);
        }
        if (settled) {
            g_settled = true;
            if (live)
                UE_LOGI("prop_verb_sync: the watches on its %d rows are live", static_cast<int>(std::size(kWatches)));
            else
                UE_LOGE("prop_verb_sync: a prop verb watch is not live -- that prop's state stays each machine's own");
        }
    }
    if (IsClient()) ClientFlashes(::GetTickCount64());
    if (IsClient() && g_session->connected()) ClientClocks(::GetTickCount64());
    if (g_session && g_session->running()) TieBalloons(::GetTickCount64());
    if (IsHost()) {
        HostAlarms(::GetTickCount64());
        HostSweep(::GetTickCount64());
    }
}

// HOST: a client's eaten banana or food box: its leftover spawned where the food is (its world copy, still standing ahead of the
// eat's commit) or, eaten from the hand, at the eater (its hand holding that food); one a second per slot.
uint64_t g_leftoverAt[N::kMaxPeers] = {};
void HostLeftover(int slot, const N::PropVerbAskPayload& p, void* food, void* body) {
    const uint8_t kind = p._pad[0];
    const wchar_t* const foodCls = kind == 1 ? L"prop_food_banana_C" : L"prop_foodBox_C";
    const uint64_t now = ::GetTickCount64();
    const bool world = p.eid != 0;
    ue_wrap::FVector at{}, by{};
    const char* why = (kind != 1 && kind != 2) || p._pad[1] || p._pad[2]       ? "an unknown leftover"
                      : g_leftoverAt[slot] && now < g_leftoverAt[slot] + 1000u ? "too soon"
                      : !body || !E::TryGetActorLocation(body, by)             ? "no body"
                      : world && !IsKind(food, foodCls)                        ? "no such food"
                      : !world && !coop::hand_item::HeldClassIsA(static_cast<uint8_t>(slot), foodCls) ? "not in its hand"
                                                                                : nullptr;
    if (!why && world) {
        E::TryGetActorLocation(food, at);
        if ((at.X - by.X) * (at.X - by.X) + (at.Y - by.Y) * (at.Y - by.Y) + (at.Z - by.Z) * (at.Z - by.Z) > kReachCm * kReachCm)
            why = "not within reach";
    }
    if (why) {
        if (++g_refused <= 6) UE_LOGW("prop_verb_sync: HOST slot %d's leftover refused (%s)", slot, why);
        return;
    }
    g_leftoverAt[slot] = now;
    if (!world) at = by;
    void* const gamemode = ue_wrap::world_singleton::Gamemode();
    void* const fn = gamemode ? R::FindFunction(R::ClassOf(gamemode), L"spawnPropThroughGamemode") : nullptr;
    ue_wrap::ParamFrame f(fn);
    const R::FName row = ue_wrap::fname_utils::StringToFName(kind == 1 ? L"banana_p" : L"g_foodbox");
    const ue_wrap::FTransform xform = ue_wrap::MakeTransform(at);
    const bool made = f.valid() && f.SetRaw(L"prop", &row, sizeof(row)) && f.SetRaw(L"InputPin", &xform, sizeof(xform)) &&
                      f.Set<int32_t>(L"Amount", 1) && ue_wrap::Call(gamemode, f);
    if (++g_taken <= 6)
        UE_LOGI("prop_verb_sync: HOST slot %d's eaten %s left its %s (ok=%d)", slot, kind == 1 ? "banana" : "food box",
                kind == 1 ? "husk" : "empty box", made ? 1 : 0);
}

void OnAsk(int senderSlot, const N::PropVerbAskPayload& p) {
    if (!IsHost() || senderSlot <= 0 || senderSlot >= static_cast<int>(N::kMaxPeers)) return;
    if (p.op == kOpBunnyEgg) {
        // The egg's own check: a spawner starts only when none runs. The eaten egg itself is gone with its last bite.
        static uint64_t s_at = 0;
        const uint64_t at = ::GetTickCount64();
        bool running = false;
        for (void* o : R::FindObjectsByClass(L"bunnySpawner_C"))
            running = running || (o && R::IsLive(o) && !R::NameStartsWith(R::NameOf(o), L"Default__"));
        void* const cls = running || (s_at && at < s_at + 2000) ? nullptr : ue_wrap::object_index::ClassByName(L"bunnySpawner_C");
        if (cls && E::SpawnActor(cls, ue_wrap::FVector{})) {
            s_at = at;
            if (++g_taken <= 6) UE_LOGI("prop_verb_sync: HOST slot %d's bunny egg eaten -- the bunny spawner started", senderSlot);
        }
        return;
    }
    if (p.op == kOpCarAlarm) {
        // The keys work from anywhere: only the rate is judged. The asker's own car beeped already.
        static uint64_t s_at[N::kMaxPeers] = {};
        const uint64_t at = ::GetTickCount64();
        void* const car = GamemodeCar();
        if (!car || (s_at[senderSlot] && at < s_at[senderSlot] + 500)) return;
        s_at[senderSlot] = at;
        g_alarmReplay = true;
        Run0(car, L"alarm");
        g_alarmReplay = false;
        SendAlarmCue(senderSlot);
        if (++g_taken <= 6) UE_LOGI("prop_verb_sync: HOST sounded slot %d's car alarm", senderSlot);
        return;
    }
    if (p.op == kOpAltar) {
        coop::RemotePlayer* const who = coop::players::Registry::Get().Puppet(static_cast<uint8_t>(senderSlot));
        void* const altar = AltarNear(who && who->valid() ? who->GetActor() : nullptr);
        const uint64_t at = ::GetTickCount64();
        if (!altar || (g_lastAt[senderSlot] && at < g_lastAt[senderSlot] + kGapMs)) {
            if (++g_refused <= 6) UE_LOGW("prop_verb_sync: HOST slot %d's rune altar check refused (%s)", senderSlot,
                                          altar ? "too soon" : "no rune altar near");
            return;
        }
        g_lastAt[senderSlot] = at;
        Run0(altar, L"check");
        if (++g_taken <= 6) UE_LOGI("prop_verb_sync: HOST ran slot %d's rune altar check", senderSlot);
        return;
    }
    void* const o = EL::LiveActorOfType(static_cast<EL::ElementId>(p.eid), EL::ElementType::Prop);
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(static_cast<uint8_t>(senderSlot));
    void* const body = rp && rp->valid() ? rp->GetActor() : nullptr;
    if (p.op == kOpLeftover) {
        HostLeftover(senderSlot, p, o, body);
        return;
    }
    ue_wrap::FVector at{}, by{};
    const bool chest = IsClass(o, kChest), hive = IsClass(o, kHive), crate = IsClass(o, kCrate);
    const bool lamp = IsClass(o, kLamp), rune = IsClass(o, kRune), obelisk = IsClass(o, kObelisk);
    const bool vaccine = IsClass(o, kVaccine), sky = IsClass(o, kSky), toy = IsClass(o, kToy), duc = IsClass(o, kDuc);
    const bool argm = IsClass(o, kArgm), knife = IsClass(o, kKnife), pizza = IsClass(o, kPizza);
    bool sliceable = false;
    for (const wchar_t* cls : kSliceable) sliceable = sliceable || IsKind(o, cls);
    const bool flippable = p.op == kOpFlip && o && R::IsLive(o);   // any prop the lane keys: the flip reads only its body
    const bool tripod = IsClass(o, kTripod), tio = IsClass(o, kTio), goose = IsClass(o, kGoose), safe = IsClass(o, kSafe), counted = CountField(o) != nullptr, clock = IsClass(o, kClock), pumpkin = IsClass(o, kPumpkin);
    const bool tank = IsClass(o, kGastank);
    const bool cookable = p.op == kOpCook && IsKind(o, L"prop_cookingFood_C");
    const bool librarian = IsClass(o, kLibrarian);
    const bool shot = (p.op == kOpZeroG || p.op == kOpDisint) && o && R::IsLive(o);   // any prop the lane keys
    const bool discBox = IsClass(o, kDiscBox);
    const bool ours = discBox || shot || IsClass(o, kYogurt) || librarian || cookable || tank || pumpkin || clock || counted || safe || goose || tio || chest || hive || crate || lamp || rune || obelisk || vaccine || sky || toy || duc || argm || knife || pizza ||
                      sliceable || flippable || tripod;
    const uint32_t turn = static_cast<uint32_t>(p._pad[0]) | (static_cast<uint32_t>(p._pad[1]) << 8) |
                          (static_cast<uint32_t>(p._pad[2]) << 16);
    int32_t ax = 0, ay = 0, az = 0;
    // A cookinator shoots: its target stands as far as its shot carries.
    const float reachCm = obelisk ? kObeliskReachCm : knife ? kKnifeReachCm : cookable ? 3000.f : shot ? 5000.f : kReachCm;   // a held knife's copy lags its holder
    // A TV remote in the asker's hand presses its linked prop from anywhere (its RMB runs the prop's own action).
    const bool remote = coop::hand_item::HeldClassIs(static_cast<uint8_t>(senderSlot), L"prop_tvremote_C");
    const bool reach = ours && body && E::TryGetActorLocation(o, at) && E::TryGetActorLocation(body, by) &&
                       (remote || (at.X - by.X) * (at.X - by.X) + (at.Y - by.Y) * (at.Y - by.Y) + (at.Z - by.Z) * (at.Z - by.Z) <=
                                      reachCm * reachCm);
    const uint64_t now = ::GetTickCount64();
    // A tripod's turns come as fast as its wheel steps, each only when its angles moved: the gap is not theirs.
    // A goose breaks however it was struck (a throw, a blast): its break is asked from wherever the asker stands, once.
    const bool soon = p.op != kOpTurn && p.op != kOpTioHit && p.op != kOpGooseBreak && g_lastAt[senderSlot] &&
                      now < g_lastAt[senderSlot] + kGapMs;
    const char* why = !ours                                                              ? "no prop of this lane"
                      : !reach && p.op != kOpGooseBreak                                  ? "not within reach"
                      : soon                                                             ? "too soon"
                      : p.op == kOpOpen && !(chest && Get(o, L"hasKey") && !Get(o, L"opened")) ? "no key, or open"
                      : p.op == kOpGold && !(chest && Get(o, L"hasGold"))                ? "no gold"
                      : p.op == kOpBees && !(hive && !Get(o, L"hasBees"))                ? "bees already"
                      : p.op == kOpHoney && !(hive && Get(o, L"full"))                   ? "not full here"
                      : p.op == kOpAlarm && !(crate && !Get(o, L"alarm"))                ? "no crate, or alarmed"
                      : p.op == kOpLamp && !lamp                                         ? "no lamp"
                      : p.op == kOpRune && !rune                                         ? "no rune"
                      : p.op == kOpWake && !(obelisk && !CompActive(o, L"obelisk_loop"))   ? "no obelisk, or awake"
                      : p.op == kOpPull && !(obelisk && !g_loose.count(p.eid))           ? "no obelisk, or loose"
                      : p.op == kOpVaccine && !(vaccine && !Get(o, L"used"))             ? "no vaccine, or used"
                      : p.op == kOpSky && !sky                                           ? "no sky piece"
                      : p.op == kOpToy && !(toy && !Comp(o, L"a"))                       ? "no toy, or flying"
                      : p.op == kOpQuack && !duc                                         ? "no duck"
                      : p.op == kOpArgm && !(argm && !Get(o, L"taken"))                  ? "no argm, or taken"
                      : p.op == kOpBloody && !knife                                      ? "no knife"
                      : p.op == kOpLid && !pizza                                         ? "no pizza"
                      : p.op == kOpBite && !(pizza && Int(o, L"health") && *Int(o, L"health") > 0) ? "no pizza, or eaten"
                      : p.op == kOpSlice && !sliceable                                   ? "nothing to slice"
                      : p.op == kOpTurn && !(tripod && UnpackAngles(turn, ax, ay, az))  ? "no tripod, or angles out of range"
                      : p.op == kOpTioHit && !tio                                        ? "no Tio"
                      : p.op == kOpGooseBreak && !(goose && !g_doneOnce.count(p.eid)) ? "no goose, or broken"
                      : p.op == kOpSafeOpen && !(safe && !g_doneOnce.count(p.eid))    ? "no safe, or opened"
                      : p.op == kOpCountDown && !(counted && Int(o, CountField(o)) && *Int(o, CountField(o)) > 0) ? "nothing to count off"
                      : p.op == kOpClock && !clock                                         ? "no clock"
                      : p.op == kOpPumpkin && !pumpkin                                     ? "no pumpkin"
                      : p.op == kOpDrain && !(tank && Float(o, L"fuel") && *Float(o, L"fuel") > 0.f) ? "no tank, or empty"
                      : p.op == kOpCook && !cookable                                     ? "no cooking food"
                      : p.op == kOpLibrarian && !(librarian && !Get(o, L"lig"))          ? "no librarian, or lit"
                      : p.op == kOpYogurtOpen && !(IsClass(o, kYogurt) && !Get(o, L"open")) ? "no yogurt, or open"
                      : shot && !E::IsActorRootSimulatingPhysics(o)                      ? "not a physics prop here"
                      : p.op == kOpDiscTake && !(discBox && Discs(o) && Discs(o)->num > 0) ? "no disc box, or empty"
                      : p.op == kOpDiscPut && !(discBox && Discs(o) && Discs(o)->num < kMaxDiscs && p._pad[0] <= 2) ? "no disc box, or full"
                      : p.op < kOpOpen || p.op > kOpDiscPut || p.op == kOpCarAlarm || p.op == kOpBunnyEgg || p.op == kOpLeftover || p.op == kOpAltar ? "an unknown ask"
                                                                                         : nullptr;
    if (why) {
        if (++g_refused <= 6) UE_LOGW("prop_verb_sync: HOST slot %d's ask %u at eid %u refused (%s)", senderSlot, p.op, p.eid, why);
        return;
    }
    g_lastAt[senderSlot] = now;
    if (p.op == kOpOpen) {
        ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(o), L"actionOptionIndex"));
        if (f.valid() && f.Set<void*>(L"player", body) && f.Set<uint8_t>(L"action", 4)) ue_wrap::Call(o, f);
    } else if (p.op == kOpGold) {
        *Bool(o, L"hasGold") = false;
        Upd(o);
        ue_wrap::economy::AddPoints(kGoldPoints);   // the shared balance: the host's
    } else if (p.op == kOpAlarm) {
        HostAlarm(o);
    } else if (p.op == kOpLamp || p.op == kOpRune) {
        ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(o), L"actionOptionIndex"));
        if (f.valid() && f.Set<void*>(L"player", body) && f.Set<uint8_t>(L"action", 4)) ue_wrap::Call(o, f);
    } else if (p.op == kOpWake) {
        // Its walk box's touch, as that player's body: the box shuts and the 10 s wake runs here.
        ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(o), kRowObeliskWalk.Name()));
        if (f.valid()) {
            f.Set<void*>(L"OtherActor", body);
            ue_wrap::Call(o, f);
        }
    } else if (p.op == kOpPull) {
        HostLoosen(o, p.eid);
    } else if (p.op == kOpVaccine) {
        *Bool(o, L"used") = true;
        Run0(o, L"Init");
    } else if (p.op == kOpSky) {
        Run0(o, L"Capture");
        ++g_shots[p.eid];
    } else if (p.op == kOpToy) {
        Run0(o, L"Activate");
    } else if (p.op == kOpQuack) {
        Sound(o, L"qwak", true);
    } else if (p.op == kOpArgm) {
        *Bool(o, L"taken") = true;
    } else if (p.op == kOpBloody) {
        *Bool(o, L"bloody") = true;
        Upd(o);
    } else if (p.op == kOpTioHit) {
        // Its own hit, as that player's swing: its count, and past 50 its gift (a host birth, which crosses).
        ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(o), L"addDamage"));
        if (f.valid() && f.Set<void*>(L"actor", body) && f.Set<float>(L"damage", 1.f)) ue_wrap::Call(o, f);
    } else if (p.op == kOpPumpkin) {
        // Its own take, as that player's: the Halloween master counts it and the pumpkin ends (its destroy crosses).
        ue_wrap::prop_use::CallActionOptionIndex(o, body, nullptr, {}, 4, nullptr);
    } else if (p.op == kOpClock) {
        // The asker's alarm: the sweep names it to every player.
        WriteClock(o, static_cast<uint32_t>(p._pad[0]) | (static_cast<uint32_t>(p._pad[1]) << 8));
    } else if (p.op == kOpDiscTake || p.op == kOpDiscPut) {
        // The asker's stick left the box or went in: the host's list follows, redrawn by its own gen.
        const IntArr* const a = Discs(o);
        int32_t kinds[kMaxDiscs] = {};
        int32_t n = a->num;
        for (int32_t i = 0; i < n; ++i) kinds[i] = a->data[i];
        if (p.op == kOpDiscTake) --n;
        else kinds[n++] = p._pad[0];
        if (SetDiscs(o, kinds, n)) Run0(o, L"gen");
    } else if (p.op == kOpZeroG || p.op == kOpDisint) {
        // The gun's own component on the host's copy; a disintegrator's push along the asker's forward.
        void* const comp = AddComp(o, p.op == kOpZeroG ? L"comp_zerog_C" : L"comp_disintegrate_C");
        if (comp && p.op == kOpDisint) {
            const float yaw = static_cast<float>(p._pad[0]) / 255.f * 6.2831853f - 3.14159265f;
            const float pitch = static_cast<float>(p._pad[1]) / 255.f * 3.14159265f - 1.5707963f;
            const ue_wrap::FVector v{std::cos(pitch) * std::cos(yaw), std::cos(pitch) * std::sin(yaw), std::sin(pitch)};
            if (const int32_t off = R::FindPropertyOffset(R::ClassOf(comp), L"force"); off >= 0)
                std::memcpy(static_cast<char*>(comp) + off, &v, sizeof(v));
        }
        if (++g_taken <= 6) UE_LOGI("prop_verb_sync: HOST slot %d's %s on eid %u (added=%d)", senderSlot,
                                    p.op == kOpZeroG ? "zero-g shot" : "disintegrator shot", p.eid, comp ? 1 : 0);
    } else if (p.op == kOpYogurtOpen) {
        // Opened, with the cap the asker's roll gave it.
        if (bool* const open = Bool(o, L"open")) *open = true;
        if (bool* const cap = Bool(o, L"cap")) *cap = p._pad[0] != 0;
        Run0(o, L"set");
    } else if (p.op == kOpLibrarian) {
        // Its own light on the host's copy: the sweep names it.
        Run0(o, L"attemptIgnite");
    } else if (p.op == kOpCook) {
        // The food's own cook, on the host's copy: the cooked food is the host's birth.
        Run0(o, L"cookItem");
    } else if (p.op == kOpDrain) {
        // The fuel the asker's can took, off the host's tank.
        const float took = static_cast<float>(static_cast<uint32_t>(p._pad[0]) | (static_cast<uint32_t>(p._pad[1]) << 8)) / 100.f;
        float* const f = Float(o, L"fuel");
        *f = std::fmax(0.f, *f - std::fmin(took, 100.f));
    } else if (p.op == kOpCountDown) {
        // One off the host's count: the slice or shrimp itself was the taker's (a hand's, or a birth the host made).
        --*Int(o, CountField(o));
        UpdCount(o);
    } else if (p.op == kOpSafeOpen) {
        // Unlocked and opened once: the loot is the host's births.
        g_doneOnce.insert(p.eid);
        if (bool* const locked = Bool(o, L"locked")) *locked = false;
        Run0(o, L"opened");
        Run0(o, L"updLock");
    } else if (p.op == kOpGooseBreak) {
        // Its own break: the 100 Rufus are host births, mirrored on every peer. The goose's end is the asker's destroy.
        g_doneOnce.insert(p.eid);
        Run0(o, L"broken");
    } else if (p.op == kOpTurn) {
        TurnTo(o, ax, ay, az);   // the sweep names the angles to every player
    } else if (p.op == kOpFlip) {
        // The spatula's own flip, on the host's copy with the asker's facing.
        const int32_t mo = R::FindPropertyOffset(R::ClassOf(o), L"StaticMesh");
        void* const mesh = mo >= 0 ? *reinterpret_cast<void**>(static_cast<char*>(o) + mo) : nullptr;
        void* const comp = mesh ? mesh : E::RootComponentOf(o);
        const ue_wrap::FVector fwd = E::GetActorForwardVector(body);
        ue_wrap::ParamFrame lin(comp ? R::FindDispatchFunctionCached(R::ClassOf(comp), L"SetPhysicsLinearVelocity") : nullptr);
        if (lin.valid() && lin.Set<ue_wrap::FVector>(L"NewVel", ue_wrap::FVector{0.f, 0.f, 300.f}) && lin.Set<bool>(L"bAddToCurrent", true))
            ue_wrap::Call(comp, lin);
        ue_wrap::ParamFrame ang(comp ? R::FindDispatchFunctionCached(R::ClassOf(comp), L"SetPhysicsAngularVelocityInDegrees") : nullptr);
        if (ang.valid() && ang.Set<ue_wrap::FVector>(L"NewAngVel", ue_wrap::FVector{fwd.X * 300.f, fwd.Y * 300.f, fwd.Z * 300.f}) &&
            ang.Set<bool>(L"bAddToCurrent", true))
            ue_wrap::Call(comp, ang);
    } else if (p.op == kOpSlice) {
        Run0(o, L"slice");   // its pieces are host-born and its end the host's destroy, both of which reach every peer
    } else if (p.op == kOpLid) {
        // The box's own lid verb, as that player's press: `open` flips and the lid plays.
        ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(o), L"actionOptionIndex"));
        if (f.valid() && f.Set<void*>(L"player", body) && f.Set<uint8_t>(L"action", 10)) ue_wrap::Call(o, f);
    } else if (p.op == kOpBite) {
        // The slice the client ate: its food was its own player's, the pizza is the host's.
        int32_t* const h = Int(o, L"health");
        *h -= 1;
        Run0(o, L"updSlices");
        if (*h <= 0) Run0(o, L"pizzaEaten");
    } else if (p.op == kOpBees) {
        *Bool(o, L"hasBees") = true;
        Upd(o);
    } else {
        *Bool(o, L"full") = false;
        if (int32_t* const h = Int(o, L"honey")) *h = 0;
        Upd(o);
        // A collection angers the hive: its own body sends a wasp swarm for a minute (a world actor the host mirrors; the
        // asker's own swarm is refused there as every client's is).
        void* const cls = ue_wrap::object_index::ClassByName(L"waspSwarm_C");
        ue_wrap::FVector at{};
        void* const swarm = cls && E::TryGetActorLocation(o, at) ? E::BeginDeferredSpawn(cls, at, ue_wrap::FRotator{}) : nullptr;
        if (swarm) {
            if (float* const life = Float(swarm, L"lifespan")) *life = 60.f;
            E::FinishDeferredSpawn(swarm, at, ue_wrap::FRotator{});
        }
    }
    if (++g_taken <= 6) UE_LOGI("prop_verb_sync: HOST took slot %d's ask %u at eid %u", senderSlot, p.op, p.eid);
}

void OnState(const N::PropVerbStatePayload& p) {
    if (!IsClient()) return;
    void* const o = EL::LiveActorOfType(static_cast<EL::ElementId>(p.eid), EL::ElementType::Prop);
    if (p.kind == kKindChest && IsClass(o, kChest)) {
        const bool wasOpen = Get(o, L"opened");
        if (bool* b = Bool(o, L"hasKey")) *b = (p.flags & 1) != 0;
        if (bool* b = Bool(o, L"hasGold")) *b = (p.flags & 4) != 0;
        if ((p.flags & 2) && !wasOpen) {
            ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(o), L"Open"));
            if (f.valid()) ue_wrap::Call(o, f);
        }
        Upd(o);
    } else if (p.kind == kKindHive && IsClass(o, kHive)) {
        if (bool* b = Bool(o, L"hasBees")) *b = (p.flags & 1) != 0;
        if (bool* b = Bool(o, L"full")) *b = (p.flags & 2) != 0;
        if (int32_t* h = Int(o, L"honey")) *h = p.value;
        Upd(o);
    } else if (p.kind == kKindVarg && IsClass(o, kVarg)) {
        if (PropNameIs(o, L"coal") != ((p.flags & 1) != 0)) {
            static R::InstanceOffset s_name(L"name");
            const int32_t off = s_name.Of(o);
            if (off >= 0) {
                *reinterpret_cast<R::FName*>(static_cast<char*>(o) + off) =
                    ue_wrap::fname_utils::StringToFName((p.flags & 1) ? L"coal" : L"varg");
                Run0(o, L"init");
            }
        }
    } else if (p.kind == kKindCompost && IsClass(o, kCompost)) {
        int32_t* const lv = Int(o, L"level");
        const int32_t ao = R::FindPropertyOffset(R::ClassOf(o), L"accumulate");
        if (ao >= 0) *reinterpret_cast<float*>(static_cast<char*>(o) + ao) = static_cast<float>(p.value) / 1000.f;
        if (lv && *lv != p.flags) {
            *lv = p.flags;
            Upd(o);
        }
    } else if ((p.kind == kKindStack && IsClass(o, kStack)) || (p.kind == kKindRoll && IsClass(o, kRoll)) ||
               (p.kind == kKindWire && IsClass(o, kWire))) {
        if (int32_t* const n = Int(o, p.kind == kKindStack ? L"bricks" : p.kind == kKindRoll ? L"sheets" : L"uses")) *n = p.value;
    } else if (p.kind == kKindClock && IsClass(o, kClock)) {
        const uint32_t v = static_cast<uint32_t>(p.value) & 0x1FFFu;
        if (PackClock(o) != v) WriteClock(o, v);
        g_clockKnown[o] = v;
    } else if (p.kind == kKindDiscs && IsClass(o, kDiscBox)) {
        const IntArr* const a = Discs(o);
        const int32_t n = p.flags <= kMaxDiscs ? p.flags : kMaxDiscs;
        int32_t kinds[kMaxDiscs] = {};
        uint32_t v = static_cast<uint32_t>(p.value);
        for (int32_t i = 0; i < n; ++i, v /= 3u) kinds[i] = static_cast<int32_t>(v % 3u);
        bool same = a && a->num == n;
        for (int32_t i = 0; same && i < n; ++i) same = a->data[i] == kinds[i];
        if (!same && SetDiscs(o, kinds, n)) Run0(o, L"gen");
    } else if (p.kind == kKindYogurt && IsClass(o, kYogurt)) {
        bool* const open = Bool(o, L"open");
        bool* const cap = Bool(o, L"cap");
        int32_t* const n = Int(o, L"uses");
        const bool o1 = (p.flags & 1) != 0, c1 = (p.flags & 2) != 0;
        if ((open && *open != o1) || (cap && *cap != c1) || (n && *n != p.value)) {
            if (open) *open = o1;
            if (cap) *cap = c1;
            if (n) *n = p.value;
            Run0(o, L"set");
        }
    } else if (p.kind == kKindLibrarian && IsClass(o, kLibrarian)) {
        // Its light and its seconds: its own upd draws the light (and rolls seconds of its own, put back after).
        const bool lit = (p.flags & 1) != 0;
        bool* const lig = Bool(o, L"lig");
        int32_t* const secs = Int(o, L"secs");
        if (lig && *lig != lit) {
            *lig = lit;
            Upd(o);
        }
        if (secs && p.value >= 0 && p.value <= 600) *secs = p.value;
    } else if (p.kind == kKindTankFuel && IsClass(o, kGastank)) {
        float v = 0.f;
        std::memcpy(&v, &p.value, sizeof(v));
        if (float* const f = Float(o, L"fuel"); f && std::isfinite(v) && v >= 0.f) *f = v;
    } else if (p.kind == kKindLampFuel && IsClass(o, kOilLamp)) {
        float v = 0.f;
        std::memcpy(&v, &p.value, sizeof(v));
        if (float* const f = Float(o, L"fuel"); f && std::isfinite(v) && v >= 0.f) *f = v;
    } else if (p.kind == kKindSwitch && IsClass(o, kSwitch)) {
        // Its own flip, with no player (wire_sync sends a flip only for this machine's own player): its sprite with it.
        if (Get(o, L"active") != ((p.flags & 1) != 0)) ue_wrap::prop_use::CallActionOptionIndex(o, nullptr, nullptr, {}, 5, nullptr);
    } else if (p.kind == kKindCount && CountField(o)) {
        if (int32_t* const n = Int(o, CountField(o)); n && *n != p.value) {
            *n = p.value;
            UpdCount(o);
        }
    } else if (p.kind == kKindArg2 && IsClass(o, kArg2)) {
        if (int32_t* const n = Int(o, L"size"); n && *n != p.value) {
            *n = p.value;
            Upd(o);
        }
    } else if (p.kind == kKindTripod && IsClass(o, kTripod)) {
        int32_t x = 0, y = 0, z = 0;
        uint32_t now = 0;
        if (p.value >= 0 && UnpackAngles(static_cast<uint32_t>(p.value), x, y, z) &&
            !(PackAngles(o, now) && now == static_cast<uint32_t>(p.value))) {
            TurnTo(o, x, y, z);
            g_turnTold[p.eid] = static_cast<uint32_t>(p.value);
        }
    } else if (p.kind == kKindScuba && IsClass(o, kScuba)) {
        const int32_t off = R::FindPropertyOffset(R::ClassOf(o), L"fuel");
        const float fuel = (p.flags & 1) != 0 ? static_cast<float>(p.value) / 100.f : -1.f;
        if (off >= 0 && *reinterpret_cast<float*>(static_cast<char*>(o) + off) != fuel) {
            *reinterpret_cast<float*>(static_cast<char*>(o) + off) = fuel;
            Run0(o, L"init");
        }
    } else if (p.kind == kKindPizza && IsClass(o, kPizza)) {
        const bool open = (p.flags & 1) != 0;
        if (Get(o, L"open") != open) {
            *Bool(o, L"open") = open;
            Run0(o, L"openAnim");
        }
        if (int32_t* const h = Int(o, L"health"); h && *h != p.value) {
            *h = p.value;
            Run0(o, L"updSlices");
        }
    } else if (p.kind == kKindLamp && IsClass(o, kLamp)) {
        // The lamp slides open or shut (its own `open` plays its timeline toward `opened`).
        const bool on = (p.flags & 1) != 0;
        if (Get(o, L"opened") != on) {
            *Bool(o, L"opened") = on;
            ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(o), L"open"));
            if (f.valid()) ue_wrap::Call(o, f);
        }
    } else if (p.kind == kKindRune && IsClass(o, kRune)) {
        ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(o), L"SetActive"));
        if (f.valid() && f.Set<bool>(L"active", (p.flags & 1) != 0)) ue_wrap::Call(o, f);
    } else if (p.kind == kKindDodec && IsClass(o, kDodec)) {
        // The host's woken dodecahedron's glow; its lift and its shots are the host's.
        const bool on = (p.flags & 1) != 0;
        if (bool* b = Bool(o, L"isactive")) *b = on;
        const int32_t off = R::FindPropertyOffset(R::ClassOf(o), L"eff_doohickey");
        void* const c = off >= 0 ? *reinterpret_cast<void**>(static_cast<char*>(o) + off) : nullptr;
        if (c && R::IsLive(c)) {
            ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(c), L"SetActive"));
            if (f.valid() && f.Set<bool>(L"bNewActive", on)) ue_wrap::Call(c, f);
        }
    } else if (p.kind == kKindObelisk && IsClass(o, kObelisk)) {
        // The host's waking (its hum, its glow, its walk box shut) and its freeing (a loose prop, put out).
        void* const b = Comp(o, L"billboard");
        auto show = [&](bool v) {
            ue_wrap::ParamFrame f(b ? R::FindDispatchFunctionCached(R::ClassOf(b), L"SetVisibility") : nullptr);
            if (f.valid() && f.Set<bool>(L"bNewVisibility", v) && f.Set<bool>(L"bPropagateToChildren", true)) ue_wrap::Call(b, f);
        };
        if ((p.flags & 2) && !g_loose.count(p.eid)) {
            g_loose.insert(p.eid);
            Run0(o, L"setPropProps");
            Sound(o, L"obelisk_loop", false);
            Sound(o, L"obelisk_on", false);
            show(false);
        } else if ((p.flags & 1) && !(p.flags & 2) && !CompActive(o, L"obelisk_loop")) {
            if (void* const w = Comp(o, L"walk")) {
                ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(w), L"SetCollisionEnabled"));
                if (f.valid() && f.Set<uint8_t>(L"NewType", 0)) ue_wrap::Call(w, f);
            }
            Sound(o, L"obelisk_loop", true);
            Sound(o, L"obelisk_on", true);
            show(true);
        }
    } else if (p.kind == kKindVaccine && IsClass(o, kVaccine)) {
        if ((p.flags & 1) && !Get(o, L"used")) {
            *Bool(o, L"used") = true;
            Run0(o, L"Init");
        }
    } else if (p.kind == kKindSky && IsClass(o, kSky)) {
        // A capture of the host's count; a joiner's catch-up only takes the count.
        const auto it = g_shots.find(p.eid);
        const bool fresh = !p.catchUp && (it == g_shots.end() ? p.flags != 0 : it->second != p.flags);
        g_shots[p.eid] = p.flags;
        if (!fresh) return;
        Run0(o, L"Capture");
    } else if (p.kind == kKindToy && IsClass(o, kToy)) {
        // The host's toy flies: its whirr here (its flight is the prop's motion).
        if (void* const a = Comp(o, L"audio")) {
            ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(a), (p.flags & 1) ? L"SetActive" : L"Deactivate"));
            if (f.valid()) {
                if (p.flags & 1) {
                    f.Set<bool>(L"bNewActive", true);
                    f.Set<bool>(L"bReset", true);
                }
                ue_wrap::Call(a, f);
            }
        }
    } else if (p.kind == kKindDuc && IsClass(o, kDuc)) {
        const auto it = g_shots.find(p.eid);
        const bool fresh = !p.catchUp && (it == g_shots.end() ? p.flags != 0 : it->second != p.flags);
        g_shots[p.eid] = p.flags;
        if (!fresh) return;
        Sound(o, L"qwak", true);
    } else if (p.kind == kKindLlama && IsClass(o, kLlama)) {
        // The host's scare: its cry and its light while `h`.
        const bool on = (p.flags & 1) != 0;
        if (Get(o, L"h") == on) return;
        *Bool(o, L"h") = on;
        if (on) Sound(o, L"audio", true);
        SetVisible(o, L"pointlight", on);
    } else if (p.kind == kKindDream && IsClass(o, kDream)) {
        const bool on = (p.flags & 1) != 0;
        if (Get(o, L"isevil") == on) return;
        *Bool(o, L"isevil") = on;
        Upd(o);
    } else if (p.kind == kKindMotion && IsClass(o, kMotion)) {
        // Its own timer clicks as the light it is shown turns.
        const bool on = (p.flags & 1) != 0;
        if (CompVisible(o, L"pointlight") == on) return;
        SetVisible(o, L"pointlight", on);
    } else if (p.kind == kKindArgm && IsClass(o, kArgm)) {
        if (bool* b = Bool(o, L"taken")) *b = (p.flags & 1) != 0;
    } else if (p.kind == kKindRad && IsClass(o, kRad)) {
        // A hidden argem the host's hit revealed shows here by its own `set`.
        if ((p.value >> 30) & 1)
            if (bool* const shown = Bool(o, L"b"); shown && !*shown) {
                *shown = true;
                Run0(o, L"set");
            }
        const int32_t count = p.value & ~(1 << 30);
        // The host's feed: its count, a pulse of its light and its eat (once, where the host's plays ten).
        int32_t* const i = Int(o, L"i");
        if (!i || count <= *i) {
            if (i) *i = count;
            return;
        }
        *i = count;
        if (!p.catchUp) {
            if (void* const a = Comp(o, L"a")) {
                ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(a), L"PlayFromStart"));
                if (f.valid()) ue_wrap::Call(a, f);
            }
            PlayAt(o, L"eat");
        }
    } else if (p.kind == kKindUnwise && IsClass(o, kUnwise)) {
        // The host's feeds and slaps: its eat, its slap's sound and this player's punch when near.
        const auto it = g_shots.find(p.eid);
        const bool fed = !p.catchUp && (it == g_shots.end() ? p.flags != 0 : it->second != p.flags);
        const auto sl = g_slaps.find(p.eid);
        const int32_t slaps = p.value >> 16;
        const bool slapped = !p.catchUp && (sl == g_slaps.end() ? slaps != 0 : sl->second != slaps);
        g_shots[p.eid] = p.flags;
        g_slaps[p.eid] = slaps;
        if (int32_t* const i = Int(o, L"i")) *i = p.value & 0xFFFF;
        if (fed) PlayAt(o, L"eat");
        if (slapped) {
            Sound(o, L"s", true);
            SlapMe(o);
        }
        if (!fed && !slapped) return;
    } else if (p.kind == kKindKnife && IsClass(o, kKnife)) {
        if (Get(o, L"bloody") == ((p.flags & 1) != 0)) return;
        *Bool(o, L"bloody") = (p.flags & 1) != 0;
        g_bloodAsked.insert(p.eid);   // the host's word: its upd here asks nothing back
        Upd(o);
    } else if (p.kind == kKindFur && IsClass(o, kFur)) {
        // The host's slots (each shut to its piece once taken) and its waking: a flash of its light and its sound.
        const bool was = Get(o, L"activated");
        for (int k = 0; k < 2; ++k) {
            const bool on = (p.flags & (1 << k)) != 0;
            if (Get(o, k ? L"has_2" : L"has_1") == on) continue;
            *Bool(o, k ? L"has_2" : L"has_1") = on;
            if (void* const slot = Comp(o, k ? L"2" : L"1")) {
                ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(slot), L"SetCollisionEnabled"));
                if (f.valid() && f.Set<uint8_t>(L"NewType", 1)) ue_wrap::Call(slot, f);
            }
        }
        *Bool(o, L"activated") = (p.flags & 4) != 0;
        if ((p.flags & 4) && !was && !p.catchUp) {
            SetVisible(o, L"pointlight", true);
            g_flashes.push_back({o, ::GetTickCount64() + 2000});
            if (void* const snd = SoundAsset(L"halloweenAmb_8")) E::PlaySound2D(o, snd, 2.f, 0.9f, 0.f, false);
        }
    } else if (p.kind == kKindPot && IsKind(o, kPot)) {
        uint8_t* const d = Byte(o, L"dirtlevel");
        if (!d || *d == p.flags) return;
        *d = p.flags;
        Run0(o, L"updateDirt");
    } else if (p.kind == kKindSauce && IsClass(o, kSauce)) {
        // The host's pour: its count, and its pour's sound for each drop gone.
        int32_t* const d = Int(o, L"drops");
        if (!d) return;
        if (p.value > *d) return;   // drops only go: a count above this copy's is an older word
        const bool poured = p.value < *d;
        *d = p.value;
        if (poured) {
            ++g_pours;
            if (void* const a = Comp(o, L"audio")) {
                ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(a), L"Play"));
                if (f.valid()) ue_wrap::Call(a, f);
            }
        }
        if (!poured || g_pours > 3) return;   // a pour's drops are many: only its first few are logged
    } else if (p.kind == kKindCrate && IsClass(o, kCrate)) {
        // The host's alarm: its sound while on, its end sound when it stops.
        const bool on = (p.flags & 1) != 0, was = Get(o, L"alarm");
        if (bool* b = Bool(o, L"alarm")) *b = on;
        Sound(o, L"arircratealarm", on);
        if (was && !on) Sound(o, L"arircratealarm_s", true);
    } else if (p.kind == kKindNest && IsClass(o, kNest)) {
        // A woken nest's swarm cloud and buzz; its swarms cross on their own (coop/world/world_actor_sync).
        const bool on = (p.flags & 1) != 0;
        if (bool* b = Bool(o, L"active")) *b = on;
        for (const wchar_t* name : {L"particlesystem", L"wasps_cue"}) {
            const int32_t off = R::FindPropertyOffset(R::ClassOf(o), name);
            void* const c = off >= 0 ? *reinterpret_cast<void**>(static_cast<char*>(o) + off) : nullptr;
            if (!c || !R::IsLive(c)) continue;
            ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(c), on ? L"Activate" : L"Deactivate"));
            if (!f.valid()) continue;
            if (on) f.Set<bool>(L"bReset", true);
            ue_wrap::Call(c, f);
        }
    } else {
        return;
    }
    if (++g_applied && ++g_tookKind[p.kind & 31] <= 3) UE_LOGI("prop_verb_sync: CLIENT %s eid %u took the host's state %u",
                                  KindName(p.kind), p.eid, p.flags);
}

void OnDisconnect() {
    if (g_asked || g_taken || g_refused || g_states || g_applied)
        UE_LOGI("prop_verb_sync: session end -- asks %u, taken %u, refused %u, states %u, applied %u; key touches refused "
                "%u, hive rolls refused %u, obelisk walks refused %u, pours shown %u, duck hops refused %u, dream touches "
                "refused %u", g_asked, g_taken, g_refused, g_states, g_applied, g_keysRefused, g_rollsRefused, g_walksRefused,
                g_pours, g_hopsRefused, g_dreamsRefused);
    g_asked = g_taken = g_refused = g_states = g_applied = g_rollsRefused = g_keysRefused = g_walksRefused = g_pours = 0;
    g_turnTold.clear();
    g_hopsRefused = g_dreamsRefused = 0;
    g_quacking.clear();
    g_slaps.clear();
    g_flashes.clear();
    g_bloodAsked.clear();
    for (uint8_t& n : g_toldKind) n = 0;
    for (uint8_t& n : g_tookKind) n = 0;
    g_loose.clear();
    g_shots.clear();
    g_pullAsked.clear();
    g_told.clear();
    g_alarms.clear();
    for (uint64_t& t : g_lastAt) t = 0;
    for (bool& r : g_ready) r = false;
}

}  // namespace coop::prop_verb_sync
