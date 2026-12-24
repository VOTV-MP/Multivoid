// coop/dev/dish_server_drill_detail.h -- the server farm as this machine holds it, read into rows and printed, for the
// drill of coop/dev/dish_server_drill.h. No turns and no verdict here. Every function is for the game thread but Narrow.

#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace coop::dev::dish_server_drill::detail {

constexpr const char* kTag = "dish_server_drill";

// One box: an entry of the gamemode's server list, or a dish's box that the list lacks. A dead or null entry has its
// position and nothing read from it.
struct BoxRow {
    void* box = nullptr;
    bool live = false;
    bool broken = false;
    int dish = -1;       // the index of the dish that holds it
    std::wstring key;    // the save key
    std::wstring line;   // the table's words
};

struct DishRow {
    int index = -1;
    void* held = nullptr;  // the dish's `server` reference, live or not: compared, never read through
    void* box = nullptr;   // the same while it is live
    std::wstring want;     // DISHSERVER_<dish key>
    std::wstring line;
};

struct Farm {
    std::vector<BoxRow> boxes;    // in the server list's order, then the dishes' boxes it lacks
    std::vector<DishRow> dishes;  // by position in the gamemode's dishs
    int servers = 0, live = 0, nokey = 0, dupkeys = 0, broken = 0;
    uint64_t digest = 0;  // over the sorted live keys
    uint64_t order = 0;   // over the keys in the server list's order
};

// Every wrapper reader the rows need is resolved.
bool ReadersReady();

// False while the gamemode's dishes are not there to read.
bool ReadFarm(Farm& out);

void PrintTable(const char* name, const Farm& farm);

// `digest=<> order=<> broken=<>`, the guest's answer.
std::string SumWords(const Farm& farm);

// The dish's line and the lines of the boxes that are its own, for the settle's compare.
std::wstring RowsOfDish(const Farm& farm, size_t dish);

// The first live box of that key, or null.
void* BoxByKey(const Farm& farm, const std::string& key);

// The dish's live box: its `server`, else the listed box of the key it wants. `route` says which. Null with neither.
void* BoxOfDish(const Farm& farm, size_t dish, const char*& route);

// A key as the drill's commands carry it (UTF-8).
std::string Narrow(const std::wstring& text);

}  // namespace coop::dev::dish_server_drill::detail
