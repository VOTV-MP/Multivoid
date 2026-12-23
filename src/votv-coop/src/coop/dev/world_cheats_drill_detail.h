// coop/dev/world_cheats_drill_detail.h -- what the world_cheats drill's files share: coop/dev/world_cheats_drill (the
// tick, the state and the verdict), _arms (what each arm does on each peer) and _acts (the cheat doors and the set-up
// they stand on). Private to the three; nothing else includes it. Game thread.

#pragma once

#include "ue_wrap/core/types.h"

#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>
#include <string>

namespace coop::net { class Session; }
namespace coop::config_registry { struct FlagRow; struct EnumRow; }

namespace coop::dev::world_cheats_drill::detail {

constexpr const char* kTag = "[WCHEATS-DRILL]";
constexpr const char* kVerdict = "world_cheats";
constexpr const char* kBindEvent = "arirGraff_4";   // an event a player is offered, bound to kBindKey
constexpr uint16_t kBindKey = 0x77;                 // F8, which the game does not bind
constexpr uint64_t kBoundMs = 180000;               // any wait; past it the run is INVALID

enum class Arm { None, Off, On, Own, Join, Sandbox, Solo };

struct State {
    int step = 0;
    uint64_t stepAt = 0;
    int ticks = 0;          // ticks since an event a later look waits on
    bool done = false;
    std::string savedBinds;
    bool bindsSaved = false;
    bool hostSet = false;   // the host wrote a setting or a permission that the end puts back
    std::string userUnset;  // the host: the command that lifts the denial it put on the guest, while it stands
    std::vector<std::pair<const coop::config_registry::FlagRow*, std::string>> written;   // rows SetRow wrote, as they were
    std::vector<std::pair<const coop::config_registry::EnumRow*, std::string>> writtenChoices;   // the same, of choices
    // baselines of the step in flight
    int32_t points = 0;
    int crowbars = 0;
    unsigned fires = 0;
    unsigned landed = 0;
    unsigned landingRefused = 0;
    uint32_t refusals = 0;
    ue_wrap::FVector at{};
    bool placed = false;    // the first guest: put at the base's bed, away from the host
    int okAnswers = 0;      // a guest: the host's answers to his requests
    int offAnswers = 0;
    int told = -1;          // alone: the reason the request path gave the ask made with cheats off
};
extern State g;

Arm ArmNow();
const char* ArmName();
void Next();                         // to the next step, said in the log
void Pass(const std::string& why);   // the host's or the solo peer's alone
void Fail(const std::string& why);
void Invalid(const std::string& why);
// True when `cond`; else false, and INVALID once the step has waited past the bound for `what`.
bool Wait(bool cond, const char* what);

// ---- the arms (_arms) -------------------------------------------------------------------------------------------
void HostTick(coop::net::Session& s);
void PeerTick(coop::net::Session& s);
void SoloTick();
// The rig said `rig: READY solo-world` in this process. Any thread.
bool SoloWorldSaid();

// ---- the doors and their set-up (_acts) -------------------------------------------------------------------------
// Write a row of this install, what it held kept for CleanUp.
void SetRow(const coop::config_registry::FlagRow& row, const char* value);
void SetRow(const coop::config_registry::EnumRow& row, const char* value);
// The developer keys and the object labels on, as a player's saved rows would have them.
void LabelsSavedOn();
// Bind kBindEvent to kBindKey, the player's own binds saved first. True once the bind stands.
bool BindStands();
// The host's door for items, points and events (cheat_run, sender 0). False and `why` when one did not refuse.
bool HostDoorsRefuse(std::string& why);
// Every door of this machine's own, each by its function: it asks the switch and nothing opens. The free camera's door
// is posted, so CameraStayedShut judges it a tick later.
bool LocalDoorsRefuse(std::string& why);
bool CameraStayedShut(std::string& why);
// F1 and the bound event key reach the game.
bool KeysStayTheGames(std::string& why);
// Where the local player stands; false when unread.
bool LocalAt(ue_wrap::FVector& out);
bool Moved(const ue_wrap::FVector& from);
int Crowbars();
std::string NickOf(int slot);
// Put back the rows SetRow wrote, the event binds and, on the host, what hostSet wrote.
void CleanUp();

}  // namespace coop::dev::world_cheats_drill::detail
