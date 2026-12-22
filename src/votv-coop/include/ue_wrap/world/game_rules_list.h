// ue_wrap/world/game_rules_list.h -- the game's own list of world rules (ui_gameRulesList_C, the save menu's "game rules"),
// as a widget a window of ours makes and shows to be read. A list made with no owner fills its rows when it is first shown
// (its Construct); its load() then shows one rules struct, and nothing of ours writes a rule through it. The rows say which one
// the pointer is on through their own hover event. Principle 7: the engine only, no co-op state. Game thread.

#pragma once

#include "ue_wrap/world/game_rules.h"

#include <cstdint>
#include <string>
#include <vector>

namespace ue_wrap::game_rules_list {

inline constexpr const wchar_t* kClassName = L"ui_gameRulesList_C";

// The list's class, loaded by path when the process has not met it yet. False, said once, when it cannot be had.
bool LoadClass();

// The list's rows (uicomp_gameRuleSlot_C) in its own order; empty until the list has been shown.
std::vector<void*> Rows(void* list);

// The running world's rules (mainGameInstance.gameRules) as the struct's bytes. False when they cannot be read.
bool ReadRunningBytes(std::vector<uint8_t>& out);

// Every row shows the running world's rules, through the list's own load. False, said once, when it cannot.
bool ShowRunningRules(void* list);

// Save, Reset and their bar are collapsed, the rows take the height, and every row's controls are disabled. The row's own button stays enabled: its hover is how
// the list says which rule is under the pointer, and its click only tells the list's `selected`, which nobody binds.
void MakeReadOnly(void* list, const std::vector<void*>& rows);

// Whether the four controls of a row read disabled.
bool ControlsDisabled(void* row);

// One row as the player sees it.
struct Row {
    void*             widget = nullptr;
    game_rules::Kind  kind = game_rules::Kind::Bool;  // which of the rules its control holds
    int               index = 0;                      // among the rules of that kind (game_rules::NthOfKind)
    std::wstring      name;                           // the row's own display name
    std::wstring      value;                          // what a slider or a combo box shows; empty for a checkbox
    bool              checked = false;                // a checkbox's state
    bool              hidden = false;                 // the game does not show the category the row is in
};
// Every row of the list, read. False when the list has none.
bool ReadRows(void* list, std::vector<Row>& out);

// The row's description, the text the game shows for the rule.
std::wstring Description(void* row);

// `fn` runs inside a row's own hover event, for any row of any list, until UnwatchHover. One watcher at a time; `row` names
// the rows' class. False, said, when the event did not resolve or the observer table is full.
using HoverFn = void (*)(void* row);
bool WatchHover(void* row, HoverFn fn);
void UnwatchHover();

}  // namespace ue_wrap::game_rules_list
