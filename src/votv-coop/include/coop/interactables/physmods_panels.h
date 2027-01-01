// coop/interactables/physmods_panels.h -- the panels that take modules, the desk and its radar: their arrays by wire
// slot, and the canonical array as the host sends it. The base of the modules lane: the watches (physmods_sync), a
// client's asks (physmods_ask) and the host's judge (physmods_judge) stand on it, and it uses none of them. Game thread.

#pragma once

#include "coop/net/protocol.h"

#include <cstdint>

namespace coop::net { class Session; }
namespace ue_wrap::script_gate { struct Call; }

namespace coop::physmods_panels {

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

inline constexpr int kPanelCount = 2;
const Panel (&Panels())[kPanelCount];

// Every panel's array in wire order. False when one does not read.
bool ReadPanels(uint8_t* out);

// The panel owning wire slot `slot`, or null.
const Panel* PanelAt(int slot);

// The wire slot whose component `component` is, or -1.
int SlotOfComponent(void* component);

bool ReadSlot(int slot, uint8_t& byte);
void PlaySlotSound(int slot, bool in);

// Whether this machine's desk is on so that a module blasts: its panel's hot.
bool DeskHot();

// The refiner's cap label reads the Auto Processing module's presence, and the game repaints it from neither a plug
// nor an unplug (updPhysMods leaves it), so every peer repaints it whenever that presence changes, by any writer.
void RepaintCapLabelIfModuleChanged(const uint8_t* before, const uint8_t* after);

// HOST: the canonical array to `onlySlot`, or to every client when it is -1; `live` for a change, which is heard.
void SendCanonical(int onlySlot, bool live);

void SetSession(coop::net::Session* session);
coop::net::Session* Session();

// An object parameter of a watched call, from the caller's storage when it is passed by reference.
void* ObjectParam(const ue_wrap::script_gate::Call& call, const wchar_t* name);

namespace dev {   // the module drill reads it; counted always
// The slot sounds this peer was told to play.
uint64_t SoundsAsked();
}  // namespace dev

}  // namespace coop::physmods_panels
