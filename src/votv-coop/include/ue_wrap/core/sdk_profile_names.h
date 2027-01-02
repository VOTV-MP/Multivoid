// ue_wrap/core/sdk_profile_names.h -- the version surface, part 2: content names.
//
// Everything here is a game-content identity (blueprint class names, UFunction names, level names,
// save-landmark coordinates): it changes when the game's blueprints or maps change, not when the
// engine recompiles. Re-derive from the CXX header dump or bp_reflect on a game-version bump.
// sdk_profile.h includes this header, so consumers keep one include and the P::name:: spelling.

#pragma once

namespace ue_wrap::profile {

// ---- content names (change with game content, not the engine) ------------
namespace name {
inline constexpr const wchar_t* MainPlayerClass = L"mainPlayer_C";
inline constexpr const wchar_t* GamemodeClass = L"mainGamemode_C";
// AmainGamemode_C::transition(FName LevelName): the game's own level-travel verb;
// ReturnToMainMenu calls it with the full path "/Game/menu" (the short name does not resolve).
inline constexpr const wchar_t* MainGamemodeTransitionFn = L"transition";
inline constexpr const wchar_t* ActorClass = L"Actor";
inline constexpr const wchar_t* WorldClass = L"World";
inline constexpr const wchar_t* SetActorLocationFn = L"K2_SetActorLocation";
inline constexpr const wchar_t* GameplayLevel = L"untitled_1";

// The checkpoint spawn point at the base entrance (the actor centre, world cm; re-derive per game
// version): every client appearance is teleported here (coop/session/teleport_client).
inline constexpr float kKPPSpawnX = -37695.f;
inline constexpr float kKPPSpawnY =  69978.f;
inline constexpr float kKPPSpawnZ =   6420.f;

// Engine classes and functions dispatched through (stable engine names, kept here so the porting
// surface is one file). The persistent GameInstance subclass is game content (the world context
// that survives a level load).
inline constexpr const wchar_t* KismetSystemLibraryClass = L"KismetSystemLibrary";
inline constexpr const wchar_t* ExecuteConsoleCommandFn = L"ExecuteConsoleCommand";
inline constexpr const wchar_t* GameInstanceClass = L"mainGameInstance_C";

// The live UsaveSlot_C instance holds the player's current runtime vitals (food, sleep, health,
// coffeePower), which the BP mutates in place and SaveGameToSlot serialises whole; its field
// offsets are resolved at runtime through FindPropertyOffset (a BP-cooked class).
inline constexpr const wchar_t* SaveSlotClass = L"saveSlot_C";

// Actor spawning (the BlueprintCallable deferred-spawn pair the K2 SpawnActorFromClass node uses)
// and transform get/set.
inline constexpr const wchar_t* GameplayStaticsClass = L"GameplayStatics";

// UGameplayStatics::BeginDeferredActorSpawnFromClass is the deferred-spawn entry every BP "spawn
// actor of class" graph compiles to; intercepting it is one engine-level hook for every NPC and
// spawner class (the constant is BeginDeferredSpawnFn below).

// The NPC class allowlist. A guest's game bears none of these but what coop/world/shared_births
// lets through (the caller reads null); the host's births are enrolled and reach the guest as
// EntitySpawn, their moves in the EntityPose batch. All are targeting-compatible with the mainPlayer_C orphan puppet
// (AIPerception, PawnSensing or a Cast to mainPlayer_C reach a real Pawn of the same class).
inline constexpr const wchar_t* NpcClass_Zombie       = L"npc_zombie_C";
inline constexpr const wchar_t* NpcClass_KerfurOmega  = L"kerfurOmega_C";
inline constexpr const wchar_t* NpcClass_Krampus      = L"npc_krampus_C";
inline constexpr const wchar_t* NpcClass_Funguy       = L"npc_funguy_C";
inline constexpr const wchar_t* NpcClass_GoreSlither  = L"npc_goreSlither_C";
// insomniac_C (and its rare insomniac_Child_C): a sleepless player's own hallucination. The gamemode's
// trySpawnInsomniac rolls it from that player's sleep beside that player's camera, and it walks at that player's pawn,
// so every peer spawns its own and it is NOT on kNpcAllowlist: never broadcast, never suppressed, never mirrored.
inline constexpr const wchar_t* NpcClass_Fossilhound  = L"fossilhound_C";
// eyer_C, the night eyes: each player's own, seen by the others as a copy (coop/creatures/owner_entity_sync), and NOT
// on kNpcAllowlist.
inline constexpr const wchar_t* NpcClass_Eyer         = L"eyer_C";
inline constexpr const wchar_t* NpcClass_Antibreather = L"antibreather_C";
inline constexpr const wchar_t* NpcClass_Orborb       = L"npc_orborb_C";
inline constexpr const wchar_t* NpcClass_ArirFollower = L"npc_arirFollower_C";
inline constexpr const wchar_t* NpcClass_AriralShooter   = L"npc_ariral_shooter_C";
inline constexpr const wchar_t* NpcClass_AriralPigBeater = L"npc_ariral_pigBeater_C";
// The slapper, a child of npc_arirFollower_C: mirrored through its parent's row of kNpcAllowlist.
inline constexpr const wchar_t* NpcClass_ArirSlapper     = L"arirSlapper_C";
// The Ariral that steals the Ariral gun: event_arirStealsGun_C, placed in the level, rolls it on every peer, so the
// host's alone is born and a guest's refused (coop/creatures/gun_thief_host).
inline constexpr const wchar_t* NpcClass_ArirGunStealer  = L"npc_arirGunStealer_C";
// Event and late-game creatures in the same layer (verified against the CXX header dump):
// killerwisp_C (Akillerwisp_C : ACharacter, the lethal yellow Killer Wisp, not the base wisp_C
// swarm nor the coloured per-player wisps; AIPerception plus a Target APawn; spawned by
// ticker_yellowWispSpawner_C late in the game) and ventCrawler_C (AventCrawler_C : ACharacter, the
// ventCrawler event). Both ride the npc lane's spawn catch and pose stream; the vent crawler's
// wall crawl is a known yaw-only gap.
inline constexpr const wchar_t* NpcClass_KillerWisp   = L"killerwisp_C";
inline constexpr const wchar_t* NpcClass_VentCrawler  = L"ventCrawler_C";
// The other story-event creatures. Their packages are hard imports of the eventer and of the
// level-placed gray controller and balls follower, so they load with the level, as ventCrawler_C
// does. grayboar_C stays out: its SuperStruct is prop_C, not Character (the boar-war prop is the
// prop lane's); only the grayboarPawn_C helper it mints is a Character.
inline constexpr const wchar_t* NpcClass_GrayTest     = L"grayTest_C";      // graysforest pack
inline constexpr const wchar_t* NpcClass_Eg           = L"eg_C";            // eggvasion and night eggs
inline constexpr const wchar_t* NpcClass_TentacleBall = L"tentacleBall_C";  // tentacleBalls pack
// wisp_C (Awisp_C : ACharacter): the wispSwarm-event wisp and the ambient sky wisp
// (ticker_wispSpawner_C spawns at absolute map coordinates, world-anchored, so host-authoritative
// too). Both spawn paths are EX_CallMath, caught by the ufunction_hook Func thunk on
// BeginDeferred. A mirror spawns invisible and fades in at the tick-driven landing edge, so it keeps its actor tick (CMC parked) and the pose lane
// drives the landing (ue_wrap::wisp::DriveWispLanding). The 8 colour variants are direct
// ACharacter subclasses, not wisp_C children, so each is listed.
inline constexpr const wchar_t* NpcClass_Wisp         = L"wisp_C";
inline constexpr const wchar_t* NpcClass_WispB        = L"wisp_b_C";
inline constexpr const wchar_t* NpcClass_WispRed      = L"wisp_red_C";
inline constexpr const wchar_t* NpcClass_WispBl       = L"wisp_bl_C";
inline constexpr const wchar_t* NpcClass_WispW        = L"wisp_w_C";
inline constexpr const wchar_t* NpcClass_WispG        = L"wisp_g_C";
inline constexpr const wchar_t* NpcClass_WispO        = L"wisp_o_C";
inline constexpr const wchar_t* NpcClass_WispP        = L"wisp_p_C";
inline constexpr const wchar_t* NpcClass_WispBlu      = L"wisp_blu_C";
// geomOcta_C (AgeomOcta_C : ACharacter): the Geom Octahedron. Host-authored; a client's mirror keeps its presentation
// and has only its decisions refused (coop/creatures/npc_mirror_brain).
inline constexpr const wchar_t* NpcClass_GeomOcta     = L"geomOcta_C";
// deer_C and walkingTree_C (each : ACharacter): the ambient creatures their tickers roll at absolute map points. Host-rolled;
// the spawn_authority rows refuse a client's tickers (coop/world/spawn_authority).
inline constexpr const wchar_t* NpcClass_Deer         = L"deer_C";
inline constexpr const wchar_t* NpcClass_WalkingTree  = L"walkingTree_C";
inline constexpr const wchar_t* NpcClass_Kavotia      = L"kavotia_C";       // the Hole Repair's guards (coop/world/hole_sync)
inline constexpr const wchar_t* NpcClass_ErieLive     = L"eriePlushLive_C";  // its evil and good forms are its subclasses
// centipedeHead_C (: ACharacter), Wolfgang the cave centipede, with its young (wolfgangJr_C) as a subclass. The host's; a
// copy births and pulls its own body (coop/creatures/npc_mirror_families).
inline constexpr const wchar_t* NpcClass_Wolfgang     = L"centipedeHead_C";
// The Rufus of a broken goose plush; the big one (thiccfus_C) is its subclass and runs its graph.
inline constexpr const wchar_t* NpcClass_Rufus        = L"rufus_C";
// A prop that walks and hunts (the murder kerfur): a creature family on the prop lanes, its copy's brain off.
inline constexpr const wchar_t* PropClass_MurderKerfur = L"murderKerfur_C";

// The allowlist array: a class is a creature when it or an ancestor carries one of these names,
// compared as engine FNames (coop/creatures/creature_class), so no class has to be loaded. sizeof-derived,
// so a new entry binds everywhere.
inline constexpr const wchar_t* kNpcAllowlist[] = {
    NpcClass_Zombie,
    NpcClass_KerfurOmega,
    NpcClass_Krampus,
    NpcClass_Funguy,
    NpcClass_GoreSlither,
    NpcClass_Fossilhound,
    NpcClass_Antibreather,
    NpcClass_Orborb,
    NpcClass_ArirFollower,
    NpcClass_AriralShooter,
    NpcClass_AriralPigBeater,
    NpcClass_ArirGunStealer,
    NpcClass_KillerWisp,   // yellow Killer Wisp (late-game; AIPerception like the 12)
    NpcClass_VentCrawler,  // the ventCrawler event (its wall crawl is a yaw-only gap)
    NpcClass_GrayTest,
    NpcClass_Eg,
    NpcClass_TentacleBall,
    NpcClass_Wisp,         // wispSwarm-event and ambient sky wisp (both host-authoritative)
    NpcClass_WispB,        // sky-wisp color variants (ticker_wispSpawner map; direct ACharacter
    NpcClass_WispRed,      //   subclasses, NOT wisp_C children -- each needs its own row)
    NpcClass_WispBl,
    NpcClass_WispW,
    NpcClass_WispG,
    NpcClass_WispO,
    NpcClass_WispP,
    NpcClass_WispBlu,
    NpcClass_GeomOcta,          // the Geom Octahedron; host-authored ACharacter, pose rides EntityPose
    NpcClass_Deer,
    NpcClass_WalkingTree,
    NpcClass_Kavotia,
    NpcClass_ErieLive,          // the living Erie, born of an Erie hold or a plush; the host's
    NpcClass_Wolfgang,          // and its young, by their class chain
    NpcClass_Rufus,             // born of a broken goose plush or the SAT console; the host's
};
inline constexpr size_t kNpcAllowlistSize = sizeof(kNpcAllowlist) / sizeof(kNpcAllowlist[0]);

// The non-Character event actors the Character-only NPC mirror cannot replicate: npc_pose_drive
// drives position, yaw and the CMC, so these AActor/APawn ships and saucers get a transform-only
// full-rotation mirror (coop::element::WorldActor, coop/world/world_actor_sync). Their births are
// judged with the creatures' (coop/world/shared_births), and the list is disjoint from
// kNpcAllowlist. Verified AActor/APawn in the CXX header dump; matched by name and kept curated.
inline constexpr const wchar_t* kWorldActorAllowlist[] = {
    L"ufoDropper_body_C",          // ufoDropper delivery saucer body (the gray "drop pod")
    L"ufoDropper_car_C",           // ufoDropper car variant
    L"ufoDropper_tank_C",          // the saucer that drops the Firetank's box (graystank)
    L"ufoDropper_pig_C",           // the saucer that drops the boar (graystank with combat off)
    L"rozitBorg_C",                // Rozital mothership (borgRozital event)
    L"jellyfish_C",                // space jellyfish
    L"morningUfo_C",               // morningGay event UFO
    L"ufo_ballfo_C",               // the gamemode's ambient UFOs (coop/world/ufo_sync): the ball,
    L"ufo_boofo_spawn1_C",         // the boo,
    L"ufo_pillfo_C",               // the pill,
    L"ufo_joel_C",                 // and Joel over the radio tower
    L"superEgger_C",               // super egger
    L"ufoAlienDropper_C",          // the Halloween horde's saucer, minted by its alien summoner (coop/world/alien_dropper_sync)
    L"HoelUfo_C",                  // the super fog's "Thunder Wisp", minted by superFog_C
    L"ufo_trifo_C",                // the TriFO, minted by the signal screen (analogDScreenTest_C) at the trifo signal
    L"theBody_C",                  // The Body: the gamemode's tickerBody mints it at a random map point
    L"piramid2_C",                 // walking pyramid event actor (a plain AActor; brain suppression and the
                                   // gather relay: coop/creatures/piramid_sync)
    L"baocoin_C",                  // the sell gun's coin: Abaocoin_C : AActor, not Aprop_C, so it rides no prop
                                   // lane; host-minted and mirrored (coop/items/coingun_sync)
    L"waspSwarm_C",                // a wasp nest's swarm, minted by the nest's loop (prop_waspnest_C)
    L"doohickeyLazer_C",           // a woken dodecahedron's laser, minted by its shot timer (prop_dodec_C)
    L"wendigoDreamer_C",           // the wend skull's wendigo, minted by its ignite (prop_wendSkull_C)
    L"wendussy_C",                 // and its ten
    L"puffballExplosion_C",        // a mature puffball's burst, minted by its break (prop_puffballMature_C)
    L"mushroomSpore_C",            // and the spores the burst throws
    L"fire_C",                     // a ground fire: a bomb bottle's break mints two (prop_bombBottle_C), a lit cigarette in a bed one
                                   // (cig_C); its box, size and rate ride the birth blob (coop/world/world_actor_fire)
    L"plungerProjectile_C",        // a thrown plunger's flight; a guest's waits for the host's (coop/shots/shot_hosted)
    L"fireball_C",                 // the fireball gun's fireball, held the same way. The krampus's throwFireball,
                                   // the asmodena's fireball and the dev pawn's fire spawn it too, from brains a
                                   // mirror does not run (npc_mirror.cpp), so on the host alone
    L"erieDrag_C",                 // the Erie hold's drag-off: the evil one's at its 100th hit (coop/shots/shot_hosted)
    L"erieDrag_evil_C",            // the dragged Erie's forms, the chop, a dug Erie's rise and the white fire of its
                                   // descent: each loads only with its family, so each is
                                   // matched here by its name. The living Erie is a creature (kNpcAllowlist)
    L"erieDrag_good_C",
    L"erieChop_C",
    L"erieRise_C",
    L"fire_white_C",
    L"hexpillar_C",                // a basalt pillar, from a dug stone or a pillar's own tick; its growth rides the birth blob
                                   // and HexPillarGrow (coop/world/hexpillar_sync)
    L"fallingBody_C",              // the falling flesh body the body saucer drops (ufoDropper_body_C)
    L"firetankDeploy_C",           // the Firetank's box, which falls, opens and bears it (coop/creatures/firetank_sync)
    L"firetank_C",                 // the Firetank: an APawn, which a transform-only mirror serves as well; the Gray
                                   // Invasion bears it too (boarInvasion_C)
    L"cookier_C",                  // the Cookier, placed in the map: the host's, enrolled for its walk (coop/world/cookier_sync)
    L"snowman_C",                  // a snowman, made by a rolling snowball's action 4 (coop/props/prop_act_snowman)
    L"holeBottom_C",               // the Hole Repair's bottom room and its Igetis (coop/world/hole_sync); its device is a prop
    L"igetis_C",
    L"greenfire_C",                // the green fire of greenFireSpawner_C's night; its count rides the birth blob and an
                                   // EventCue (coop/world/greenfire_sync)
    L"fakeRadarWalker_C",          // the lantern prank's radar blips (three a prank)
    L"saltpile_C",                 // the salt event's pile, saved: a guest's save load of one is refused too
    L"alienJump_C",                // the jumping alien cutout, hidden until its box shows it (coop/world/event_show_sync)
    L"arirShip_C",                 // the Ariral fighter's flyby: plays itself and ends itself (coop/world/event_show_sync)
    L"halloweenPumpkin_C",         // the Halloween pumpkins: the host's set, a guest's take asked (coop/props/prop_act_halloween)
    L"ominousBunny_C",             // the Easter event's bunny, minted by its zone (coop/world/easter_sync),
    L"superHolyShitAngryBunny_C",  // and the angry one an eaten egg brings
    L"wolfgangEggs_C",             // the egg pile the cave lays beside Wolfgang's nest (coop/props/prop_act_egg_pile)
};
inline constexpr size_t kWorldActorAllowlistSize =
    sizeof(kWorldActorAllowlist) / sizeof(kWorldActorAllowlist[0]);

inline constexpr const wchar_t* BeginDeferredSpawnFn = L"BeginDeferredActorSpawnFromClass";
inline constexpr const wchar_t* FinishSpawningActorFn = L"FinishSpawningActor";

// The story-save load: the game's own entry (GameplayStatics::LoadGameFromSlot,
// mainGameInstance_C::setSaveSlotObject with loadObjects=true, then untitled_1; the save selects
// the mode).
inline constexpr const wchar_t* LoadGameFromSlotFn = L"LoadGameFromSlot";
inline constexpr const wchar_t* SetSaveSlotObjectFn = L"setSaveSlotObject";

// The live host-world capture (save_capture.cpp): repopulate the world save from live actors, then
// serialise it to a scratch slot for a joiner (a kerfur the host turned on after its last
// autosave is captured live). All on AmainGamemode_C except SaveGameToSlot.
inline constexpr const wchar_t* MainGamemodeSaveObjectsFn  = L"saveObjects";   // saveObjects(bool quicksave)
inline constexpr const wchar_t* MainGamemodeSaveTriggersFn = L"saveTriggers";  // saveTriggers()
inline constexpr const wchar_t* SaveGameToSlotFn           = L"SaveGameToSlot";  // (USaveGame*, FString slot, int32 idx) -> bool
inline constexpr const wchar_t* ActorClassName = L"Actor";  // owns K2_Get/SetActorLocation
inline constexpr const wchar_t* GetActorLocationFn = L"K2_GetActorLocation";
inline constexpr const wchar_t* GetActorRotationFn = L"K2_GetActorRotation";
inline constexpr const wchar_t* GetActorVelocityFn = L"GetVelocity";  // AActor::GetVelocity -> FVector (cm/s)
inline constexpr const wchar_t* GetActorScale3DFn = L"GetActorScale3D";  // AActor -> FVector
inline constexpr const wchar_t* CollectGarbageFn = L"CollectGarbage";  // KismetSystemLibrary static; schedules a full GC purge end-of-frame (post-sweep plateau collapse). Class constant @ the existing KismetSystemLibraryClass above.
inline constexpr const wchar_t* PropInventoryContainerPlayerClass = L"prop_inventoryContainer_player_C";  // PER-PLAYER inventory container -- never snapshot-expressed/broadcast/swept (prop_lifecycle::IsPerPlayerPropClass)
inline constexpr const wchar_t* PropBurgerHallucinateClass = L"prop_burgerHallucinate_C";  // a starving player's own food hallucination (mainGamemode_C::addHallFood) -- per-player like the container above
inline constexpr const wchar_t* GetActorForwardVectorFn = L"GetActorForwardVector";
inline constexpr const wchar_t* GetActorUpVectorFn = L"GetActorUpVector";
inline constexpr const wchar_t* SetActorRotationFn = L"K2_SetActorRotation";
inline constexpr const wchar_t* SetActorLocationAndRotationFn = L"K2_SetActorLocationAndRotation";
inline constexpr const wchar_t* SetActorScale3DFn = L"SetActorScale3D";  // AActor::SetActorScale3D(FVector) -> void
inline constexpr const wchar_t* SetLifeSpanFn = L"SetLifeSpan";  // AActor::SetLifeSpan(float InLifespan) -> void
inline constexpr const wchar_t* SetActorTickEnabledFn = L"SetActorTickEnabled";
inline constexpr const wchar_t* IsActorTickEnabledFn = L"IsActorTickEnabled";
inline constexpr const wchar_t* SetActorHiddenInGameFn = L"SetActorHiddenInGame";        // AActor::SetActorHiddenInGame(bool bNewHidden) -- visual-only (instant-world deferred-hide)
inline constexpr const wchar_t* SetActorEnableCollisionFn = L"SetActorEnableCollision";  // AActor::SetActorEnableCollision(bool bNewActorEnableCollision) -- the Off mode of a mirror hide (a parked NPC, a held mirror)
inline constexpr const wchar_t* DestroyActorFn = L"K2_DestroyActor";
inline constexpr const wchar_t* TeleportToFn = L"K2_TeleportTo";  // bool(FVector, FRotator); large-distance teleport that survives Character/CMC constraints
inline constexpr const wchar_t* GetActorBoundsFn = L"GetActorBounds";   // (bool,FVector&,FVector&,bool); world-space AABB of the actor's mesh

// Controller removal: an auto-possessing remote pawn's second PlayerController fights the local
// player's input and view; GetController, Detach, destroy.
inline constexpr const wchar_t* PawnClassName = L"Pawn";
inline constexpr const wchar_t* GetControllerFn = L"GetController";
inline constexpr const wchar_t* DetachFromControllerFn = L"DetachFromControllerPendingDestroy";

// SetSkeletalMesh is owned by USkinnedMeshComponent and SetAnimClass by USkeletalMeshComponent;
// FindFunction does not climb to super, so each resolves from its own class.
inline constexpr const wchar_t* SkeletalMeshComponentClass = L"SkeletalMeshComponent";
inline constexpr const wchar_t* SkinnedMeshComponentClass = L"SkinnedMeshComponent";
inline constexpr const wchar_t* SetSkeletalMeshFn = L"SetSkeletalMesh";   // USkinnedMeshComponent
inline constexpr const wchar_t* SetAnimClassFn = L"SetAnimClass";         // USkeletalMeshComponent
inline constexpr const wchar_t* SetMasterPoseComponentFn = L"SetMasterPoseComponent";  // USkinnedMeshComponent

// UStaticMeshComponent::SetStaticMesh: the trash-proxy mirror's mesh swap (pile <-> clump, the
// mesh resolved from chipType through getChipPileType); resolved from its own class.
inline constexpr const wchar_t* StaticMeshComponentClass = L"StaticMeshComponent";
inline constexpr const wchar_t* SetStaticMeshFn = L"SetStaticMesh";       // UStaticMeshComponent

// The broom (ue_wrap/actors/broom). Its stroke's chip-pile loop keeps the pile it is turning into a
// clump in an ubergraph local, the one both the clump's spawn and the pile's destroy read. The
// stroke is entered by the notify of the swing montage the right mouse button plays; the notify
// function's name carries its graph node's GUID, so a recook of the broom renames it. `player` is
// the holder the broom's graph writes on the button's press.
inline constexpr const wchar_t* BroomClass = L"prop_broom_C";
inline constexpr const wchar_t* BroomUbergraphFn = L"ExecuteUbergraph_prop_broom";
inline constexpr const wchar_t* BroomSweptPileLocal = L"K2Node_DynamicCast_AsActor_Chip_Pile";
inline constexpr const wchar_t* BroomStrokeNotifyFn = L"OnNotifyBegin_6E812E554132A6D770F1F3A21FF9EAC0";
inline constexpr const wchar_t* BroomNotifyNameParam = L"NotifyName";
inline constexpr const wchar_t* BroomStrokeNotifyName = L"clean";
inline constexpr const wchar_t* BroomHolderProp = L"player";

// The fire extinguisher and its wall mount (ue_wrap/actors/fire_extinguisher). The extinguisher's
// own members are its charge, its hand spray and its runaway thrust; the mount's `fireExt` names
// the extinguisher its box last snapped onto its attach point.
inline constexpr const wchar_t* FireExtinguisherClass = L"prop_fireExt_C";
inline constexpr const wchar_t* FireExtinguisherMountClass = L"fireExtHolder_C";
inline constexpr const wchar_t* FireExtMountHeldProp = L"fireExt";
inline constexpr const wchar_t* FireExtChargeProp = L"life";
inline constexpr const wchar_t* FireExtSprayingProp = L"firing";
inline constexpr const wchar_t* FireExtThrustingProp = L"active";
// Its member components, by property name (FX::Member): the spray effect, the thrust effect and sound, the thruster.
inline constexpr const wchar_t* FireExtSprayEffectProp = L"eff_ext";
inline constexpr const wchar_t* FireExtThrustEffectProp = L"eff_fireExtThr";
inline constexpr const wchar_t* FireExtThrustSoundProp = L"fireExtThrust";
inline constexpr const wchar_t* FireExtThrusterProp = L"PhysicsThruster";

// The held item's right mouse button, int_objects_C's playerHandUse_RMB / playerHandRelease_RMB:
// the player's input reaches the item in its hand through these, with itself as the argument.
inline constexpr const wchar_t* HandUseRmbFn = L"playerHandUse_RMB";
inline constexpr const wchar_t* HandReleaseRmbFn = L"playerHandRelease_RMB";
inline constexpr const wchar_t* HandUsePlayerParam = L"player";

// AmainPlayer_C::arm(customLength, out start, out end, out rotation): the reach segment every
// held-tool trace aims along, from the camera of player index 0.
inline constexpr const wchar_t* MainPlayerArmFn = L"arm";
inline constexpr const wchar_t* MainPlayerArmStartParam = L"start";
inline constexpr const wchar_t* MainPlayerArmEndParam = L"end";

// The kerfur AnimBP generated class (the asset AnimBlueprint_kerfurOmega_regular plus the '_C'
// suffix of BP-generated classes).
inline constexpr const wchar_t* AnimBPKerfurRegularClass = L"AnimBlueprint_kerfurOmega_regular_C";
// That AnimBP has a state machine of two states, normalState and atvState; atvState plays the sit pose a kerfur and
// the puppet ride in. The engine's own UAnimInstance getters (AnimGetter natives) report a machine's state by the index
// ue_wrap/actors/anim_state_machine derives from the class's anim nodes (the node types it walks are the two structs below).
inline constexpr const wchar_t* AnimInstanceClass = L"AnimInstance";
inline constexpr const wchar_t* AnimBPKerfurNormalState = L"normalState";
inline constexpr const wchar_t* AnimBPKerfurAtvState = L"atvState";
inline constexpr const wchar_t* AnimNodeBaseStruct = L"AnimNode_Base";
inline constexpr const wchar_t* AnimNodeStateMachineStruct = L"AnimNode_StateMachine";
inline constexpr const wchar_t* GetCurrentStateNameFn = L"GetCurrentStateName";                        // (MachineIndex)->FName
inline constexpr const wchar_t* GetCurrentStateElapsedFn = L"GetInstanceCurrentStateElapsedTime";      // (MachineIndex)->float s
inline constexpr const wchar_t* GetTransitionCrossfadeFn = L"GetInstanceTransitionCrossfadeDuration";  // (MachineIndex, TransitionIndex)->float s

// The dev freecam: a spawned ACameraActor the view is pointed at (SetViewTargetWithBlend), look
// from the game's own control rotation, moved by WASD per frame.
inline constexpr const wchar_t* CameraActorClass = L"CameraActor";
inline constexpr const wchar_t* ControllerClassName = L"Controller";
inline constexpr const wchar_t* GetControlRotationFn = L"GetControlRotation";
// The engine's own setter, the one the game's blueprints call (mainPlayer's bytecode:
// EX_VirtualFunction SetControlRotation). It carries no K2_ prefix: under that name it never
// resolved, and every caller took the direct field write.
inline constexpr const wchar_t* SetControlRotationFn = L"SetControlRotation";
inline constexpr const wchar_t* PlayerControllerClassName = L"PlayerController";
inline constexpr const wchar_t* AddYawInputFn = L"AddYawInput";  // APlayerController, (float Val)
// APlayerController::ProjectWorldLocationToScreen(FVector, FVector2D&, bool
// bPlayerViewportRelative) -> bool: the world-to-viewport projection of the screen-space nameplates
// (false behind the camera).
inline constexpr const wchar_t* ProjectWorldToScreenFn = L"ProjectWorldLocationToScreen";
inline constexpr const wchar_t* SetViewTargetWithBlendFn = L"SetViewTargetWithBlend";
inline constexpr const wchar_t* PlayerCameraManagerClass = L"PlayerCameraManager";
inline constexpr const wchar_t* GetCameraLocationFn = L"GetCameraLocation";
inline constexpr const wchar_t* GetCameraRotationFn = L"GetCameraRotation";
inline constexpr const wchar_t* GetFovAngleFn = L"GetFOVAngle";

// Component visibility (USceneComponent BlueprintCallable): forces the third-person body meshes
// visible on an unpossessed remote pawn.
inline constexpr const wchar_t* SceneComponentClass = L"SceneComponent";
inline constexpr const wchar_t* SetVisibilityFn = L"SetVisibility";
// K2_SetRelativeRotation runs the transform propagation (UpdateComponentToWorld and the child
// re-evaluation) that a direct RelativeRotation write skips.
inline constexpr const wchar_t* SetRelativeRotationFn = L"K2_SetRelativeRotation";
inline constexpr const wchar_t* SetHiddenInGameFn = L"SetHiddenInGame";
inline constexpr const wchar_t* GetComponentLocationFn = L"K2_GetComponentLocation";
inline constexpr const wchar_t* GetComponentForwardFn = L"GetForwardVector";
// The kerfur body-facing sync: the kerfur BP rotates its ACharacter::Mesh world rotation each tick
// to face the local player, which never runs on a tick-less mirror; the host reads
// K2_GetComponentRotation and the mirror is driven with K2_SetWorldRotation
// (Engine.hpp:17941/17950).
inline constexpr const wchar_t* GetComponentRotationFn = L"K2_GetComponentRotation";
inline constexpr const wchar_t* GetComponentScaleFn = L"K2_GetComponentScale";
inline constexpr const wchar_t* SetWorldRotationFn = L"K2_SetWorldRotation";
inline constexpr const wchar_t* SetWorldLocationAndRotationFn = L"K2_SetWorldLocationAndRotation";
inline constexpr const wchar_t* SetRelativeScale3DFn = L"SetRelativeScale3D";
inline constexpr const wchar_t* RelativeRotationProp = L"RelativeRotation";
inline constexpr const wchar_t* RelativeScale3DProp = L"RelativeScale3D";

// Component destruction (UActorComponent::K2_DestroyComponent): removes the local-only systems a
// remote pawn must not own (its PostProcessComponent grades the local screen).
inline constexpr const wchar_t* ActorComponentClass = L"ActorComponent";
inline constexpr const wchar_t* DestroyComponentFn = L"K2_DestroyComponent";
inline constexpr const wchar_t* PostProcessComponentClass = L"PostProcessComponent";

// The world-space nameplate: a translucent UWidgetComponent (TextRender cannot do partial alpha)
// rendering our own UMG (UUserWidget + UTextBlock through SpawnObject) to a render target
// composited with Widget3DPassThrough_Translucent; BlendMode must be set Transparent (the ctor
// default is Masked).
inline constexpr const wchar_t* WidgetComponentClass = L"WidgetComponent";
inline constexpr const wchar_t* AddComponentByClassFn = L"AddComponentByClass";      // on Actor
inline constexpr const wchar_t* FinishAddComponentFn = L"FinishAddComponent";        // on Actor
inline constexpr const wchar_t* SetTintColorAndOpacityFn = L"SetTintColorAndOpacity";// FLinearColor
inline constexpr const wchar_t* RequestRedrawFn = L"RequestRedraw";                  // sets bRedrawRequested
inline constexpr const wchar_t* RequestRenderUpdateFn = L"RequestRenderUpdate";      // forces render-state/RT refresh
inline constexpr const wchar_t* SetTickableWhenPausedFn = L"SetTickableWhenPaused";  // on UActorComponent
inline constexpr const wchar_t* SetComponentTickEnabledFn = L"SetComponentTickEnabled";  // on UActorComponent -- a runtime-added WidgetComponent doesn't tick -> never draws its RT
inline constexpr const wchar_t* IsComponentTickEnabledFn = L"IsComponentTickEnabled";  // on UActorComponent -- a park restarts only a movement it stopped
inline constexpr const wchar_t* NameplateSetTextFn = L"SetText";                     // UTextBlock::SetText(FText)
inline constexpr const wchar_t* TextBlockClass = L"TextBlock";
inline constexpr const wchar_t* ImageClass = L"Image";                              // UImage -- every frame, fill and scrim we build
inline constexpr const wchar_t* KismetTextLibraryClass = L"KismetTextLibrary";
inline constexpr const wchar_t* ConvStringToTextFn = L"Conv_StringToText";           // FString -> FText
// The world-space WidgetComponent's translucent material (a runtime-added component may have the
// slot null, a blank quad); bIsTwoSided=true uses the two-sided slot.
inline constexpr const wchar_t* Widget3DTranslucentMatName = L"Widget3DPassThrough_Translucent";
inline constexpr const wchar_t* Widget3DTranslucentOneSidedMatName = L"Widget3DPassThrough_Translucent_OneSided";
inline constexpr const wchar_t* MaterialInstanceConstantClass = L"MaterialInstanceConstant";  // class of those MICs

// The nameplate is our own UMG (no cooked widget reused): NewObject is the reflected
// UGameplayStatics::SpawnObject(objectClass, Outer); a UUserWidget -> UWidgetTree -> UTextBlock
// root, then UWidgetComponent::SetWidget.
inline constexpr const wchar_t* SpawnObjectFn = L"SpawnObject";        // on GameplayStatics: (objectClass, Outer)->UObject*
inline constexpr const wchar_t* UserWidgetClass = L"UserWidget";
inline constexpr const wchar_t* WidgetTreeClass = L"WidgetTree";
// The game's full-screen widgets a revive leaves to be read: the death chain's black screen and the blood-loss blur.
inline constexpr const wchar_t* BlackScreenWidgetClass = L"blackScreen_C";
inline constexpr const wchar_t* BloodLossBlurWidgetClass = L"ui_bloodLossBlur_C";
// The game-over sequence (a black screen that types a text, then travels to the menu) and the widget it shows.
inline constexpr const wchar_t* GameOverClass = L"gameover_C";
inline constexpr const wchar_t* GameOverScreenWidgetClass = L"ui_gameoverScreen_C";
// The nameplate (the nick, and the health, stats and bubble the viewer's style names): a UVerticalBox root
// stacks its rows, each text block carrying its own ColorAndOpacity; AddChildToVerticalBox returns
// the slot, and the default Fill slot plus centre justification needs no slot writes.
inline constexpr const wchar_t* VerticalBoxClass = L"VerticalBox";
inline constexpr const wchar_t* AddChildToVerticalBoxFn = L"AddChildToVerticalBox";  // UVerticalBox::AddChildToVerticalBox(UWidget*)->UVerticalBoxSlot*
inline constexpr const wchar_t* SetWidgetFn = L"SetWidget";            // UWidgetComponent::SetWidget(UUserWidget*)
inline constexpr const wchar_t* FontName = L"Roboto";                  // /Engine/EngineFonts/Roboto.Roboto
inline constexpr const wchar_t* FontClassName = L"Font";
inline constexpr const wchar_t* MenuFontTypeface = L"Font";            // font_ui's one typeface (FSlateFontInfo::TypefaceFontName), named by every text of the save screen's Attention window
inline constexpr const wchar_t* MenuFontName = L"font_ui";             // /Game/main/fonts/font_ui (Share Tech Mono), the game's menu and subtitle font, size 16 on the menu labels
inline constexpr const wchar_t* TerminalFontName = L"font_terminal";   // the HUD stat font (FSEX300)
inline constexpr const wchar_t* TerminalFontPath = L"/Game/main/fonts/font_terminal.font_terminal";   // loaded by path where the HUD is not resident (the main menu)
// The screen-space HUD feed (a UUserWidget added to the viewport, not a world WidgetComponent).
inline constexpr const wchar_t* AddToViewportFn = L"AddToViewport";        // UUserWidget::AddToViewport(int32 ZOrder)
inline constexpr const wchar_t* RemoveFromViewportFn = L"RemoveFromViewport";  // UUserWidget::RemoveFromViewport()
inline constexpr const wchar_t* WidgetClass = L"Widget";                   // owns SetVisibility (FindFunction = owning class, no super walk)
inline constexpr const wchar_t* WidgetSetVisibilityFn = L"SetVisibility";  // UWidget::SetVisibility(ESlateVisibility); HitTestInvisible=3
inline constexpr const wchar_t* SetPositionInViewportFn = L"SetPositionInViewport";    // UUserWidget(FVector2D Position, bool bRemoveDPIScale)
inline constexpr const wchar_t* SetAlignmentInViewportFn = L"SetAlignmentInViewport";  // UUserWidget(FVector2D Alignment)
// The client's pause-menu "Save Game" button grey-out; all owned by UWidget, resolved on
// WidgetClass.
inline constexpr const wchar_t* WidgetSetIsEnabledFn = L"SetIsEnabled";       // UWidget::SetIsEnabled(bool bInIsEnabled) -- blocks input + semantic disable (NOT a raw 0xB4 write: packed bitfield)
inline constexpr const wchar_t* WidgetSetRenderOpacityFn = L"SetRenderOpacity";  // UWidget::SetRenderOpacity(float InOpacity) -- brush-independent visual dim
inline constexpr const wchar_t* WidgetSetToolTipTextFn = L"SetToolTipText";   // UWidget::SetToolTipText(FText InToolTipText) -- the hover text of a widget that takes the pointer
inline constexpr const wchar_t* WidgetGetIsEnabledFn = L"GetIsEnabled";       // UWidget::GetIsEnabled()->bool ReturnValue (read-back diagnostic)
inline constexpr const wchar_t* UiMenuClass = L"ui_menu_C";                   // VOTV unified main+pause menu widget: mainGamemode_C makes one per level and holds it in pause_mainMenu (the pause menu in a game level, the main menu in the menu level)
inline constexpr const wchar_t* UiMenuButtonSaveProp = L"button_Save";        // UButton* @ ui_menu_C+0x2D0 (the "Save Game" button)
inline constexpr const wchar_t* UiMenuIsPauseProp = L"isPause";               // bool @ ui_menu_C+0x4C0 (true => the in-game pause menu, not the main menu)

// The menu button: the UMG classes and UFunctions that construct a UButton at runtime inside the
// live menu. Class names are UE FNames (no U prefix); each UFunction resolves on its owning class.
inline constexpr const wchar_t* ButtonClass = L"Button";                      // UButton
inline constexpr const wchar_t* PanelWidgetClass = L"PanelWidget";            // UPanelWidget (owns Slots/ClearChildren; base of CanvasPanel/HBox/VBox)
inline constexpr const wchar_t* ContentWidgetClass = L"ContentWidget";        // UContentWidget (owns SetContent; UButton is-a ContentWidget)
inline constexpr const wchar_t* SetContentFn = L"SetContent";                 // UContentWidget::SetContent(UWidget*)->UPanelSlot*
inline constexpr const wchar_t* GetContentFn = L"GetContent";                 // UContentWidget::GetContent() -> UWidget*
inline constexpr const wchar_t* WidgetIsHoveredFn = L"IsHovered";             // UWidget::IsHovered()->bool ReturnValue
inline constexpr const wchar_t* WidgetHasMouseCaptureFn = L"HasMouseCapture"; // UWidget::HasMouseCapture()->bool ReturnValue
inline constexpr const wchar_t* ButtonIsPressedFn = L"IsPressed";            // UButton::IsPressed()->bool ReturnValue
inline constexpr const wchar_t* ClearChildrenFn = L"ClearChildren";           // UPanelWidget::ClearChildren() -- detach all children (objects survive); for the insert-at-top reorder

// The native main-menu version label: our own UTextBlock injected as the top row of the
// VerticalBox that holds the game's label rows (txt_version's HorizontalBox row sits in
// VerticalBox_138), so the coop version line reads as one more native label and shows and hides
// with the menu.
inline constexpr const wchar_t* UiMenuTxtVersionProp = L"txt_version";        // UTextBlock* @ ui_menu_C+0x430 (the version label -- our anchor)
inline constexpr const wchar_t* UiMenuCreditsTextProp = L"text_aut";          // UTextBlock* on ui_menu_C: the game's own credits block ("Founder / Head of Development: ..."), the bottom-left corner; its font, size and opacity are the roll's
inline constexpr const wchar_t* TextBlockSetColorFn = L"SetColorAndOpacity";  // UTextBlock::SetColorAndOpacity(FSlateColor) -- the SETTER; a raw ColorAndOpacity write after Slate construction never propagates (UMG bakes props at attach)
// ui_menu_C fields for the inject, resolved by FindPropertyOffset (recook-robust).
inline constexpr const wchar_t* UiMenuButtonStartProp = L"button_start";      // UButton* @ +0x2E0 (NEW GAME). The inject derives its parent VerticalBox from this button's slot and clones its FButtonStyle, tints and VBox slot layout (engine_widget.cpp); the four brushes carry no ResourceObject, so no texture loads. The label style is not cloned (null at some inject timings) but set to measured constants.
inline constexpr const wchar_t* MainPlayerEscapeFn = L"InpActEvt_Escape_K2Node_InputKeyEvent_0";  // engine input event that opens the pause menu (ProcessEvent-dispatched, same class as the flashlight InpActEvt_* we already observe)
// ui_menu_C's click handler of its "Main menu" button: its ubergraph block runs lib_C::loadLevel("menu")
// unless an event is active or the camera is out of bounds.
inline constexpr const wchar_t* PauseMenuQuitClickFn = L"BndEvt__button_Menu_K2Node_ComponentBoundEvent_5_OnButtonClickedEvent__DelegateSignature";
// Head-bone anchoring (USceneComponent::GetSocketLocation, world; the bones are enumerated to find
// the head).
inline constexpr const wchar_t* GetSocketLocationFn = L"GetSocketLocation";  // (FName)->FVector (world)
inline constexpr const wchar_t* GetNumBonesFn = L"GetNumBones";
inline constexpr const wchar_t* GetBoneNameFn = L"GetBoneName";              // (int32)->FName

// Physics-prop pickup: the hook surface is the engine-native UPhysicsHandleComponent UFunctions.
// The BP-side verbs on mainPlayer_C (smoothGrab, pickupObject, dropGrabObject, ...) are called by
// other script and then never appear as ProcessEvent's function; our own let-go calls
// dropGrabObject (engine_mainplayer). What does dispatch during a player's grab: InpActEvt_use (the E press),
// grab__UpdateFunc / grab__FinishedFunc (the `grab` timeline), GrabComponentAtLocation* (pickup),
// SetTargetLocation* (every tick), ReleaseComponent (drop).

// The UPhysicsHandleComponent UFunctions (the light-grab path): ProcessEvent-dispatched, matched
// by the UFunction* resolved through reflection::FindFunction on the class.
inline constexpr const wchar_t* PhysicsHandleComponentClass            = L"PhysicsHandleComponent";
inline constexpr const wchar_t* GrabComponentAtLocationFn              = L"GrabComponentAtLocation";
inline constexpr const wchar_t* SetTargetLocationFn                    = L"SetTargetLocation";
inline constexpr const wchar_t* SetTargetLocationAndRotationFn         = L"SetTargetLocationAndRotation";
inline constexpr const wchar_t* ReleaseComponentFn                     = L"ReleaseComponent";

// The UPhysicsConstraintComponent UFunctions (the heavy-drag path: mainPlayer_C.heavyGrab is a
// constraint, distinct from grabHandle); also ProcessEvent-dispatched.
inline constexpr const wchar_t* PhysicsConstraintComponentClass        = L"PhysicsConstraintComponent";
inline constexpr const wchar_t* SetConstrainedComponentsFn             = L"SetConstrainedComponents";
inline constexpr const wchar_t* BreakConstraintFn                      = L"BreakConstraint";

// UPrimitiveComponent::AddImpulse(FVector, FName BoneName, bool bVelChange): the throw signal; the
// BP-inlined throwHoldingProp must call it on the released prop's component.
inline constexpr const wchar_t* PrimitiveComponentClass                = L"PrimitiveComponent";
inline constexpr const wchar_t* AddImpulseFn                           = L"AddImpulse";

// Secondary, the input level: the grabbed prop's identity is read from mainPlayer_C.grabbing_actor
// inside the InpActEvt observer. The "_41" K2Node ordinal is version-fragile (a BP recook can
// renumber it).
inline constexpr const wchar_t* MainPlayerUseInputEventFn    = L"InpActEvt_use_K2Node_InputActionEvent_41";
// The LMB (fire) action: the native throw-when-holding seam (InpActEvt_fire -> throwHoldingProp),
// separate from use/E. Two handlers (_58 press, _59 release); the client intercepts both, and cancels
// a press that sends a carry's throw, with its release.
inline constexpr const wchar_t* MainPlayerFireInputEventFn58 = L"InpActEvt_fire_K2Node_InputActionEvent_58";
inline constexpr const wchar_t* MainPlayerFireInputEventFn59 = L"InpActEvt_fire_K2Node_InputActionEvent_59";
// ULightComponent::SetIntensity(float) (Engine.hpp:13551), inherited by USpotLightComponent: the
// receiver mirrors the sender's intensity on the puppet's light_R with it (the BP toggles
// Intensity, not bVisible); it marks the render state dirty, which a direct field write does not.
inline constexpr const wchar_t* SetIntensityFn      = L"SetIntensity";

// USpotLightComponent's cone-angle setters: both call MarkRenderStateDirty, so the receiver uses
// them to mirror the sender's cone; a direct field write leaves the proxy stale.
inline constexpr const wchar_t* SetOuterConeAngleFn = L"SetOuterConeAngle";
inline constexpr const wchar_t* SetInnerConeAngleFn = L"SetInnerConeAngle";

// The flashlight click is the USoundWave `/Game/audio/effects/flashlight.flashlight`; the receiver
// plays it at the puppet's location through UGameplayStatics::PlaySoundAtLocation. Resolved by
// leaf name `flashlight` filtered by class `SoundWave`, once, and cached.
inline constexpr const wchar_t* FlashlightClickSoundName = L"flashlight";
inline constexpr const wchar_t* SoundWaveClass           = L"SoundWave";
inline constexpr const wchar_t* PlaySoundAtLocationFn    = L"PlaySoundAtLocation";

// A USoundWave alone has no spatialisation (PlaySoundAtLocation plays 2D without an attenuation
// override), so a USoundAttenuation is constructed at runtime through UGameplayStatics::SpawnObject
// rather than borrowing the game's `att_*` assets; its field offsets are `off::att`.
inline constexpr const wchar_t* SoundAttenuationClass = L"SoundAttenuation";

// mainPlayer_C drives every ragdoll cause through `ragdollMode(bool ragdoll, bool passOut, bool
// death)` (mainPlayer.hpp:484) and recovers through `forceGetUp()` (line 641). On an unpossessed puppet
// ragdollMode(true,true,false) flips isRagdoll and spawns the ragdoll actor, and forceGetUp clears the AnimBP
// gate; coop/player/player_damage refuses ragdollMode on a peer's puppet, whoever calls it.
inline constexpr const wchar_t* MainPlayerRagdollModeFn = L"ragdollMode";
inline constexpr const wchar_t* MainPlayerForceGetUpFn  = L"forceGetUp";
// `forceWakeup()`: the unconditional stand-up. It jumps straight to the ubergraph block (@25800)
// that restores the movement mode, capsule collision, camera attach and EnableInput and detaches
// the ragdoll mesh, reading no gate; `wakeup(passOut)` early-outs on `dead || isWakingUp ||
// noWakeup` (@26584) and `forceGetUp()` runs a 0.2 s latent Delay first (@39625), so the KO
// respawn calls this one.
inline constexpr const wchar_t* MainPlayerForceWakeupFn = L"forceWakeup";

// The primary player-damage entry: addDamage and punch end in it on the owning peer's own possessed
// mainPlayer_C, so a delivered hit runs through that peer's armour and inventory BP and drops its
// saveSlot.health; coop/player/player_damage refuses it on a peer's puppet. The FName keeps its
// spaces.
inline constexpr const wchar_t* MainPlayerAddPlayerDamageFn = L"Add Player Damage";
// The pawn's own let-go of what it grabs, light or heavy: no throw.
inline constexpr const wchar_t* MainPlayerDropGrabObjectFn = L"dropGrabObject";

inline constexpr const wchar_t* MaterialInstanceConstantClassName = L"MaterialInstanceConstant";

// A fresh USpotLightComponent is spawned on the puppet through AddComponentByClass +
// FinishAddComponent, the only reflection-callable path that runs
// UActorComponent::RegisterComponent (which creates the FSceneProxy); the class-default light_R's
// SceneProxy stays null under reflection-only writes.
inline constexpr const wchar_t* SpotLightComponentClass = L"SpotLightComponent";

// The standard flashlight's battery class (Aprop_batts_C): a TSubclassOf written into
// saveSlot.flashlightBattery marks "a battery is inserted" (a class reference, not an instance).
inline constexpr const wchar_t* BattsClass = L"prop_batts_C";

// The flashlight equipment class (the FName the BP uses to identify the item).
inline constexpr const wchar_t* FlashlightEquipmentClass = L"prop_equipment_flashlight_C";

// The UTimelineComponent BP-callable methods (the autotest forces the `grab` timeline so the
// timeline observers fire without a real E press); ProcessEvent-dispatched.
inline constexpr const wchar_t* TimelineComponentClass       = L"TimelineComponent";
inline constexpr const wchar_t* TimelinePlayFromStartFn      = L"PlayFromStart";

// The Aprop_C BP class name (the prop registry's GUObjectArray scan).
inline constexpr const wchar_t* PropClass             = L"prop_C";

// `Aprop_C.thrown(AmainPlayer_C* Player)`: the throw event the prop's BP wires to the whoosh sound
// and the particle trail; the receiver calls it on release with a non-zero impulse so the effects
// fire as for a local throw (prop.hpp:166).
inline constexpr const wchar_t* PropThrownFn          = L"thrown";

// Aprop_C.Init: the BP construction script that runs on every Aprop spawn (the FinishSpawningActor
// path). A POST hook on the base class catches every derivative's spawn (mushroom growth, save
// load, inventory drops); the host broadcasts, the client skips.
inline constexpr const wchar_t* PropInitFn            = L"Init";

// On the receiver Aprop_C.setKey is dispatched between Begin and Finish so the prop's Init() does not
// overwrite Key with NewGuid.
inline constexpr const wchar_t* PropSetKeyFn            = L"setKey";

// UKismetStringLibrary::Conv_StringToName(const FString&) -> FName (BlueprintPure). Never called: its native thunk is where
// fname_utils::ResolveNative finds the engine's FName constructor, which every name made from a string goes through.
inline constexpr const wchar_t* KismetStringLibraryClass = L"KismetStringLibrary";
inline constexpr const wchar_t* ConvStringToNameFn       = L"Conv_StringToName";
// UGameEngine: the boot waits for its first instance before any function lookup (bootstrap/boot.cpp). Measured on the rig: a
// peer whose Conv_StringToName was absent resolved it after that wait; the engine source is unread.
inline constexpr const wchar_t* GameEngineClass          = L"GameEngine";

// The UPrimitiveComponent physics UFunctions (exec thunks SetPhysicsLinearVelocity 0x1430DFA40,
// SetPhysicsAngularVelocityInDegrees 0x1430DF7B0, GetPhysicsLinearVelocity 0x1430DC550,
// GetPhysicsAngularVelocityInDegrees 0x1430DC320): the host reads the held mesh's velocity at the
// release edge and the receiver writes it after SetSimulatePhysics(true), so the body re-enters
// the simulation with the launch state.
inline constexpr const wchar_t* SetSimulatePhysicsFn                 = L"SetSimulatePhysics";
inline constexpr const wchar_t* IsSimulatingPhysicsFn                = L"IsSimulatingPhysics";
inline constexpr const wchar_t* GetPhysicsLinearVelocityFn           = L"GetPhysicsLinearVelocity";
inline constexpr const wchar_t* GetPhysicsAngularVelocityInDegreesFn = L"GetPhysicsAngularVelocityInDegrees";
inline constexpr const wchar_t* SetPhysicsLinearVelocityFn           = L"SetPhysicsLinearVelocity";
inline constexpr const wchar_t* SetPhysicsAngularVelocityInDegreesFn = L"SetPhysicsAngularVelocityInDegrees";
// GetCenterOfMass: a body's centre of mass in world space, a welded body's the whole weld's.
inline constexpr const wchar_t* GetCenterOfMassFn                    = L"GetCenterOfMass";
// GetClosestPointOnCollision: the distance from a world point to the component's collision (0 inside it, -1 with none).
inline constexpr const wchar_t* GetClosestPointOnCollisionFn          = L"GetClosestPointOnCollision";
// PutRigidBodyToSleep: UPrimitiveComponent's own call, the one the game's Blueprints make to rest a body.
inline constexpr const wchar_t* PutRigidBodyToSleepFn                = L"PutRigidBodyToSleep";
inline constexpr const wchar_t* WakeAllRigidBodiesFn                 = L"WakeAllRigidBodies";
inline constexpr const wchar_t* SetEnableGravityFn                   = L"SetEnableGravity";
inline constexpr const wchar_t* IsGravityEnabledFn                   = L"IsGravityEnabled";

// AdaynightCycle_C: the singleton weather authority (the scheduler timers, the state fields, the
// mutator UFunctions), resolved through R::FindObjectByClass.
inline constexpr const wchar_t* DaynightCycleClass = L"daynightCycle_C";

// AlightningStrike_C: the one-shot strike actor (three audio components, a point light, a sphere
// collider, a timeline self-destruct); its location is its own transform. The receiver spawns it
// through the deferred pair.
inline constexpr const wchar_t* LightningStrikeClass = L"lightningStrike_C";

// AsuperFog_C: the dense "super fog" event actor. Not stored on the cycle; its existence is its
// active state, so the receiver finds and destroys live instances by class.
inline constexpr const wchar_t* SuperFogClass = L"superFog_C";

// AdirectionalWind_C: the wind actor (a singleton), resolved by class like the cycle
// (coop/weather_sync through ue_wrap/directionalwind).
inline constexpr const wchar_t* DirectionalWindClass = L"directionalWind_C";

// The scheduler UFunctions: the client intercepts them (a PRE cancel) so it never decides "rain
// now"; the host's POST observer reads the post-mutation cycle state and broadcasts WeatherState.
inline constexpr const wchar_t* DaynightCycle_timerRainFn       = L"timerRain";
inline constexpr const wchar_t* DaynightCycle_superFogEventFn   = L"superFogEvent";

// The mutator UFunctions the receiver invokes to apply the host's state: causeRain(bool) starts
// or stops the visible rain; setRainProperties(bool, 4 floats) writes the scalar block and drives
// setRainParameters; intComs_triggerSnow fans out to 53 BP listeners (a direct field write would
// miss them); setWindParameters() reads the cycle state into AdirectionalWind_C; spawnFog spawns
// the rolling-fog actor (mirror-spawned by coop/weather_fog, suppressed on the client).
// SetFogDensity is only the dev fogprobe's.
inline constexpr const wchar_t* DaynightCycle_causeRainFn          = L"causeRain";
inline constexpr const wchar_t* DaynightCycle_setRainPropertiesFn  = L"setRainProperties";
inline constexpr const wchar_t* DaynightCycle_setWindParametersFn  = L"setWindParameters";
inline constexpr const wchar_t* DaynightCycle_intComsTriggerSnowFn = L"intComs_triggerSnow";
inline constexpr const wchar_t* DaynightCycle_spawnFogFn           = L"spawnFog";
inline constexpr const wchar_t* DaynightCycle_setFogDensityFn      = L"SetFogDensity";  // dev fogprobe only
// setRainParticles directly activates or deactivates the cycle's rainEffect
// UParticleSystemComponent; causeRain does not always activate it, so the receiver calls this
// after causeRain.
inline constexpr const wchar_t* DaynightCycle_setRainParticlesFn   = L"setRainParticles";

// The red sky's toggle on AmainGamemode_C: spawnRedSky() destroys the redSkyEvent_C held at
// mainGamemode.redSky @0x0888 (mainGamemode.hpp:150) when one lives and spawns one there otherwise
// (ue_wrap/world/red_sky).
inline constexpr const wchar_t* MainGamemode_SpawnRedSkyFn      = L"spawnRedSky";
// The two weather-event birth classes (weather_event_births' client birth catch).
inline constexpr const wchar_t* WeatherFogControllerClass      = L"weatherFogController_C";
inline constexpr const wchar_t* BlackFogClass                  = L"blackFog_C";
// SetCollisionEnabled (UPrimitiveComponent): remote_prop::OnSpawn restores default collision
// (QueryAndPhysics=3) on wire-converged props whose local copy a natural-spawn pipeline left at
// NoCollision. The param is `NewType` (ECollisionEnabled::Type).
inline constexpr const wchar_t* SetCollisionEnabledFn                = L"SetCollisionEnabled";
// The cap-mushroom class: it overrides Aprop_C::Init and its natural-spawn path
// (AmushroomSpawner_C::Spawn -> spawnedNaturally()) sets its StaticMesh to NoCollision.
// The white mushroom, prop_food_mushroom7_C, turns into prop_puffballMature_C, a separate species.
inline constexpr const wchar_t* PropFoodMushroomClass                = L"prop_food_mushroom_C";
}  // namespace name

}  // namespace ue_wrap::profile
