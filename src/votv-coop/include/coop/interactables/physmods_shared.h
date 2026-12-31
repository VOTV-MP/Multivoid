// coop/interactables/physmods_shared.h -- what the halves of the modules lane share: the panels that take modules,
// and the canonical array. Defined in physmods_sync.cpp. Game thread.

#pragma once

#include "coop/net/protocol.h"

#include <cstdint>

namespace coop::net { class Session; }
namespace ue_wrap::script_gate { struct Call; }

namespace coop::physmods_sync {

inline constexpr int kWireSlots = static_cast<int>(sizeof(coop::net::PhysModsStatePayload::bytes));

// A panel with module slots. The wire numbers every panel's slots in one row, `first` upwards.
struct Panel {
    int first;
    int count;
    bool (*read)(uint8_t* out);        // its array, `count` bytes; false with no panel here
    bool (*write)(const uint8_t* in);  // the array alone
    void (*repaint)(const uint8_t* before, const uint8_t* now);  // its consumers after a write; `before` null if unread
    bool (*takes)(uint8_t byte);
    void* (*component)(int i);         // the primitive a module is put into
    bool (*hot)();                     // an edit now would explode it
    bool (*onScreen)(void* actor);     // a press on it goes to the screen the player looks at, not to a slot
    void (*sound)(void* component, bool in);
};

// The panel owning wire slot `slot`, or null.
const Panel* PanelAt(int slot);

// The wire slot whose component `component` is, or -1.
int SlotOfComponent(void* component);

bool ReadSlot(int slot, uint8_t& byte);
void PlaySlotSound(int slot, bool in);

// HOST: the canonical array to `onlySlot`, or to every client when it is -1; `live` for a change, which is heard.
void SendCanonical(int onlySlot, bool live);

coop::net::Session* Session();

// An object parameter of a watched call, from the caller's storage when it is passed by reference.
void* ObjectParam(const ue_wrap::script_gate::Call& call, const wchar_t* name);

}  // namespace coop::physmods_sync
