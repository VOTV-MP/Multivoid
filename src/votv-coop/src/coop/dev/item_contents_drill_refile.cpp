// coop/dev/item_contents_drill_refile.cpp -- the item-contents drill's refile and firstpour arms: the held can put away and taken out
// again by the game's own verbs (the held-item put-away of simulateDrop, then the player container's getObject for its record, found by key, and
// the hand's pickup of what comes out). refile: the key of the can must be the same before and after, and the forged can's pour is
// then paid from the host's count. firstpour: a can with a key the host never saw, written into the hold and poured at once, is held for
// the profile that claims it and then paid; the red hold_off refuses it.
// See coop/dev/item_contents_drill.h.

#include "item_contents_drill_detail.h"

#include "drive_drill_verbs.h"

#include "coop/dev/drill_hand.h"

#include "coop/net/net_clock.h"
#include "coop/player/hand_item.h"
#include "coop/player/hand_record_sync.h"
#include "coop/player/players_registry.h"
#include "coop/props/prop_act_request.h"
#include "coop/props/prop_key_index.h"

#include "ue_wrap/actors/inventory.h"
#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"

#include <string>

namespace coop::dev::item_contents_drill::detail {
namespace {

namespace PS = harness::autotest::peer_signal;
namespace RV = coop::rig_verdict;
namespace DV = coop::dev::drive_drill_verbs;
namespace IC = coop::item_contents;

std::wstring HostHeldKey() {
    std::wstring key;
    OnGT([&] { key = coop::hand_record_sync::HeldKey(kClientSlot); });
    return key;
}

// CLIENT: the can in the hand put away and taken out, each step the game's own. Sets the can's key as the hand held it before and
// as it holds it after. False with the drill ended: INVALID when a step did not run, FAIL when the key changed.
bool RefileHeldCan(std::wstring& before, std::wstring& after) {
    void* me = nullptr;
    int32_t records0 = -1;
    LogKeyPath("before the put-away");
    OnGT([&] {
        me = coop::players::Registry::Get().Local();
        void* const can = coop::hand_item::LocalHandActor();
        if (can) before = ue_wrap::prop::GetKeyString(can);
        records0 = ue_wrap::inventory::LivePersonalStoreCount();
    });
    if (!me || before.empty() || records0 < 0) {
        End(RV::Outcome::Invalid, "refile: the client's hand holds no keyed can to put away, or its inventory is unread");
        return false;
    }
    // The game's own put-away of the held item: simulateDrop spawns the hold's record and hands it to putObjectInventory2.
    const bool ran = PutAwayHeld();
    unsigned pending = 0;
    OnGT([&] { pending = coop::prop_act_request::dev::PendingId(); });
    UE_LOGI("item-contents: CLIENT simulateDrop (put-away) on the held can '%ls': ran=%d, ask pending=%u", before.c_str(), ran ? 1 : 0,
            pending);
    if (!ran) {
        End(RV::Outcome::Invalid, "refile: simulateDrop did not run for the held can '%ls'", before.c_str());
        return false;
    }
    if (pending != 0 && !Until("the put-away's ask answered", kEventSec, [] {
            bool settled = false;
            OnGT([&] { settled = coop::prop_act_request::dev::PendingId() == 0; });
            return settled;
        }))
        return false;
    // The event: a record joined the pockets. A put-away the game refused (no room) leaves the pockets as they were.
    if (!Until("a record in this inventory from the put-away", kEventSec, [&] {
            int32_t now = -1;
            OnGT([&] { now = ue_wrap::inventory::LivePersonalStoreCount(); });
            return now > records0;
        }))
        return false;
    LogKeyPath("after the put-away");
    bool keyed = false;
    OnGT([&] {
        ue_wrap::save_record::SaveRecord r;
        keyed = ue_wrap::inventory::ReadByKey(before, r);
    });
    if (!keyed) {
        End(RV::Outcome::Fail, "refile: the key changed across the put-away: no pocket record holds '%ls' (the key path lines name the pockets' keys)",
            before.c_str());
        return false;
    }
    if (!Until("this hand empty", kEventSec, [] { return HeldCan() == nullptr; })) return false;
    ue_wrap::CachedObjRef spawned;
    OnGT([&] { spawned.Set(DV::TakeOut(kCanClass, before)); });
    if (!spawned.Raw()) {
        End(RV::Outcome::Invalid, "refile: the player container's getObject returned no can for the record '%ls'", before.c_str());
        return false;
    }
    // The hand's pickup of what came out, asked again every kHoldRetryMs while the hand stays empty (ClientHold's shape).
    uint64_t lastAsk = 0;
    if (!Until("the can back in this hand", kEventSec, [&] {
            if (HeldCan()) return true;
            const uint64_t now = coop::net::NowMs();
            if (lastAsk == 0 || now - lastAsk >= kHoldRetryMs) {
                lastAsk = now;
                OnGT([&] {
                    void* p = spawned.Get();
                    if (!p) p = coop::prop_key_index::Find(before);
                    if (me && p) DV::Hold(me, p);
                });
            }
            return HeldCan() != nullptr;
        }))
        return false;
    OnGT([&] { after = ue_wrap::prop::GetKeyString(coop::hand_item::LocalHandActor()); });
    UE_LOGI("item-contents: CLIENT refile: the held can's key before '%ls', after '%ls'", before.c_str(), after.c_str());
    if (before != after) {
        End(RV::Outcome::Fail, "refile: the key changed across a refile ('%ls' -> '%ls')", before.c_str(), after.c_str());
        return false;
    }
    return true;
}

}  // namespace

// ---- refile ----

void HostRefile() {
    Fixture f;
    const float fuel = kCanFuel;
    if (!HostFixture(f, kCanClass, &fuel) || !HostAwaitTake(f, "refile", "can_in_hand")) return;
    std::string t;
    PS::Mark("rf_go");
    if (!Next("rf_held", t)) return;
    // The event: the host's hand record names the can's own key again, the count it stands on.
    if (!Until("the refiled can's key as the host's hand record names it", kEventSec, [&] { return HostHeldKey() == f.canKey; })) return;
    if (!HostJudgePour(f, "refile", "rf_pour", "rf_poured", true)) return;
    End(RV::Outcome::Pass, "a can put away and taken out kept its key, and its forged pour was paid from the host's count of %.0f",
        static_cast<double>(kCanFuel));
    UE_LOGI("item-contents: DONE on host");
}

void ClientRefile() {
    Fixture f;
    if (!ClientFixture(f, kCanClass) || !ClientHold(f, "can_in_hand")) return;
    std::string t;
    if (!Next("rf_go", t)) return;
    if (!Forge(kForged)) {
        End(RV::Outcome::Invalid, "the client could not forge the can in its hand");
        return;
    }
    std::wstring before, after;
    if (!RefileHeldCan(before, after)) return;
    PS::Mark("rf_held", Narrow(after));
    if (!Next("rf_pour", t)) return;
    const float gained = Pour(f.genKey, false);
    UE_LOGI("item-contents: CLIENT poured the refiled can: the copy gained %.2f", static_cast<double>(gained));
    PS::Mark("rf_poured", "gained=" + std::to_string(gained));
    UE_LOGI("item-contents: DONE on client");
}

// ---- firstpour ----

// The can the client writes into its own hold: a key the host's world and ledger never held (a craft result, a buy, a reward).
constexpr const wchar_t* kFreshKey = L"drillfirstpourcan";

void HostFirstPour() {
    Fixture f;
    if (!HostFixture(f, kCanClass, nullptr)) return;
    uint32_t waited0 = 0;
    OnGT([&] { waited0 = IC::dev::CountsNow().pending; });
    Fixture fresh = f;   // the count judged is the fresh key's
    fresh.canKey = kFreshKey;
    // The host's pay event decides (HostJudgePour); the profile that carries the key is what the held pour waits for.
    if (!HostJudgePour(fresh, "firstpour", "fp_go", "fp_poured", false)) return;
    uint32_t waited = 0;
    float count = -1.f;
    IC::Source source = IC::Source::Observed;
    OnGT([&] { waited = IC::dev::CountsNow().pending - waited0; });
    CountOf(kFreshKey, count, source);
    if (waited < 1) {
        End(RV::Outcome::Invalid, "firstpour: the profile arrived before the pour: it was paid with no wait for the count");
        return;
    }
    if (source != IC::Source::Claimed) {
        End(RV::Outcome::Invalid, "firstpour: the count of the fresh key did not come from the profile's claim");
        return;
    }
    End(RV::Outcome::Pass, "a pour of a can the host had never seen was held for the profile that claimed it (%u pour waited) and paid %.0f",
        waited, static_cast<double>(kCanFuel));
    UE_LOGI("item-contents: DONE on host");
}

void ClientFirstPour() {
    Fixture f;
    if (!ClientFixture(f, kCanClass)) return;
    std::string t;
    if (!Next("fp_go", t)) return;
    // The can is written into the hold with a fresh key and 10, and poured at once: before this peer's next profile can carry it.
    const float amount = kCanFuel;
    bool written = false;
    OnGT([&] { written = coop::dev::drill_hand::TakeIntoHandNow(L"gascan", kCanClass, &amount, kFreshKey); });
    if (!written || !Until("the written can in this hand", kEventSec, [] { return HeldCan() != nullptr; })) {
        if (!written) End(RV::Outcome::Invalid, "the client could not write a can with a fresh key into its hand");
        return;
    }
    const float gained = Pour(f.genKey, false);
    UE_LOGI("item-contents: CLIENT poured the written can at once: the copy gained %.2f", static_cast<double>(gained));
    PS::Mark("fp_poured", "gained=" + std::to_string(gained));
    UE_LOGI("item-contents: DONE on client");
}

}  // namespace coop::dev::item_contents_drill::detail
