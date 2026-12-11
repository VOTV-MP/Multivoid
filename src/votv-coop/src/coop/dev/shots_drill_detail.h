// coop/dev/shots_drill_detail.h -- what the shots drill's files share: the arm table, the verdict lines and the lobby-chat
// lines the three peers say to each other. Private to coop/dev: shots_drill.cpp (the table, the lines, the tick),
// shots_drill_host.cpp (the host's half), shots_drill_peer.cpp (the shooter's and the watcher's), shots_drill_effect.cpp (the effect
// arms' judges on a client) and shots_drill_reds.cpp (the forged reports of the judge's reds). See coop/dev/shots_drill.h.

#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace coop::net { class Session; }
namespace coop::shots { struct LaneCounters; }
namespace ue_wrap { struct FVector; }

namespace coop::dev::shots_drill::detail {

using Clock = std::chrono::steady_clock;

// The two clients' slots, as `mp.py smoke --observer` joins them: the first is the shooter, the second the watcher.
constexpr uint8_t kShooterSlot = 1;
constexpr uint8_t kWatcherSlot = 2;

// A step's bound, never a wait: what a bound passing says is INVALID.
constexpr auto kBound = std::chrono::seconds(120);
constexpr auto kStepBound = std::chrono::seconds(10);
// hosted_zerog: the interval its target's place is sampled over, a measurement and no wait for a verdict.
constexpr auto kPoseGap = std::chrono::seconds(2);
// The join arm's second life waits on a relaunched client's boot, its load and its join: still a bound, never a wait.
constexpr auto kRejoinBound = std::chrono::seconds(300);

// How far from a shot's origin a puppet is told of it (the cue's near list, coop/shots/shot_cue.cpp).
constexpr float kCueRangeCm = 40000.f;

// What the shot's show looks like on a watcher: a muzzle flash, a copy of the shot actor, nothing (the sticky bomb), or the
// prop the gun fired (the flare), which crosses as a prop and is no shot. A hosted row's shot is the host's: cue is its flash
// played on the shooter's mirror where the item has one (counted, a flash not required), made is what the host's shot leaves
// standing here (the Erie hold's drag-off, a world actor of the host's), of the arm's copyClass.
enum class Show : uint8_t { Trace, Copy, Planted, Prop, Cue, Made };

// How the shooter uses its item: a fun gun's press (its ammo set first), a plain left use (the sonic gun), or a hit with the
// held item at its own player (the evil Erie hold, its count set one short of its drag-off), a right use (a plunger's throw).
enum class Use : uint8_t { Gun, Hand, Hit, Throw };

// The first five are the honest arms. not_holder and impact_over are the judge's reds: the shooter FORGES a report the host
// must refuse (no gun in the hand; an entry whose impulse is 1e9), and the host decides on the refusal. join is the crossbow
// twice, the watcher leaving and a new one joining between the two shots.
//
// forged_key and extra_hits are the judge's reds on a REAL target: the host spawns a creature, the shooter finds its mirror,
// aims at it and forges what the judge's entry rules refuse. forged_key reports a pistol shot it holds no gun for and then
// names that shot in a ShotHit: the entry is refused as the refused shot's. extra_hits holds the pistol and reports one shot
// with one entry more than the row counts: the first is applied and the others are refused as over the shot.
//
// flare is the flare gun, which the shot table has no row for: its flare is a prop a player's own spawn made, so it crosses
// as a player's birth (coop/props/prop_spawn_authoring). The host decides at the birth it accepts, the watcher at the prop.
// The hosted arms from kavotia on are shots_drill_hosted.cpp's; hosted_hit fires at the watcher's own player (shots_drill_victim.cpp),
// hosted_rate forges three reports of the Erie hold's row, one more than its bucket holds (shots_drill_reds.cpp); hosted_dir
// one of the kavotia's with its dir against its aim, hosted_wall one from behind the floor; hosted_noready fires with the
// shooter's READY off, so its shot plays locally.
enum class Arm : uint8_t { Pistol, Crossbow, Rpg, Shotgun, Sticky, NotHolder, ImpactOver, Join, ForgedKey, ExtraHits, Flare,
                           Fireball, Kavotia, Igetis, Doohickey, Sonic, Erie, HostedForged, Plunger, HostedHit, HostedRate, HostedDir, HostedWall,
                           HostedNoReady, HostedCook, HostedZerog, HostedDisint, HostedEffectDir };

// hosted_cook, hosted_zerog and hosted_disint are the effect rows (coop/shots/shot_effect.h): the shooter uses the item once at a
// target the host staged (a raw patty, a box), its own effect is refused and the host makes it. hosted_effect_dir forges a report of
// the zero-g row whose aim is reversed, which the judge must refuse.

// One arm: the gun the shooter holds (the game's hand row, class and asset path; null for an arm that holds none), the shot
// table's row id the host's judge counts it under (a forged arm: the row its report names), how many fire bodies the shooter
// runs, and what the watcher must see. The class a show copy must be is the drill's own literal, never the lane's table.
struct Spec {
    const char*    name;
    Arm            arm;
    uint8_t        rowId;
    const wchar_t* handRow;
    const wchar_t* cls;
    const wchar_t* path;
    int            shots;
    Show           show;
    const wchar_t* copyClass;  // the show copy's exact class (Copy), or what the host's shot leaves standing (Made)
    bool           blast;      // the shot's blast is asked of the host (the rpg)
    bool           ground;     // aimed at the ground 20 m ahead rather than level 15 m ahead
    const char*    refuses;    // a forged arm: the reason the host must refuse the forged report with, else null
    bool           join;       // two lives of the watcher: it leaves after the first shot and a new one joins for the second
    const char*    entryReason = nullptr;  // a hit arm: the reason the host must refuse the forged entry(ies) with, else null
    Use            use = Use::Gun;         // how the shooter uses its item
    bool           hosted = false;         // the row is a hosted one: the host must make what it judged
    bool           victim = false;         // the watcher's own player is the target: it must take the hit once
    bool           landsBlast = false;     // the host's shot actor blasts natively: the host must capture it and the watcher apply it
    bool           localOnly = false;      // the shooter asks nothing of the host: its shot plays locally and the host makes nothing
    // An effect arm's target: the prop the host stages ahead of the shooter's puppet (its asset path and class name), which the
    // shooter finds as a mirror and aims at; null for an arm with none.
    const wchar_t* targetPath = nullptr;
    const wchar_t* targetClass = nullptr;
};

// ---- the hosted arms (shots_drill_hosted.cpp) ----

// The item's hand row: the arm's own, or its class default's `name` (the game's list_props row). Null when unreadable.
const wchar_t* HandRowOf(const Spec& sp);

// SHOOTER: one use of a Hand or Hit arm's item, aimed. False when the verb did not run.
bool UseItem(const Spec& sp, void* player, void* held);

// SHOOTER: what a hosted red let through on this client since `base`, as the FAIL's text, or null.
// SHOOTER, a dissolve row's arm: what became of its held local bodies (hosted::HoldLocal). Held one per shot; each hidden and
// with its tick off (hosted::PrepareHeld), the fireball's own tick refused none; then gone by the confirm or the row's lifetime
// bound. Fail names the first fault in `text`; Pending is a body still standing, to be waited on by the step's bound.
enum class Held : uint8_t { Ok, Pending, Fail };
Held HeldCheck(const Spec& sp, const coop::shots::LaneCounters& now, const coop::shots::LaneCounters& base, char* text, size_t n);

const char* HostedShooterFault(const Spec& sp, const coop::shots::LaneCounters& now, const coop::shots::LaneCounters& base, char* text,
                               size_t n);

// HOST: the arm's target (the sonic arm's box, an effect arm's box or raw food), staged ahead of the shooter's puppet before the
// ready line. False (said INVALID) when not made.
bool StageTarget(const Spec& sp);

// Whether the arm stages a target on the host.
inline bool StagesTarget(const Spec& sp) { return sp.arm == Arm::Sonic || sp.targetPath != nullptr; }

// HOST, an effect arm: the fault in what the effect did to the staged target, or null (the row's component stands on it or its work
// is done, the raw food is cooked); null for an arm that is no effect arm. Game thread.
const char* EffectWorldFault(const Spec& sp, char* text, size_t n);

// ---- the effect arms' judges on a client (shots_drill_effect.cpp) ----

// This peer's mirror of the prop the arm's host staged: the host names its element id in a chat line (HostTargetPrefix) and the mirror
// is that element's, never a search by class (the world holds other props of the same class). Null until the line is seen and the
// mirror has bound here.
void* PropMirrorOf(const Spec& sp);

// SHOOTER: the centre of that mirror's bounds as the aim and its element id, true once the mirror is bound.
bool FindPropTarget(const Spec& sp, ue_wrap::FVector& aim, uint32_t& eid);

// HOST: the staged target's element id, 0 until the prop lane has given it one. And the line that names it.
uint32_t StagedTargetEid();
std::string HostTargetPrefix(const Spec& sp);

// SHOOTER: what an effect arm's own use did on this client since `base` (refused once per use, the mirror holding none of the row's
// component), read when the host is done. Null when sound or the arm is no effect arm, else the FAIL's text.
const char* EffectShooterFault(const Spec& sp, const coop::shots::LaneCounters& now, const coop::shots::LaneCounters& base,
                               char* text, size_t n);

// WATCHER, an effect row with a look: Fail names the look dropped or the copy carrying the component in `text`; Wait is the look
// not yet taken; Ok for a row with no look or a look taken whole.
enum class LookState : uint8_t { Ok, Wait, Fail };
LookState EffectLookCheck(const Spec& sp, const coop::shots::LaneCounters& now, const coop::shots::LaneCounters& base, char* text,
                          size_t n);

// WATCHER, hosted_zerog: the mirror's pose against the host's stream. The host says its target's place twice (HostPosePrefix, k = 0 at
// the effect, k = 1 two seconds on). The line reaches the watcher after the moment it was taken, so the watcher keeps a ring of its
// mirror's places over the last kPoseWindow and reads each line against the CLOSEST of them, not the one at its arrival; the observed
// gap is logged each time. The arm holds when each gap is within kTrackBoundCm and the two chosen places moved alike within the same
// bound. Wait is a line not seen yet or no place in the ring; Fail names the reading in `text`.
constexpr float kTrackBoundCm = 100.f;
constexpr int   kPoseSamples = 2;
constexpr int   kPoseRing = 128;
constexpr auto  kPoseWindow = std::chrono::milliseconds(1500);
struct PoseSample {
    Clock::time_point at{};
    float             p[3] = {};
};
struct PoseTrack {
    int        seen = 0;
    int        head = 0, n = 0;
    PoseSample ring[kPoseRing];
    float      host0[3] = {}, mirror0[3] = {};
};
enum class Track : uint8_t { Ok, Wait, Fail };
Track EffectPoseCheck(const Spec& sp, PoseTrack& t, char* text, size_t n);
std::string HostPosePrefix(const Spec& sp, int k);

// WATCHER, hosted_cook: the cooked prop the host's DONE line names (`cooked=<element id>`, 0 when it names none) must be a prop mirror
// here. Wait is the mirror not bound yet; Fail is a DONE that names none.
Track EffectCookedCheck(const Spec& sp, uint32_t cookedEid, char* text, size_t n);

// SHOOTER, hosted_zerog, before its use: wait until ITS copy of the target simulates physics (the hit component the gun's own body
// tests, so that its add is reached and there is something to refuse). Ok logs how long it waited; Wait is not yet; Fail is the bound
// passing, to be said INVALID. `since` is the wait's start, taken at the first call. Any other arm is Ok at once.
Track EffectShotReady(const Spec& sp, Clock::time_point& since, char* text, size_t n);

// HOST, hosted_cook: the prop element born since the target was staged, within kCookedNearCm of where the raw food stood, of
// the class the raw food's own cook makes (its cookedClass, or the class its cookedProp row names): the product. True with its
// element id once enrolled.
bool CookedProp(uint32_t& eid);

// HOST, hosted_zerog: the staged target's present place; false once it is gone.
bool TargetPose(ue_wrap::FVector& at);

// HOST: what the host made of the hosted shots it judged since `base`, as the FAIL's text, or null when it made each one
// (the sonic arm: and its blast pushed a prop).
const char* HostedHostFault(const Spec& sp, const coop::shots::LaneCounters& now, const coop::shots::LaneCounters& base,
                            uint64_t judged, char* text, size_t n);

// The live actors of the arm's copyClass in this world (Made).
int MadeHere(const Spec& sp);

// Whether the arm strikes a real target the host spawned (the forged entries name its element).
inline bool HitsTarget(const Spec& sp) { return sp.entryReason != nullptr; }

// Whether the arm fires a real gun that the lane's fire body reports (the table's rows): the shooter then says when its last
// report is sent, and the host decides at that line. A forged arm sends its own message; the flare is no row's shot.
inline bool FiresRows(const Spec& sp) { return sp.cls && sp.rowId != 0 && !sp.refuses && !HitsTarget(sp) && !sp.localOnly; }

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
// within the cue's range; the shooter says its last shot is sent; the host says it is done, once that line is in and the
// judge has every shot, the rest of its line `cue=on|off judged=<n>`.
//
// The join arm has two lives. Its watcher says its ready line with a tail of its own (a clock reading), so the host tells a
// new occupant's line from the first one's; the host's ready and done lines name their life (1, then 2) for the shooter, who
// lives through both. The other arms' lines carry no life.
std::string WatcherReadyLine(const Spec& sp);
std::vector<std::string> WatcherReadyTails(const Spec& sp);
std::string HostReadyPrefix(const Spec& sp);
std::string HostReadyLine(const Spec& sp, int life);
std::string HostDonePrefix(const Spec& sp);
std::string HostDoneLife(const Spec& sp, int life);
// What the host's DONE line says after its prefix before the verdict's own words: the life, for the join arm.
std::string HostDoneHead(const Spec& sp, int life);
// The shooter says its last shot is sent (FiresRows arms): the prefix, for the host to read, and the whole line, which tells
// how many shots the arm fires and how many reports the lane sent. The join arm's names its life.
std::string ShooterDonePrefix(const Spec& sp, int life);
std::string ShooterDoneLine(const Spec& sp, int life, uint64_t sent);

// The first refusal reason of this peer's lane that rose since `base`, for a line.
const char* RisenReason(const coop::shots::LaneCounters& now, const coop::shots::LaneCounters& base);

// ---- the three halves ----

void HostTick(coop::net::Session& s, const Spec& sp);
void HostReset();

void ShooterTick(coop::net::Session& s, const Spec& sp);
void ShooterReset();

void WatcherTick(const Spec& sp);
void WatcherReset();

// ---- the hit arm (shots_drill_victim.cpp) ----

enum class StageResult : uint8_t { Waiting, Ready, Failed };

// SHOOTER, each tick until Ready: beside the victim's puppet (already near, or put there by the director's stand beside a
// peer through the game's own teleport), with `aim` the puppet's place. Failed names the step in `why`; Waiting is the step's
// own bound to judge, `why` saying what it waits on.
StageResult StageBesideVictim(void* player, ue_wrap::FVector& aim, const char*& why);

// WATCHER, the victim: its baseline, and the fault of what its own machine took since: more than one hit is a fault at once,
// and at the host's DONE (`done`) so is no hit or a health that did not fall. Null while sound.
void VictimBase();
enum class VictimState : uint8_t { Ok, Wait, Fail };
VictimState VictimCheck(bool done, bool hostRefused, char* text, size_t n);
void VictimReset();

// ---- the forged arms (shots_drill_reds.cpp) ----

// SHOOTER: the arm's forged ShotReport, sent on the session's own send (the lane's outbox would never make one). `origin` and
// `end` are where the shot begins and ends; a hit arm's entries name element `targetEid` at `end`, and forged_key's follow in
// a ShotHit of the reported shot. False when the session took no message.
bool SendForged(coop::net::Session& s, const Spec& sp, const ue_wrap::FVector& origin, const ue_wrap::FVector& end,
                uint32_t targetEid);

// What the host's counters say of the forged report since `base`: still nothing, refused for the arm's reason, refused for
// another, or judged. `text` (of `n` bytes) says why for the last two.
enum class Forged : uint8_t { Waiting, Refused, WrongReason, Judged };
Forged ForgedOutcome(const Spec& sp, const coop::shots::LaneCounters& now, const coop::shots::LaneCounters& base, char* text,
                     size_t n);

// What the host's entry counters say of a hit arm's forged entries since `base`: not all counted yet, refused for the arm's
// reason as the arm wants (forged_key: one refused and none applied; extra_hits: exactly one applied and the others refused),
// applied beyond what the arm allows, or refused for another reason. `text` says why for the last two.
enum class Entries : uint8_t { Waiting, Held, Applied, WrongReason };
Entries EntriesOutcome(const Spec& sp, const coop::shots::LaneCounters& now, const coop::shots::LaneCounters& base, char* text,
                       size_t n);

}  // namespace coop::dev::shots_drill::detail
