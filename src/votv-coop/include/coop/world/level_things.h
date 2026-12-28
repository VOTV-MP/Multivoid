// coop/world/level_things.h -- things the level holds whose own tick changes them: one lane, the host's.
//
// 0.9.0n. Each of these ran on every peer for that peer's own player and its own dice, so a wall stood for one player and not for
// another. A client's own body is refused, the host's is left to run, and what it made of the thing is told: a dish's open base
// (dish_Child_C), a street lamp, the footprint by the pole, the picture in the sky (NewBlueprint41_C), a rock candle's flame, a
// wine rack's bottles, a warp box's tiles and gate, the arcade's record.

#pragma once

// Told without a state: a rustle of the freezer (freezerAudioBox_C), the walk of the map's unseen walker (NewBlueprint16_C), the
// place of the graffiti that moves while nobody looks (rorGraf_C), the second-long skeleton of the gathered bones (NewBlueprint1_C,
// rolled by the host with anybody walking). The plush of ABplushSpawner_C crosses as a prop, its spawner
// reads the nearest player. A body that asks whether its thing was seen counts a client's look too (coop/player/client_sight). A
// fence's planks (splineFence_C) tilt alike on every machine by dice of the fence's name, untold.

//   HOST   -- looks at the things ten times a second and sends a change (EventCue 730..735); SendJoin sends all to a joiner.
//   CLIENT -- keeps the host's word for each thing by its name in the level and puts the copy right when it differs, so a word
//             that came before the level did is not lost. A use of its player's is asked (LevelThingAsk): the note that shows the
//             footprint, a flame at a candle, a bottle from a rack, a warp box's gate, a record. Game thread.

#include "ue_wrap/core/types.h"

#include <cstdint>

namespace coop::net { class Session; struct EventCuePayload; struct LevelThingAskPayload; }

namespace coop::level_things {

inline constexpr uint32_t kCueLevelState  = 730;  // x = the thing's name, hashed to 24 bits; y = Kind; z = its state
inline constexpr uint32_t kCueFreezerStir = 731;  // x, y, z = where the freezer rustles
inline constexpr uint32_t kCueWalkerPlace = 732;  // x, y, z = where the unseen walker is
inline constexpr uint32_t kCueGraffitiPlace = 733;  // x, y, z = where the graffiti is
inline constexpr uint32_t kCueGraffitiTurn = 734;   // x, y, z = its pitch, yaw and roll; told right after its place
inline constexpr uint32_t kCueBones = 735;          // x, y, z = where the bones' skeleton shows for its second

// The kinds that keep a state, as they cross.
enum class Kind : uint8_t { Dish, Lamp, Footprint, Picture, Candle, Rack, Warp, Arcade, Count };

void Install(coop::net::Session* session);
void Tick();
bool OnCue(const coop::net::EventCuePayload& p);
// HOST: a client's use of a thing, judged by its body, its reach and its hand.
void OnAsk(int senderSlot, const coop::net::LevelThingAskPayload& p);
void SendJoin(int slot);
void OnDisconnect();

// [dev] For the drill.
namespace dev {
// How many things of `kind` stand here, how many of them are on, and an order-free digest of (name, state).
struct Look {
    int count = 0;
    int on = 0;
    uint32_t digest = 0;
};
Look Read(Kind kind);
// The first thing of `kind` here, or null.
void* First(Kind kind);
// HOST: the thing's own body run into `on`. False when it did not take.
bool Put(Kind kind, void* thing, uint32_t state);
bool ShowBones();              // HOST: the skeleton, without its roll
uint32_t BonesSeen();         // CLIENT: how many of the host's showed here
uint32_t StateOf(Kind kind);   // of First; 0 with none
uint64_t Refused();          // CLIENT: its own bodies refused
uint32_t StirsPlayed();      // CLIENT: the host's rustles played here
uint32_t WalkerPlaces();     // CLIENT: the walker's places taken
uint32_t AsksServed();       // HOST: clients' uses run
bool GraffitiAt(ue_wrap::FVector& at);
bool MoveGraffiti();         // HOST: put a metre aside
}  // namespace dev

}  // namespace coop::level_things
