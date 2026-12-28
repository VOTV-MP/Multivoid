// coop/props/prop_act_fire_ask.h -- a client's light on a prop is the host's to perform. A prop's fire runs on the host's copy
// alone (coop/props/prop_act_fire), so a client whose player lights a prop with a tool must not light its own copy.
//   - CLIENT (prop_act_fire_ask.cpp): on an active client session the owner's own light verb (`ignite` on a prop element or a
//     laid candle, and the salt rocket's and the candle's `attemptIgnite`) is refused, whatever called it. A refusal is the player's when the local player's own
//     igniting tool is running in the engine's hand (the lighter, the torch, the flamethrower, the toolgun's ignite tool, a lit
//     flare, the sauce); it is queued, in click order, and sent as PropIgniteIntent once this client's own hand announce of the
//     tool is out and the target's host eid is known. Any other refusal (a world fire) is counted and dropped: the host's own
//     world fire lights its copy.
//   - HOST (prop_act_fire_ask_host.cpp): the intent joins its sender's queue (a per-sender budget and cap), is checked -- the
//     sender's world, the form of the message, the target, that the sender lives, its reach, the tool its hand held -- and the
//     same verb then runs on the host's own copy with the tool's own fuel, as single player would. The prop's fire then reaches
//     every peer as the fire aspect (coop/props/prop_act_fire).
// MTA's shape, request, check, perform and reply (reference/mtasa-blue/Server/mods/deathmatch/logic/CGame.cpp:
// 3018-3140, Packet_Vehicle_InOut); no reply is sent here: a refused light is counted and dropped.
// Game thread throughout.

#pragma once

#include "ue_wrap/core/script_gate.h"

#include <cstdint>

namespace coop::net {
class Session;
}  // namespace coop::net

namespace coop::prop_act_fire_ask {

// A prop whose own hit lights it (the party demon: its addDamage calls its own ignite) is the player's light too while the
// hit's body runs on a client with that client's player as the damage's causer: it is queued as verb 2, with no tool to announce. The host checks the target for a class its
// own hit lights and the sender for reach, in place of a tool, and runs ignite with that class's own fuel.

// Why the host refused an intent, one counter each.
enum class Refusal : uint8_t { NotWorldReady, Malformed, QueueFull, Gone, NotRocket, Reach, NoTool, SenderDead, NotHitLit, Count };

// Snake case: "not_world_ready", "malformed", "queue_full", "gone", "not_rocket", "reach", "no_tool", "sender_dead",
// "not_hit_lit".
const char* RefusalName(Refusal r);

// What this process's half of the lane has counted since the session began.
// The client: playerRefused, calls taken as the player's own and queued; hitAsked, those of them a prop's own hit made;
// worldRefused, calls refused that were not;
// pendingFull, lights dropped because the queue of sixteen was full; pendingDead, lights whose target died before they
// were sent; notAnnounced, lights dropped because the hand lane looked at the hand after the click and did not announce
// its tool; unspawned, lights dropped because the target's host eid did not come in time; askOff, lights dropped by the
// drill's red arm; repeated, calls of a light already queued or just sent for the same target, verb and tool (a tool that lights
// every frame: one goes each refill of the host's budget); sent, messages sent.
// The host: waited, ticks a head waited for a hand state still owed; performed, lights run on the host's copy by verb
// (0 attemptIgnite, 1 ignite, 2 a prop's own hit); refused, by reason. NotRocket is a verb 0 on what is neither a salt rocket
// nor a laid candle, NotHitLit a verb 2 on a prop whose own hit does not light it.
struct Counters {
    uint32_t playerRefused, hitAsked, worldRefused, pendingFull, pendingDead, notAnnounced, unspawned, askOff, repeated, sent,
        waited;
    uint32_t performed[3];
    uint32_t refused[static_cast<int>(Refusal::Count)];
};
Counters GetCounters();

// Store the session and register the gate rows, once for the process. Idempotent; called every load tick.
void Install(coop::net::Session* s);

// Resolve and settle the watches; on a new world forget every slot's queue and the client's (they name props of the world that
// ended); on a client send the queue's head first; on the host serve each slot's queue; say the counters once a minute while any
// moved. Every role, every gameplay tick.
void Tick();

// HOST: the slot whose light runs on the host's copy right now (its ignite or attemptIgnite, inside the judge), or 0xFF.
// For a lane that names who lit a thing (coop/creatures/furfur_haunt: who burned a wend skull). Game thread.
uint8_t LightingSlot();

// One line of the counters when any moved, then everything cleared and the counters zeroed.
void OnDisconnect();

// Host receive: raw bytes, as the dispatch hands them; the format check and its refusal live here.
void OnIntentReceived(int senderSlot, const uint8_t* bytes, uint16_t len);

// CLIENT, for the owner's light verbs: whether this call must be cancelled, and queued for the host when the local player's own
// tool made it. `verb` is 0 for the `attemptIgnite` of a laid candle or the salt rocket (`always` skips the element test: a
// rocket is the host's whatever its row) and 1 for `ignite`; an `ignite` inside a prop's own hit is queued as verb 2. False
// for a call that is the game's own to run: no active client session, the fire aspect's own write, or an owner that is no
// element (a held tool, the player: its fire is its own).
bool AskLight(const ue_wrap::script_gate::Call& c, uint8_t verb, bool always);

}  // namespace coop::prop_act_fire_ask
