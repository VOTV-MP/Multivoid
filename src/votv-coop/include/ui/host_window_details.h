// ui/host_window_details.h -- the right-hand detail panel of the hosting window: the New game
// heading (its name and mode are ui/host_window_newgame), or the chosen save's details, its
// screenshot and its backups with the pick among them.
// Split from ui/host_window_native, which keeps the shell, the world list and the connection
// choice; this half owns the panel's widgets and the backup selection. Game thread only.

#pragma once

#include "ue_wrap/engine/save_browser.h"

namespace ui::host_window_details {

// Builds both panels (New game, a save's details) into `detailCol`, a UVerticalBox. False when a
// widget could not be spawned: a build failure to retry, with nothing half-kept.
bool Build(void* detailCol);

// The panel's widgets and state, forgotten with their menu instance. Touches no engine object.
void Forget();

// The screen became live: the old pointer position is not evidence of a hover.
void BecameLive();

// Which panel shows and what it says, for the chosen save, or for New game when `parent` is null.
// Latched for New game: the panel switch and the screenshot request each ask once per change, so
// a call that changes nothing costs no engine call. NOT latched for a save: every call rewrites
// its texts and its backup rows (engine calls and a folder-order sort), so the caller calls it
// only on an event, a new save list or a new choice, never per tick. True when the panel's layout
// may have moved (a save's details were rewritten, or the panel switched), for the fit probe.
bool Sync(const ue_wrap::save_browser::SaveInfo* parent);

// What Next hosts: the chosen backup when one is chosen, else `parent` itself.
const ue_wrap::save_browser::SaveInfo* Target(const ue_wrap::save_browser::SaveInfo& parent);

// The chosen save's screenshot is read from its file on a reader thread (a walk over the save's
// property headers that seeks past every other property, and one block of at most 8 MiB), and the
// bytes are imported here: call this once per menu tick, game thread. A tick with nothing owed costs
// two atomic loads; a result for a save no longer chosen is dropped, and one reader runs at a time.
void Pump();

// The screenshot image, and whether the request for the chosen save's screenshot has been answered
// (shown or found absent): for the window's self-check.
void* PreviewImage();
bool  PreviewSettled();

// The backup rows shown, and one of them: its box, its slot, and whether it is the main save's own
// row. False for a row not shown.
int  BackupRowCount();
bool BackupRow(int index, void*& box, std::wstring& slot, bool& isMain);

// A different save was chosen: its backups start unchosen. Call before Sync.
void SelectionChanged();

// The backup rows' skin, all of them: for a new list or a new choice. A hover change repaints
// only the rows it touched (RepaintRow).
void Repaint();
void RepaintRow(int index);

// The backup list's own hover. PollHover says whether the list moved under the pointer or the pointer
// moved; it asks the engine (a dispatch) only while the pointer moves or settles, or when the list
// is taller than its view and can scroll under a still pointer. ResolveHover then reads the row
// under the pointer (-1 when the panel shows no backups) and returns whether it changed; Hovered
// is the row before and after it.
bool PollHover(bool saveChosen);
bool ResolveHover(bool saveChosen);
int  Hovered();

// A click on the backup row under the pointer: chooses it and re-syncs. True when it consumed the
// click. `parent` is the chosen save.
bool HandleClick(const ue_wrap::save_browser::SaveInfo& parent);

}  // namespace ui::host_window_details
