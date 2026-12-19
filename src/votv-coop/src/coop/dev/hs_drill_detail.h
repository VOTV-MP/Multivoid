// coop/dev/hs_drill_detail.h -- what hs_drill.cpp (the walk and the verdict) shares with hs_drill_read.cpp (the reads, the
// callbacks and the log lines). Private to the probe.

#pragma once

#include <cstdint>
#include <string>

namespace coop::dev::hs_drill::detail {

// Registers, once the script gate is installed: the POST callback on lib_C::loadLevel, the class_ready group that puts a
// post-observer on ui_saveSlots_C::Construct as soon as the class is loaded, and the world-change listener. False when the gate
// refused the loadLevel watch (logged); true again on later calls.
bool InstallWatches();

// One line of the game's own state around a Play: GameInstance.save_gameInst (pointer), slotName and loadObjects, and the
// visibility of the slot screen's CanvasPanel_48 (the Launch-anyways panel). `when` names the moment.
void LogState(const char* when, void* saveScreen);

// The slot screen's widgets by their real geometry (M2): the parent chain of `playButton` and of the save list, then the named
// canvases, each with its slot's offsets and anchors when it is a canvas slot, and the Construct count.
void LogSlotScreen(void* saveScreen, void* playButton);

// What may cover `target` at its centre: the target's visibility chain, then the live widgets that read Visible, hold that point in
// their cached rect and are not the target, its ancestors or its descendants, smallest first, each with its owning screen. A
// scan of every live widget: said once a second at most, while a press waits on a covered target. `what` names the target.
void LogCover(const char* what, void* target);

// What the game's mode choice says about its own lock. The Story button starts disabled and the game enables it when the main save
// lists the achievement `tutorial09`; storyKnown is false when the button could not be read.
struct ModeLock {
    bool storyKnown = false;
    bool storyEnabled = false;
    bool achievementsRead = false;
    bool tutorial09 = false;
};

// The lock, read quietly (the poll while the game applies it).
ModeLock ReadModeLock(void* menu);

// The lock once, said: each mode button's enabled flag and visibility, the label TextBlock_2 of the mode screen with its text, and
// the achievements the main save lists (name and completed flag). Returns the same as ReadModeLock.
ModeLock LogModeLock(void* menu);

// The game's own main-menu test, read where the probe stands: the level name, the world kind, the generation.
void LogLevel(const char* when);

// The script gate's call counter (M7): Begin takes the baseline when the hold is taken; Log says the calls, game-thread calls
// and matched bodies since then and since the Play call, with the milliseconds.
void GateBegin(uint64_t nowMs);
void GateLog(const char* when, uint64_t nowMs);

// The probe's frame count, told at every tick, so a world change the identity reports from inside its refresh is dated by it.
void NoteFrame(uint64_t frame);

// The Play call was made at `frame`, `nowMs`: the world watch starts from here.
void NotePlay(uint64_t frame, uint64_t nowMs);

// Asked once per frame after the Play call: logs each kind the world reads as it changes and a heartbeat each 2 s; true, with
// a summary, once the kind reads Gameplay in a world that changed after the Play.
bool WatchWorld(uint64_t frame, uint64_t nowMs, std::string& summary);

unsigned Constructs();
unsigned LoadLevels();

// A widget pointer in the log's shape and a visibility byte as its word.
const char* VisWord(int vis);

}  // namespace coop::dev::hs_drill::detail
