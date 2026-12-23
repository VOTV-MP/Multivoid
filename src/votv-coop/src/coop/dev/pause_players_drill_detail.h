// coop/dev/pause_players_drill_detail.h -- what the Players page drill's files share: the step runner's state, the
// verdict, the posted press, the steps every arm starts with, and the scripts of the arms. See coop/dev/pause_players_drill.h.
// Game thread only.

#pragma once

#include "coop/dev/posted_click.h"
#include "coop/session/rig_verdict.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace coop::dev::pause_players_drill::detail {

enum class Res { Wait, Done };

// One step of an arm's script: `run` is asked every frame until it says Done; `boundMs` from the step's own start only ever
// says INVALID. `arg` is what `Arg()` returns while it runs. `menuMayVanish` lets the step run with no pause menu up.
struct Step {
    const char* waits;
    Res (*run)();
    uint64_t boundMs;
    const char* arg = nullptr;
    bool menuMayVanish = false;
    void (*onBound)() = nullptr;   // said at the bound, before the INVALID: what the step was waiting on
};

struct Script {
    const Step* steps = nullptr;
    size_t count = 0;
};

constexpr uint64_t kBoundMs = 90000;        // every step's bound, from the step's own start; past it the drill says INVALID
constexpr uint64_t kReadyBoundMs = 300000;  // the first step waits for a hosted or joined world
constexpr uint64_t kClearBoundMs = 100000;  // the clipboard's 60 s clear, with margin
constexpr uint64_t kPeerBoundMs = 240000;   // a step that waits for the other peer's line, or for the host's loss
constexpr const char* kTestCode = "K7Q2MX9R";  // a test value; it is compared, never logged
constexpr const char* kFailedLine = "[PPD] failed";   // a verdict peer's end without a PASS, told to the peer that supports it

// ---- the run's state ---------------------------------------------------------------------------------------------------
extern std::string    g_arm;       // the row's value without its _red
extern bool           g_red;
extern bool           g_host;      // this peer is the host (the Players page's own viewer role)
extern uint64_t       g_stepMs;
extern unsigned       g_enter0;
extern unsigned short g_picked;
extern std::string    g_reply;
extern unsigned       g_replies;
extern bool           g_baseListed;
extern unsigned       g_resume0;
extern unsigned       g_joined;    // how many times `rig: READY joined` has been said

const char* Arg();                 // the running step's argument

// ---- the verdict -------------------------------------------------------------------------------------------------------
void Finish(coop::rig_verdict::Outcome o, const char* what);
void FinishF(coop::rig_verdict::Outcome o, const char* fmt, ...);
void Fail(const char* what);
void Invalid(const char* what);
// The peer that only supports an arm ends with no verdict line; a host that granted takes the grant back on every end.
void EndQuiet(const char* what);
// The game window to coop-screenshots/<file>, for the lead's eyes; logs the path. False when it could not be captured.
bool ShotNow(const wchar_t* file);

// ---- the shared steps and helpers --------------------------------------------------------------------------------------
void* Menu();
void CallMenu(const wchar_t* fnName);
int CountOf(const std::wstring& s);
void OnReply(std::string_view line);                  // the command reply observer
Res Press(void* widget, const char* what);            // posted down, read pressed, up, click handled
Res PressAt(void* widget, float fraction, const char* what);   // the same at `fraction` of the widget's width
Res Ready();
Res Escape();
Res WaitMenu();
Res PressPlayers();
Res JudgeShown();
Res Say();                                            // says Arg() in the lobby chat
Res WaitSeen();                                       // waits for Arg() to have been said by the other peer

// ---- the scripts -------------------------------------------------------------------------------------------------------
Script SoloScript(const std::string& arm);            // the arms the host runs alone
Script PeerScript(const std::string& arm, bool host); // the arms two peers run together; empty for a peer that stands by
Script AdminScript(const std::string& arm, bool host); // the two-player arm of the host's tools, admin
Script TabsScript();                                   // the host's arm of the record lists, tabs
Script CheatsScript();                                 // the host's arm of the cheats switch and I am stuck, cheats
Script RightsScript(const std::string& arm, bool host); // the rights arms: three peers, or the host alone

// Every end of a run, a verdict or a quiet end: the host takes back any grant it made.
void PeersCleanup();
void AdminCleanup();   // and any ban a tools arm made
void CheatsCleanup();  // and the cheats the cheats arm turned on
void RightsCleanup();  // and every right a rights arm gave
// At the host's `hosting`, before a guest can join: the bans a run that died left, told by the drill's own reasons.
void ClearLeftBans();

// ---- what the tools arms share -----------------------------------------------------------------------------------------
constexpr const char* kMadeUpId = "c0ffee00c0ffee00c0ffee00c0ffee00";   // no player's id
constexpr const char* kTabsReason = "pp drill made-up id";
constexpr const char* kBanReason = "pp drill asked in the window";

extern long g_pressX, g_pressY;   // the client pixel the last press the frame made went to

std::wstring Wide(const char* utf8);
bool Banned(const std::string& id);
bool Shown(void* widget);                            // it is not Collapsed
// Press on a widget that may be gone before its click is handled: the one the press began on is kept to its end.
Res PressKept(void* widget, const char* what);
bool Keeping();                                      // such a press is under way
Res PressBannedTab();
Res PressSeenTab();
Res PressUnban();

struct Rect {                                        // a widget's, in Slate units
    float x = 0.f, y = 0.f, w = 0.f, h = 0.f;
};
bool ReadRect(void* widget, Rect& out);              // false until it is laid out
bool ReadScreen(float& w, float& h);                 // the screen's own size in the same units
bool Settled(const std::vector<Rect>& now);          // the rects read the same on three reads running
bool Near(float got, float want);                    // within one unit
void LogRect(const char* what, const Rect& r);

// A step table's two leading steps, as the scripts spell them.
#define PP_PRE {"the world, its player, the pause menu and the page's watches", &Ready, kReadyBoundMs}, \
               {"the player's Escape event", &Escape, kBoundMs},                                        \
               {"the pause menu to open with the Players button injected", &WaitMenu, kBoundMs}
#define PP_OPENPAGE {"the Players button to take a press", &PressPlayers, kBoundMs}, \
                    {"the page to be shown", &JudgeShown, kBoundMs}

}  // namespace coop::dev::pause_players_drill::detail
