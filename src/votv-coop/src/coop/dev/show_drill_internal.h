// coop/dev/show_drill_internal.h -- [dev] what the parts of the creature shows' drill share (src-local): the classes,
// the counts of what was sent and what was played (show_drill_judge.cpp), and the reads of a creature both machines
// make.

#pragma once

#include "coop/net/protocol.h"  // kCreatureShowLooks

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/types.h"

#include <cstdint>
#include <string>

namespace ue_wrap::facts {
class Function;
}  // namespace ue_wrap::facts

namespace coop::dev::show_drill {

inline constexpr char kTag[] = "show";
inline constexpr char kWaveMark[] = "show_wave";  // the host's signal: the sound both games set to loop, by its path
// The pitch the host plays the hound's looping sound at. A hound's copy starts that sound by itself, so only the host's
// pitch on it says that the host's state came.
inline constexpr float kWavePitch = 0.63f;
inline constexpr float kPositionSlack = 0.5f;     // seconds of montage time the copy may stand from the host's

enum Cls : int { kZombie, kHound, kOcta, kBucket, kClasses };
struct ClassRow {
    const wchar_t* cls;
    const wchar_t* path;
};
inline constexpr ClassRow kClass[kClasses] = {
    {L"npc_zombie_C", L"/Game/objects/npc/npc_zombie.npc_zombie_C"},
    {L"fossilhound_C", L"/Game/objects/fossilhound.fossilhound_C"},
    {L"geomOcta_C", L"/Game/objects/misc/geomOcta.geomOcta_C"},
    {L"npc_zombie_bucketHead_C", L"/Game/objects/npc/npc_zombie_bucketHead.npc_zombie_bucketHead_C"},
};

std::string Narrow(const std::wstring& s);

// ---- the host's side ----

void ListenSent();  // takes the host's observer. Game thread

struct SentStat {
    uint32_t messages = 0;  // every show put for this creature
    uint32_t toJoiner = 0;  // of those, the ones put to one slot
    uint32_t outside = 0;   // of those to everybody, the ones that are no look
    int32_t looks[coop::net::kCreatureShowLooks] = {};  // the value of the last look at each place
    uint8_t looked = 0;                                 // a bit per place a look was sent for
    float montageAt = -1.f;  // the position the last montage was sent with
};
SentStat StatOf(uint32_t eid);
// The value last sent for `eid` at the row of `cls`'s family that says `what`; -1 when none was. Game thread.
enum class Shown : uint8_t { Armour, Hidden };
int32_t LastLook(uint32_t eid, void* cls, Shown what);

// What a step expects of the sends. Game thread; `actor` is the live host creature.
enum class Want { Attack, Impact, Voice, AnyMontage, AngryHum, Plays, HelmetBreak };
uint32_t CountSent(uint32_t eid, void* actor, Want want);
uint32_t CountKept(uint32_t eid, void* actor, Want want);  // of those, the ones a birth kept

// A sound at a place whose asset's path has `part` in it, for `eid` of class `cls`: sent by the host, or, with
// `played`, played on the guest for the host. Game thread.
bool NamedSound(uint32_t eid, void* cls, const wchar_t* part, bool played);

// `op.index.variant=sent/held,...`, or `-`: the judge command's list.
std::string SentList(uint32_t eid, bool octa);
std::string MeshName(void* actor);  // of its skeletal mesh, for the log. Game thread
std::string SaySent(uint32_t eid, void* cls);     // the same, by names, for the log. Game thread

// ---- the guest's side ----

bool ListenPlayed();  // the pre hooks on the nine natives; false when one was refused. Game thread
// The counts of `eid` against what the host says it sent: `ok`, `FAIL <why>` or `INVALID <why>`. Game thread.
std::string Judge(uint32_t eid, const std::wstring& cls, const std::string& list);

// ---- alone ----

bool ListenAlone(void* zombieClass);  // the pre hooks on the audio components' starts. Game thread
struct Alone {
    uint32_t seen = 0;    // a zombie's audio component started
    uint32_t marked = 0;  // of those, inside a marked run
};
Alone AloneCounts();

// ---- the reads both machines make. Game thread ----

void* ComponentNamed(void* actor, const wchar_t* member);  // the live component in that member; null otherwise
bool ReadMontage(void* mesh, int& section, float& position);  // the montage it plays now; false when none
bool ReadHidden(void* actor, bool& hidden);
bool ReadArmour(void* actor, float& armour);              // a zombie's headArmor
bool SetLooping(void* sound, bool looping, bool* was);     // the sound asset's own bLooping, in memory

// ---- the host's stage, shared by its steps ----

// A creature a step raised.
struct Body {
    ue_wrap::CachedObjRef ref;
    uint32_t eid = 0;
    void* cls = nullptr;
    Cls kind = kZombie;
    uint32_t born = 0;  // what had been sent to every guest for it when it stood: its birth's own
};

// A place far from both players, a different side for each `which`, and clear of the places given before: two bodies
// on one spot fight as they are born. A verdict when none is found.
bool FarSpot(int which, ue_wrap::FVector& out);
// The creature of `kind` at `want`, `spawned` run on it before its element is made; a verdict when none stands.
bool Raise(Cls kind, const ue_wrap::FVector& want, Body& out, void (*spawned)(void*) = nullptr);
// The same, and idle: from its birth on none of its own graph runs, so all it does is what the step gives it. A zombie or
// a hound; a verdict when its graph could not be held.
bool RaiseIdle(Cls kind, const ue_wrap::FVector& want, Body& out, void (*spawned)(void*) = nullptr);
bool Seen(const Body& b);     // the guest's mirror of it stands
void Destroy(const Body& b);

// The zombie family's event graph, as a row the drill's own watches name.
const ue_wrap::facts::Function& ZombieGraph();

// The guest rejoined and guarded again, or a verdict is said; and the number the host knows the body by since then,
// false with none (show_drill_states.cpp). Renumber: game thread.
bool Rejoined();
bool Renumber(Body& b);

// The steps of a joiner's states and of a state for a copy not there yet (show_drill_states.cpp).
bool StepRejoin();
bool StepHeld();
bool StepHeldMontages();
void RestoreWave();  // the sound a step set to loop, as it was

// ---- the two roles ----

void RunHost();
void RunAlone();
void RunGuestSide();
void RunLooksHost();   // show_drill=looks (show_drill_looks.cpp)
void RunLooksGuest();

// The guest's `load`: the hooks in, the classes pinned; `ok` or why not. And the rig's --rejoin-marker line.
std::string GuestSeen(uint32_t eid);  // the answer to Seen, in every run of the drill
std::string GuestLoad();
void GuestSayReady();

}  // namespace coop::dev::show_drill
