// coop/dev/chat_drill_native_detail.h -- what the chat drill's native arm's files share (and the words arm borrows): chat_drill_native.cpp (the thread, the
// helpers, the order of the legs and the verdict), _keys.cpp (keys, escape, focus, yield), _view.cpp (look, scroll, ttl, evict),
// _cost.cpp (spread, cost) and _client.cpp (client 1's steps). Private to the drill.

#pragma once

#include "coop/session/rig_verdict.h"
#include "ui/chat/chat_lines.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace coop::dev::chat_drill_native::detail {

// Every wait ends INVALID at its wall-clock bound, naming what it waited for; a verdict is never decided by that bound.
inline constexpr uint64_t kBoundMs = 60000;
inline constexpr const char* kHostDone = "[native-drill] host done";

// Runs `f` on the game thread and returns what it answered.
bool Q(const std::function<bool()>& f);

// Why the running leg ended short: false, so a step can `return Failed(...)`. A FAIL's `code` names the reason, which a red arm
// must meet exactly; an INVALID is a premise that did not hold. The first reason recorded stands until ClearReason.
bool Failed(const char* code, const char* fmt, ...);
bool Invalid(const char* fmt, ...);
void ClearReason();
// What the recorded reason says, empty with none. For a drill that borrows these helpers and says its own verdict.
const char* ReasonText();
// One line of the drill in the log, under the drill's own tag.
void Note(const char* fmt, ...);

// Waits until `cond` (asked on the game thread) holds; INVALID on a shutdown, a world change or the bound.
bool WaitUntil(const char* what, const std::function<bool()>& cond, uint64_t boundMs = kBoundMs);
// Waits `frames` presented frames, so that what was posted before has been drawn and answered.
bool Frames(unsigned frames);
// The same as WaitUntil over a window of presented frames: false with no reason set when `cond` never held in them, false
// with INVALID set when the window was not presented.
bool WithinFrames(unsigned frames, const std::function<bool()>& cond);

// ---- keys and the pointer, posted to the game window ----
bool KeyDown(unsigned vk);
bool KeyUp(unsigned vk);
bool KeyRepeat(unsigned vk);          // the key-down of an auto-repeat
bool Press(unsigned vk);              // down and up, and the frames that answer them
bool Type(const wchar_t* text);       // as characters alone
// A posted click in the middle of the widget `widgetOf` names; a second form at a share of the game window's size.
bool Click(const std::function<void*()>& widgetOf, const char* what);
bool ClickAt(float fx, float fy);
// One step of the mouse wheel over the widget, away from the player (older lines) with `up`.
bool Wheel(const std::function<void*()>& widgetOf, bool up);

// ---- the bar ----
bool BarOpen();                       // any thread
std::string BarLine();                // what the field holds
// The chat key, then the bar up with the keyboard; Escape, then the bar down. OpenBar is a step's preparation (INVALID when
// the bar stays shut); ReopenBar is the thing judged (FAIL under `code`).
bool OpenBar();
bool ReopenBar(const char* code);
bool CloseBar();

// ---- the lines ----
struct Rows {
    std::vector<ui::chat_lines::DrillRow> history, live;
};
Rows ReadRows();
ui::chat_lines::DrillView View();
// `count` history lines "[native-drill] <tag> <n>" pushed into this peer's own store in one call.
void PushLines(const char* tag, int count);
// Waits until the history box holds `rows` rows.
bool WaitHistory(size_t rows);
// The screen y of the widget's top edge and its height, in Slate units. False when it has no geometry.
bool ScreenY(void* widget, float& y, float& height);
bool PlaceOf(void* widget, float& y, float& height);   // the same, on the game thread

// ---- the legs (each false with its reason set) ----
bool LegKeys();
bool LegEscape();
bool LegFocus();
bool LegYield();
bool LegLook();
bool LegScroll();
bool LegTtl();
bool LegEvict();
bool LegSpread();
bool LegCost();
// The pause menu closed by the game's own resume, and the yield leg's dialog taken away, when either is up. ClosePause is
// false with INVALID set when the menu stays up.
bool ClosePause();
void CloseYieldDialog();
// What a leg leaves open, closed, so the next one starts clean.
void CleanUp();

// Client 1's part, whole: it says its own lines and, at the end, the verdict.
void RunClient();

// The verdict of client 1, the drill's last word: PASS with no failed step, else the step named and the reason it left.
void Verdict(const char* failedStep);
// The drill stops asking whether the world changed: its own next step changes it.
void StopWatchingWorld();

}  // namespace coop::dev::chat_drill_native::detail
