// ue_wrap/actors/ominous_bunny.h -- the Easter event's ominous bunny (ominousBunny_C), its eggs and its zone.
// Engine-wrapper layer: reads, two writes and the bunny's own calls, no networking. Game thread.
//
// The bunny speaks through six tutorialHint_C child actors, of which its graph shows one at a time. A hint's last line
// ends in textFinished, which leaves the hint's `done` set and broadcasts finishedSpeaking to the bunny.

#pragma once

#include <cstdint>
#include <vector>

namespace ue_wrap::ominous_bunny {

enum class Talk : uint8_t { Start, Repeat, NoGive, GotReply, ExistsReply, Collected };
inline constexpr int kTalks = 6;
inline constexpr const wchar_t* kEggClass = L"prop_easteregg_bunnyOwn_C";   // the only eggs it takes

// Every live bunny, one born this frame included: the object index is drained first. For an event, never a tick.
std::vector<void*> Bunnies();
bool IsBunny(void* actor);        // an ominousBunny_C
bool IsEgg(void* actor);          // a kEggClass
void* Zone();                     // the level's easterZone_C, or null

bool SpawnedEggs(void* bunny);    // its first talk ended: the eggs are out
bool CollectedEggs(void* bunny);  // every egg is in
int RequiredEggs(void* bunny);    // how many it still asks for; -1 when unreadable
bool WriteFlags(void* bunny, bool spawnedEggs, bool collectedEggs);

void* TalkOf(void* bunny, Talk t);
bool TalkActive(void* bunny, Talk t);
bool TalkDone(void* bunny, Talk t);
void ShowTalk(void* bunny, Talk t, bool shown);   // setActive and the hidden flag, as the bunny's graph does both
void StartTalk(void* bunny, Talk t);
void StopTalk(void* bunny, Talk t);               // the subtitles', as a step out of the hint's sphere does

bool Hidden(void* actor);

}  // namespace ue_wrap::ominous_bunny
