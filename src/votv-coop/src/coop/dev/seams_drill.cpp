// coop/dev/seams_drill.cpp -- the rows of the act drill's phase `seams` and the host's judge of the four signals the rows
// move. One client takes a trowel into its hand, drops it, takes it again, pockets a second trowel (the grab chain throws
// the first from the hand), eats a food's last use and a snack to its last use; the host's counters (coop/dev/seams_drill.h) are compared to what each act
// makes happen at the client's done line. The leave and rejoin that follow are seams_drill_finale.cpp. See
// coop/dev/prop_act_drill.h.

#include "coop/dev/prop_act_drill.h"
#include "coop/dev/seams_drill.h"

#include "coop/items/player_inventory_sync.h"
#include "coop/save/world_lineage.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/engine_mainplayer.h"

#include <cstdint>
#include <cstdio>
#include <string>

namespace coop::dev::prop_act_drill::detail {
namespace {

namespace SD = coop::dev::seams_drill;
namespace E  = ue_wrap::engine;

constexpr const wchar_t* kFixerPath = L"/Game/objects/prop_wallfixer.prop_wallfixer_C";
constexpr const wchar_t* kFixerLeaf = L"prop_wallfixer_C";
constexpr int kPocket = 0, kUse = 1, kHold = 2;   // SD::Counts' family indexes

// CLIENT, the drop rows' target: the item in the hand, which the game's drop puts into the world.
const char* MakeHeld(void* player, void** out) {
    E::MainPlayerGrabState hand{};
    if (!E::ReadMainPlayerGrabState(player, hand) || !hand.holdingActor) return "the hand holds nothing to drop";
    *out = hand.holdingActor;
    return nullptr;
}

// What every signal must read at the done line of each row, cumulative: the judged destroys of each family (a pair, destroyed),
// the host's accepted births of the first trowel's key, and whether a stored profile must have arrived by now.
struct Expect {
    uint32_t pairs[3];
    uint32_t births;
    bool profile;
};
//                       pocket use hold
constexpr Expect kExpect[] = {
    /* take A     */ {{0, 0, 1}, 0, false},
    /* drop A     */ {{0, 0, 1}, 1, true},
    /* retake A   */ {{0, 0, 2}, 1, true},
    /* pocket B   */ {{1, 0, 2}, 2, true},   // the grab chain empties the hand first: A, held since the retake, is thrown
    /* last food  */ {{1, 1, 2}, 2, true},
    /* last chips */ {{1, 2, 2}, 2, true},
};

Judged JudgeSeams(const Row& row, coop::element::ElementId, const Baseline&, std::string* why) {
    const Phase& ph = Seams();
    const size_t idx = static_cast<size_t>(&row - ph.rows);
    if (idx >= ph.count || idx >= sizeof(kExpect) / sizeof(kExpect[0])) {
        *why = "a row this phase does not own";
        return Judged::Fail;
    }
    SD::Counts& c = SD::Get();
    const Expect& e = kExpect[idx];
    char buf[200];
    if (c.faults) {
        *why = "an announce broke its own contract: " + c.firstFault;
        return Judged::Fail;
    }
    if (c.open || c.otherFamily) {
        *why = c.open ? "a judged destroy was announced Before and never After" : "a judged destroy of an unexpected family";
        return Judged::Fail;
    }
    // Every count is exact: the done line rides the lane behind the messages the act sent, so a count short at this line is
    // an announce that did not come, and one above it a double.
    static const char* const kFamily[] = {"pocket", "use", "hold"};
    for (int i = 0; i < 3; ++i) {
        if (c.before[i] == e.pairs[i] && c.after[i] == e.pairs[i] && c.destroyed[i] == e.pairs[i]) continue;
        std::snprintf(buf, sizeof buf, "judged destroys of %s: %u Before, %u After, %u destroyed, %u of each expected",
                      kFamily[i], c.before[i], c.after[i], c.destroyed[i], e.pairs[i]);
        *why = buf;
        return Judged::Fail;
    }
    const uint32_t serial = coop::world_lineage::Observe().serial;
    if (c.worldChanged != 1 || c.lastSerial != serial) {
        std::snprintf(buf, sizeof buf, "%u world changes announced (last serial %u), 1 expected at the host's serial %u",
                      c.worldChanged, c.lastSerial, serial);
        *why = buf;
        return Judged::Fail;
    }
    // The count the profile signal is judged by does not feed it: the host's own tally of the blobs it took.
    const uint32_t received = coop::player_inventory_sync::ProfilesReceived();
    if (c.arrived != received || c.quarantined || c.invalidGuid) {
        std::snprintf(buf, sizeof buf, "%u profiles received by the host, %u announced (%u quarantined, %u invalid)",
                      received, c.arrived, c.quarantined, c.invalidGuid);
        *why = buf;
        return Judged::Fail;
    }
    if (e.profile && c.stored == 0) {
        *why = "no profile stored yet";
        return Judged::Wait;
    }
    if (c.birthWatched != e.births || c.birthReel != 0) {
        std::snprintf(buf, sizeof buf, "%u accepted births of the first trowel's key (%u reel ejects), %u expected",
                      c.birthWatched, c.birthReel, e.births);
        *why = buf;
        return Judged::Fail;
    }
    if (c.departed != 0) {
        *why = "a departure was announced while the client stood";
        return Judged::Fail;
    }
    if (idx == 0) {
        c.watchKey = c.key[kHold];
        UE_LOGI("%s the first trowel's key is '%ls'", kTag, c.watchKey.c_str());
    } else if (idx == 2 && c.key[kHold] != c.watchKey) {
        *why = "the retake's judged destroy names another key than the first take's";
        return Judged::Fail;
    }
    std::snprintf(buf, sizeof buf, "pairs pocket %u use %u hold %u, births %u, profiles %u (%u stored), world %u", c.before[kPocket],
                  c.before[kUse], c.before[kHold], c.birthWatched, c.arrived, c.stored, c.worldChanged);
    *why = buf;
    return Judged::Pass;
}

// The name of the first borrowed row a table lacked: Install says INVALID with it, and the placeholder below never runs.
const char* g_missingRow = nullptr;

// A row borrowed from another phase's table, by its lookup's answer.
Row Borrowed(const Row* found, const char* name) {
    if (found) return *found;
    if (!g_missingRow) g_missingRow = name;
    return Row{"(missing row)", nullptr, nullptr, Verb::Hold, Ends::Hand, nullptr};
}

}  // namespace

// HOST: the copy the client's drop put into the world, which the retake's row takes as its target.
void* SeamsDroppedActor() { return SD::Get().birthActor.Get(); }

const Phase& Seams() {
    static const Row kRows[] = {
        {"take A",  kFixerPath, kFixerLeaf, Verb::Hold,   Ends::Hand,      nullptr},
        {"drop A",  nullptr,    kFixerLeaf, Verb::Drop,   Ends::Dropped,   nullptr, Target::Client, false, false, &MakeHeld},
        {"retake A", kFixerPath, kFixerLeaf, Verb::Hold,  Ends::Hand,      nullptr, Target::Dropped},
        {"pocket B", kFixerPath, kFixerLeaf, Verb::Pocket, Ends::Inventory, nullptr},
        Borrowed(HonestRow("eat last use"), "eat last use"),
        Borrowed(SnackRow("last chips"), "last chips"),
    };
    static const Phase p{.name = "seams", .rows = kRows, .count = sizeof(kRows) / sizeof(kRows[0]), .judge = &JudgeSeams,
                         .finale = &SeamsFinale};
    return p;
}

const char* SeamsMissingRow() {
    Seams();   // the borrowed rows are looked up by its first call
    return g_missingRow;
}

}  // namespace coop::dev::prop_act_drill::detail
