// coop/dev/bury_drill.cpp -- see coop/dev/bury_drill.h. The arms, their carriers and their verdicts.
//
// The peers talk through peer_signal's marks (the folder VOTVCOOP_CAN_DIR): a mark is written once and read when the other peer's
// tick polls for it. Each arm is decided at an event of the lane: a row applied, a drain-done applied or sent, a mound's end
// applied, or the report that carries one of them to the peer that judges.

#include "coop/dev/bury_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/element/registry.h"
#include "coop/net/net_clock.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"
#include "coop/world/bury/bury_client.h"
#include "coop/world/bury/bury_host.h"
#include "coop/world/bury/bury_wire.h"

#include "harness/autotest/peer_signal.h"

#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/world_identity.h"
#include "ue_wrap/world/dirthole_item.h"

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace coop::dev::bury_drill {
namespace {

namespace PS = harness::autotest::peer_signal;
namespace D  = ue_wrap::dirthole_item;
namespace R  = ue_wrap::reflection;
namespace OI = ue_wrap::object_index;
namespace E  = ue_wrap::engine;
namespace RV = coop::rig_verdict;

constexpr const char* kTag = "bury-drill";
constexpr uint64_t kPollMs = 250;
constexpr uint64_t kBoundMs = 300000;   // a bound only says INVALID
constexpr float kSameCm = 2.f;          // a copy within this of the host's mound stands at its place
constexpr const char* kCrossReport = "bury_cross_report";
constexpr const char* kJoinReport = "bury_join_report";
constexpr const char* kPulledHidden = "bury_pulled_hidden";
constexpr const wchar_t* kBoxPath = L"/Game/objects/prop_box.prop_box_C";

enum class Arm : uint8_t { Off, MoundCross, Sweep, Join, Pulled };

Arm ArmOfRow() {
    static const Arm a = [] {
        const std::string v = ::coop::config::ResolveEnum(::coop::config_registry::rows::bury_drill);
        if (v == "mound_cross") return Arm::MoundCross;
        if (v == "sweep") return Arm::Sweep;
        if (v == "join") return Arm::Join;
        if (v == "pulled") return Arm::Pulled;
        return Arm::Off;
    }();
    return a;
}

bool ForceWaitRow() {
    static const bool s = ::coop::config::ResolveFlag(::coop::config_registry::rows::bury_force_wait);
    return s;
}

const char* ArmName(Arm a) {
    switch (a) {
    case Arm::MoundCross: return "mound_cross";
    case Arm::Sweep: return "sweep";
    case Arm::Join: return "join";
    case Arm::Pulled: return "pulled";
    default: return "off";
    }
}

bool g_started = false, g_over = false, g_hooked = false;
uint64_t g_nextPoll = 0, g_liveMs = 0, g_readyMs = 0;   // g_readyMs: the client's world was announced
uint64_t g_waitMs = 0;   // the host first saw slot 1 world-ready while the forced wait held its drain-done
bool g_hostLive = false;       // the host's drain of slot 1 is done
bool g_clientDrained = false;  // the client applied the host's drain-done
bool g_nearStaged = false;     // the client moved one save-loaded mound 1 cm in the world numbered g_nearWorld (the join arm)
uint32_t g_nearWorld = 0;
uint64_t g_nearHash = 0;       // bury_wire::PlaceHash of the displaced mound's place before it moved: the host's twin of it stands there

void Verdict(RV::Outcome outcome, const char* fmt, ...) {
    char text[300];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(text, sizeof(text), fmt, ap);
    va_end(ap);
    g_over = true;
    RV::Say(kTag, outcome, "%s: %s", ArmName(ArmOfRow()), text);
}

uint32_t BitsOf(float f) {
    uint32_t b;
    std::memcpy(&b, &f, sizeof(b));
    return b;
}

float FloatOf(uint32_t bits) {
    float f;
    std::memcpy(&f, &bits, sizeof(f));
    return f;
}

uint64_t NameHash(const std::string& s) {
    uint64_t h = 1469598103934665603ull;
    for (char c : s) h = (h ^ static_cast<unsigned char>(c)) * 1099511628211ull;
    return h;
}

// The numbers of a report line, one per word in the base its position names, read without sscanf. False when the words are not exactly
// those, or one is not a number in its base.
bool Numbers(const std::string& text, const std::vector<int>& bases, std::vector<unsigned long long>& out) {
    out.clear();
    size_t at = 0;
    for (int base : bases) {
        while (at < text.size() && text[at] == ' ') ++at;
        const size_t end = text.find(' ', at);
        const std::string word = text.substr(at, end == std::string::npos ? std::string::npos : end - at);
        if (word.empty()) return false;
        char* stop = nullptr;
        out.push_back(std::strtoull(word.c_str(), &stop, base));
        if (!stop || *stop != 0) return false;
        if (end == std::string::npos) at = text.size();
        else at = end;
    }
    while (at < text.size() && text[at] == ' ') ++at;
    return at == text.size();
}

bool Due(uint64_t now) {
    if (now < g_nextPoll) return false;
    g_nextPoll = now + kPollMs;
    return true;
}

// ---- mound_cross ---------------------------------------------------------------------------------------------------------------

struct Expect {
    uint32_t id = 0;
    int cls = 0;
    float at[3] = {};
    uint64_t nameHash = 0;
};
constexpr size_t kExpectRing = 128;
Expect g_expect[kExpectRing];
size_t g_expectN = 0;
bool g_reported = false;

// HOST: every birth the lane tells of, as the host's own actor stands before its row is sent.
void OnHostBirth(uint32_t id, void* actor) {
    D::Mound m;
    if (!D::Read(actor, m)) return;
    Expect& e = g_expect[g_expectN++ % kExpectRing];
    e.id = id;
    e.cls = m.cls;
    e.at[0] = m.at.X;
    e.at[1] = m.at.Y;
    e.at[2] = m.at.Z;
    e.nameHash = NameHash(m.name);
}

// CLIENT: the first row applied after the drain-done is the host's next birth: this copy is reported.
void OnClientRow(uint32_t id, void* actor, bool afterDrain) {
    if (ArmOfRow() != Arm::MoundCross || !afterDrain || g_reported || g_over) return;
    D::Mound m;
    if (!D::Read(actor, m)) {
        g_reported = true;
        coop::bury_client::JoinCounts jc;
        coop::bury_client::CountsOf(jc);
        if (jc.unresolved != 0)   // a copy made with no name: the row's name hash named none of the client's
            return Verdict(RV::Outcome::Fail, "the client could not resolve the name hash of mound id %u: its copy has no name", id);
        Verdict(RV::Outcome::Fail, "the lane's own copy of mound id %u does not read on the client", id);
        return;
    }
    g_reported = true;
    char line[160];
    std::snprintf(line, sizeof(line), "%u %d %08x %08x %08x %llx", id, m.cls, BitsOf(m.at.X), BitsOf(m.at.Y), BitsOf(m.at.Z),
                  static_cast<unsigned long long>(NameHash(m.name)));
    PS::Mark(kCrossReport, line);
    UE_LOGI("bury-drill: mound_cross: the client reports its copy of mound id %u (%s)", id, line);
}

// HOST: the client's report, judged where it is read.
void JudgeCross(const std::string& text) {
    std::vector<unsigned long long> w;
    if (!Numbers(text, {10, 10, 16, 16, 16, 16}, w)) {
        Verdict(RV::Outcome::Invalid, "the client's report does not parse: %s", text.c_str());
        return;
    }
    const unsigned id = static_cast<unsigned>(w[0]), bx = static_cast<unsigned>(w[2]), by = static_cast<unsigned>(w[3]);
    const unsigned bz = static_cast<unsigned>(w[4]);
    const int cls = static_cast<int>(w[1]);
    const unsigned long long hash = w[5];
    const Expect* host = nullptr;
    for (const Expect& e : g_expect)
        if (e.id == id) host = &e;
    if (!host) {
        Verdict(RV::Outcome::Invalid, "the client reports mound id %u, which the host did not see born after the hook was set", id);
        return;
    }
    const float dx = FloatOf(bx) - host->at[0], dy = FloatOf(by) - host->at[1], dz = FloatOf(bz) - host->at[2];
    const float dist = std::sqrt(dx * dx + dy * dy + dz * dz);
    if (cls != host->cls || hash != host->nameHash || !(dist <= kSameCm)) {
        Verdict(RV::Outcome::Fail, "mound id %u: the client's copy is class %d (host %d), name %s, %.1f cm from the host's mound", id,
                cls, host->cls, hash == host->nameHash ? "equal" : "different", static_cast<double>(dist));
        return;
    }
    Verdict(RV::Outcome::Pass, "mound id %u: the client's copy has the host's class, name and place (%.2f cm)", id,
            static_cast<double>(dist));
}

// ---- sweep (the client decides) --------------------------------------------------------------------------------------------------

ue_wrap::CachedObjRef g_stage;   // kept for the probe line only: its world stamp can read a live mound as dead
int32_t g_stageSerial = 0;       // the staged actor's slot serial; the verdict reads the slot by index and this serial, no world stamp
bool g_staged = false;
uint32_t g_stageWorld = 0;   // the world the mound was staged in: a menu world's is discarded by the load, and the stage is made again
bool g_stageQueued = false;  // at the drain-done the staged mound stood and the lane's sweep queue held it

// A place no host mound stands at: a float triple of its own.
constexpr float kStageAt[3] = {1234.5f, -4321.25f, 90000.f};

// Whether the staged mound's object slot still holds it: by the pointer, the index and the serial taken at the stage.
bool StageStands() { return R::IsLiveByIndex(g_stage.Raw(), g_stage.Idx()) && R::SlotSerial(g_stage.Idx()) == g_stageSerial; }

// CLIENT, the drain-done applied, its sweep not yet started: the join arm's report, taken here so a host birth that lands while the
// paced sweep runs is not in it. `total` is the world's mounds as they will stand once the sweep has destroyed what it queued.
void OnClientDrainDone() {
    g_clientDrained = true;
    if (!g_over && ArmOfRow() == Arm::Sweep && g_staged && g_stageWorld == ue_wrap::world_identity::Generation() && StageStands())
        g_stageQueued = coop::bury_client::SweepQueueHolds(g_stage.Raw());   // the queue is built; the sweep has destroyed none yet
    if (g_over || ArmOfRow() != Arm::Join) return;
    uint32_t count = 0;
    uint64_t digest = 0;
    coop::bury_client::DigestBound(count, digest);
    coop::bury_client::JoinCounts jc;
    coop::bury_client::CountsOf(jc);
    std::vector<void*> held;
    D::ReadHeld(held);
    const bool displaced = g_nearStaged && g_nearWorld == ue_wrap::world_identity::Generation();
    char line[240];
    std::snprintf(line, sizeof(line), "%u %llx %u %u %u %u %zu %u %u %d %llx", count, static_cast<unsigned long long>(digest), jc.bound,
                  jc.spawned, jc.queued, jc.local, held.size() - std::min<size_t>(held.size(), jc.queued), jc.nearBound, jc.unresolved,
                  displaced ? 1 : 0, static_cast<unsigned long long>(displaced ? g_nearHash : 0));
    PS::Mark(kJoinReport, line);
    UE_LOGI("bury-drill: join: the client reports %s", line);
}

// CLIENT, the sweep done: the sweep arm's verdict, by the lane's own outcome. The staged mound is read by its slot, never by a
// world-stamped ref, and the lane's sweep queue must have held it at the drain-done, else the mound went by another cause.
void OnClientSweepDone() {
    if (g_over || ArmOfRow() != Arm::Sweep) return;
    if (!g_staged || g_stageWorld != ue_wrap::world_identity::Generation())
        return Verdict(RV::Outcome::Invalid, "no mound was staged in this world before it was announced");
    coop::bury_client::JoinCounts jc;
    coop::bury_client::CountsOf(jc);
    const bool stands = StageStands();
    UE_LOGI("bury-drill: sweep: at the verdict the stage ref is stamped to world %p, the current world is %p, the slot %s the mound (swept %u)",
            g_stage.StampedWorld(), ue_wrap::world_identity::CurrentWorld(), stands ? "holds" : "no longer holds", jc.swept);
    if (stands) return Verdict(RV::Outcome::Fail, "the staged mound stands after the host's drain-done sweep (swept %u)", jc.swept);
    if (!g_stageQueued)
        return Verdict(RV::Outcome::Fail, "the staged mound is gone but the sweep never queued it: it did not go by the lane (swept %u)", jc.swept);
    Verdict(RV::Outcome::Pass, "the staged mound the host has no row for was destroyed by the drain-done sweep (swept %u)", jc.swept);
}

// CLIENT, before its world is announced: one extra dirthole_item_C where the host has none.
void StageSweep() {
    if (g_over) return;
    if (g_staged && g_stageWorld != ue_wrap::world_identity::Generation()) {   // the world changed under the stage: a menu world's
        g_staged = false;
        g_stage.Reset();
    }
    if (g_staged) return;
    if (coop::net_pump::HasAnnouncedWorldReady()) return Verdict(RV::Outcome::Invalid, "the world was announced before a mound was staged");
    std::vector<void*> held;
    if (!D::ReadHeld(held)) return;   // the world is not up yet
    D::Mound m;
    m.cls = 0;
    m.at = ue_wrap::FVector{kStageAt[0], kStageAt[1], kStageAt[2]};
    m.name = "bury_sweep_stage";
    void* actor = D::Spawn(m);
    if (!actor) return Verdict(RV::Outcome::Invalid, "the staged mound could not be spawned");
    g_stage.Set(actor);
    g_stageSerial = R::SlotSerial(g_stage.Idx());
    g_stageQueued = false;
    g_staged = true;
    g_stageWorld = ue_wrap::world_identity::Generation();
    UE_LOGI("bury-drill: sweep: the client staged a mound at %.1f %.1f %.1f before its world was announced (the stage ref is stamped to world %p, "
            "the current world is %p)", static_cast<double>(kStageAt[0]), static_cast<double>(kStageAt[1]), static_cast<double>(kStageAt[2]),
            g_stage.StampedWorld(), ue_wrap::world_identity::CurrentWorld());
}

// CLIENT (join arm), before its world is announced: one save-loaded mound moved 1 cm, so the row that names it finds no copy at its
// place and only the near pass can bind it.
void StageNear() {
    if (g_over) return;
    if (g_nearStaged && g_nearWorld != ue_wrap::world_identity::Generation()) g_nearStaged = false;   // a menu world's
    if (g_nearStaged) return;
    if (coop::net_pump::HasAnnouncedWorldReady()) return Verdict(RV::Outcome::Invalid, "the world was announced before a mound was displaced");
    std::vector<void*> held;
    if (!D::ReadHeld(held) || held.empty()) return;   // the world is not up yet
    for (void* actor : held) {
        D::Mound m;
        if (D::ReadPartial(actor, m) != D::ReadState::Whole || m.grab) continue;
        ue_wrap::FVector to = m.at;
        to.X += 1.f;
        ue_wrap::FVector now{};
        if (!E::SetActorLocation(actor, to) || !E::TryGetActorLocation(actor, now) || std::fabs(now.X - to.X) > 0.01f) continue;
        g_nearStaged = true;
        g_nearWorld = ue_wrap::world_identity::Generation();
        const float was[3] = {m.at.X, m.at.Y, m.at.Z};
        g_nearHash = coop::bury_wire::PlaceHash(static_cast<uint8_t>(m.cls), was);
        UE_LOGI("bury-drill: join: the client moved a save-loaded mound of class %d 1 cm, from %.2f %.2f %.2f, before its world was announced",
                m.cls, static_cast<double>(m.at.X), static_cast<double>(m.at.Y), static_cast<double>(m.at.Z));
        return;
    }
}

// ---- join (the host decides) -------------------------------------------------------------------------------------------------------

uint32_t g_joinCount = 0;
uint64_t g_joinDigest = 0;
bool g_joinExpected = false;
std::vector<uint64_t> g_joinPlaces;   // the PlaceHash of each mound the drain owed, standing at the snapshot

// HOST: just before slot 1's drain-done, what the drain owes the joiner: each mound still standing, by class and place bits.
void OnHostDrain(int slot, const std::vector<uint32_t>& owed) {
    if (slot != 1) return;
    g_joinCount = 0;
    g_joinDigest = 0;
    g_joinPlaces.clear();
    for (uint32_t id : owed) {
        D::Mound m;
        if (!D::Read(coop::bury_host::ActorOfId(id), m)) continue;
        const float place[3] = {m.at.X, m.at.Y, m.at.Z};
        const uint64_t h = coop::bury_wire::PlaceHash(static_cast<uint8_t>(m.cls), place);
        g_joinDigest += h;
        g_joinPlaces.push_back(h);
        ++g_joinCount;
    }
    g_joinExpected = true;
    g_hostLive = true;
    g_liveMs = coop::net::NowMs();
    UE_LOGI("bury-drill: the host's drain of slot 1 owes %u mound(s) (digest %llx)", g_joinCount, static_cast<unsigned long long>(g_joinDigest));
}

void JudgeJoin(const std::string& text) {
    std::vector<unsigned long long> w;
    if (!Numbers(text, {10, 16, 10, 10, 10, 10, 10, 10, 10, 10, 16}, w)) {
        Verdict(RV::Outcome::Invalid, "the client's report does not parse: %s", text.c_str());
        return;
    }
    const unsigned count = static_cast<unsigned>(w[0]);
    const unsigned long long digest = w[1];
    const unsigned bound = static_cast<unsigned>(w[2]), spawned = static_cast<unsigned>(w[3]), queued = static_cast<unsigned>(w[4]);
    const unsigned local = static_cast<unsigned>(w[5]), total = static_cast<unsigned>(w[6]), nearBound = static_cast<unsigned>(w[7]);
    const unsigned unresolved = static_cast<unsigned>(w[8]);
    if (w[9] == 0) {
        Verdict(RV::Outcome::Invalid, "the client moved no save-loaded mound 1 cm before its world was announced");
        return;
    }
    if (count != g_joinCount || digest != g_joinDigest) {
        Verdict(RV::Outcome::Fail, "the joiner holds %u mound(s), the host's drain owed %u (digests %s)", count, g_joinCount,
                digest == g_joinDigest ? "equal" : "differ");
        return;
    }
    if (local > 0 && g_joinCount > 0 && bound == 0) {   // the save's own copies were there and no row took one: the bind never ran
        Verdict(RV::Outcome::Fail, "the joiner held %u save-loaded mound(s) at its world-ready and bound none (spawned %u, to sweep %u)",
                local, spawned, queued);
        return;
    }
    if (unresolved != 0) {   // a row's name hash named none of the client's names
        Verdict(RV::Outcome::Fail, "the joiner could not resolve the name hash of %u spawned mound(s)", unresolved);
        return;
    }
    // The mound the client moved 1 cm is a row's near match, unless the host ended its twin before the drain (no row names it then,
    // and the lane rightly sweeps it): the near check is then skipped, said.
    const bool twinEnded = std::find(g_joinPlaces.begin(), g_joinPlaces.end(), w[10]) == g_joinPlaces.end();
    if (twinEnded) UE_LOGI("bury-drill: join: the host's twin of the displaced mound (place hash %llx) is not among the mounds the drain owed: its "
                           "end is the host's, and the near check is skipped", static_cast<unsigned long long>(w[10]));
    if (nearBound == 0 && !twinEnded) {   // the near pass must have bound one
        Verdict(RV::Outcome::Fail, "the near pass bound no row although the client held a mound 1 cm from its row's place (bound %u, spawned %u, to sweep %u)",
                bound, spawned, queued);
        return;
    }
    if (total != g_joinCount) {   // a copy the rows did not take stands beside the bound ones: the set is doubled
        Verdict(RV::Outcome::Fail, "the joiner's world will hold %u mound(s), the host's drain owed %u (bound %u, spawned %u, to sweep %u, local %u)",
                total, g_joinCount, bound, spawned, queued, local);
        return;
    }
    Verdict(RV::Outcome::Pass, "the joiner holds the %u mound(s) the host's drain owed it, by class and place (bound %u of which %u near, spawned %u, to sweep %u)",
            count, bound, nearBound, spawned, queued);
}

// ---- pulled ----------------------------------------------------------------------------------------------------------------------

ue_wrap::CachedObjRef g_mound;
ue_wrap::FVector g_moundAt{};
bool g_pulledStaged = false, g_holeMade = false;
uint32_t g_cliId = 0;
bool g_hiddenSent = false;

int ReadFlag(void* actor, const wchar_t* name) {
    int32_t off = -1;
    uint8_t mask = 0;
    if (!actor || !R::FindBoolProperty(R::ClassOf(actor), name, off, mask)) return -1;
    return (static_cast<const uint8_t*>(actor)[off] & mask) ? 1 : 0;
}

// HOST: a prop and a grab mound with the game's own path (processBuriedItem's: the copy, a mound, buryItem), both born here.
void StagePulled() {
    void* const local = coop::players::Registry::Get().Local();
    ue_wrap::FVector at{};
    if (!local || !E::TryGetActorLocation(local, at)) return;
    void* const cls = ue_wrap::asset_load::LoadObjectByPath(kBoxPath);
    if (!cls) return Verdict(RV::Outcome::Invalid, "the prop class %ls does not load", kBoxPath);
    at.X += 300.f;
    at.Z += 150.f;
    void* const prop = E::SpawnActor(cls, at);
    D::Mound m;
    m.cls = 0;
    m.at = at;
    m.name = "bury_pulled_stage";
    m.grab = true;
    void* const mound = prop ? D::Spawn(m) : nullptr;
    if (!mound || !D::BuryItem(mound, prop)) return Verdict(RV::Outcome::Invalid, "the prop and its grab mound could not be staged");
    g_mound.Set(mound);
    g_moundAt = at;
    g_pulledStaged = true;
    g_liveMs = coop::net::NowMs();
    UE_LOGI("bury-drill: pulled: the host buried a prop in a grab mound at %.0f %.0f %.0f", static_cast<double>(at.X),
            static_cast<double>(at.Y), static_cast<double>(at.Z));
}

// HOST: the client holds the mound and has hidden its prop copy: the host's own reveal, a dirthole_C on the mound.
void MakeHole() {
    void* cls = OI::ClassByName(L"dirthole_C");
    if (!cls) cls = ue_wrap::asset_load::LoadObjectByPath(L"/Game/objects/dirthole.dirthole_C");
    if (!cls || !g_mound.Alive()) return Verdict(RV::Outcome::Invalid, "the hole class does not resolve or the mound is gone");
    g_holeMade = true;
    E::SpawnActor(cls, g_moundAt);
    g_over = true;   // the host has nothing to say: the client decides at its mound's end
    UE_LOGI("bury-drill: pulled: the host spawned a dirthole_C on the mound");
}

// CLIENT: the game's buryItem was done with the prop's copy: it must read hidden, and the host is told.
void OnClientBuried(uint32_t id, uint32_t propEid, void* prop) {
    (void)propEid;
    if (ArmOfRow() != Arm::Pulled || g_hiddenSent || g_over) return;
    g_cliId = id;
    g_hiddenSent = true;
    PS::Mark(kPulledHidden, ReadFlag(prop, L"bHidden") == 1 ? "hidden" : "visible");
}

// CLIENT: the mound's end: the prop copy it held must be shown, its collision on.
void OnClientGone(uint32_t id, uint32_t propEid) {
    if (ArmOfRow() != Arm::Pulled || !g_hiddenSent || id != g_cliId || g_over) return;
    void* const prop = coop::element::LivePropActor(propEid);
    if (!prop) return Verdict(RV::Outcome::Invalid, "the prop copy of eid %u is not on the client at the mound's end", propEid);
    const int hidden = ReadFlag(prop, L"bHidden"), collision = ReadFlag(prop, L"bActorEnableCollision");
    if (hidden == 0 && collision == 1) return Verdict(RV::Outcome::Pass, "the prop copy is shown and its collision is on at the mound's end");
    Verdict(RV::Outcome::Fail, "at the mound's end the prop copy reads hidden=%d collision=%d", hidden, collision);
}

// ---- the tick ----------------------------------------------------------------------------------------------------------------------

void SetHooks(bool host) {
    if (g_hooked) return;
    g_hooked = true;
    if (host) {
        coop::bury_host::SetBirthHook(&OnHostBirth);
        coop::bury_host::SetDrainHook(&OnHostDrain);
    } else {
        coop::bury_client::SetRowHook(&OnClientRow);
        coop::bury_client::SetBuriedHook(&OnClientBuried);
        coop::bury_client::SetGoneHook(&OnClientGone);
        coop::bury_client::SetDrainDoneHook(&OnClientDrainDone);
        coop::bury_client::SetSweepDoneHook(&OnClientSweepDone);
    }
}

void HostTick(coop::net::Session& s, uint64_t now) {
    if (ArmOfRow() == Arm::Sweep) {   // the client decides; the host has nothing to say
        g_over = true;
        return;
    }
    // The forcing row bury_force_wait needs a grab mound on the host before the joiner's drain: the pulled arm's own staging.
    if (ArmOfRow() == Arm::Join && ForceWaitRow() && !g_pulledStaged && !g_hostLive) return StagePulled();
    // The forced wait ends at the prop lane's bracket: a drain-done that does not go within the bound after the slot is world-ready
    // says INVALID (the hold never ended), never PASS or FAIL.
    if (ArmOfRow() == Arm::Join && ForceWaitRow() && g_pulledStaged && !g_hostLive && s.IsSlotWorldReady(1)) {
        if (g_waitMs == 0) g_waitMs = now;
        if (now - g_waitMs > kBoundMs)
            return Verdict(RV::Outcome::Invalid, "the host's drain-done never went within %llu s of the slot being world-ready",
                           static_cast<unsigned long long>(kBoundMs / 1000));
    }
    if (!g_hostLive || !s.IsSlotWorldReady(1)) return;
    if (now - g_liveMs > kBoundMs) return Verdict(RV::Outcome::Invalid, "no report from the client within %llu s of the drain",
                                                  static_cast<unsigned long long>(kBoundMs / 1000));
    std::string text;
    switch (ArmOfRow()) {
    case Arm::MoundCross:
        if (PS::Peek(kCrossReport, text)) JudgeCross(text);
        return;
    case Arm::Join:
        if (g_joinExpected && PS::Peek(kJoinReport, text)) JudgeJoin(text);
        return;
    case Arm::Pulled:
        if (!g_pulledStaged) return StagePulled();
        if (!g_holeMade && PS::Peek(kPulledHidden, text)) {
            if (text == "hidden") MakeHole();
            else Verdict(RV::Outcome::Invalid, "the client's prop copy was not hidden before the reveal (%s)", text.c_str());
        }
        return;
    default:
        return;   // sweep: the client decides
    }
}

void ClientTick(uint64_t now) {
    if (ArmOfRow() == Arm::Sweep) StageSweep();
    if (ArmOfRow() == Arm::Join) StageNear();
    if (g_readyMs == 0 && coop::net_pump::HasAnnouncedWorldReady()) g_readyMs = now;
    if (g_readyMs != 0 && now - g_readyMs > kBoundMs && (ArmOfRow() == Arm::Sweep || ArmOfRow() == Arm::Pulled))   // a bound only says INVALID
        Verdict(RV::Outcome::Invalid, "no verdict within %llu s of the client's world being announced", static_cast<unsigned long long>(kBoundMs / 1000));
    if (g_clientDrained && g_liveMs == 0) g_liveMs = now;
    if (g_clientDrained && now - g_liveMs > kBoundMs && ArmOfRow() == Arm::MoundCross && !g_reported)
        Verdict(RV::Outcome::Invalid, "no mound was born on the host within %llu s of the drain-done", static_cast<unsigned long long>(kBoundMs / 1000));
}

}  // namespace

void Tick(coop::net::Session* s) {
    if (ArmOfRow() == Arm::Off || !s || g_over) return;
    if (!g_started) {
        g_started = true;
        if (!PS::Begin(kTag)) {   // says its own INVALID
            g_over = true;
            return;
        }
    }
    const bool host = s->role() == coop::net::Role::Host;
    SetHooks(host);
    const uint64_t now = coop::net::NowMs();
    if (!host) ClientTick(now);
    if (!Due(now)) return;
    if (host) HostTick(*s, now);
}

void OnDisconnect() {
    g_started = g_over = g_hooked = false;
    g_hostLive = g_clientDrained = false;
    g_nextPoll = g_liveMs = g_readyMs = g_waitMs = 0;
    g_expectN = 0;
    for (Expect& e : g_expect) e = Expect{};
    g_reported = false;
    g_stage.Reset();
    g_stageSerial = 0;
    g_staged = false;
    g_stageWorld = 0;
    g_nearStaged = false;
    g_nearWorld = 0;
    g_nearHash = 0;
    g_stageQueued = false;
    g_joinExpected = false;
    g_joinPlaces.clear();
    g_joinCount = 0;
    g_joinDigest = 0;
    g_mound.Reset();
    g_pulledStaged = g_holeMade = g_hiddenSent = false;
    g_cliId = 0;
}

}  // namespace coop::dev::bury_drill
