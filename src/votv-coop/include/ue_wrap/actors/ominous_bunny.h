// ue_wrap/actors/ominous_bunny.h -- the Easter event's ominous bunny (ominousBunny_C), its eggs and its zone.
// Engine-wrapper layer: reads, writes and the bunny's own calls, no networking. Game thread.
//
// The bunny speaks through six tutorialHint_C child actors, of which its graph shows one at a time. A hint broadcasts
// finishedSpeaking when a player uses it past its last line, and when a talk in the middle is stopped, as by a step out of
// its sphere. The bunny listens to the first talk and the repeated one from its birth, and to the goodbye only from the
// body that takes the last egg.

#pragma once

#include <cstdint>
#include <vector>

namespace ue_wrap::ominous_bunny {

enum class Talk : uint8_t { Start, Repeat, NoGive, GotReply, ExistsReply, Collected };
inline constexpr int kTalks = 6;
inline constexpr const wchar_t* kEggClass = L"prop_easteregg_bunnyOwn_C";   // the only eggs it takes

// Every live bunny, one born this frame included: the object index is drained first. For an event, never a tick.
std::vector<void*> Bunnies();
std::vector<void*> AngryBunnies();  // as Bunnies, every live superHolyShitAngryBunny_C
bool IsBunny(void* actor);        // an ominousBunny_C
bool IsEgg(void* actor);          // a kEggClass
void* Zone();                     // the level's easterZone_C, or null

bool SpawnedEggs(void* bunny);    // its first talk ended: the eggs are out
bool CollectedEggs(void* bunny);  // every egg is in
int RequiredEggs(void* bunny);    // how many it still asks for; -1 when unreadable
bool WriteFlags(void* bunny, bool spawnedEggs, bool collectedEggs);

void* TalkOf(void* bunny, Talk t);
bool TalkActive(void* bunny, Talk t);
bool TalkRuns(void* bunny, Talk t);                // started and not heard out: a line of it is the one shown
void ShowTalk(void* bunny, Talk t, bool shown);   // setActive and the hidden flag, as the bunny's graph does both
void StartTalk(void* bunny, Talk t);
bool ListenGoodbye(void* bunny);                   // as that body does; once however often it is called. False: not bound
void StopTalk(void* bunny, Talk t);               // as a step out of the hint's sphere does: it counts as heard out

bool Hidden(void* actor);

}  // namespace ue_wrap::ominous_bunny
