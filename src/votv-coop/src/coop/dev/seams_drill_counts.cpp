// coop/dev/seams_drill_counts.cpp -- the seams drill's five subscribers and the counts they keep. See coop/dev/seams_drill.h.
// A subscriber only counts and reads what its announce carries; every contract the announce states (the pair, the live actor,
// the key, the slot) is checked here and a break is a fault the judge fails on.

#include "coop/dev/seams_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/items/player_inventory_sync.h"
#include "coop/player/player_profile_store.h"
#include "coop/props/prop_drop_intent.h"
#include "coop/props/remote_prop.h"
#include "coop/session/net_pump.h"

#include "ue_wrap/core/log.h"

namespace coop::dev::seams_drill {
namespace {

namespace PS = coop::player_profile_store;
namespace RP = coop::remote_prop;
using coop::net::PropActFamily;

constexpr const char* kTag = "[SEAMS-DRILL]";
constexpr int kClientSlot = 1;

Counts g_counts;

void Fault(const char* what) {
    if (g_counts.faults++ == 0) g_counts.firstFault = what;
    UE_LOGW("%s announce fault: %s", kTag, what);
}

int FamilyIndex(PropActFamily f) {
    switch (f) {
    case PropActFamily::Pocket: return 0;
    case PropActFamily::Use:    return 1;
    case PropActFamily::Hold:   return 2;
    default:                    return -1;
    }
}

bool HasKey(const std::wstring& key) { return !key.empty() && key != L"None"; }

void OnJudgedDestroy(int slot, PropActFamily family, coop::element::ElementId eid, void* actor, const std::wstring& key,
                     bool destroyed, RP::JudgedPhase phase) {
    Counts& c = g_counts;
    const int i = FamilyIndex(family);
    if (i < 0) {
        ++c.otherFamily;
        return;
    }
    if (slot != kClientSlot) Fault("a judged destroy for a slot other than the client's");
    if (phase == RP::JudgedPhase::Before) {
        if (c.open) Fault("a Before while the pair before it has no After");
        c.open = true;
        c.openFamily = i;
        c.openEid = eid;
        ++c.before[i];
        if (!actor) Fault("a Before with no live actor");
        if (!HasKey(key)) Fault("a Before with no key");
        c.key[i] = key;
        UE_LOGI("%s judged destroy BEFORE family %d eid %u", kTag, static_cast<int>(family), static_cast<unsigned>(eid));
        return;
    }
    if (!c.open || c.openFamily != i || c.openEid != eid) Fault("an After that is not its Before's");
    c.open = false;
    ++c.after[i];
    if (actor) Fault("an After with an actor");
    if (key != c.key[i]) Fault("an After whose key is not its Before's");
    if (destroyed) ++c.destroyed[i];
    UE_LOGI("%s judged destroy AFTER family %d eid %u destroyed=%d", kTag, static_cast<int>(family),
            static_cast<unsigned>(eid), destroyed ? 1 : 0);
}

void OnProfileArrived(uint8_t slot, const std::string& guid, PS::PutOutcome outcome, const std::vector<uint8_t>& blob) {
    Counts& c = g_counts;
    ++c.arrived;
    switch (outcome) {
    case PS::PutOutcome::Stored:      ++c.stored; break;
    case PS::PutOutcome::Same:        ++c.same; break;
    case PS::PutOutcome::Quarantined: ++c.quarantined; break;
    case PS::PutOutcome::InvalidGuid: ++c.invalidGuid; break;
    }
    if (slot != kClientSlot) Fault("a profile from a slot other than the client's");
    if (guid.empty()) Fault("a profile with no GUID");
    if (blob.empty()) Fault("a profile with no bytes");
    c.lastArrivalSlot = slot;
    c.lastArrivalGuid = guid;
    UE_LOGI("%s profile arrived slot %u outcome %d bytes %zu", kTag, static_cast<unsigned>(slot), static_cast<int>(outcome),
            blob.size());
}

void OnWorldChanged(uint32_t serial) {
    ++g_counts.worldChanged;
    g_counts.lastSerial = serial;
    UE_LOGI("%s world changed: serial %u", kTag, static_cast<unsigned>(serial));
}

void OnBirthAccepted(uint8_t slot, coop::prop_drop_intent::BirthSource source, const std::wstring& key,
                     const std::wstring& cls, void* actor) {
    Counts& c = g_counts;
    if (!actor) Fault("a birth with no actor");
    if (source == coop::prop_drop_intent::BirthSource::ReelEject) {
        ++c.birthReel;
    } else if (slot == kClientSlot && HasKey(c.watchKey) && key == c.watchKey) {
        ++c.birthWatched;
        c.birthActor.Set(actor);
    } else {
        ++c.birthOther;
    }
    UE_LOGI("%s birth accepted: slot %u source %d key '%ls' class '%ls'", kTag, static_cast<unsigned>(slot),
            static_cast<int>(source), key.c_str(), cls.c_str());
}

void OnSlotDeparted(int slot, const std::string& guid) {
    Counts& c = g_counts;
    ++c.departed;
    c.lastDepartedSlot = slot;
    c.lastDepartedGuid = guid;
    if (guid.empty()) Fault("a departure with no GUID");
    UE_LOGI("%s slot departed: slot %d", kTag, slot);
}

}  // namespace

Counts& Get() { return g_counts; }

bool SecondLife() {
    static const bool second = coop::config::ReadEnv("VOTVCOOP_SEAMS_DRILL_REJOIN") == "1";
    return second;
}

void Subscribe() {
    if (!coop::config::ResolveFlag(coop::config_registry::rows::seams_drill)) return;
    const bool ok = RP::SubscribeJudgedDestroy(&OnJudgedDestroy) &&
                    coop::player_inventory_sync::SubscribeProfileArrived(&OnProfileArrived) &&
                    PS::SubscribeWorldChanged(&OnWorldChanged) &&
                    coop::prop_drop_intent::SubscribeBirthAccepted(&OnBirthAccepted) &&
                    coop::net_pump::SubscribeSlotDeparted(&OnSlotDeparted);
    UE_LOGI("%s armed: the five subscribers are %s", kTag, ok ? "in" : "NOT all in (a table was full)");
}

}  // namespace coop::dev::seams_drill
