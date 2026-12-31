// coop/moderation/lightning_list.h -- the host's list of players the sky owes lightning: a nick and how many strikes are left.
//
// Persistence is multivoid-lightning.txt in the mod's folder, a line per player: `<nick> <strikes>`. A nick may hold spaces, so
// the strikes are the line's last word when it is a number, and a line without one is owed kMost. The case of a nick does not
// count (coop/text/case_fold), a number is held to kMost, 0 is nobody, and `#` begins a comment. A player may write the file by
// hand while the game is closed: the host reads it at each session start and writes it anew at each strike, so what is left
// outlives a restart. A file that could not be read is never written over. Only the host reads or writes it. Any thread.

#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace coop::lightning_list {

inline constexpr int kMost = 10;

struct Owed {
    std::wstring nick;  // as it was written
    int          left = 0;
};

// The file's text, pure. Of two lines with one nick the later holds. A byte-order mark and CR are dropped.
std::vector<Owed> Parse(std::string_view text);
std::string       Serialize(const std::vector<Owed>& list);

// The host's session start: the file is the list.
void Load();

int LeftFor(const std::wstring& nick);

// `left` strikes are owed to `nick` from now on, 0 takes it off the list; the file is written when that changed something.
void Set(const std::wstring& nick, int left);

// Moves at every change of the list.
uint32_t Revision();

// [dev] Where the file lies; empty when the mod has no data folder.
std::wstring FilePath();

}  // namespace coop::lightning_list
