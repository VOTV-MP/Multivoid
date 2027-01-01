// coop/net/client_authorship.h -- which reliable kinds a client may author to the host, one row per kind.
//
// MTA lets a client ask the server to run an event only if the event was registered as remotely triggerable,
// and checks that once, where the event arrives (reference/mtasa-blue/Server/mods/deathmatch/logic/CGame.cpp:
// 2663-2711; the server's own events register false, :1668); a packet id only the server sends is refused by
// its packet translator's table (CPacketTranslator.cpp:62-228). Ours is the same flag per kind, kept beside the
// lane and relay tables because our kinds are the protocol's fixed enum rather than runtime registrations: the
// host's receive edge (session_receive.cpp) drops a Host kind, or a value that names no kind, from a seated
// client before it is inboxed or relayed.
// Only the host asks the table. A Host kind reaches a client from the host alone (the host relays only Client kinds,
// session_receive.cpp asserts it), so a client needs no sender check to trust one; a handler shared with a relayed
// Client kind may test the slot for that kind (pile_look's look rides both), and a Host kind's slot may name an origin
// the host stamped (a signal catch's catcher), never an authenticity test. MTA's client also refuses a server event
// not marked remote (its CPacketHandler.cpp:5026-5040); ours does not ask: a client's one link is the host's, which
// relays some Client kinds besides its own (session_lanes.h).
#pragma once

// Every enumerator is named below, and .github/ci/reliablekind_gate.py fails the build when one is missing,
// named twice, or relayable without being Client. A new kind is Host or Client from its first commit.
//   Client -- an honest client sends it to the host (its sending path read).
//   Host   -- no client may author it: its handler refused a non-host sender by name before this table moved
//             the refusal here, its only senders are the host's, or no one sends it yet (as MTA refuses an
//             event until it is registered, its remote-trigger flag false by default: addEvent,
//             reference/mtasa-blue/Server/mods/deathmatch/logic/luadefs/CLuaFunctionDefs.Event.cpp:26,32; a
//             client sender, when built, moves its row to Client).

#include "coop/net/protocol.h"  // ReliableKind

#include <cstdint>

