// ui/pause_players/pause_players_rights.h -- the host's block for one player's rights on the Players page: what
// "<name>" may do in the host's game. One builder, drawn in two places: under the voice part for a seated guest, and
// under the player id on Seen before. Everything in it comes from the rights table (coop/permissions/rights_lines.h)
// and the store's answers read by the player's id. A press asks through the rights command a person types, and the
// reply line says what came of it. Game thread only.

#pragma once

#include <cstdint>
#include <string>

namespace ui::pause_players::rights_block {

enum class Place : uint8_t { Seat, Record };

// The player a block speaks of. `playerNo` is his number while he sits in a seat, 0 when he is gone: a command then
// names him by his id.
struct Target {
    std::string    id;    // 32 hex, proved
    std::string    name;  // UTF-8
    unsigned short playerNo = 0;
};

// Builds the block, collapsed, at the end of `column`. `repaint` redraws the pane the block stands in, whose text holds
// Note(). False when a widget did not build or bind.
bool Build(Place place, void* column, void* donorBtn, void (*repaint)());

// The block shows `target`, or goes with null. The store is read only when the target or the permission answers moved,
// or a timed one ran out.
void Show(Place place, const Target* target);

// A frame of the shown page: a few compares; true when the permission answers moved or a painted one ran out, after both
// blocks were painted again.
bool Follow();

// The words the pane under the block holds, empty with no block shown.
std::wstring Note(Place place);

// "Let them run the game" asks to be pressed twice; another press, another player or the close drops the first.
void ClearArms();

void Forget(Place place);

}  // namespace ui::pause_players::rights_block
