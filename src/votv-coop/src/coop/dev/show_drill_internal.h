// coop/dev/show_drill_internal.h -- [dev] what the parts of the creature shows' drill share (src-local): the classes,
// the counts of what was sent and what was played (show_drill_judge.cpp), and the reads of a creature both machines
// make.

#pragma once

#include <cstdint>
#include <string>

namespace coop::dev::show_drill {

inline constexpr char kTag[] = "show";
inline constexpr char kWaveMark[] = "show_wave";  // the host's signal: the sound both games set to loop, by its path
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
    int32_t lastLook = -1;  // the value of the last look
};
SentStat StatOf(uint32_t eid);

// What a step expects of the sends. Game thread; `actor` is the live host creature.
enum class Want { Attack, Impact, Voice, AnyMontage, AngryHum, Plays, HelmetBreak };
uint32_t CountSent(uint32_t eid, void* actor, Want want);
uint32_t CountKept(uint32_t eid, void* actor, Want want);  // of those, the ones a birth kept

std::string SentList(uint32_t eid, bool octa);    // `op.index.variant=n,...`, or `-`: the judge command's list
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

// ---- the two roles ----

void RunHost();
void RunAlone();
void RunGuestSide();

}  // namespace coop::dev::show_drill
