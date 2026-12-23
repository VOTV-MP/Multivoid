// coop/dev/container_intent_drill_put_zip.cpp -- the put arm putzip's own terms, the HOST's. It runs as a record put
// (container_intent_drill_put*.cpp): the client pockets a zip drive as born, which holds more read-writes than a plain
// floppy's class default, and puts it into the shared backpack. The arm passes when the host grants the put and its
// backpack holds a record of the drive's class with those read-writes. The red disc_bound_base bounds every disc by the
// plain floppy's default, so the host refuses the put.

#include "container_intent_drill_put.h"

#include "coop/props/container_act_host.h"
#include "coop/props/container_contents_io.h"
#include "coop/session/rig_verdict.h"

#include "ue_wrap/actors/container_inventory.h"
#include "ue_wrap/actors/floppy_disc.h"
#include "ue_wrap/actors/save_record.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"

#include <cstdint>
#include <cstdio>
#include <vector>

namespace coop::dev::container_intent_drill::detail {
namespace {

namespace AH = coop::props::container_act_host;
namespace FD = ue_wrap::floppy_disc;
namespace RV = coop::rig_verdict;

constexpr const char* kTag = "container-intent";

int32_t g_born = -1;   // the read-writes the zip drive was spawned with

// The arm's FAIL on the rig's verdict line and the drill's own.
void ZipFail(const char* why) {
    RV::Say(kTag, RV::Outcome::Fail, "%s", why);
    Fail("%s", why);
}

}  // namespace

bool PutZipNoteBorn(void* item) {
    FD::DiscContent content;
    void* const base = ue_wrap::object_index::ClassByName(L"prop_floppyDisc_C");
    int32_t plain = -1;
    if (!FD::ReadDiscContent(item, content) || !base || !FD::ReadDefaultReadWrites(base, plain)) {
        PutInvalid("the zip drive's read-writes or the plain floppy's default did not read (born %d, plain %d)",
                   content.readWrites, plain);
        return false;
    }
    if (content.readWrites <= plain) {
        PutInvalid("the zip drive was born with %d read-writes, not above the plain floppy's %d: both bounds pass it",
                   content.readWrites, plain);
        return false;
    }
    g_born = content.readWrites;
    UE_LOGI("[CI-DRILL] host %s: the zip drive is born with %d read-writes, a plain floppy's default is %d", ArmName(),
            g_born, plain);
    return true;
}

void PutZipRefused() {
    char why[200];
    std::snprintf(why, sizeof(why), "the client's put of the zip drive was not granted: the host's put_bad_leaf=%u "
                  "(a disc record past its bound), born with %d read-writes", AH::TallyOf(AH::Tally::PutBadLeaf), g_born);
    ZipFail(why);
}

bool PutZipJudge(void* target) {
    void* const inv = ue_wrap::container_inventory::InventoryOf(target);
    std::vector<ue_wrap::save_record::SaveRecord> recs;
    if (!inv || !coop::props::container_contents_io::ReadRecords(inv, recs, /*neuterNested=*/false)) {
        ZipFail("the target's records do not read after the put");
        return false;
    }
    int32_t held = -1;
    for (const auto& r : recs)
        if (r.className == kZipClass && !r.ints.empty() && !r.ints[0].empty()) held = r.ints[0][0];
    UE_LOGI("[CI-DRILL] host %s: the target's record of %ls holds %d read-writes, born %d", ArmName(), kZipClass, held, g_born);
    if (held != g_born) {
        char why[160];
        std::snprintf(why, sizeof(why), "the target holds no zip drive record with %d read-writes (read %d)", g_born, held);
        ZipFail(why);
        return false;
    }
    return true;
}

void PutZipPass() { RV::Say(kTag, RV::Outcome::Pass, "the host holds the zip drive's record with its %d read-writes", g_born); }

void PutZipReset() { g_born = -1; }

}  // namespace coop::dev::container_intent_drill::detail
