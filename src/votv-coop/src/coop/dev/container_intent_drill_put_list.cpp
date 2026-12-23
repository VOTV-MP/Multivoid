// coop/dev/container_intent_drill_put_list.cpp -- the put arm putlist's own terms, both halves. It runs as a record put
// (container_intent_drill_put*.cpp): the client pockets a plain drive and then a zip drive, asks to put the zip drive,
// and while that ask's replay is parked takes the plain drive out of its own inventory, so the asked record sits one
// index lower. The arm passes when the host's backpack holds exactly the asked record and the client lost exactly that
// one. The red container_act_no_reselect leaves the selection where it was, so the put is aborted.

#include "container_intent_drill_put.h"
#include "container_route_drill_detail.h"
#include "drive_drill_verbs.h"

#include "coop/props/container_contents_io.h"
#include "coop/session/rig_verdict.h"

#include "ue_wrap/actors/container_inventory.h"
#include "ue_wrap/actors/inventory.h"
#include "ue_wrap/actors/save_record.h"
#include "ue_wrap/core/log.h"

#include <cstdint>
#include <cstdio>
#include <string>
#include <utility>
#include <vector>

namespace coop::dev::container_intent_drill::detail {
namespace {

namespace AR = coop::props::container_act_request;
namespace DV = coop::dev::drive_drill_verbs;
namespace RD = coop::dev::container_route_drill::detail;
namespace RV = coop::rig_verdict;
namespace SR = ue_wrap::save_record;

constexpr const char* kTag = "container-intent";

using Entry = std::pair<std::wstring, std::wstring>;   // a record's class and key

std::wstring       g_askedKey;   // the client's: the key of the record it asked to put
std::vector<Entry> g_kept;       // and what its inventory held once the record ahead had left
std::wstring       g_hostKey;    // the host's: the key of the zip drive it spawned

void ListFail(const char* why) {
    RV::Say(kTag, RV::Outcome::Fail, "%s", why);
    Fail("%s", why);
}

int IndexOf(const std::vector<SR::SaveRecord>& recs, const std::wstring& cls, const std::wstring& key) {
    for (size_t i = 0; i < recs.size(); ++i)
        if (recs[i].className == cls && recs[i].key == key) return static_cast<int>(i);
    return -1;
}

}  // namespace

bool PutListDrop(char* why, size_t whyLen) {
    ue_wrap::inventory::LivePersonalStore before;
    if (!ue_wrap::inventory::ReadLivePersonalStore(before)) {
        std::snprintf(why, whyLen, "the own inventory does not read under the parked replay");
        return false;
    }
    int asked = -1, ahead = -1;
    for (size_t i = before.records.size(); i-- > 0;) {
        const std::wstring& cls = before.records[i].className;
        if (asked < 0 && cls == kZipClass) asked = static_cast<int>(i);
        else if (asked >= 0 && ahead < 0 && cls == RD::kDriveClass) ahead = static_cast<int>(i);
    }
    if (asked < 0 || ahead < 0) {
        std::snprintf(why, whyLen, "the own inventory holds no %ls ahead of the asked %ls", RD::kDriveClass, kZipClass);
        return false;
    }
    g_askedKey = before.records[asked].key;
    ue_wrap::inventory::LivePersonalStore after;
    if (!DV::TakeOut(RD::kDriveClass, before.records[ahead].key) || !ue_wrap::inventory::ReadLivePersonalStore(after) ||
        after.records.size() + 1 != before.records.size() || IndexOf(after.records, kZipClass, g_askedKey) != asked - 1) {
        std::snprintf(why, whyLen, "the drive ahead of the asked record did not leave the own inventory (%zu -> %zu record(s))",
                      before.records.size(), after.records.size());
        return false;
    }
    g_kept.clear();
    for (const SR::SaveRecord& r : after.records) g_kept.emplace_back(r.className, r.key);
    UE_LOGI("[CI-DRILL] client %s: the record ahead left, the asked record moved from item %d to item %d of %zu", ArmName(),
            asked, asked - 1, after.records.size());
    return true;
}

// The client's end: the act done, and of what the inventory held when the replay was released only the asked record gone.
bool PutListClientJudge(const PutSettle& s) {
    ue_wrap::inventory::LivePersonalStore now;
    const bool read = ue_wrap::inventory::ReadLivePersonalStore(now);
    const bool askedGone = read && IndexOf(now.records, kZipClass, g_askedKey) < 0;
    size_t kept = 0;
    for (const Entry& e : g_kept)
        if (e.second != g_askedKey && read && IndexOf(now.records, e.first, e.second) >= 0) ++kept;
    const bool onlyAsked = askedGone && kept + 1 == g_kept.size() && now.records.size() == kept;
    if (s.p.outcome == AR::dev::PutOutcome::Done && onlyAsked && s.stray == 0) {
        PutPass(s.stray);
        return true;
    }
    PutFail("act -> %s (why: %s), the asked record %s, %zu of %zu other record(s) kept, own %zu -> %zu, stray %d",
            AR::dev::PutOutcomeName(s.p.outcome), AR::dev::LastWhy(), askedGone ? "gone" : "still held", kept,
            g_kept.empty() ? 0 : g_kept.size() - 1, g_kept.size(), now.records.size(), s.stray);
    return true;
}

bool PutListNoteAsked(void* item) {
    SR::SaveRecord rec;
    if (!SR::CaptureOwnRecord(item, rec) || rec.key.empty() || rec.key == L"None") {
        PutInvalid("the asked zip drive has no key to tell it by");
        return false;
    }
    g_hostKey = rec.key;
    return true;
}

void PutListRefused() { ListFail("the client's put of the asked record did not end as asked (its FAIL line says why)"); }

bool PutListHostJudge(void* target) {
    void* const inv = ue_wrap::container_inventory::InventoryOf(target);
    std::vector<SR::SaveRecord> recs;
    if (!inv || !coop::props::container_contents_io::ReadRecords(inv, recs, /*neuterNested=*/false)) {
        ListFail("the target's records do not read after the put");
        return false;
    }
    int zips = 0, drives = 0;
    for (const SR::SaveRecord& r : recs) {
        zips += r.className == kZipClass ? 1 : 0;
        drives += r.className == RD::kDriveClass ? 1 : 0;
    }
    const bool asked = IndexOf(recs, kZipClass, g_hostKey) >= 0;
    UE_LOGI("[CI-DRILL] host %s: the target holds %d %ls and %d %ls record(s), the asked one %s", ArmName(), zips, kZipClass,
            drives, RD::kDriveClass, asked ? "among them" : "missing");
    if (!asked || zips != 1 || drives != 0) {
        ListFail("the target does not hold exactly the asked record");
        return false;
    }
    RV::Say(kTag, RV::Outcome::Pass, "the host holds exactly the record the client asked to put, after the list moved");
    return true;
}

void PutListReset() {
    g_askedKey.clear();
    g_kept.clear();
    g_hostKey.clear();
}

}  // namespace coop::dev::container_intent_drill::detail
