// coop/world/sound_relay.h -- a sound the game plays at a place on one machine alone, played there on every peer.
//
// GameplayStatics::PlaySoundAtLocation is a local one-shot. A player's melee hit (mainPlayer_C::attack, the struck
// material's impact sound) is heard only by the hitter, and the vent knocker (kocker_C::knock), the wandering church's
// bells (church_C) and a lightning analyzer's sparks, the host's world, only by the host (Ghezra/Multivoid#41, #39). A
// pre hook on that call finds the Sound in the sound table (coop/world/sound_catalog) when the calling Blueprint function
// is on this lane's list -- a player's own (its object this machine's player, either role) or the host's world (sent by
// the host) -- and sends its index, its place, volume and pitch (SoundAt): a client to the host, which judges it
// (coop/world/sound_judge), plays it and sends it to the other clients; the host to all. A client's own copy of a
// host-world actor plays nothing: the host's sound is the one it hears. A receiver plays the table's sound at the same
// place with the table's attenuation, a small sound with the near falloff. The relayed play has no Blueprint caller, so it
// is never sent again. Game thread.

#pragma once

#include <cstdint>

namespace coop::net {
class Session;
struct SoundAtPayload;
}  // namespace coop::net

namespace coop::sound_relay {

// Why a received sound was not played.
enum class Refusal : uint8_t {
    NotReady,   // this peer's sound table is not built
    Digest,     // the sender's table is not this one
    Index,      // the index names no sound
    Caller,     // the host: the sound's entry is not one a client's player plays (a knock, a bell, a spark)
    NoBody,     // the host: the sender has no body here that took a pose
    Reach,      // the host: the place is beyond a melee swing's reach of the sender's body
    Budget,     // the host: the sender has asked too often
    kCount
};
const char* RefusalName(Refusal r);

// What this peer has done with sounds, since the process began: for the drill, which decides on these.
struct Counts {
    uint32_t playedHere = 0;      // a catalogued sound the game played here for a listed caller
    uint32_t sent = 0;            // of those, sent
    uint32_t notCatalogued = 0;   // a listed caller's sound the table does not hold for that caller
    uint32_t notReadyHere = 0;    // a listed caller's sound this peer's table was not built for: nothing sent
    uint32_t played = 0;          // a peer's sound played here
    uint32_t playedSparks = 0;    // of those, a lightning analyzer's spark
    uint32_t playedNear = 0;      // of those, played with the near falloff (prop_sound::NearFieldAttenuation)
    uint32_t actsPlaced = 0;      // a 2D sound of an act run for another player, played at its device (RunForOther)
    uint32_t watchedInEar = 0;    // [dev] a 2D sound of the watched actor (Watch2D) let through to this player's ear
    uint16_t lastPlayedHere = 0;  // the index of the last of the first
    uint16_t lastPlayed = 0;      // the index of the last of the fourth
    uint32_t refused[static_cast<int>(Refusal::kCount)] = {};
};
Counts GetCounts();

// Store the session, put the hook on once and arm it while a session is connected. Called every load tick. Game thread.
void Install(coop::net::Session* session);

// Another peer's sound: play it here.
void OnSoundAt(int senderSlot, const coop::net::SoundAtPayload& p);

// HOST: a 2D sound `source` played in an act the host runs for client `slot`, which hears it in its own ear
// (requester_feedback's Scope). A device's sound of the table plays here at the device and goes to the other clients; any
// other is the asker's alone. Game thread.
void OnAskersSound(void* source, void* sound, float volume, float pitch, uint8_t slot);

void OnDisconnect();

bool KeptInEar(const char* act);          // the drill's red leaves this act's sounds as the game plays them
void SayPlaced(const char* act, int n);   // counts `n` sounds of an act played at its device
// From now on this machine does not hear the 2D sounds `actor` plays: an actor the host runs for a far client (a flesh rain
// begun for it), whose sounds that client plays itself. Forgotten when the actor dies. Game thread.
void Mute2DFrom(void* actor);

// While one lives, a 2D sound the game plays (GameplayStatics::PlaySound2D) is cancelled, counted and kept. A peer's replay
// of another player's action runs the game's own function, whose 2D sound is heard by the presser alone in single player:
// here it would play at full volume wherever the listener stands. PlaceAt plays the kept sounds at an actor instead, with
// the near falloff (prop_sound::NearFieldAttenuation), so they are heard near it and nowhere else. Only a replay of
// another peer's action holds one; the sounds of this player's own action are never cancelled.
class ScopedSuppress2D {
public:
    ScopedSuppress2D();
    ~ScopedSuppress2D();
    ScopedSuppress2D(const ScopedSuppress2D&) = delete;
    ScopedSuppress2D& operator=(const ScopedSuppress2D&) = delete;
    int Cancelled() const;
    // Plays the sounds cancelled under this scope at `actor`; returns how many played.
    int PlaceAt(void* actor);

private:
    int m_before;
    int m_keptBase;
};

// Runs `run`, an act of another player's that this machine does on its own copy of `actor`: the 2D sounds the game plays in it
// for its one player are heard at `actor` instead of in this player's ear. Returns what `run` does. `act` names the act for the
// drill's reds (guest_act_sound_red).
template <class Run>
auto RunForOther(void* actor, const char* act, Run&& run) {
    if (KeptInEar(act)) return run();
    ScopedSuppress2D quiet;
    auto result = run();
    SayPlaced(act, quiet.PlaceAt(actor));
    return result;
}

// [dev] The actor whose 2D sounds are counted when they reach this player's ear (Counts::watchedInEar); null for none.
void Watch2D(void* actor);

}  // namespace coop::sound_relay
