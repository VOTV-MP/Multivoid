// coop/interactables/physmods_ask.h -- the client's half of the modules lane (see physmods_sync.h): what this
// player does with a module, cancelled here and asked of the host. Game thread.

#pragma once

#include <cstdint>

namespace coop::net { struct PhysModsStatePayload; }
namespace ue_wrap::script_gate { struct Call; enum class Verdict : uint8_t; }

namespace coop::physmods_ask {

// A connected client's plug call (`module` into the slot `component`) and its actionOptionIndex, at their entry.
ue_wrap::script_gate::Verdict OnPlug(void* module, void* component);
ue_wrap::script_gate::Verdict OnPress(const ue_wrap::script_gate::Call& call);

// A prop bound to its element id here (the prop mirror funnel): a module let go at a slot is asked now.
void OnBound(uint32_t eid, void* actor);

// The host's answer to an ask.
void OnAnswer(const coop::net::PhysModsStatePayload& p);

// What this client's hand did with a prop the host gave it (coop/props/hand_give). Not gripped also says a prop's
// end (coop/props/remote_prop_destroy): the guard of a module that ends ends with it.
void OnTaken(uint32_t eid, bool gripped);

// Per net pump: a slot just emptied is held until its module's grip has ended.
void Tick();

void OnClientWorldReady();
void OnDisconnect();

namespace dev {   // the module drill reads these; counted always
struct Asks {
    uint32_t waited = 0;               // modules let go at a slot that waited for their id
    uint32_t asked = 0, answered = 0;  // asks sent to the host, answers received
    uint32_t eid = 0;                  // the last answer's
    uint8_t reason = 0;                // the last answer's ModuleReason
};
Asks Read();
bool Held(int slot);  // the wire slot is still held for a module just taken from it
}  // namespace dev

}  // namespace coop::physmods_ask
