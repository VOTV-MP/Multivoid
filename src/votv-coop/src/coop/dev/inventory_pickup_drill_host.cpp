// coop/dev/inventory_pickup_drill_host.cpp -- the pickup drill's host half (see coop/dev/inventory_pickup_drill.h): the
// three things spawned and named, the guest's lives counted, its profiles kept and judged, and the save leg.

#include "coop/comms/chat_sync.h"
#include "coop/config/config.h"
#include "coop/dev/director/routes.h"
#include "coop/dev/prop_act_drill.h"   // the act drill's handshake reads: a line in the feed, NowMs
#include "coop/items/player_inventory_sync.h"
#include "coop/items/player_profile.h"
#include "coop/net/session.h"
#include "coop/player/player_profile_store.h"
#include "coop/player/profile_world_saves.h"
#include "coop/player/roster.h"
#include "inventory_pickup_drill_detail.h"   // co-located private headers (src tree, not include/)
#include "record_digest.h"
#include "ue_wrap/actors/floppy_disc.h"
#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/trace.h"
#include "ue_wrap/desk/drive_chain.h"
#include "ue_wrap/engine/engine.h"

#include <cmath>
#include <string>
#include <vector>

namespace coop::dev::inventory_pickup_drill::detail {
namespace {

namespace R = ue_wrap::reflection;
namespace E = ue_wrap::engine;
namespace DC = ue_wrap::drive_chain;
namespace FD = ue_wrap::floppy_disc;
namespace SR = ue_wrap::save_record;
namespace KI = coop::prop_key_index;
namespace PIS = coop::player_inventory_sync;
namespace PWS = coop::profile_world_saves;
namespace PAD = coop::dev::prop_act_drill::detail;
namespace RV = coop::rig_verdict;

constexpr uint64_t kHostBoundMs = 300000;   // a life's beginning to the last event the host needs of it
constexpr float kVitalsSlack = 5.f;
constexpr float kApartCm = 80.f;            // the least distance between the three spots

constexpr const wchar_t* kStampName = L"INV-PICKUP-DRILL";

// Fixed content, so two runs and two logs compare; a non-zero date, so no receiver stamps Now.
bool Stamp(Kind kind, void* actor) {
    if (kind == Kind::Drive) {
        ue_wrap::signal_dynamic::Row row;
        row.name = kStampName;
        row.id = L"INV-DRILL";
        row.object = L"selftest";
        row.signal = L"selftest";
        row.size = 10.f;
        row.decoded = 10.f;
        row.date = 638000000000000000LL;
        row.frequency = 2;
        row.quality = 3;
        row.hasData = true;
        return DC::EnsureResolved() && DC::WriteDriveRow(actor, row) && DC::CallDriveUpd(actor);
    }
    if (kind == Kind::Disc) {
        FD::DiscContent c;
        c.readWrites = 777;
        c.data.push_back(std::wstring(kStampName) + L"-row-0");
        c.data.push_back(std::wstring(kStampName) + L"-row-1");
        return FD::EnsureResolved() && FD::WriteDiscContent(actor, c);
    }
    return true;
}

enum class Seed { Index, Keys, Done };
struct HostRun {
    Seed     seed = Seed::Index;
    uint64_t seedAt = 0;                        // when the seed's wait in progress began
    ue_wrap::CachedObjRef things[kThingCount];
    coop::net::Session* session = nullptr;
    bool     ready = false;                     // a guest's world was up at the last read
    int      life = 0;                          // the guest's lives, counted at each world coming up
    uint64_t lifeAt = 0, feedAt = 0;
    bool        held = false;                   // life 1's profile is kept
    std::string kept[kThingCount];              // its records' values
    float       food = 0.f, sleep = 0.f;
    bool recordsOk = false;                     // life 2's profile matched what is kept
    bool worldOk = false;                       // and none of the three stands in this world
    bool checked = false;                       // the guest's `life 2 checked` row is in
};
HostRun g_host;

// A level spot 100 to 150 cm off `me`, kApartCm clear of the spots already taken, that a route from the player reaches.
bool GroundSpot(void* player, const ue_wrap::FVector& me, const std::vector<ue_wrap::FVector>& taken, ue_wrap::FVector& out) {
    const float feet = me.Z - E::GetActorCharacterHalfHeight(player);
    for (const float radius : {125.f, 105.f, 145.f}) {
        for (int i = 0; i < 16; ++i) {
            const float a = static_cast<float>(i) * 0.3926991f;
            const ue_wrap::FVector at{me.X + radius * std::cos(a), me.Y + radius * std::sin(a), me.Z};
            bool crowded = false;
            for (const ue_wrap::FVector& other : taken)
                crowded = crowded || std::hypot(at.X - other.X, at.Y - other.Y) < kApartCm;
            if (crowded) continue;
            ue_wrap::trace::Hit ground;
            if (!ue_wrap::trace::LineHitStatDyn(player, {at.X, at.Y, at.Z + 50.f}, {at.X, at.Y, at.Z - 250.f}, &ground) ||
                !ground.blocked)
                continue;
            const float up = ground.point.Z - feet;
            if (up < -4.f || up > 25.f) continue;
            std::vector<ue_wrap::FVector> route;
            if (!coop::director::RouteFrom(player, me, at, &route) || route.empty()) continue;
            if (std::hypot(route.back().X - at.X, route.back().Y - at.Y) > kReachCm) continue;  // the walk would end short
            out = {at.X, at.Y, ground.point.Z + 20.f};
            return true;
        }
    }
    return false;
}

// The host's own three things, always spawned, the drive and the disc with their contents written.
bool HostSpawn(void* player) {
    ue_wrap::FVector me{};
    if (!E::TryGetActorLocation(player, me)) {
        Decide(RV::Outcome::Invalid, "the host player's location could not be read");
        return false;
    }
    std::vector<ue_wrap::FVector> taken;
    for (int i = 0; i < kThingCount; ++i) {
        const Thing& t = kThings[i];
        ue_wrap::FVector at{};
        if (!GroundSpot(player, me, taken, at)) {
            Decide(RV::Outcome::Invalid, "no level spot with a route for the %s", t.label);
            return false;
        }
        void* cls = R::FindClass(t.cls);
        void* born = cls ? E::SpawnActor(cls, at) : nullptr;
        if (!born) {
            Decide(RV::Outcome::Invalid, "the spawn of the %s ('%ls') failed (class=%p)", t.label, t.cls, cls);
            return false;
        }
        if (!Stamp(t.kind, born)) {
            Decide(RV::Outcome::Invalid, "the %s's contents could not be written", t.label);
            return false;
        }
        g_host.things[i].Set(born);
        taken.push_back(at);
        UE_LOGI("[INV-PICKUP-DRILL] HOST: spawned the %hs '%ls' at (%.0f, %.0f, %.0f)", t.label, t.cls, at.X, at.Y, at.Z);
    }
    return true;
}

// Once: the three things spawned when this player stands and the object index holds the world, then named by their keys.
void HostSeedTick() {
    HostRun& h = g_host;
    if (h.seed == Seed::Done) return;
    void* player = LocalPlayer();
    if (!player) return;
    const uint64_t now = PAD::NowMs();
    if (!h.seedAt) h.seedAt = now;
    const bool late = now - h.seedAt > kBoundMs;
    if (h.seed == Seed::Index) {
        if (!KI::CanAnswer()) {
            if (late) Decide(RV::Outcome::Invalid, "the object index never held the world within %d s",
                             static_cast<int>(kBoundMs / 1000));
            return;
        }
        KeyCensus();   // what stands in the world BEFORE this peer acts
        if (!HostSpawn(player)) return;
        h.seed = Seed::Keys;
        h.seedAt = now;
        return;
    }
    std::wstring keys[kThingCount];
    std::string line = kHostSeeded;
    for (int i = 0; i < kThingCount; ++i) {
        void* actor = h.things[i].Get();
        if (!actor) {
            Decide(RV::Outcome::Invalid, "the %s died before it had a key", kThings[i].label);
            return;
        }
        keys[i] = ue_wrap::prop::GetInteractableKeyString(actor);
        if (keys[i].empty() || keys[i] == L"None") {
            if (late) Decide(RV::Outcome::Invalid, "the %s had no key within %d s", kThings[i].label,
                             static_cast<int>(kBoundMs / 1000));
            return;
        }
        if (i) line += ' ';
        for (const wchar_t c : keys[i]) {
            if (c <= L' ' || c > L'~') {
                Decide(RV::Outcome::Invalid, "the %s's key does not cross the chat line", kThings[i].label);
                return;
            }
            line += static_cast<char>(c);
        }
    }
    for (int i = 0; i < kThingCount; ++i) g_keys[i] = keys[i];
    coop::chat_sync::QueueSend(line);
    h.seed = Seed::Done;
    UE_LOGI("[INV-PICKUP-DRILL] HOST: seeded keys crowbar='%ls' drive='%ls' disc='%ls'", g_keys[0].c_str(), g_keys[1].c_str(),
            g_keys[2].c_str());
}

// A guest's world coming up begins its next life, and the guest is told which. Read on the tick and at a profile's arrival,
// which can fall in the tick its sender's world came up.
void HostLifeEdge() {
    const bool ready = g_host.session && g_host.session->AnyWorldReadyPeer();
    if (ready && !g_host.ready) {
        ++g_host.life;
        g_host.lifeAt = PAD::NowMs();
        if (g_host.life > 1 && !g_host.held) {   // a guest relaunched before it had pocketed the three: nothing to bring back
            Decide(RV::Outcome::Invalid, "the guest came back before the host held its life 1");
            return;
        }
        coop::chat_sync::QueueSend(kHostLife + std::to_string(g_host.life));
        UE_LOGI("[INV-PICKUP-DRILL] HOST: the guest's life %d begins", g_host.life);
        KeyCensus();
    }
    g_host.ready = ready;
}

// Whether a pocketed thing's record holds what was stamped on the thing: two empty records would compare equal.
bool CarriesStamp(Kind kind, const SR::SaveRecord& rec) {
    if (kind == Kind::Plain) return true;
    for (const auto& row : rec.signals)
        if (kind == Kind::Drive && row.name == kStampName) return true;
    for (const auto& group : rec.strings)
        for (const std::wstring& s : group)
            if (kind == Kind::Disc && s.rfind(kStampName, 0) == 0) return true;
    return false;
}

// Life 1: the first profile that carries the three things and the drill's vitals is what the rejoin must bring back.
void HostKeep(const coop::player_profile::Profile& p) {
    if (!p.hasVitals || std::fabs(p.vitals.food - kDrillFood) > kVitalsSlack ||
        std::fabs(p.vitals.sleep - kDrillSleep) > kVitalsSlack)
        return;
    std::string values[kThingCount];
    for (int i = 0; i < kThingCount; ++i) {
        const SR::SaveRecord* rec = FindCarried(p.items, g_keys[i]);
        if (!rec) return;
        values[i] = coop::dev::record_digest::ValuesOf(*rec);
        if (!CarriesStamp(kThings[i].kind, *rec)) {
            Decide(RV::Outcome::Fail, "the pocketed %s's record does not carry its contents (%s)", kThings[i].label,
                   values[i].c_str());
            return;
        }
    }
    if (RedSwap()) values[kDisc] = values[kDrive];
    for (int i = 0; i < kThingCount; ++i) {
        g_host.kept[i] = values[i];
        UE_LOGI("[INV-PICKUP-DRILL] HOST keeps the %hs key='%ls': %hs", kThings[i].label, g_keys[i].c_str(), values[i].c_str());
    }
    g_host.food = p.vitals.food;
    g_host.sleep = p.vitals.sleep;
    g_host.held = true;
    UE_LOGI("[INV-PICKUP-DRILL] HOST HOLDS LIFE 1");
}

// Life 2: the first profile against what is kept.
void HostJudge(const coop::player_profile::Profile& p) {
    for (int i = 0; i < kThingCount; ++i) {
        int count = 0;
        const SR::SaveRecord* rec = FindCarried(p.items, g_keys[i], &count);
        if (!rec) {
            Decide(RV::Outcome::Fail, "the host's copy lost the %s", kThings[i].label);
            return;
        }
        if (count > 1) {
            Decide(RV::Outcome::Fail, "the host's copy holds the %s %d times", kThings[i].label, count);
            return;
        }
        const std::string values = coop::dev::record_digest::ValuesOf(*rec);
        if (values != g_host.kept[i]) {
            Decide(RV::Outcome::Fail, "the %s came back with other contents (kept %s, came %s)", kThings[i].label,
                   g_host.kept[i].c_str(), values.c_str());
            return;
        }
    }
    if (!p.hasVitals || std::fabs(p.vitals.food - g_host.food) > kVitalsSlack ||
        std::fabs(p.vitals.sleep - g_host.sleep) > kVitalsSlack) {
        Decide(RV::Outcome::Fail, "the food or sleep did not come back (kept %.0f and %.0f, came %.0f and %.0f%s)", g_host.food,
               g_host.sleep, p.vitals.food, p.vitals.sleep, p.hasVitals ? "" : ", none carried");
        return;
    }
    g_host.recordsOk = true;
    UE_LOGI("[INV-PICKUP-DRILL] HOST: life 2's profile carries what was kept");
}

void OnProfile(uint8_t /*slot*/, const std::string& /*guid*/, coop::player_profile_store::PutOutcome /*outcome*/,
               const coop::player_profile::Profile& profile, const std::vector<uint8_t>& /*blob*/) {
    if (Decided()) return;
    HostLifeEdge();
    if (Decided() || g_host.seed != Seed::Done) return;
    // A rejoined guest sends its first profile before its world is up. Life 1 is over once no world of a guest's is, so a
    // profile that arrives then is the next life's.
    const bool next = g_host.life >= 2 || (g_host.life == 1 && !g_host.ready);
    if (!next && g_host.life == 1 && !g_host.held) HostKeep(profile);
    else if (next && g_host.held && !g_host.recordsOk) HostJudge(profile);
}

}  // namespace

void HostTick(coop::net::Session& session) {
    static bool s_subscribed = false;
    g_host.session = &session;
    if (!s_subscribed) s_subscribed = PIS::SubscribeProfileArrived(&OnProfile);
    HostLifeEdge();
    HostSeedTick();
    if (Decided() || g_host.life == 0) return;
    const uint64_t now = PAD::NowMs();
    const bool late = now - g_host.lifeAt > kHostBoundMs;
    if (g_host.life == 1) {
        if (late && !g_host.held)
            Decide(RV::Outcome::Invalid, "no profile of life 1 carried the three things and the drill's vitals within %d s",
                   static_cast<int>(kHostBoundMs / 1000));
        return;
    }
    if (!g_host.checked && now - g_host.feedAt >= kFeedEveryMs) {
        g_host.feedAt = now;
        g_host.checked = PAD::HostSaidLive(kClientChecked, nullptr);
    }
    if (g_host.recordsOk && !g_host.worldOk) {
        int which = 0;
        const KI::Read read = StandingInWorld(which);
        if (read == KI::Read::Hit) {
            Decide(RV::Outcome::Fail, "the %s is carried and also stands in the host's world", kThings[which].label);
            return;
        }
        g_host.worldOk = read == KI::Read::Miss;
    }
    if (g_host.worldOk && g_host.checked)
        Decide(RV::Outcome::Pass, "the rejoined guest carries the crowbar, the drive and the disc with the same contents, food "
                                  "and sleep, and none of them stands in a world");
    else if (late)
        Decide(RV::Outcome::Invalid, "life 2 did not end within %d s (profile %s, the guest's row %s)",
               static_cast<int>(kHostBoundMs / 1000), g_host.recordsOk ? "judged" : "not judged",
               g_host.checked ? "in" : "not in");
}

// HOST, with VOTVCOOP_INV_PICKUP_DRILL_SAVE set: save the world through the game's own
// saveSlot_C::save, when a joiner's world comes up. The host writes each player's profile to disk
// only with its own world save, and a rig host never saves by itself, so without this the cut is
// never exercised. The moment is a joiner's arrival: the save after a REJOIN is the one that cuts
// what the first life left. `1` writes the slot the host loaded, once per arrival. `quick` writes
// twice: the player's quicksave (a NEW <slot>_SUB_<n> file), then the pause menu's plain save of
// the main slot -- two files from one world. The test rig puts the loaded slot and its profile
// files back after the run. The arrival is read off the session as a whole (two peers; a third
// would need the edge per slot). The first save waits for a joiner's profile to reach the host
// after the edge (ProfilesReceived rising); the second for the first's write to be cut
// (profile_world_saves::Written rising); either past kBoundMs says INVALID.
constexpr int kSaveRuns = 6;

void HostSaveTick(coop::net::Session& session) {
    static const std::string s_mode = ::coop::config::ReadEnv("VOTVCOOP_INV_PICKUP_DRILL_SAVE");
    static const bool s_on = s_mode == "1" || s_mode == "quick";
    if (!s_on || !coop::roster::LocalIsHost()) return;
    static bool s_wasReady = false;
    static int s_left = 0, s_runs = 0;
    static uint32_t s_profilesAt = 0, s_writesAt = 0;   // the counts to see rise
    static uint64_t s_waitSince = 0;
    const bool ready = session.AnyWorldReadyPeer();
    if (ready && !s_wasReady) {
        s_left = s_mode == "quick" ? 2 : 1;
        s_profilesAt = PIS::ProfilesReceived();
        s_waitSince = PAD::NowMs();
    }
    s_wasReady = ready;
    if (s_left == 0 || s_runs >= kSaveRuns) return;
    const bool firstOfArrival = s_left == (s_mode == "quick" ? 2 : 1);
    if (firstOfArrival ? PIS::ProfilesReceived() == s_profilesAt : PWS::Written() == s_writesAt) {
        if (PAD::NowMs() - s_waitSince > kBoundMs) {
            Decide(RV::Outcome::Invalid, "HOST save #%d: %s within %d s", s_runs + 1,
                   firstOfArrival ? "no profile reached the host after the arrival" : "the first save's write was never cut",
                   static_cast<int>(kBoundMs / 1000));
            s_left = 0;
        }
        return;
    }
    const bool firstSaveOfTheTwo = s_mode == "quick" && firstOfArrival;
    if (firstSaveOfTheTwo) s_writesAt = PWS::Written();   // before the call: the write is inside it
    --s_left;
    s_waitSince = PAD::NowMs();   // the second save's wait counts from this one
    ++s_runs;
    void* slot = ue_wrap::inventory::ResolveSaveSlot();
    void* fn = slot ? R::FindFunction(R::ClassOf(slot), L"save") : nullptr;
    if (!fn) {
        UE_LOGE("[INV-PICKUP-DRILL] HOST save #%d: saveSlot_C::save did not resolve (slot=%p)", s_runs, slot);
        return;
    }
    // saveToSlot, quicksave first: (true, *) -> a new subsave; (false, true) -> the loaded slot as
    // named; (false, false) -> the main slot, also when a subsave is what was loaded.
    const bool quick = firstSaveOfTheTwo;
    const bool plain = s_mode == "quick" && !quick;
    ue_wrap::ParamFrame f(fn);
    f.Set(L"quicksave", quick);
    f.Set(L"overwriteSubsave", !quick && !plain);
    f.Set(L"isForcedSave", true);  // save() hands saveToSlot `false` whatever this says
    const bool called = ue_wrap::Call(slot, f);
    UE_LOGI("[INV-PICKUP-DRILL] HOST save #%d through saveSlot_C::save (%hs) -> %hs", s_runs,
            quick ? "quicksave: a new subsave" : plain ? "plain: the main slot" : "the loaded slot",
            called ? "called" : "CALL FAILED");
    if (s_left == 0) UE_LOGI("[INV-PICKUP-DRILL] HOST SAVES DONE for this arrival (%d so far)", s_runs);
}

}  // namespace coop::dev::inventory_pickup_drill::detail
