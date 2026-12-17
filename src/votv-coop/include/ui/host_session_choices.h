// ui/host_session_choices.h -- the two-row CHOICE selector the session-settings screen is built out
// of, and the one place its row kit lives. Game thread only, like every native-screen module.
//
// WHY THIS IS A MODULE AND NOT A THIRD COPY. host_session_settings.cpp grew two of these by hand --
// WHO MAY JOIN and SERVER LIST -- as structurally identical blocks: a heading, a const table of two
// {title, detail} answers, two rows, a chosen index, a hover index, an
// editability predicate, and a repaint driving TWO independent style channels. The connection-type
// rework adds a third, who may connect, which is where the kit's rule -- no shared framework before
// three working cases -- is satisfied, and a third copy would have been the third place to get the
// two-channel style wrong.
//
// The style is docs/votv-ui-style.md's State section and is not a choice this module makes:
// selection is a row FILL change, hover lights the FRAME and the TEXT, and the two are independent
// (native_screen's ApplySelectableSkin). ImGui's HeaderHovered shape -- one channel, fill on hover --
// would look foreign in VOTV's own menus.

#pragma once

#include "ue_wrap/engine/widget_click.h"

#include <cstdint>

namespace ui::host_session_choices {

// One answer to one question. Both strings are narrow UTF-8 literals owned by the caller, wrapped in
// L10N_MARK where they are written: the wording is product surface and belongs beside the question it
// answers, not here. Build looks each up in the catalogue and widens it where it draws.
struct Answer {
    const char* title;
    const char* detail;
};

// A built selector. The caller keeps one of these per question and hands it back on every
// repaint / hover / click, so this module holds no per-question state of its own and two
// screens can own selectors at once without a registry.
//
// `chosen` is an INDEX rather than a bool because a question with two answers today is a
// question with three tomorrow, and every read site would otherwise encode the arity.
struct Selector {
    void* bg[2]    = {nullptr, nullptr};   // the rows' flat buttons: the hit targets and the event sources
    void* edge[2]  = {nullptr, nullptr};   // the frame's border image
    void* face[2]  = {nullptr, nullptr};   // the frame's fill image, the selection channel
    void* title[2] = {nullptr, nullptr};   // the text channel
    int   chosen   = 0;
    int   hover    = -1;
    // CAN THE PLAYER MOVE IT AT ALL. A selector that is fixed by something else still
    // STATES THE TRUTH -- it keeps its selection fill and loses the white -- rather than
    // disappearing, because a control that vanishes teaches nothing and a control that
    // ignores clicks teaches the wrong thing.
    bool  editable = true;
    int8_t enabled = -1;   // what Repaint last wrote to the buttons (1 enabled, 0 disabled), -1 = nothing written yet
};

// Build the heading (a marked literal, looked up here) and the two rows into `column`. Returns
// false if any widget failed, and the caller must treat that as a build failure: a half-built
// selector is a question with one visible answer.
//
// The caller owns the failure path. This does NOT clear `out` on failure -- the screen's own
// teardown does that, and a module that half-cleaned would hide which widget was missing.
bool Build(void* column, const char* heading, const Answer (&answers)[2], Selector& out);

// Apply both style channels for the current `chosen` / `hover` / `editable`, and enable or disable the rows' buttons to
// match `editable` (lighting up a row the player cannot move promises a control that is not there).
void Repaint(Selector& s);

// Which of the selector's rows is `widget` (0 or 1), or -1 when it is neither: the table a click or hover handler maps
// the widget its event names to its row through.
int RowOf(const Selector& s, void* widget);

// Binds every row's OnClicked, OnHovered and OnUnhovered to the handlers (ue_wrap/engine/widget_click): a row is a flat
// UButton around its framed children, so Slate says when it is clicked, hovered or left, and a selector the player cannot
// move holds disabled buttons, which take no click. False when one refused; the caller releases the screen, which unbinds
// what was bound.
bool Bind(const Selector& s, ue_wrap::widget_click::Handler onClicked, ue_wrap::widget_click::Handler onHovered,
          ue_wrap::widget_click::Handler onUnhovered);

// Drops every row's entries from the bind table. Touches no engine object, so it is safe on rows that died with their menu.
void Unbind(const Selector& s);

// Drop every widget pointer. The VALUES (`chosen`) survive on purpose: they are the player's
// answers, and a menu-instance rebuild must not silently reset a question they already
// answered.
void ClearWidgets(Selector& s);

}  // namespace ui::host_session_choices