namespace coop::net {

enum class ClientAuthorship : uint8_t { Client, Host, NotAKind };

constexpr ClientAuthorship AuthorshipOf(ReliableKind k) {
    switch (k) {
    case ReliableKind::Join:
    case ReliableKind::BuildSignature:  // a client's signature of its build claim, ahead of its Join
    case ReliableKind::PropRelease:
    case ReliableKind::FoodBite:
    case ReliableKind::FoodRelease:
    case ReliableKind::FoodHand:
    case ReliableKind::MediaDeviceState:
    case ReliableKind::PropActState:   // the host's, and one kind a client reports: its authored prop's health (prop_act_state::OnReport)
    case ReliableKind::PlantEdit:
    case ReliableKind::HandRecord:
    case ReliableKind::RoombaIntent:
    case ReliableKind::FileWant:      // a client asks for a file the host announced
    case ReliableKind::PhotoFlashAsk:
    case ReliableKind::CraftAsk:
    case ReliableKind::DetectorPulse:  // a client's own detector; the host's passes them on
    case ReliableKind::BucketPourAsk:
    case ReliableKind::BucketLevelAsk:
    case ReliableKind::CoverIntent:
    case ReliableKind::FireExtIntent:
    case ReliableKind::PrintAsk:
    case ReliableKind::PrintedIntent:
    case ReliableKind::DeskShortRequest:
    case ReliableKind::ContainerBreakRequest:
    case ReliableKind::MinerIntent:
    case ReliableKind::DingusReport:
    case ReliableKind::PropSpawn:
    case ReliableKind::PropDestroy:
    case ReliableKind::LightState:
    case ReliableKind::ContainerState:
    case ReliableKind::ItemActivate:
    case ReliableKind::WindowCleanState:
    case ReliableKind::GrimeState:
    case ReliableKind::GarageDoorState:
    case ReliableKind::ApplianceState:
    case ReliableKind::PowerControlState:
    case ReliableKind::AtvState:
    case ReliableKind::OrderRequest:
    case ReliableKind::FireflySpawn:
    case ReliableKind::SaveTransferRequest:
    // The bulk transfer runs both ways: a client sends a stream (a picture) and the receiver's End for the host's.
    // The host's receiver bounds what a client may send (types, direction, size, budget, flood buckets).
    case ReliableKind::BulkBegin:
    case ReliableKind::BulkChunk:
    case ReliableKind::BulkEnd:
    case ReliableKind::ClientWorldReady:
    case ReliableKind::InventoryPickup:
    case ReliableKind::ChatMessage:
    case ReliableKind::LockerDoorState:
    case ReliableKind::DeviceClaim:
    case ReliableKind::DishAimState:
    case ReliableKind::EmailDelete:
    case ReliableKind::SavedSignalAppend:
    case ReliableKind::SavedSignalDelete:
    case ReliableKind::VoiceState:
    case ReliableKind::ToyVoiceAsk:       // a press of a toy's voice button: the host judges it
    case ReliableKind::KerfurConvertRequest:
    case ReliableKind::PropStickState:
    case ReliableKind::DeskLogLine:
    case ReliableKind::SleepState:
    case ReliableKind::KerfurCommand:
    case ReliableKind::BuryAsk:           // a client's dig: the host judges it and makes the hole
    case ReliableKind::BuryCarry:         // the held item of a client's use of a hole: the host judges it with the ask
    case ReliableKind::GrabIntent:
    case ReliableKind::ThrowIntent:
    case ReliableKind::SkinChange:
    case ReliableKind::NameplateChange:
    case ReliableKind::AlarmState:
    case ReliableKind::NickColorChange:
    case ReliableKind::NickChange:
    case ReliableKind::HandItem:
    case ReliableKind::PropDropIntent:
    case ReliableKind::RoachConsumed:
    case ReliableKind::OwnerEntitySpawn:
    case ReliableKind::OwnerEntityPose:
    case ReliableKind::OwnerEntityDestroy:
    case ReliableKind::DeskInput:
    case ReliableKind::DeskScanEvent:
    case ReliableKind::ReelSlot:
    case ReliableKind::ReelEjectIntent:
    case ReliableKind::DeskSndFx:
    case ReliableKind::PortablePcLidState:
    case ReliableKind::LaptopPowerIntent:
    case ReliableKind::PcPartsResetIntent:  // a client's reset of the computer's parts, which the host performs
    case ReliableKind::PlayDeckEvent:
    case ReliableKind::PhysModsState:
    case ReliableKind::DriveSlotState:
    case ReliableKind::DrivePayload:
    case ReliableKind::RackState:
    case ReliableKind::MeadowAppend:
    case ReliableKind::MeadowDelete:
    case ReliableKind::MeadowOrder:
    case ReliableKind::LaptopQuad:
    case ReliableKind::FloppyBoxState:
    case ReliableKind::ContainerContents:
    case ReliableKind::CoinGunSell:
    case ReliableKind::CoinCollect:
    case ReliableKind::AuthHello:
    case ReliableKind::AuthProof:
    case ReliableKind::PropSaveDataIntent:
    case ReliableKind::PropNametag:       // op 1 a client's tag; ops 2 and 3 are the host's, its handler checks the slot
    case ReliableKind::FloppySlotState:
    case ReliableKind::HookState:
    case ReliableKind::HookDestroy:
    case ReliableKind::HookAnchorCommit:
    case ReliableKind::HookRetrieve:      // op 0 a client's pickup; op 1 is the host's, its handler checks the slot
    case ReliableKind::BroomStroke:
    case ReliableKind::LinkProbe:
    case ReliableKind::LinkProbeReply:
    case ReliableKind::PackTrashIntent:
    case ReliableKind::DroneFlyIntent:
    case ReliableKind::WoodchipperIntent:
    case ReliableKind::FloodIntent:
    case ReliableKind::KerfurDressIntent:
    case ReliableKind::SoundAt:
    case ReliableKind::GeneratorIntent:
    case ReliableKind::AtvRequest:
    case ReliableKind::UpgradeIntent:
    case ReliableKind::WindowStroke:
    case ReliableKind::WindowWant:    // a client asks for the window's picture
    case ReliableKind::PingAsk:       // a client asks the host to mark a spot
    case ReliableKind::WispTouchAnswer:  // whether a wisp's scene began for the player it touched
    case ReliableKind::DreamerClaim:  // a client's nightmare took the host's waiting dream
    case ReliableKind::ToiletScareAsk:  // a client's toilet use at 3:33 asks for the scare
    case ReliableKind::DoorVerbIntent:
    case ReliableKind::SleepingbagIntent:
    case ReliableKind::KeypadIntent:
    case ReliableKind::OvenRepairState:
    case ReliableKind::KerfusIntent:
    case ReliableKind::CordLinkState:
    case ReliableKind::ServerUpgradeState:
    case ReliableKind::SatConsole:
    case ReliableKind::DishCalibIntent:
    case ReliableKind::PowerGridState:
    case ReliableKind::DeskVerb:
    case ReliableKind::EraserPressIntent:
    case ReliableKind::FuseTowerState:
    case ReliableKind::DeskPingVerdict:
    case ReliableKind::ServerRepair:
    case ReliableKind::CommandRequest:
    case ReliableKind::StatOrderReply:
    case ReliableKind::StatQueryReply:
    case ReliableKind::PointSackRedeem:
    case ReliableKind::AtmAsk:
    case ReliableKind::AwardClaim:
    case ReliableKind::CoffeeActionIntent:
    case ReliableKind::CrematorIntent:
    case ReliableKind::CargoLiftIntent:
    case ReliableKind::RemoverRequest:
    case ReliableKind::HitIntent:
    case ReliableKind::ExplosionRequest:
    case ReliableKind::RodStrikeAsk:
    case ReliableKind::AriralSwingAsk:
    case ReliableKind::AtvExplodeRequest:
    case ReliableKind::PropIgniteIntent:
    case ReliableKind::AtvSeat:
    case ReliableKind::AtvTakeover:
    case ReliableKind::PropActRequest:
    case ReliableKind::PropActCommit:
    case ReliableKind::ContainerActRequest:
    case ReliableKind::ContainerActCommit:
    case ReliableKind::SpillIntent:
    case ReliableKind::SpillPourIntent:
    case ReliableKind::SpawnerRollIntent:
    case ReliableKind::GroundHoseIntent:
    case ReliableKind::LightStringAsk:
    case ReliableKind::CameraToggleIntent:
    case ReliableKind::LaptopTabReport:
    case ReliableKind::LaptopCameraReport:
    case ReliableKind::AlbumAsk:
    case ReliableKind::PropDriveEnd:
    case ReliableKind::PropSyncClaim:
    case ReliableKind::DevParityReport:
    case ReliableKind::DevContainerParity:
    case ReliableKind::DevDrillMarker:
    case ReliableKind::PropPropsIntent:
    case ReliableKind::WalkerSeen:
    case ReliableKind::PropSelfEnd:   // a client's contact and answer; the client checks the host's question itself
    case ReliableKind::CheatRequest:
    case ReliableKind::AtvPartIntent:
    case ReliableKind::AtvWash:  // and the host's, to the ATV's syncer or a refused asker (atv_wash)
    case ReliableKind::AtvSpawnAsk:
    case ReliableKind::SurfaceWash:  // and the host's value (surface_wash)
    case ReliableKind::PryAsk:
    case ReliableKind::VelocityStickAsk:
    case ReliableKind::GarbageShot:
    case ReliableKind::HandToolShow:  // and the host's word, with the holder's slot (hand_tool_show)
    case ReliableKind::ChildPropHitAsk:
    case ReliableKind::ChairSeatAsk:  // a client's player sat down or stood up
    case ReliableKind::BuildPlaceAsk:
    case ReliableKind::WireAsk:
    case ReliableKind::WireCut:  // a client's ask to cut; the client takes the host's own
    case ReliableKind::ScoopAsk:
    case ReliableKind::OvenProgressState:
    case ReliableKind::ShotReport:
    case ReliableKind::ShotHit:
        return ClientAuthorship::Client;
    // The Host row matches MTA's protected element data, which a client may not write: opt-in there
    // (reference/mtasa-blue/Server/mods/deathmatch/logic/CGame.cpp:2743-2755), the only mode here.
    case ReliableKind::EntitySpawn:
    case ReliableKind::EntityDestroy:
    case ReliableKind::RestoreVitals:
    case ReliableKind::TeleportClient:
    case ReliableKind::DoorState:
    case ReliableKind::WeatherState:
    case ReliableKind::RedSky:
    case ReliableKind::BadSun:
    case ReliableKind::CreatureEventActive:
    case ReliableKind::LightningStrike:
    case ReliableKind::ExplosionSpawn:
    case ReliableKind::AssignPeerSlot:
    case ReliableKind::RosterRow:
    case ReliableKind::PlayerHit:
    case ReliableKind::WispTouch:
    case ReliableKind::BalanceSync:
    case ReliableKind::KeypadState:
    case ReliableKind::SnapshotBegin:
    case ReliableKind::SnapshotComplete:
    case ReliableKind::SkyState:
    case ReliableKind::DroneState:
    case ReliableKind::PropConvert:
    case ReliableKind::TurbineState:
    case ReliableKind::WoodchipperState:
    case ReliableKind::FloodState:
    case ReliableKind::KerfurDressState:
    case ReliableKind::GeneratorState:
    case ReliableKind::PrintReply:
    case ReliableKind::PrintedState:
    case ReliableKind::PrinterJob:
    case ReliableKind::PrinterJobEnd:
    case ReliableKind::AtvHostState:
    case ReliableKind::SkySignalState:
    case ReliableKind::EmailAppend:
    case ReliableKind::CompState:
    case ReliableKind::CompData:
    case ReliableKind::WispGrab:
    case ReliableKind::WispTear:
    case ReliableKind::AtvSpawn:
    case ReliableKind::AtvAnswer:
    case ReliableKind::AtvDestroy:
    case ReliableKind::KerfurConvert:
    case ReliableKind::WorldActorSpawn:
    case ReliableKind::WorldActorDestroy:
    case ReliableKind::PropSnapPos:
    case ReliableKind::EventFire:
    case ReliableKind::PyramidGather:
    case ReliableKind::EventSnapshot:
    case ReliableKind::ServerState:
    case ReliableKind::RoachState:
    case ReliableKind::ChatLine:
    case ReliableKind::AuthChallenge:
    case ReliableKind::LightGroupState:
    case ReliableKind::GrabRefused:
    case ReliableKind::JoinPhaseNote:
    case ReliableKind::UpgradeLevels:
    case ReliableKind::KerfusState:
    case ReliableKind::DishHashcodes:
    case ReliableKind::ServerSetting:
    case ReliableKind::CommandReply:
    case ReliableKind::MuteNotice:    // the host's word to a player about their own mute
    case ReliableKind::PermissionGrants:
    case ReliableKind::CoinGunResult:
    case ReliableKind::AtmAnswer:
    case ReliableKind::OrderRefused:
    case ReliableKind::OrderQueue:
    case ReliableKind::StatOrder:
    case ReliableKind::StatQuery:
    case ReliableKind::PropSaveData:
    case ReliableKind::EventCue:
    case ReliableKind::ChatSpeaker:
    case ReliableKind::ChatChannels:  // the host's channel table
    case ReliableKind::ChatAnswer:    // the host's answer to one client's line
    case ReliableKind::PileResyncRequest:
    case ReliableKind::SkySignalCatch:
    case ReliableKind::DeskState:
    case ReliableKind::DishArm:
    case ReliableKind::DishSnapshot:
    case ReliableKind::DishCalib:
    case ReliableKind::TaskNewState:
    case ReliableKind::HookAnchored:
    case ReliableKind::RemoverResult:
    case ReliableKind::PropActReply:
    case ReliableKind::ContainerActReply:
    case ReliableKind::CameraActiveState:
    case ReliableKind::CameraLightState:
    case ReliableKind::LaptopTabState:
    case ReliableKind::LaptopCameraState:
    case ReliableKind::AlbumState:
    case ReliableKind::LaptopPowerState:  // the computer's level is the host's: a client asks with LaptopPowerIntent
    case ReliableKind::AtvSetComplete:
    case ReliableKind::PropSyncAnswer:
    case ReliableKind::WorldSaved:
    case ReliableKind::PropHoldRefused:
    case ReliableKind::PropPropsState:
    case ReliableKind::FoodState:
    case ReliableKind::PlantState:
    case ReliableKind::RoombaState:
    case ReliableKind::PictureId:     // the host's picture table: no client authors a row
    case ReliableKind::FileDeny:      // the host's refusal of a Want: no client authors one
    case ReliableKind::ContentListEnd: // the host has announced every file it offers: no client authors it
    case ReliableKind::PrinterModelRow: // the file the host made of its printer model: no client authors a row
    case ReliableKind::SkinRow:       // the skin file the host gives out: no client authors a row
    case ReliableKind::WorldSpeed:    // the host's world speed, a time clock's
    case ReliableKind::WindowDraw:    // the host's numbered draw of its window: no client authors one
    case ReliableKind::Ping:          // the host's mark for everybody: a client's copy is a forged ping
    case ReliableKind::DreamerState:  // the host's waiting dreamer
    case ReliableKind::CraftRecipe:
    case ReliableKind::CrematorFuel:
    case ReliableKind::CoverState:
    case ReliableKind::FireExtState:
    case ReliableKind::DeskShortState:
    case ReliableKind::GarbageBinState:
    case ReliableKind::MinerState:
    case ReliableKind::SwingerRestPose:
    case ReliableKind::GeomOctaEvent:
    case ReliableKind::CreatureShow:   // what a host creature showed: a client authors none
    case ReliableKind::HandGive:       // a prop the host made for one guest's hand: a client gives none
    case ReliableKind::BuildPlaceRefused:   // the host's answer to one guest's wall or nail
    case ReliableKind::ErieCarry:      // the host's word that a guest carries an Erie: a client authors none
    case ReliableKind::RadioJam:       // the host's word that its event jams the radios: a client authors none
    case ReliableKind::DevLoadFiller:
    case ReliableKind::SpillState:
    case ReliableKind::SpillPour:
    case ReliableKind::VentCrawlState:
    case ReliableKind::AmbientTreeState:
    case ReliableKind::AmbientFixtureState:
    case ReliableKind::HexPillarGrow:
    case ReliableKind::CrematorState:
    case ReliableKind::CargoLiftState:
    case ReliableKind::CrematorHit:
    case ReliableKind::RequesterFeedback:
    case ReliableKind::KerfurCommandAnswer:
    case ReliableKind::WalkerState:
    case ReliableKind::OrbEvent:
    case ReliableKind::UfoEvent:
    case ReliableKind::CheatResult:
    case ReliableKind::CheatNotice:   // the host's word on a guest's cheats: a client authors none
    case ReliableKind::AwardPaid:     // the host's word on who earned an award's points: a client authors none
    case ReliableKind::PryState:
    case ReliableKind::VelocityStick:
    case ReliableKind::DingusFound:
    case ReliableKind::BucketState:
    case ReliableKind::DoorDentState:
    case ReliableKind::BuildingSnapshot:
    case ReliableKind::BuildingState:
    case ReliableKind::GroundHoseState:
    case ReliableKind::LightString:
    case ReliableKind::ItemContentState:
    case ReliableKind::ShotCue:
    case ReliableKind::DecalBind:
    case ReliableKind::DecalDrainDone:
    case ReliableKind::BuryState:
    case ReliableKind::BuryAnswer:
    case ReliableKind::ShotEffect:
    case ReliableKind::ChildPropBreak:
    case ReliableKind::ChairSeatState:
    case ReliableKind::ToyVoiceState:  // what each toy's voice is: a client authors none
    case ReliableKind::WireBorn:
    case ReliableKind::FurfurState:
        return ClientAuthorship::Host;
    }
    return ClientAuthorship::NotAKind;  // a value that names no kind: refused like Host
}

}  // namespace coop::net
