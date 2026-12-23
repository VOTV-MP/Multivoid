// coop/creatures/wisp_touch.h -- what a coloured wisp does to a guest it touches: the white (wisp_w), black (wisp_bl),
// orange (wisp_o), purple (wisp_p) and green (wisp_g) wisps.
//
// Each of the five does its whole effect from the overlap stub of its contact sphere, on the player of the machine
// that runs it. So the host refuses the stub when the toucher is a guest's puppet, under every condition (the white
// and the black wisp's touch ends in QuitGame on the machine that runs it), and tells that guest; the guest's machine
// runs the same stub of its own copy, the mirror brain letting the one entry through. The host's own player is served
// by the game. MTA's pickup has the shape: the server sees the hit, tells the player who made it and spends the pickup
// (reference/mtasa-blue/Server/mods/deathmatch/logic/CPickup.cpp:428-435; its on-foot test is CanUse's, :379).
//
// The orange, purple and green wisps are spent by a served touch, as the game spends them. The white and black wisps
// end the guest's game: the guest answers whether the scene began and goes to the menu where the game would have quit.
// The wisp stays on the host, touching no other guest, until the answer says no scene is on, or until the guest whose
// scene began has left, and then it goes too. A wisp that would end the HOST's game ends the session first, with its
// own reason. Coop layer; game thread.

#pragma once

#include <cstddef>
#include <cstdint>

namespace coop::net { class Session; }

namespace coop::wisp_touch {

// Watch the five touch stubs, the day cycle's rewind and the gamemode's save, and register with the mirror brain,
// the quit hook, the slot departures and the death seam. Each latches; called every pump tick. Game thread.
void Install(coop::net::Session* session);

// Session end or the last guest's departure: the touches still pending and the scene running here are forgotten.
void OnDisconnect();

// GUEST: the host's word that the wisp `wispEid` touched this player. Game thread.
void OnTouch(uint32_t wispEid);

// HOST: the answer of the guest in `senderSlot` to a white or black wisp's touch. One that no record waits for is
// dropped. Game thread.
void OnAnswer(int senderSlot, uint32_t wispEid, bool begun);

// True while this machine runs a copy's touch stub on the host's word, as player_hit::InApply is for a hit.
bool InReplay();

// Why a guest's touch was not served (host), or a received one not run (guest).
enum class Why : uint8_t {
    NotReady, NotAlive, SceneOn, Taken, KillerWisp, Driving, NoElement, SendFailed,  // the host
    NoCopy, OwnNotAlive, OwnSceneOn, NoStub,                                         // the guest
    Count
};

// [dev], for a drill: what the lane has done in this process. Game thread.
struct Counters {
    uint32_t served = 0;       // HOST: touches sent to a guest
    uint32_t ran = 0;          // GUEST: touch stubs run on the host's word
    uint32_t refused[static_cast<size_t>(Why::Count)] = {};
    uint32_t scenesBegun = 0;  // GUEST: a white wisp's capture or a black wisp's end seen to begin
    uint32_t scenesEnded = 0;  // GUEST: ... and ended by leaving for the menu
};
Counters Read();

}  // namespace coop::wisp_touch
