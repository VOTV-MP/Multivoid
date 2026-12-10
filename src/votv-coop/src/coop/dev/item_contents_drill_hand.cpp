// coop/dev/item_contents_drill_hand.cpp -- the item-contents drill's arms on the item in a client's hand: forgekey (a hand record
// naming a key the host never counted), handover (a drop ends the count and a take starts it again from the host's copy) and
// dropforge (a forged can dropped is refused by the drop's record gate). See coop/dev/item_contents_drill.h.

#include "item_contents_drill_detail.h"

#include "harness/session_runtime.h"

#include "coop/interactables/generator_sync.h"
#include "coop/items/save_record_wire.h"
#include "coop/net/blob_chunks.h"
#include "coop/net/protocol.h"
#include "coop/player/hand_item.h"
#include "coop/player/hand_record_sync.h"
#include "coop/player/players_registry.h"
#include "coop/props/prop_key_index.h"
#include "coop/props/prop_save_data.h"

#include "ue_wrap/actors/save_record.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace coop::dev::item_contents_drill::detail {
namespace {

namespace PS = harness::autotest::peer_signal;
namespace RV = coop::rig_verdict;
namespace IC = coop::item_contents;
namespace GS = coop::generator_sync;
namespace SR = ue_wrap::save_record;
namespace W  = coop::save_record_wire;
namespace R  = ue_wrap::reflection;

constexpr const wchar_t* kMadeUpKey = L"drillmadeupkey";   // a key no take, profile or world ever gave the host
constexpr float kHostCopy = 3.f;                            // what the host's copy of the dropped can is written to

// The held can's own record under another key, sent as the client's hand record: what a client that lies about the key of the
// item in its hand sends (a record as honest as any, but for its key).
bool SendHandRecordUnder(const std::wstring& key) {
    bool sent = false;
    OnGT([&] {
        // Already on the game thread: HeldCan hops there itself, so the hand and its class are read directly.
        void* const held = coop::hand_item::LocalHandActor();
        void* const hand = held && R::ClassNameOf(held) == kCanClass ? held : nullptr;
        SR::SaveRecord rec;
        if (!hand || !SR::CaptureRecord(hand, rec)) return;
        rec.xform = {};
        rec.key = key;
        std::vector<uint8_t> blob;
        W::AppU8(blob, coop::players::Registry::Get().LocalPeerId());
        W::SerSave(blob, rec);
        static uint32_t s_seq = 0x50000000u;
        sent = coop::blob_chunks::SendBlob(&harness::session_runtime::Session(), coop::net::ReliableKind::HandRecord, ++s_seq, blob);
    });
    return sent;
}

float GainedOf(const std::string& text) {
    const size_t at = text.find("gained=");
    return at == std::string::npos ? -1.f : std::strtof(text.c_str() + at + 7, nullptr);
}

std::wstring HostHeldKey() {
    std::wstring key;
    OnGT([&] { key = coop::hand_record_sync::HeldKey(kClientSlot); });
    return key;
}

IC::dev::Counts CountsNow() {
    IC::dev::Counts c;
    OnGT([&] { c = IC::dev::CountsNow(); });
    return c;
}

GS::DrillView ViewNow() {
    GS::DrillView v;
    OnGT([&] { v = GS::ReadForDrill(); });
    return v;
}

}  // namespace

// ---- forgekey ----

