// ue_wrap/world/awards.h -- the game's achievements (the player's profile, mainGamemode.save_main) and advancements (the
// save, mainGamemode.saveSlot), and the points each awards.
//
// 0.9.0n: save_main.progressAchievement(name) and saveSlot.pradvanc(name) find the entry's index `ind` in
// achievementsNames / advancementsNames, raise its progress, and on completing it pay its struct_achievement's
// `award` through mainGamemode.addPoints -> lib_C::addPoints. Engine-wrapper layer (principle 7): reflected reads, no
// coop or network state. Game thread.

#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace ue_wrap::awards {

enum class Kind : uint8_t { Achievement = 1, Advancement = 2 };

// The entry named at index `ind` of `owner`'s names list (`owner` a save_main_C for an achievement, a saveSlot_C for an
// advancement). False when the list or the index does not read.
bool NameAt(Kind kind, void* owner, int32_t ind, std::wstring& name);

// THIS machine's award for the entry named `name` (its own save_main or saveSlot), and whether that entry is already
// completed there. False when the entry is not one of the list's or the award does not read.
bool AwardOf(Kind kind, const std::wstring& name, int32_t& award, bool& completed);

// Every entry of THIS machine's list, in order. False when the list does not read.
struct Entry {
    std::wstring name;
    int32_t award = 0, progress = 0, target = 0;
    bool completed = false;
};
bool Entries(Kind kind, std::vector<Entry>& out);

namespace dev {
// [dev] The drill's fixture: THIS machine's entry named `name` made open again (not completed, no progress), in memory.
bool Reopen(Kind kind, const std::wstring& name);
}  // namespace dev

}  // namespace ue_wrap::awards
