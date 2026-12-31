// ue_wrap/world/awards.h -- the game's achievements (the player's own profile, mainGamemode.save_main) and advancements
// (the save, mainGamemode.saveSlot), and the points each awards.
//
// 0.9.0n: save_main.progressAchievement(name) and saveSlot.prAdvanc(name) find the entry's index `ind` in
// achievementsNames / advancementsNames, raise its progress, and on completing it pay its struct_achievement's `award`
// through mainGamemode.addPoints -> lib_C::addPoints. An entry stands in those lists only from its first progress on, copied
// then from the game's table (list_achievements / list_advancements), so the table is what names every entry.
// Engine-wrapper layer (principle 7): reflected reads, no coop or network state. Game thread.

#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace ue_wrap::awards {

enum class Kind : uint8_t { Achievement = 1, Advancement = 2 };

// The entry named at index `ind` of `owner`'s names list (`owner` a save_main_C for an achievement, a saveSlot_C for an
// advancement). False when the list or the index does not read.
bool NameAt(Kind kind, void* owner, int32_t ind, std::wstring& name);

// One row of the game's table, and where THIS machine's own save stands with it.
struct Entry {
    std::wstring name;
    int32_t award = 0, target = 0;
    bool listed = false;      // this machine has made progress on it
    bool completed = false;   // and completed it
};

// Every row of the kind's table. False when the table does not read.
bool Entries(Kind kind, std::vector<Entry>& out);

// The row named `name` (compared as the game compares names, without case). False when the table has none or does not read.
bool Find(Kind kind, const std::wstring& name, Entry& out);

// The row's display name, the text this machine's game shows for it. False when the table has no such row or it does not read.
bool Title(Kind kind, const std::wstring& name, std::wstring& title);

namespace dev {
// [dev] Where THIS machine's listed entry stands.
struct Standing {
    bool completed = false;
    int32_t progress = 0;
};
// [dev] False when the entry named `name` is not listed here or does not read.
bool Stands(Kind kind, const std::wstring& name, Standing& out);
// [dev] The drill's fixture: THIS machine's listed entry named `name` made open again (not completed, no progress), in
// memory. True for an entry not listed yet, which is open.
bool Reopen(Kind kind, const std::wstring& name);
// [dev] The listed entry put back as `was`, in memory. False when it is not listed here or does not read.
bool PutBack(Kind kind, const std::wstring& name, const Standing& was);
}  // namespace dev

}  // namespace ue_wrap::awards