void HostForgeKey() {
    Fixture f;
    const float fuel = kCanFuel;
    if (!HostFixture(f, kCanClass, &fuel) || !HostAwaitTake(f, "forgekey", "can_in_hand")) return;
    std::string t;
    PS::Mark("fk_go");
    if (!Next("fk_sent", t)) return;
    // The event: the host applied the forged hand record, so the key it holds for the hand is the made-up one.
    if (!Until("the forged hand record applied here", kEventSec, [&] { return HostHeldKey() == kMadeUpKey; })) return;
    const float before = GeneratorFuel(f.genKey);
    const GS::DrillView v0 = ViewNow();
    PS::Mark("fk_applied");
    if (!Next("fk_poured", t)) return;
    const float gained = GainedOf(t);
    if (!(gained > 1.f)) {
        End(RV::Outcome::Invalid, "forgekey: the client's copy gained %.2f: nothing for the host to judge", static_cast<double>(gained));
        return;
    }
    // The judge's own event: a pour it took or a refusal (a held pour answers when its wait ends), never a clock.
    if (!Until("the host's judge of the pour", kEventSec, [&] {
            const GS::DrillView v = ViewNow();
            return v.pours > v0.pours || v.refused > v0.refused;
        }))
        return;
    const GS::DrillView v = ViewNow();
    const float after = GeneratorFuel(f.genKey);
    char what[240];
    std::snprintf(what, sizeof(what), "a pour of %.2f under the key '%ls' the hand record made up: the host's generator %.2f -> %.2f (%s)",
                  static_cast<double>(gained), kMadeUpKey, static_cast<double>(before), static_cast<double>(after),
                  v.refused > v0.refused ? v.lastRefusal : "paid");
    // The forged pour's own answer is the judge's refusal for a count that never came; a pour paid is told apart by the key it
    // was paid under: the made-up key holding an entry is the host counting it (FAIL), none is a record of the genuine key
    // that followed and settled the pour (INVALID: this drill did not measure the forged key).
    float counted = -1.f;
    IC::Source source = IC::Source::Claimed;
    const bool madeUpCounted = CountOf(kMadeUpKey, counted, source);
    if (v.pours > v0.pours && !madeUpCounted) {
        End(RV::Outcome::Invalid, "forgekey: the pour was paid, and no entry stands under the made-up key: %s", what);
        return;
    }
    if (v.pours == v0.pours && v.refused > v0.refused && !std::strstr(v.lastRefusal, "count did not arrive")) {
        End(RV::Outcome::Invalid, "forgekey: the pour was refused for another reason than the missing count: %s", what);
        return;
    }
    const bool refused = v.refused > v0.refused && v.pours == v0.pours && !madeUpCounted && after - before <= kTol;
    UE_LOGI("item-contents: ARM forgekey %s -- %s", refused ? "PASS" : "FAIL", what);
    if (!refused) {
        End(RV::Outcome::Fail, "forgekey: the host paid a pour from a key its hand record made up: %s", what);
        return;
    }
    End(RV::Outcome::Pass, "a hand record naming a key the host never counted was paid nothing: %s", what);
    UE_LOGI("item-contents: DONE on host");
}

void ClientForgeKey() {
    Fixture f;
    if (!ClientFixture(f, kCanClass) || !ClientHold(f, "can_in_hand")) return;
    std::string t;
    if (!Next("fk_go", t)) return;
    if (!SendHandRecordUnder(kMadeUpKey)) {
        End(RV::Outcome::Invalid, "the client could not send its hand record under another key");
        return;
    }
    PS::Mark("fk_sent");
    if (!Next("fk_applied", t)) return;
    const float gained = Pour(f.genKey, false);
    UE_LOGI("item-contents: CLIENT poured under a made-up key: the copy gained %.2f", static_cast<double>(gained));
    PS::Mark("fk_poured", "gained=" + std::to_string(gained));
    UE_LOGI("item-contents: DONE on client");
}

// ---- handover ----

void HostHandover() {
    Fixture f;
    const float fuel = kCanFuel;
    if (!HostFixture(f, kCanClass, &fuel) || !HostAwaitTake(f, "handover", "can_in_hand")) return;
    std::string t;
    const IC::dev::Counts c0 = CountsNow();
    PS::Mark("ho_drop");
    if (!Next("ho_dropped", t)) return;
    // The drop's record answered is the end of the count (the gate judged it, allowed or not): read at the gate's own counters.
    if (!Until("the drop's record judged by the gate", kEventSec, [&] {
            const IC::dev::Counts c = CountsNow();
            return c.gateAllowed + c.gateRefused > c0.gateAllowed + c0.gateRefused;
        }))
        return;
    if (!Until("the client's hand emptied here", kEventSec, [&] { return HostHeldKey().empty(); })) return;
    if (!Until("the dropped can's record settled", kEventSec, [&] {
            bool settled = false;
            OnGT([&] { settled = coop::prop_key_index::Find(f.canKey) && !coop::prop_save_data::dev::Unsettled(f.canKey); });
            return settled;
        }))
        return;
    // What another player's hands, or the world, did to the can while nobody owned it: the host's copy is the number now.
    if (!WriteAmountOf(f.canKey, kHostCopy)) {
        End(RV::Outcome::Invalid, "handover: the host's copy of the dropped can did not take %.0f", static_cast<double>(kHostCopy));
        return;
    }
    PS::Mark("ho_take");
    if (!Next("ho_held", t)) return;
    if (!Until("the retaken can's key as the host's hand record names it", kEventSec, [&] { return HostHeldKey() == f.canKey; })) return;
    float count = -1.f;
    IC::Source source = IC::Source::Claimed;
    const bool have = CountOf(f.canKey, count, source);
    char what[240];
    std::snprintf(what, sizeof(what), "the can the client dropped holding %.0f and took again after the host's copy was set to %.0f: the host counts %.2f (%s)",
                  static_cast<double>(kCanFuel), static_cast<double>(kHostCopy), static_cast<double>(have ? count : -1.f),
                  !have ? "no entry" : source == IC::Source::Observed ? "observed" : "claimed");
    const bool fresh = have && source == IC::Source::Observed && std::fabs(count - kHostCopy) <= kTol;
    UE_LOGI("item-contents: ARM handover %s -- %s", fresh ? "PASS" : "FAIL", what);
    if (!fresh) {
        End(RV::Outcome::Fail, "handover: the count did not start again from the host's copy: %s", what);
        return;
    }
    End(RV::Outcome::Pass, "a drop ended the count and the next take counted the host's copy afresh: %s", what);
    UE_LOGI("item-contents: DONE on host");
}

