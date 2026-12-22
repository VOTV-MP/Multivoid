// coop/dev/spawn_menu_drill_detail.h -- private to the spawn menu drill: the state its script and its instruments share,
// its endings, and the instruments (spawn_menu_drill_acts.cpp) the script (spawn_menu_drill.cpp) is written in. An
// instrument that takes a sub-step `s` is called each tick while the drill's sub-step is in its span, and answers true
// once done; a failure or a bound ends the drill from inside it. Game thread.

#pragma once

#include "coop/dev/posted_click.h"
#include "coop/session/rig_verdict.h"
#include "ue_wrap/core/reflection.h"

#include <cstdint>
#include <string>

namespace coop::dev::spawn_menu_drill::detail {

inline constexpr const char* kTag = "[SPAWN-MENU-DRILL]";
inline constexpr uint64_t kStepBoundMs = 120000;   // a peer waiting on the other: INVALID only
inline constexpr uint64_t kEventBoundMs = 30000;   // a posted key, a grants bit or a birth reaching this peer: INVALID only
inline constexpr int kSlot = 1;

struct State {
    int step = 0;            // the script's step, 1-based; 0 before the peers are ready
    int sub = 0;             // where inside it
    uint64_t at = 0;         // when the sub-step began
    bool host = false;       // this peer's role
    bool said = false;       // this step's go or ok is said
    bool done = false;
    bool keyHeld = false;    // the menu key is posted down
    uint32_t base = 0;       // a counter's value before the act being judged
    uint32_t mark = 0;       // the marker being waited on
    uint32_t ticks = 0;
    int born = 0;            // cube rows counted before the act
    uint32_t answered = 0;   // HOST: the client's requests the host had answered before the step, whatever the answer
    uint16_t dropped = 0;    // HOST: the player number of the row the drill dropped
    int click = 0;           // the posted click's stage
    coop::dev::posted_click::Aim aim;
};
extern State g;

// ---- the clock and the endings ----------------------------------------------------------------------------------
void Sub(int sub);
bool Late(uint64_t bound);
void Step(int step);
void* Local();
void End(bool host, coop::rig_verdict::Outcome how, const std::string& why);
bool Fail(const std::string& why);      // ends the run with this step named; answers false
bool Invalid(const std::string& why);   // the same, as a run that could not measure
// The host's entry about the client in slot 1: "true", "false" or "unset".
void HostPut(const char* value);

// ---- what the drill watches and reads ---------------------------------------------------------------------------
bool Watched();          // the script-gate watches stand (asked once)
uint32_t Bodies();       // the menu's spawn verb bodies that ran in this game
void Reset();            // the state and the counters start over
bool ReadKey();          // the key the game binds to the spawn menu
bool CursorShown();
int CountRow();          // the live props of the drill's row
bool SpawnCube();        // the menu's own spawn() of that row
bool ToolHalf(bool& shown);   // the toolgun half drawn or not; INVALID and false when not found
bool ClickSearchBox();   // the posted click on the button over the search box, to its end
bool SearchHeld();       // the menu's own release rule: the box or the parameters hold it open
void RefusedSlots(int& total, int& drawn);   // the slots of rows a player is not offered, and those not collapsed
ue_wrap::reflection::FName ToolgunSpawn();
bool AltClickCube();     // the click on the cube's slot with Alt held
void CallFilterList();   // what a tab's press runs
bool Opened(const char* what);
bool Closed(const char* what);
bool Bits(bool menu, bool cheats);           // the host's word about this player has arrived as given

// ---- the instruments that take ticks ----------------------------------------------------------------------------
bool Drained(int s);      // two sub-steps: what was posted before has run
bool Press(int s);        // four sub-steps: the key down, its press run, what it posted run
bool ReleaseKey(int s);   // four sub-steps: the key up, the same
bool Click(void* widget, const char* what);   // a posted click, to its end
// The click just handled had no effect: a FAIL with `why`, or INVALID when something from outside the game took the click.
bool NoEffect(const std::string& why);
bool Picture(int s, const wchar_t* file);     // two sub-steps
bool Holds(int want, const char* what);       // this peer's count of the row reaches `want`; more fails at once

}  // namespace coop::dev::spawn_menu_drill::detail
