// coop/props/food_tick_gate.h -- on a client, a world food's or beer's own tick does not run: the host's does.
//
// A food's tick rolls its temperature and spoilage and, at the ends of the range, spawns a burnt or frozen copy and
// destroys itself; a beer's tick is its spill, which spends a use and, at the last, births the empty bottle and destroys
// itself. Every peer running one is a separate author (prop_food_sync and snack_act send the host's numbers).
// The refusal is at the script-body gate, by a watch on the class and the function name (the shape of
// coop/world/plant_gate), not by switching the actor's tick off: the food's `init` and the coffee cup's BeginPlay
// (Delay(0), then SetActorTickEnabled(true)) turn a switched-off tick back on.
//
// A Declared row covers a class and the subclasses that inherit its ReceiveTick, not one that overrides it: each food
// subclass that declares its own tick has a row, and of the snacks the beer alone does (the wine inherits it).
//
// Refused: on an active client session, every food and beer except the one in the LOCAL player's hand (its holder's, which keeps
// its tick), and the blue brain cheese in that hand too, whose tick births a gore slither and destroys the cheese; on any session,
// the copy shown in another slot's hand (hand_item's mirror), whose own tick could burn it. Solo and the host's foods run. Game thread.

#pragma once

#include <cstdint>

namespace coop::food_tick_gate {

// Register the watches, once for the process, ahead of a joining client's world load: its foods tick from that world's
// first frame. A watch that did not register is said in one ERROR line. The refusal reads the session
// spawn_authority holds, so spawn_authority::Install runs first, at the same call site. Each watch is live at its
// registration (script_gate::WatchName). Any thread.
void Install();

// Session end: say what the gate did this session and start the counts again from zero (the watches stay registered).
void OnDisconnect();

// What the gate did this session: the bodies it refused, and the bodies that RAN though the rule says refuse (a body
// the gate let through, so it counts a refusal that did not hold). Read-only, for drills. Game thread.
struct Counts {
    std::uint64_t refused = 0;
    std::uint64_t ran = 0;
};
Counts GetCounts();

// Drill instrument (coop/dev/prop_act_drill_snack.cpp): counts, from zero, the refused ticks of ONE actor and its ticks
// that ran against the rule (the evidence of a copy's own run); null stops counting. One pointer compare per refused or
// ran tick, zero by default. Game thread.
void CountRefusalsOf(void* actor);
std::uint64_t RefusalsOfCounted();
std::uint64_t RanOfCounted();

}  // namespace coop::food_tick_gate
