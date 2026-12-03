// harness/autotest/autotest_spill_load.cpp -- TEST-ONLY: the spill drill's class-load leg, the rejoin step's last word.
// The rejoin's save carries every decal the host holds, so the classes of the replay are loaded in the rejoined process before
// a word names them. The lane's own load from its table (spill_decal_class) is needed only by a word of a class the host
// laid after the save was cut. So the host wipes the wine decals while the client is away (ClassLoadPrepare), and once the
// rejoined client is world-ready and its replay checked, the client says the wine class is not loaded in its process
// (ClassLoadClient); the host then lays a wine through the game's own spawn path (ClassLoadHost: an opened bottle on its head,
// as the drill's step C does), and the client must make every decal of it, the class loaded from the lane's table. Red arm:
// spill_class_load_off. The leg ends on the client's word event for the class (made or refused); a bound only says INVALID.

#include "autotest_spill_detail.h"   // co-located private header (src tree, not include/)

#include "harness/autotest/peer_signal.h"

#include "coop/session/rig_verdict.h"
#include "coop/world/spill_sync.h"
#include "coop/world/spill_word_match.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"

#include <string>
#include <vector>

namespace harness::autotest::spill_drill {
namespace {

namespace PS = harness::autotest::peer_signal;
namespace RV = coop::rig_verdict;
using PS::AwaitText;
using PS::Mark;

constexpr const wchar_t* kLoadClass = L"grime_wine_C";   // laid by step C only: the host can leave its world without one

std::string Name() { return Narrow(kLoadClass); }

}  // namespace

void ClassLoadPrepare() {
    size_t wiped = 0;
    OnGameThread([&] {
        for (void* d : Decals(kLoadClass)) {
            Clean(d, 100000.f, nullptr);   // past its dirt, the decal's own clean ends it
            ++wiped;
        }
    });
    const bool none = WaitFor([] { return Decals(kLoadClass).empty(); }, 10);
    UE_LOGI("spill-drill: the host wiped %zu %hs decal(s) while the client was away: %hs", wiped, Name().c_str(),
            none ? "none stand" : "some still stand");
}

bool ClassLoadHost() {
    // The rejoined client says lc_ready only as its last step; any earlier verdict of its (a failed check, an INVALID) comes as
    // rejoin_done. That word ends this wait: the host lays no wine, and the caller reads it and judges.
    std::string ready;
    if (!PS::WaitFor("the rejoined client's lc_ready or rejoin_done", 150,
                     [&] { std::string word; return PS::Peek("lc_ready", ready) || PS::Peek("rejoin_done", word); }))
        return false;
    if (ready.empty()) return true;
    if (ready.rfind("INVALID", 0) == 0) {
        RV::Say("spill-drill", RV::Outcome::Invalid, "the rejoined client: %s", ready.c_str());
        return false;
    }
    size_t standing = 0;
    OnGameThread([&] { standing = Decals(kLoadClass).size(); });
    if (standing != 0) {
        Mark("lc_rows", "ABORT");
        RV::Say("spill-drill", RV::Outcome::Invalid, "%zu %s decal(s) stand on the host: the class is not absent from its world",
                standing, Name().c_str());
        return false;
    }
    const auto laid = Pour(kWinePath, kLoadClass, 240.f, true, false, "an opened wine on its head, for the class load");
    std::string rows;
    OnGameThread([&] { rows = Rows(laid); });
    if (laid.empty() || rows.empty()) {
        Mark("lc_rows", "ABORT");
        RV::Say("spill-drill", RV::Outcome::Invalid, "the host's opened wine left no %s decal", Name().c_str());
        return false;
    }
    UE_LOGI("spill-drill: the host laid %zu %hs decal(s), a class no decal of stood in its world", laid.size(), Name().c_str());
    Mark("lc_rows", rows);
    return true;
}

bool ClassLoadClient() {
    bool held = false;
    uint32_t made0 = 0, refused0 = 0;
    OnGameThread([&] {
        ue_wrap::object_index::DrainAll();   // a class the game loaded is in the index only after a drain
        held = ue_wrap::object_index::ClassByName(kLoadClass) != nullptr;
        made0 = coop::spill_sync::WordsMade(kLoadClass);
        refused0 = coop::spill_sync::Blood().refused_all;
    });
    if (held) {
        const std::string why = "INVALID the rejoined client already held the class " + Name() + ": the host's word did not need the lane's load";
        Mark("lc_ready", why);
        RejoinSays(why);
        return false;
    }
    Mark("lc_ready", "ABSENT");
    std::string text;
    if (!AwaitText("lc_rows", text, 120) || text == "ABORT") return false;
    const auto rows = ParseRows(text);
    // Each word of the host's pour is made here or refused, and the lane counts which: the event the decals are read at.
    if (!WaitFor([&] {
            return (coop::spill_sync::WordsMade(kLoadClass) - made0) + (coop::spill_sync::Blood().refused_all - refused0) >= rows.size();
        }, 60)) {
        RejoinSays("INVALID the lane met no word of the host's " + Name() + " within 60 s");
        return false;
    }
    OnGameThread([&] {
        const uint32_t refused = coop::spill_sync::Blood().refused_all - refused0;
        UE_LOGI("spill-drill: the rejoined client's lane made %u and refused %u of the host's %zu %hs words",
                coop::spill_sync::WordsMade(kLoadClass) - made0, refused, rows.size(), Name().c_str());
        Check(refused == 0, "the rejoined client's lane refused no word of a class it had not met");
        Check(coop::spill_sync::LoadedFromTable(kLoadClass), "the lane loaded the class from its table");
        Check(AllHere(rows), "every decal of the host's pour of that class lies here at its place");
        LogOff("rejoin load", rows);
    });
    return true;
}

}  // namespace harness::autotest::spill_drill