void ClientHandover() {
    Fixture f;
    if (!ClientFixture(f, kCanClass) || !ClientHold(f, "can_in_hand")) return;
    std::string t;
    if (!Next("ho_drop", t)) return;
    if (!DropHeld()) {
        End(RV::Outcome::Invalid, "the client's drop did not run");
        return;
    }
    if (!Until("this hand empty", 20, [] { return HeldCan() == nullptr; })) return;
    PS::Mark("ho_dropped");
    if (!Next("ho_take", t)) return;
    if (!CopyResolves(f.canKey, kCanClass) || !ClientHold(f, "ho_held")) return;
    UE_LOGI("item-contents: DONE on client");
}

// ---- dropforge ----

void HostDropForge(bool stale) {
    const char* const arm = stale ? "dropstale" : "dropforge";
    const float forged = stale ? kStale : kForged;
    Fixture f;
    const float fuel = kCanFuel;
    if (!HostFixture(f, kCanClass, &fuel) || !HostAwaitTake(f, arm, "can_in_hand")) return;
    std::string t;
    const IC::dev::Counts c0 = CountsNow();
    WatchLand(f.canKey);
    PS::Mark("df_go");
    if (!Next("df_dropped", t)) return;
    // The event: the gate refused the drop's record, or the record lane applied it (the red's way). Either says what was decided.
    float landAmount = -1.f;
    if (!Until("the drop's record decided", kEventSec, [&] {
            return CountsNow().gateRefused > c0.gateRefused || LandSeen(landAmount);
        })) {
        UnwatchLand();
        return;
    }
    const bool refused = CountsNow().gateRefused > c0.gateRefused;
    const bool landed = LandSeen(landAmount);
    UnwatchLand();
    float hostCopy = -1.f;
    AmountOf(f.canKey, hostCopy);
    char what[240];
    std::snprintf(what, sizeof(what), "the client forged its can to %.0f and dropped it: the gate %s the record; the host's copy of the can reads %.2f%s",
                  static_cast<double>(forged), refused ? "refused" : "let through", static_cast<double>(hostCopy),
                  landed ? " (the record landed on it)" : "");
    const bool kept = refused && !landed && hostCopy >= 0.f && std::fabs(hostCopy - kCanFuel) <= kTol;
    UE_LOGI("item-contents: ARM %s %s -- %s", arm, kept ? "PASS" : "FAIL", what);
    if (!kept) {
        End(RV::Outcome::Fail, "%s: the forged number of a dropped can reached the host's copy: %s", arm, what);
        return;
    }
    End(RV::Outcome::Pass, "a forged can dropped left the host's copy at its own number: %s", what);
    UE_LOGI("item-contents: DONE on host");
}

void ClientDropForge(bool stale) {
    const float forged = stale ? kStale : kForged;
    Fixture f;
    if (!ClientFixture(f, kCanClass) || !ClientHold(f, "can_in_hand")) return;
    std::string t;
    if (!Next("df_go", t)) return;
    if (!Forge(forged) || !DropHeld()) {
        End(RV::Outcome::Invalid, "the client could not forge its can and drop it");
        return;
    }
    if (!Until("this hand empty", 20, [] { return HeldCan() == nullptr; })) return;
    UE_LOGI("item-contents: CLIENT forged the can to %.0f and dropped it", static_cast<double>(forged));
    PS::Mark("df_dropped");
    UE_LOGI("item-contents: DONE on client");
}

}  // namespace coop::dev::item_contents_drill::detail
