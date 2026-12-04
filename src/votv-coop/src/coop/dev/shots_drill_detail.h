// coop/dev/shots_drill_detail.h -- what the shots drill's files share: the arm table, the verdict lines and the lobby-chat
// lines the three peers say to each other. Private to coop/dev: shots_drill.cpp (the table, the lines, the tick),
// shots_drill_host.cpp (the host's half) and shots_drill_peer.cpp (the shooter's and the watcher's). See coop/dev/shots_drill.h.

#pragma once

#include <chrono>
#include <cstdint>
#include <string>

namespace coop::net { class Session; }

namespace coop::dev::shots_drill::detail {

using Clock = std::chrono::steady_clock;

// The two clients' slots, as `mp.py smoke --observer` joins them: the first is the shooter, the second the watcher.
constexpr uint8_t kShooterSlot = 1;
constexpr uint8_t kWatcherSlot = 2;

// A step's bound, never a wait: what a bound passing says is INVALID.
constexpr auto kBound = std::chrono::seconds(120);
constexpr auto kStepBound = std::chrono::seconds(10);

// How far from a shot's origin a puppet is told of it (the cue's near list, coop/shots/shot_cue.cpp).
constexpr float kCueRangeCm = 40000.f;

// What the shot's show looks like on a watcher.
enum class Show : uint8_t { Trace, Copy, Planted };

enum class Arm : uint8_t { Pistol, Crossbow, Rpg, Shotgun, Sticky };

// One arm: the gun the shooter holds (the game's hand row, class and asset path), the shot table's row id the host's judge
// counts it under, how many fire bodies the shooter runs, and what the watcher must see. The class a show copy must be is the
// drill's own literal, never the lane's table.
struct Spec {
    const char*    name;
    Arm            arm;
    uint8_t        rowId;
    const wchar_t* handRow;
    const wchar_t* cls;
    const wchar_t* path;
    int            shots;
    Show           show;
    const wchar_t* copyClass;  // the show copy's exact class (Copy), else null
    bool           blast;      // the shot's blast is asked of the host (the rpg)
    bool           ground;     // aimed at the ground 20 m ahead rather than level 15 m ahead
};

// The armed row's spec, or null while the drill is off. Latched on first use.
const Spec* Active();

// ---- the lines ----

void Info(const char* fmt, ...);
void Warn(const char* fmt, ...);

// A failure (the fail marker's line) and a bound passing (the dead marker's line), each naming the role and the arm.
void Fail(const char* role, const Spec& sp, const char* fmt, ...);
void Invalid(const char* role, const Spec& sp, const char* fmt, ...);

bool Past(Clock::time_point t, std::chrono::seconds bound);

// ---- the lobby-chat lines ----

// The watcher says it is ready (its guard held, its counters taken); the host says it is, once both clients are in and stand
// within the cue's range; the host says it is done, the rest of its line `cue=on|off judged=<n>`.
std::string WatcherReadyLine(const Spec& sp);
std::string HostReadyLine(const Spec& sp);
std::string HostDonePrefix(const Spec& sp);

// ---- the three halves ----

void HostTick(coop::net::Session& s, const Spec& sp);
void HostReset();

void ShooterTick(const Spec& sp);
void ShooterReset();

void WatcherTick(const Spec& sp);
void WatcherReset();

}  // namespace coop::dev::shots_drill::detail
