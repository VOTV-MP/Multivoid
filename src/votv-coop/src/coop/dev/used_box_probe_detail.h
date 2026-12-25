// coop/dev/used_box_probe_detail.h -- the used box probe's shared parts (private to its units): the words between
// the two peers, what could not be measured, the world's readings and the key presses on one box.

#pragma once

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/types.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace coop::net { class Session; }
namespace coop::director {
class AimFan;
struct BackgroundWalk;
}

namespace coop::dev::used_box_probe::detail {

// A marker's top byte is its word; the low 24 bits are its argument.
enum class Word : uint32_t {
    // the guest's
    Arrived = 1,    // at the host (1), or the walk did not arrive (0)
    CaseDone = 2,   // the presses of case n are over
    ContentsSeen = 3,
    FoodSeen = 4,
    AdvanceDone = 5,
    Done = 6,
    Missed = 7,     // a Miss the guest could not measure
    RugCounted = 8,
    // the host's
    IdLow = 16,     // half of an element id: bits 16..23 its index (0 the box or food source), bits 0..15 the half
    IdHigh = 17,
    Press = 18,     // press the named box, case n
    Contents = 19,  // the box's births are named: n of them
    RugBefore = 20,
    RugLaid = 21,
    Food = 22,
    Advance = 23,
    End = 24,
};
inline constexpr size_t kWords = 32;

// What could not be measured, each one a clause of the INVALID verdict.
enum class Miss : uint32_t {
    None = 0,
    GuestNeverReady, GuestWalk, BoxSpawn, BoxNeverCopied, BoxNoEid, BoxNeverRested, AltField, PressStub, DirectUse,
    UseWatch, Contents, BornNoEid, Rug, Burger, AdvanceRead, AdvanceCall, GraphEntry, GuestSilent,
    GuestBody, Count,
};

inline constexpr int kSettle = 10;            // ticks a press or an entry gets before it is read
inline constexpr uint64_t kBoundMs = 60000;   // a wait past this is not measured
inline constexpr uint64_t kWalkBoundMs = 200000;
inline constexpr float kAheadCm = 100.f;      // a box stands this far ahead of its presser
inline constexpr int kCases = 4;              // {floor, standing} x {alt up, alt down}
inline bool CaseStanding(int c) { return c >= 2; }
inline bool CaseAlt(int c) { return (c & 1) != 0; }

// ---- words and the verdict (used_box_probe.cpp) ----
uint64_t Now();
void Fact(const char* fmt, ...);
void Send(Word word, uint32_t arg = 0);
void SendId(uint32_t index, uint32_t eid);    // the two halves
bool NextWord(Word& word, uint32_t& arg);     // the next unread word of this session
void Missed(Miss what);                       // records it; the guest also tells the host
const char* FirstMiss();                      // null while everything was measured
void Verdict();                               // host: PASS, or INVALID with the first miss
void WatchBox(void* box);                     // the player_use entries of this box are counted from now
uint32_t UseEntries();
uint32_t GrabbedEntries();                    // the burger's playerGrabbed entries of this session

// ---- the world (used_box_probe_world.cpp) ----
void* Me();
bool Live(void* actor);
void* ClassOfName(const wchar_t* name);
uint32_t EidOf(void* actor);
// Spawn `cls` as the host's own; `beforeFinish` writes the deferred actor's fields, false refusing the spawn.
void* Spawn(const wchar_t* cls, const ue_wrap::FVector& at, float yawDeg, bool (*beforeFinish)(void* actor, void* cls));
// A loose order box holding a cup (a prop_C by its row name) and a roll of tape (a class of its own).
void* SpawnOrderBox(const ue_wrap::FVector& at, bool standing);
void* SpawnRug(const ue_wrap::FVector& at, float yawDeg);
// The point `ahead` cm from `from` along the flat direction, at the capsule's centre or on the floor under it.
ue_wrap::FVector Beside(const ue_wrap::FVector& from, const ue_wrap::FVector& dir, float ahead, bool floor);
ue_wrap::FVector FlatDir(const ue_wrap::FVector& from, const ue_wrap::FVector& to);
void Actors(std::vector<void*>& out);                        // every live actor, sorted
void BornSince(const std::vector<void*>& before, std::vector<void*>& out);
void Items(std::vector<void*>& out);                         // every live actor of the two item classes, sorted
size_t ItemsSince(const std::vector<void*>& before, const ue_wrap::FVector& near_, bool destroy);
int CountRugs();
void LogActor(const char* what, size_t i, void* actor, uint32_t eid);
bool SetAlt(bool on);                                        // the local player's input_alt
void Face(void* target);                                     // level look at it
float OffDeg(void* target);                                  // how far the body's forward is from it, on the floor plane
void LogAdvancement(const char* peer, const char* when);     // the "burger" advancement of this machine's save

// ---- the presses on one box (used_box_probe_press.cpp) ----
class Presser {
public:
    void Start(void* box, const char* peer, int which);
    bool Tick();       // true once this case is over
    void Reset();
private:
    enum class St { Idle, Face, Press38, Read38, Aim, Press41, Press42, Read42 };
    bool Read(const char* event);   // one line; true when the box is still there
    void Go(St st) { st_ = st; ticks_ = 0; }
    ue_wrap::CachedObjRef box_;
    std::shared_ptr<coop::director::AimFan> aim_;
    const char* peer_ = "";
    int case_ = 0, ticks_ = 0;
    St st_ = St::Idle;
    bool look_ = false, simulates_ = false;
    float off_ = 0.f;
    uint32_t entries_ = 0;
};

// ---- the two peers (used_box_probe_host.cpp, used_box_probe_guest.cpp) ----
void HostTick(coop::net::Session& session);
void HostReset();
void GuestTick(coop::net::Session& session);
void GuestReset();

}  // namespace coop::dev::used_box_probe::detail
