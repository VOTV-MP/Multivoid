// coop/dev/item_contents_drill_common.cpp -- what both peers of the item-contents drill share; see item_contents_drill_detail.h.

#include "item_contents_drill_detail.h"

#include "harness/autotest.h"  // IsClientRole
#include "harness/autotest/meet.h"
#include "harness/session_runtime.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/director/aimed_grab.h"
#include "coop/interactables/generator_sync.h"
#include "coop/items/inventory_wire.h"
#include "coop/items/item_contents.h"
#include "coop/items/player_inventory_sync.h"
#include "coop/net/net_clock.h"
#include "coop/player/hand_item.h"
#include "coop/player/hand_record_sync.h"
#include "coop/player/player_profile_store.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/player/roster_ledger.h"
#include "coop/props/prop_key_index.h"
#include "coop/props/prop_save_data.h"
#include "coop/session/net_pump.h"

#include "ue_wrap/actors/gas_can.h"
#include "ue_wrap/actors/generator_portable.h"
#include "ue_wrap/actors/item_spawn.h"
#include "ue_wrap/actors/prop.h"
#include "ue_wrap/actors/inventory.h"
#include "ue_wrap/actors/save_record.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_mainplayer.h"

#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <sstream>
#include <utility>
#include <vector>

namespace coop::dev::item_contents_drill::detail {

namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace G  = ue_wrap::generator_portable;
namespace GC = ue_wrap::gas_can;
namespace PS = harness::autotest::peer_signal;
namespace RV = coop::rig_verdict;
namespace IC = coop::item_contents;
namespace GS = coop::generator_sync;

Arm ArmNow() {
    const std::string arm = coop::config::ResolveEnum(::coop::config_registry::rows::item_contents_drill);
    if (arm == "join") return Arm::Join;
    if (arm == "amend") return Arm::Amend;
    if (arm == "carried") return Arm::Carried;
    if (arm == "forgekey") return Arm::ForgeKey;
    if (arm == "handover") return Arm::Handover;
    if (arm == "dropforge") return Arm::DropForge;
    if (arm == "dropstale") return Arm::DropStale;
    if (arm == "squat") return Arm::Squat;
    if (arm == "firstjoin") return Arm::FirstJoin;
    if (arm == "refile") return Arm::Refile;
    if (arm == "firstpour") return Arm::FirstPour;
    return Arm::Held;
}

std::wstring Widen(const std::string& s) { return std::wstring(s.begin(), s.end()); }
std::string Narrow(const std::wstring& w) {
    std::string s;
    for (const wchar_t c : w) s.push_back(static_cast<char>(c));   // a prop key is ASCII
    return s;
}

void End(RV::Outcome outcome, const char* fmt, ...) {
    char what[400];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(what, sizeof(what), fmt, ap);
    va_end(ap);
    PS::Mark("end");
    RV::Say(kTag, outcome, "%s", what);
}

bool Next(const char* name, std::string& out, int seconds) {
    std::string ended;
    PS::WaitFor(name, seconds, [&] { return PS::Peek(name, out) || PS::Peek("end", ended); }, false);
    if (PS::Peek(name, out)) return true;
    if (!PS::Peek("end", ended)) End(RV::Outcome::Invalid, "no '%s' from the other peer in %d s", name, seconds);
    return false;
}

bool HostPuppetUp() {
    return Until("the announced world", kJoinSec, [] {
               bool ready = false;
               OnGT([&] { ready = coop::net_pump::HasAnnouncedWorldReady(); });
               return ready;
           }) &&
           Until("the host's puppet", 60, [] {
               bool have = false;
               OnGT([&] {
                   coop::RemotePlayer* p = coop::players::Registry::Get().Puppet(0);
                   have = p && p->valid();
               });
               return have;
           });
}

bool CopyResolves(const std::wstring& key, const wchar_t* cls) {
    return Until("the prop the host named", 120, [&] {
        bool found = false;
        OnGT([&] {
            void* p = coop::prop_key_index::Find(key);
            found = p && R::IsLive(p) && R::ClassNameOf(p) == cls;
        });
        return found;
    });
}

std::string GuidOfClient() {
    std::string guid;
    OnGT([&] { guid = coop::roster_ledger::Get(kClientSlot).guid; });
    // The ledger empties the slot the moment the client leaves ("ledger: slot 1 emptied"), and the store and the count are keyed
    // by the GUID the client had: the last one read stands until the slot names another.
    static std::string s_last;
    if (guid.empty()) return s_last;
    s_last = guid;
    return guid;
}

float GeneratorFuel(const std::wstring& key) {
    float fuel = -1.f;
    OnGT([&] {
        void* g = coop::prop_key_index::Find(key);
        bool active = false;
        if (!G::IsGenerator(g) || !G::Read(g, fuel, active)) fuel = -1.f;
    });
    return fuel;
}

bool CountOf(const std::wstring& key, float& value, IC::Source& source) {
    const std::string guid = GuidOfClient();
    bool have = false;
    OnGT([&] { have = IC::dev::EntryOf(guid, key, value, source); });
    return have;
}

namespace {
// The client's newest profile as the host's store took it (what Put stored, before the amender touches a byte): kept by the
// arrival seam, read on the game thread.
std::vector<uint8_t> g_rawBlob;
std::string g_rawGuid;

void OnRawProfile(uint8_t, const std::string& guid, coop::player_profile_store::PutOutcome outcome, const std::vector<uint8_t>& blob) {
    if (outcome != coop::player_profile_store::PutOutcome::Stored && outcome != coop::player_profile_store::PutOutcome::Same) return;
    g_rawGuid = guid;
    g_rawBlob = blob;
    // The key path: the gas can records of the profile as it arrived (the hand's hold and the pockets), said when they change.
    coop::player_profile::Profile p;
    if (!coop::inventory_wire::Deserialize(blob, p)) return;
    std::string cans;
    char amount[32];
    const auto note = [&](const char* where, const ue_wrap::save_record::SaveRecord& r) {
        if (r.className.find(L"gascan") == std::wstring::npos) return;
        std::snprintf(amount, sizeof(amount), "%.1f", r.floats.size() > 1 && !r.floats[1].empty() ? static_cast<double>(r.floats[1][0]) : -1.0);
        cans += std::string(where) + " '" + Narrow(r.key) + "' " + amount + "; ";
    };
    for (const auto& r : p.items.inventory) note("inventory", r);
    for (const auto& h : p.items.hold) note("hold", h.data);
    static std::string s_last;
    if (cans == s_last) return;
    s_last = cans;
    UE_LOGI("item-contents: [key path] the client's profile as it arrived: %s", cans.empty() ? "(no gas can)" : cans.c_str());
}
}  // namespace

bool WatchRawProfiles() {
    bool ok = false;
    OnGT([&] { ok = coop::player_inventory_sync::SubscribeProfileArrived(&OnRawProfile); });
    return ok;
}

bool StoredAmount(const std::wstring& key, float& amount, bool& roundTrips, const char** why, bool* rawSeen) {
    static std::string s_why;
    static std::string s_said;
    // Names the failure, and logs it when it differs from the one before (the callers poll).
    const auto fail = [&](std::string text) {
        s_why = std::move(text);
        if (why) *why = s_why.c_str();
        if (s_said != s_why) {
            s_said = s_why;
            UE_LOGI("item-contents: StoredAmount('%ls'): %s", key.c_str(), s_why.c_str());
        }
        return false;
    };
    std::vector<uint8_t> blob, raw;
    coop::player_profile_store::Found got = coop::player_profile_store::Found::Absent;
    const std::string guid = GuidOfClient();
    OnGT([&] {
        got = coop::player_profile_store::Get(guid, blob);
        if (g_rawGuid == guid) raw = g_rawBlob;
    });
    // The round-trip check runs on the bytes the client sent and the store kept: Get's output is amended already, and an amended
    // blob round-trips whether or not the rewrite touches only what it means to. It never gates the amount read below.
    if (rawSeen) *rawSeen = !raw.empty();
    roundTrips = raw.empty() ? true : IC::dev::AmendRoundTrips(raw, nullptr);
    if (!raw.empty() && !roundTrips) {
        const char* cause = "";
        IC::dev::AmendRoundTrips(raw, &cause);
        if (why) *why = cause;
    }
    if (got != coop::player_profile_store::Found::Yes)
        return fail("the store's Get did not find the client's profile (Found " + std::to_string(static_cast<int>(got)) + ")");
    coop::player_profile::Profile p;
    if (!coop::inventory_wire::Deserialize(blob, p)) return fail("the stored blob did not deserialize");
    std::string seen;
    const auto look = [&](const ue_wrap::save_record::SaveRecord& r) {
        if (r.className.find(L"gascan") != std::wstring::npos) seen += Narrow(r.key) + " ";
        if (r.key == key && r.floats.size() > 1 && !r.floats[1].empty()) {
            amount = r.floats[1][0];
            return true;
        }
        return false;
    };
    for (const auto& r : p.items.inventory)
        if (look(r)) return true;
    for (const auto& h : p.items.hold)
        if (look(h.data)) return true;
    return fail("no record in the stored profile holds the key; its gas can keys: " + (seen.empty() ? std::string("(none)") : seen));
}

bool AmountOf(const std::wstring& key, float& amount) {
    bool read = false;
    OnGT([&] {
        void* p = coop::prop_key_index::Find(key);
        read = p && GC::ReadAmount(p, amount);
    });
    return read;
}

bool WriteAmountOf(const std::wstring& key, float amount) {
    bool wrote = false;
    OnGT([&] {
        void* p = coop::prop_key_index::Find(key);
        float back = -1.f;
        wrote = p && GC::WriteAmount(p, amount) && GC::ReadAmount(p, back) && std::fabs(back - amount) < 0.01f;
    });
    return wrote;
}

// ---- the land of a record ----

namespace {
std::wstring g_watchKey;
bool g_landed = false;
float g_landAmount = -1.f;

void OnLand(void* actor, const std::wstring& key) {
    if (g_landed || g_watchKey.empty() || key != g_watchKey) return;
    g_landed = true;
    if (!GC::ReadAmount(actor, g_landAmount)) g_landAmount = -1.f;
}
}  // namespace

void WatchLand(const std::wstring& key) {
    OnGT([&] {
        g_watchKey = key;
        g_landed = false;
        g_landAmount = -1.f;
        coop::prop_save_data::dev::SetLandObserver(&OnLand);
    });
}

bool LandSeen(float& amountAtLand) {
    bool seen = false;
    OnGT([&] {
        seen = g_landed;
        amountAtLand = g_landAmount;
    });
    return seen;
}

void UnwatchLand() {
    OnGT([] {
        coop::prop_save_data::dev::SetLandObserver(nullptr);
        g_watchKey.clear();
    });
}
// ---- the fixture ----

std::wstring SpawnBeside(const wchar_t* cls, float aheadCm, float upCm, ue_wrap::FVector& rest, const float* amount) {
    ue_wrap::CachedObjRef actor;
    OnGT([&] {
        coop::RemotePlayer* p = coop::players::Registry::Get().Puppet(kClientSlot);
        void* who = p && p->valid() ? p->GetActor() : nullptr;
        ue_wrap::FVector at{};
        if (!who || !E::TryGetActorLocation(who, at)) return;
        const ue_wrap::FVector f = E::GetActorForwardVector(who);
        actor.Set(ue_wrap::item_spawn::Spawn(cls, {at.X + f.X * aheadCm, at.Y + f.Y * aheadCm, at.Z + upCm}));
    });
    if (!actor.Raw()) return {};
    std::wstring key;
    PS::WaitFor("the spawned prop's key", 10, [&] {
        OnGT([&] {
            if (void* a = actor.Get()) {
                std::wstring k = ue_wrap::prop::GetKeyString(a);
                if (!k.empty() && k != L"None") key = std::move(k);
            }
        });
        return !key.empty();
    }, false);
    if (key.empty()) return {};
    if (amount) {
        bool wrote = false;
        OnGT([&] { void* a = actor.Get(); wrote = a && GC::WriteAmount(a, *amount); });
        if (!wrote) return {};
    }
    ue_wrap::FVector last{};
    int still = 0;
    const bool ok = PS::WaitFor("the spawned prop at rest", kStillSec, [&] {
        bool read = false;
        ue_wrap::FVector now{};
        OnGT([&] {
            void* a = actor.Get();
            read = a && E::TryGetActorLocation(a, now);
        });
        if (!read) return false;
        const float dx = now.X - last.X, dy = now.Y - last.Y, dz = now.Z - last.Z;
        still = std::sqrt(dx * dx + dy * dy + dz * dz) < kStillCm ? still + 1 : 0;
        last = now;
        rest = now;
        return still >= kStillReadings;
    }, false);
    return ok ? key : std::wstring();
}

bool HostFixture(Fixture& f, const wchar_t* canCls, const float* canAmount) {
    std::string t;
    if (!Next("client_arrived", t, kJoinSec)) return false;
    if (!Until("the client's puppet here", 60, [] {
            bool have = false;
            OnGT([&] {
                coop::RemotePlayer* p = coop::players::Registry::Get().Puppet(kClientSlot);
                have = p && p->valid();
            });
            return have;
        }))
        return false;
    ue_wrap::FVector genAt{};
    f.genKey = SpawnBeside(L"prop_generatorP_C", kGenAheadCm, 60.f, genAt, nullptr);
    f.canKey = f.genKey.empty() ? std::wstring() : SpawnBeside(canCls, kCanAheadCm, 20.f, f.canAt, canAmount);
    if (f.genKey.empty() || f.canKey.empty()) {
        End(RV::Outcome::Invalid, "the host could not spawn a generator and a %ls in front of the client's player", canCls);
        return false;
    }
    UE_LOGI("item-contents: HOST spawned the generator '%ls' and the %ls '%ls' at rest", f.genKey.c_str(), canCls, f.canKey.c_str());
    char fact[200];
    std::snprintf(fact, sizeof(fact), "%s %s %.1f %.1f %.1f", Narrow(f.genKey).c_str(), Narrow(f.canKey).c_str(), f.canAt.X, f.canAt.Y,
                  f.canAt.Z);
    PS::Mark("fixture", fact);
    return true;
}

bool ClientFixture(Fixture& f, const wchar_t* canCls) {
    if (!HostPuppetUp()) return false;
    PS::Mark("client_ready");
    if (!harness::autotest::meet::WalkToHost(kTag)) {
        End(RV::Outcome::Invalid, "the director could not walk the client to the host");
        return false;
    }
    PS::Mark("client_arrived");
    std::string t;
    if (!Next("fixture", t, 600)) return false;
    std::string genText, canText;
    std::istringstream fact(t);
    if (!(fact >> genText >> canText >> f.canAt.X >> f.canAt.Y >> f.canAt.Z)) {
        End(RV::Outcome::Invalid, "the host's fixture does not parse: %s", t.c_str());
        return false;
    }
    f.genKey = Widen(genText);
    f.canKey = Widen(canText);
    return CopyResolves(f.genKey, L"prop_generatorP_C") && CopyResolves(f.canKey, canCls);
}

void* HeldCan() {
    void* h = nullptr;
    OnGT([&] {
        void* a = coop::hand_item::LocalHandActor();
        h = a && R::ClassNameOf(a) == kCanClass ? a : nullptr;
    });
    return h;
}

bool ClientHold(const Fixture& f, const char* mark) {
    if (!harness::autotest::meet::WalkToPoint(kTag, f.canAt, kHoldReachCm, "the can")) {
        End(RV::Outcome::Invalid, "the director could not walk the client to the can");
        return false;
    }
    // The game's own Hold Object on this peer's copy, asked again every kHoldRetryMs while the hand stays empty: the copy of a can
    // that was just put down is not taken while a drive of the host's still parks it, and an ask is answered by the host's grant.
    uint64_t lastAsk = 0;
    if (!Until("the gas can in this hand", 60, [&] {
            if (HeldCan()) return true;
            const uint64_t now = coop::net::NowMs();
            if (lastAsk == 0 || now - lastAsk >= kHoldRetryMs) {
                lastAsk = now;
                OnGT([&] {
                    void* me = coop::players::Registry::Get().Local();
                    void* can = coop::prop_key_index::Find(f.canKey);
                    bool collected = false;
                    if (me && can) E::CallMainPlayerHoldObject(me, can, collected);
                });
            }
            return HeldCan() != nullptr;
        }))
        return false;
    // The key's path, measured: the hand actor's key now and a few polls later, the key the hand record it sends names.
    LogKeyPath("at the take");
    std::wstring first;
    int polls = 0;
    PS::WaitFor("the hand actor's key a few polls later", 3, [&] {
        std::wstring now;
        OnGT([&] {
            void* const a = coop::hand_item::LocalHandActor();
            if (a) now = ue_wrap::prop::GetKeyString(a);
        });
        if (first.empty()) first = now;
        return now != first || ++polls >= 6;
    }, false);
    LogKeyPath("a few polls after the take");
    PS::Mark(mark);
    return true;
}

void LogKeyPath(const char* when) {
    OnGT([&] {
        void* const hand = coop::hand_item::LocalHandActor();
        const std::wstring cls = hand ? R::ClassNameOf(hand) : std::wstring();
        const std::wstring actorKey = hand ? ue_wrap::prop::GetKeyString(hand) : std::wstring();
        ue_wrap::save_record::SaveRecord rec;
        const bool read = hand && ue_wrap::save_record::CaptureRecord(hand, rec);
        UE_LOGI("item-contents: [key path] %s: the hand holds '%ls', actor key '%ls', the record it sends names '%ls'", when,
                cls.c_str(), actorKey.c_str(), read ? rec.key.c_str() : L"(unread)");
        ue_wrap::inventory::LivePersonalStore store;
        std::string cans;
        if (ue_wrap::inventory::ReadLivePersonalStore(store))
            for (const auto& r : store.records)
                if (r.className.find(L"gascan") != std::wstring::npos) cans += "'" + Narrow(r.key) + "' ";
        UE_LOGI("item-contents: [key path] %s: the pockets hold gas cans %s", when, cans.empty() ? "(none)" : cans.c_str());
    });
}

bool HostAwaitTake(const Fixture& f, const char* arm, const char* mark) {
    std::string t;
    if (!Next(mark, t, 600)) return false;
    if (!Until("the client's gas can in hand here", 30, [&] {
            bool held = false;
            OnGT([&] { held = coop::hand_item::HeldClassIs(kClientSlot, kCanClass); });
            return held;
        }))
        return false;
    float count = -1.f;
    IC::Source source = IC::Source::Claimed;
    if (!Until("the host's count of the taken can", kEventSec, [&] { return CountOf(f.canKey, count, source); })) return false;
    if (source != IC::Source::Observed || std::fabs(count - kCanFuel) > kTol) {
        End(RV::Outcome::Fail, "%s: the host's count of the can the client took reads %.2f (%s), not the %.0f the host's copy held", arm,
            static_cast<double>(count), source == IC::Source::Observed ? "observed" : "claimed", static_cast<double>(kCanFuel));
        return false;
    }
    UE_LOGI("item-contents: ARM %s -- the take seeded the host's count of '%ls': %.2f observed", arm, f.canKey.c_str(),
            static_cast<double>(count));
    std::wstring handKey;
    OnGT([&] { handKey = coop::hand_record_sync::HeldKey(kClientSlot); });
    UE_LOGI("item-contents: [key path] host: the world can '%ls' seeded the count; the client's hand record names '%ls'",
            f.canKey.c_str(), handKey.c_str());
    return true;
}

bool HostJudgePour(const Fixture& f, const char* arm, const char* goMark, const char* pouredMark, bool forged) {
    std::string t;
    IC::Source source = IC::Source::Claimed;
    const float before = GeneratorFuel(f.genKey);
    unsigned long long poursBefore = 0, refusedBefore = 0;
    OnGT([&] { const GS::DrillView v = GS::ReadForDrill(); poursBefore = v.pours; refusedBefore = v.refused; });
    PS::Mark(goMark);
    if (!Next(pouredMark, t)) return false;
    const size_t at = t.find("gained=");
    const float gained = std::strtof(t.c_str() + (at == std::string::npos ? 0 : at + 7), nullptr);
    if (forged ? !(gained > kCanFuel + 1.f) : !(gained > 1.f)) {
        End(RV::Outcome::Invalid, "%s: the client's copy gained %.2f: nothing %s to judge", arm, static_cast<double>(gained),
            forged ? "past the host's count" : "poured");
        return false;
    }
    // The judge's own event: a pour it took or a refusal, never a clock. A pour held for the count answers later.
    if (!Until("the host's judge of the pour", kEventSec, [&] {
            GS::DrillView v;
            OnGT([&] { v = GS::ReadForDrill(); });
            return v.pours > poursBefore || v.refused > refusedBefore;
        }))
        return false;
    const float after = GeneratorFuel(f.genKey);
    float left = -1.f;
    const bool haveEntry = CountOf(f.canKey, left, source);
    char what[240];
    std::snprintf(what, sizeof(what), "the client poured %.2f from a can the host counts at %.0f; the host's generator %.2f -> %.2f, the count %s%.2f",
                  static_cast<double>(gained), static_cast<double>(kCanFuel), static_cast<double>(before),
                  static_cast<double>(after), haveEntry ? "" : "missing, ", static_cast<double>(left));
    if (!haveEntry) {   // no entry is no count: -1 would read inside the tolerance of 0
        UE_LOGI("item-contents: ARM %s FAIL -- %s", arm, what);
        End(RV::Outcome::Fail, "%s: no entry for the held can: %s", arm, what);
        return false;
    }
    const bool paidFromCount = std::fabs((after - before) - kCanFuel) <= kTol && std::fabs(left) <= kTol;
    UE_LOGI("item-contents: ARM %s %s -- %s (%u pours waited for the count)", arm, paidFromCount ? "PASS" : "FAIL", what,
            IC::dev::CountsNow().pending);
    if (!paidFromCount) {
        End(RV::Outcome::Fail, "%s: the host took more from the can than it counted, or refused an honest pour: %s", arm, what);
        return false;
    }
    return true;
}

float Pour(const std::wstring& genKey, bool carried) {
    float gained = -1.f;
    OnGT([&] {
        void* g = coop::prop_key_index::Find(genKey);
        void* me = coop::players::Registry::Get().Local();
        void* can = carried ? (me ? coop::director::Grabbing(me) : nullptr) : coop::hand_item::LocalHandActor();
        void* fn = g ? R::FindDispatchFunctionCached(R::ClassOf(g), L"gascanFuel") : nullptr;
        float before = 0.f, after = 0.f;
        bool active = false;
        if (!fn || !me || !can || !G::Read(g, before, active)) return;
        ue_wrap::ParamFrame f(fn);
        if (!f.valid() || !f.Set<void*>(L"gascan", can) || !f.Set<void*>(L"player", me) || !f.Set<bool>(L"back", false) ||
            !ue_wrap::Call(g, f) || !G::Read(g, after, active))
            return;
        gained = after - before;
    });
    return gained;
}

bool Forge(float amount) {
    bool ok = false;
    OnGT([&] {
        void* can = coop::hand_item::LocalHandActor();
        ok = can && R::ClassNameOf(can) == kCanClass && GC::WriteAmount(can, amount);
    });
    return ok;
}

bool SendProfile() {
    bool sent = false;
    OnGT([&] { sent = coop::player_inventory_sync::SendProfileNow(&harness::session_runtime::Session()); });
    return sent;
}

bool PutAwayHeld() {
    bool ran = false;
    OnGT([&] {
        void* me = coop::players::Registry::Get().Local();
        void* const fn = me ? R::FindDispatchFunctionCached(R::ClassOf(me), L"simulateDrop") : nullptr;
        ue_wrap::ParamFrame f(fn);
        ran = fn && f.valid() && f.Set<bool>(L"dontWakeup", false) && f.Set<bool>(L"place", false) &&
              f.Set<bool>(L"dontCollect", false) && ue_wrap::Call(me, f);
    });
    return ran;
}

bool DropHeld() {
    bool dropped = false;
    OnGT([&] {
        void* me = coop::players::Registry::Get().Local();
        void* const fn = me ? R::FindDispatchFunctionCached(R::ClassOf(me), L"simulateDrop") : nullptr;
        ue_wrap::ParamFrame f(fn);
        dropped = fn && f.valid() && f.Set<bool>(L"dontCollect", true) && ue_wrap::Call(me, f);
    });
    return dropped;
}

}  // namespace coop::dev::item_contents_drill::detail
