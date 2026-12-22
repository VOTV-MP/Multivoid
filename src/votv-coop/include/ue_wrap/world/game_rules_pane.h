// ue_wrap/world/game_rules_pane.h -- the layout of the game's own rules pane (engine substrate), for the developer
// instruments that check it against the rules struct.
//
// The game shows a slot's world rules in its save menu: collapsible categories, and in each a row per rule with a name
// and a control (checkbox, slider, combo box). None of that is in the rules struct; it lives on the widgets of
// ui_gameRulesList, whose template tree hangs off the widget class and is in memory whenever the class is. This reads
// that tree.
//
// A row does not name its rule. It carries the control kind and an index among the rules of that kind in the struct's
// declaration order (ue_wrap::game_rules::NthOfKind); the game's row widget resolves it with a hand-wired switch that
// follows the same order, which is re-checked with the struct at every game target. Principle 7: the engine read only.
// Game thread; the layout is fixed for a process.
#pragma once

#include <string>
#include <vector>

namespace ue_wrap::game_rules_pane {

enum class Control { Check, Slider, Combo };

struct Row {
    std::string label;
    Control     control = Control::Check;
    int         index = 0;   // among the rules of this control's kind, declaration order
};

struct Category {
    std::string      name;
    bool             hidden = false;  // the game collapses the whole category (never shown)
    std::vector<Row> rows;
};

struct Pane {
    bool                  valid = false;
    std::vector<Category> categories;  // the game's order
};

// What the game's menu weighs a row's lock against, on the player's own profile save: the achievements they hold.
struct LockInputs {
    bool                     valid = false;
    std::vector<std::string> achievements;
};

// Reads the achievements off the profile save: the gamemode's save_main, or, where no gamemode resolves (the main menu),
// the save_main_C object itself. False when no profile save is up. Game thread.
bool ReadLockInputs(LockInputs& out);

// Read the pane's layout off the widget class. False (out.valid false) when the class or its tree
// is not loaded. Game thread.
bool Read(Pane& out);

}  // namespace ue_wrap::game_rules_pane
