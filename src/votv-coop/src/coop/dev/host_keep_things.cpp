// coop/dev/host_keep_things.cpp -- see coop/dev/host_keep_things.h.

#include "coop/dev/host_keep_things.h"

#include "coffee_drill_detail.h"  // co-located private header: SpawnProp (a prop_C named by a row), KeyRides
#include "content_measure_detail.h"  // co-located private header: SpawnBoard, SpawnPen, Ready, Surface

#include "coop/creatures/npc_sync.h"
#include "coop/creatures/owner_entity_sync.h"
#include "coop/dev/set_clock.h"
#include "coop/dev/spawn_npc.h"
#include "coop/element/element.h"
#include "coop/element/registry.h"
#include "coop/interactables/device_occupancy.h"  // HolderOf
#include "coop/items/hook_anchor.h"
#include "coop/items/hook_retrieve.h"
#include "coop/net/session.h"
#include "coop/object_content/kinds/whiteboard.h"  // drill::KeyOf, ClaimKeyOf
#include "coop/player/players_registry.h"  // Local, Puppet, kMaxPeers
#include "coop/player/remote_player.h"
#include "coop/props/dingus_sync.h"
#include "coop/props/host_spawn_watcher.h"
#include "coop/props/prop_element_tracker.h"
#include "coop/props/prop_key_index.h"
#include "coop/props/prop_snapshot.h"  // IsBracketClosed: a joiner's snapshot is over
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"

#include "harness/autotest/peer_signal.h"

#include "ue_wrap/actors/dingus.h"
#include "ue_wrap/actors/hook.h"
#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"

#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <string>

namespace coop::dev::host_keep_things {
namespace {

namespace CD = coop::dev::coffee_drill::detail;
namespace D  = ue_wrap::dingus;
namespace DO = coop::device_occupancy;
namespace E  = ue_wrap::engine;
namespace EL = coop::element;
namespace H  = ue_wrap::hook;
namespace MD = coop::dev::content_measure::detail;
namespace OI = ue_wrap::object_index;
namespace PR = ue_wrap::prop;
namespace PS = harness::autotest::peer_signal;
namespace R  = ue_wrap::reflection;
namespace PT = coop::prop_element_tracker;
namespace RV = coop::rig_verdict;
namespace WBK = coop::object_content::whiteboard;
using Clock = std::chrono::steady_clock;

constexpr const char* kTag = "host-keep";
// The peers' marks: the host's staged things, the first client's sight of them, the host's records at the rejoin, the
// rejoiner's judgement, the host's removals. The last is host_keep_drill's own word for a host INVALID.
constexpr const char* kStagedSignal = "host-keep-things-staged";
constexpr const char* kShownSignal = "host-keep-things-shown";
constexpr const char* kRejoinSignal = "host-keep-things-rejoin";
constexpr const char* kJudgedSignal = "host-keep-things-judged";
constexpr const char* kRemovedSignal = "host-keep-things-removed";
constexpr const char* kHostSaidSignal = "host-keep-host-said";
// A time bound says INVALID only: a thing that was not staged, shown or removed in it is one the drill did not measure.
constexpr auto kStageBound = std::chrono::seconds(60);
constexpr auto kSightBound = std::chrono::seconds(90);
constexpr auto kPeerBound = std::chrono::seconds(240);
constexpr auto kEvery = std::chrono::milliseconds(250);
constexpr uint16_t kHookSeq = 0xFF02;  // the drill's hooks in the host's own owner space, clear of a player's
constexpr uint16_t kHookLoadingSeq = 0xFF03;
// A wisp ends within 100 m of a camera or by day, so the drill's is made at night, 150 m or more from every player.
constexpr float kNight = 0.95f;         // the clock, as a fraction of the day
constexpr float kWispPlace = 16000.f;   // from the host
constexpr float kWispAway = 15000.f;    // the least from a client's body
constexpr float kWispUp = 1500.f;       // it falls from here onto the ground there
constexpr float kWispNear = 10000.f;    // under this a camera ends it
constexpr const wchar_t* kWispCls = L"wisp_C";
constexpr const wchar_t* kEyerCls = L"eyer_C";
constexpr const wchar_t* kPineCls = L"prop_food_pinecone_C";
constexpr const wchar_t* kDingusCls = L"prop_dingus_C";

// eyer-alone is made with the host alone, so no first client is asked of it; hook-loading ends while the rejoiner loads, so
// it is judged by its absence alone.
enum Thing : int { kHook, kEyer, kWisp, kPine, kDingus, kEyerAlone, kHookLoading, kBoard, kThings };
constexpr const char* kNames[kThings] = {"hook", "eyer", "wisp", "pinecone", "dingus", "eyer-alone", "hook-loading", "board"};

enum class HostStep : uint8_t { WaitJoin, Staging, Staged, ReadAlone, WaitRejoin, AwaitJudged, Removing, Done };
enum class ClientStep : uint8_t { Join, AwaitStaged, Sight, AwaitRejoin, Judge, AwaitRemoved, Removed, Done };

// HOST: one thing made. `raw` is its identity for the lanes' tables and is never read through; `ref` says whether it lives.
struct Made {
    ue_wrap::CachedObjRef ref;
    void* raw = nullptr;
    bool staged = false;
    uint32_t num = 0;  // the eyes' sequence number, the wisp's and the pinecone's element id
    std::string key;   // the hook's and the dingus's save key
};

// HOST: the two cups a hook is tied between, once they lie still.
struct Pair {
    ue_wrap::CachedObjRef a, b;
    ue_wrap::FVector restA{}, restB{};
    bool restKnown = false, tied = false;
};

Clock::time_point g_next{};
Clock::time_point g_since{};

HostStep g_host = HostStep::WaitJoin;
Made g_made[kThings];
Pair g_pair, g_pairLoading;
ue_wrap::CachedObjRef g_witness;
MD::Board g_board;               // HOST: the whiteboard it draws on
ue_wrap::CachedObjRef g_pen;
bool g_penDown = false;
std::string g_witnessKey;
bool g_night = false, g_wispTried = false, g_loadingEnded = false;
int g_alone[kThings] = {};
uint32_t g_pineRemoved = 0;

ClientStep g_client = ClientStep::Join;
struct Ids {
    std::string hook, hookLoading, witness, dingus, board;
    uint32_t eyer = 0, eyerAlone = 0, wisp = 0, pine = 0;
} g_ids;
ue_wrap::FVector g_wispAt{};    // where the host's wisp stood at the rejoin
bool g_hostEndedLoading = false;
bool g_staged[kThings] = {}, g_seenFirst[kThings] = {};
int g_rejoined[kThings] = {};  // -1 not measured, 0 lacking, 1 shown
bool g_held[kThings] = {}, g_aliveOnHost[kThings] = {};
ue_wrap::CachedObjRef g_pineCopy;
bool g_witnessSeen = false;

std::string Narrow(const std::wstring& w) { return std::string(w.begin(), w.end()); }
std::wstring Widen(const std::string& s) { return std::wstring(s.begin(), s.end()); }

// The value of `name=` in a mark's text, empty when it is absent.
std::string Field(const std::string& text, const char* name) {
    const std::string lead = std::string(name) + "=";
    size_t at = 0;
    while ((at = text.find(lead, at)) != std::string::npos) {
        if (at == 0 || text[at - 1] == ' ') break;
        at += lead.size();
    }
    if (at == std::string::npos) return {};
    const size_t from = at + lead.size();
    return text.substr(from, text.find(' ', from) - from);
}

uint32_t Number(const std::string& text, const char* name) {
    return static_cast<uint32_t>(std::strtoul(Field(text, name).c_str(), nullptr, 10));
}

void ReadBits(const std::string& text, const char* name, bool (&out)[kThings]) {
    const std::string bits = Field(text, name);
    for (int t = 0; t < kThings; ++t) out[t] = t < static_cast<int>(bits.size()) && bits[t] == '1';
}

std::string Bits(const bool (&in)[kThings]) {
    std::string s;
    for (bool b : in) s += b ? '1' : '0';
    return s;
}

bool Elapsed(std::chrono::seconds bound) { return Clock::now() - g_since > bound; }

// ---- the host ----------------------------------------------------------------------------------------------------------

void HostSaysInvalid(const std::string& why) {
    RV::Say(kTag, RV::Outcome::Invalid, "%s", why.c_str());
    PS::Mark(kHostSaidSignal, "INVALID");
    g_host = HostStep::Done;
}

uint32_t PineEid() {
    const EL::ElementId eid = PT::GetPropElementIdForActor(g_made[kPine].raw);
    return eid == EL::kInvalidId ? 0u : static_cast<uint32_t>(eid);
}

// The lane's own record of a thing: what its join replay and its death word are read from.
bool Holds(int t) {
    const Made& m = g_made[t];
    if (!m.raw) return false;
    switch (t) {
    case kHook:
    case kHookLoading: return coop::hook_anchor::dev::Holds(m.raw);
    case kEyer:
    case kEyerAlone: return coop::owner_entity_sync::dev::OwnedSeq(m.raw) != 0;
    case kWisp: return coop::npc_sync::GetNpcIdForActor(m.raw) != EL::kInvalidId;
    case kBoard: return !m.key.empty() && DO::HolderOf(Widen(m.key).c_str()) == 0;
    case kPine: return PineEid() != 0 && coop::host_spawn_watcher::dev::Watches(PineEid());
    default:    return !m.key.empty() && coop::dingus_sync::dev::FoundHas(Widen(m.key));
    }
}

void Keep(int t, void* actor) {
    g_made[t].raw = actor;
    g_made[t].ref.Set(actor);
    if (!actor) UE_LOGW("host-keep: [H] THING %s was not staged: its spawn failed", kNames[t]);
}

void* SpawnOf(const wchar_t* cls, const ue_wrap::FVector& at) {
    void* c = OI::ClassByName(cls);
    if (!c) c = R::FindClass(cls);
    return c ? E::SpawnActor(c, at) : nullptr;
}

// A spot beside the host's player, in its own frame.
ue_wrap::FVector Beside(void* me, const ue_wrap::FVector& at, float fwd, float right, float up) {
    const ue_wrap::FVector f = E::GetActorForwardVector(me);
    return ue_wrap::FVector{at.X + f.X * fwd - f.Y * right, at.Y + f.Y * fwd + f.X * right, at.Z + up};
}

// Everything but the wisp is made beside the host's player, in one tick: two pairs of cups for the hooks and a fifth cup
// whose end marks the end of the removals, the pinecone, the dingus (marked found as the game's load marks one, so its
// birth is read found), the night eyes far behind the player so that nothing stares at them, and a whiteboard with a pen
// off to one side. The clock is set to night here, ahead of the wisp.
bool SpawnThings() {
    void* const me = coop::players::Registry::Get().Local();
    ue_wrap::FVector at{};
    if (!me || !E::TryGetActorLocation(me, at)) return false;
    const auto place = [&](float fwd, float right, float up) { return Beside(me, at, fwd, right, up); };
    g_night = coop::dev::set_clock::ApplyTimeFraction(kNight);
    g_pair.a.Set(CD::SpawnProp(L"prop_C", place(120.f, -45.f, 20.f), L"cup"));
    g_pair.b.Set(CD::SpawnProp(L"prop_C", place(120.f, 45.f, 20.f), L"cup"));
    g_pairLoading.a.Set(CD::SpawnProp(L"prop_C", place(-150.f, -45.f, 20.f), L"cup"));
    g_pairLoading.b.Set(CD::SpawnProp(L"prop_C", place(-150.f, 45.f, 20.f), L"cup"));
    g_witness.Set(CD::SpawnProp(L"prop_C", place(120.f, 160.f, 20.f), L"cup"));
    Keep(kPine, SpawnOf(kPineCls, place(250.f, -150.f, 100.f)));
    void* cls = OI::ClassByName(kDingusCls);
    if (!cls) cls = ue_wrap::asset_load::LoadObjectByPath(L"/Game/objects/prop_dingus.prop_dingus_C");
    void* dingus = cls ? E::SpawnActor(cls, place(200.f, 110.f, 0.f)) : nullptr;
    D::RefreshClasses();
    if (dingus && !D::MarkFound(dingus)) {
        UE_LOGW("host-keep: [H] THING dingus was not staged: it could not be marked found");
        E::DestroyActor(dingus);
        dingus = nullptr;
    }
    Keep(kDingus, dingus);
    Keep(kEyer, coop::dev::spawn_npc::SpawnAt(kEyerCls, place(-1500.f, 0.f, 0.f)));
    MD::SpawnPen(g_pen);
    Keep(kBoard, MD::SpawnBoard(g_board, 1) ? g_board.prop.Get() : nullptr);   // slot 1: beside the camera
    return true;
}

// Whether `at` is kWispAway or more over the ground from every client's body; false with no body to read.
bool ClearOfClients(const ue_wrap::FVector& at) {
    int bodies = 0;
    for (int i = 1; i < static_cast<int>(coop::players::kMaxPeers); ++i) {
        coop::RemotePlayer* const p = coop::players::Registry::Get().Puppet(static_cast<uint8_t>(i));
        ue_wrap::FVector body{};
        if (!p || !p->valid() || !E::TryGetActorLocation(p->actor(), body)) continue;
        ++bodies;
        const float dx = at.X - body.X, dy = at.Y - body.Y;
        if (dx * dx + dy * dy < kWispAway * kWispAway) return false;
    }
    return bodies > 0;
}

// The wisp, made while the client watches: the one that stands when it leaves. The first of eight directions clear of it. False
// while there is none, a client's body among the reasons: it comes with its first pose, after the join is over.
bool SpawnWisp() {
    void* const me = coop::players::Registry::Get().Local();
    ue_wrap::FVector at{};
    if (!g_night || !me || !E::TryGetActorLocation(me, at)) {
        UE_LOGW("host-keep: [H] THING wisp was not staged: %s", g_night ? "the host's player does not read"
                                                                       : "the clock was not set to night");
        return true;
    }
    for (int d = 0; d < 8; ++d) {
        const float turn = static_cast<float>(d) * 0.785398f;
        const ue_wrap::FVector spot{at.X + std::cos(turn) * kWispPlace, at.Y + std::sin(turn) * kWispPlace,
                                    at.Z + kWispUp};
        if (!ClearOfClients(spot)) continue;
        Keep(kWisp, coop::dev::spawn_npc::SpawnAt(kWispCls, spot));
        UE_LOGI("host-keep: [H] the wisp is made at (%.0f,%.0f,%.0f), %.0f m from the host", spot.X, spot.Y, spot.Z,
                kWispPlace / 100.f);
        return true;
    }
    return false;
}

// Whether the wisp has touched down: its own `landed` flag, which its tick sets once its movement finds a floor.
bool Landed(void* wisp) {
    int32_t off = -1;
    uint8_t mask = 0;
    return wisp && R::FindBoolProperty(R::ClassOf(wisp), L"landed", off, mask) && off >= 0 &&
           (static_cast<const uint8_t*>(wisp)[off] & mask) != 0;
}

// The two cups lie still: neither moved since the last look.
bool CupsAtRest(Pair& p) {
    ue_wrap::FVector a{}, b{};
    if (!p.a.Get() || !p.b.Get() || !E::TryGetActorLocation(p.a.Get(), a) || !E::TryGetActorLocation(p.b.Get(), b))
        return false;
    const auto near = [](const ue_wrap::FVector& v, const ue_wrap::FVector& w) {
        const float dx = v.X - w.X, dy = v.Y - w.Y, dz = v.Z - w.Z;
        return dx * dx + dy * dy + dz * dz < 0.25f;
    };
    const bool still = p.restKnown && near(a, p.restA) && near(b, p.restB);
    p.restA = a;
    p.restB = b;
    p.restKnown = true;
    return still;
}

// A hook between the two cups, handed to the lane as the host's own anchor: the hook lane adopts it on the spot.
void TieHook(int thing, Pair& p, uint16_t seq) {
    void* const a = p.a.Get();
    void* const b = p.b.Get();
    void* const mesh = a ? PR::GetStaticMesh(a) : nullptr;
    ue_wrap::FVector at{};
    if (!H::EnsureResolved() || !a || !b || !mesh || !E::TryGetActorLocation(a, at)) return;
    p.tied = true;
    void* const hook = H::SpawnCanonical(H::Kind::Hook, at, ue_wrap::FRotator{});
    Keep(thing, hook);
    if (!hook) return;
    if (!H::AttachHead(hook, a, mesh, {at.X, at.Y, at.Z + 35.f}, {0.f, 0.f, 1.f}, b, /*checkLen=*/false,
                       /*unfreezeFrozen=*/false) ||
        !H::WriteAttachedFlags(hook, true, true) ||
        coop::hook_anchor::SendCommit(seq, H::Kind::Hook, hook) != coop::hook_anchor::CommitResult::AdoptedLocally)
        UE_LOGW("host-keep: [H] the %s was made, and its lane did not adopt it", kNames[thing]);
}

// Whether life 1 still waits to stage `t`.
bool AwaitsStaging(int t) {
    if (g_made[t].staged || t == kEyerAlone) return false;
    if (g_made[t].raw) return true;
    return (t == kHook && !g_pair.tied) || (t == kHookLoading && !g_pairLoading.tied) || (t == kWisp && !g_wispTried);
}

// One pen-down on the board, as a player's: the board lane takes the claim and holds it while the stroke is open. The
// claim's class ends a turn at 300 s, well past the arm's judgement.
void PenDownOnBoard() {
    if (g_penDown || !MD::Ready(g_board)) return;
    void* const surface = MD::Surface(g_board);
    coop::object_content::Key key = 0;
    wchar_t claim[32];
    if (!WBK::drill::KeyOf(surface, key) || !WBK::drill::ClaimKeyOf(key, claim, 32)) return;
    g_penDown = true;
    g_made[kBoard].key = Narrow(claim);
    ue_wrap::whiteboard_draw::InitDraw(surface, true, g_pen.Get());
}

void StagingStep() {
    PenDownOnBoard();
    if (!g_pair.tied && CupsAtRest(g_pair)) TieHook(kHook, g_pair, kHookSeq);
    if (!g_pairLoading.tied && CupsAtRest(g_pairLoading)) TieHook(kHookLoading, g_pairLoading, kHookLoadingSeq);
    // Made once the first hook stands, so the client has had the night's clock when the wisp lands on it.
    if (!g_wispTried && g_pair.tied) g_wispTried = SpawnWisp();
    bool all = true;
    for (int t = 0; t < kThings; ++t) {
        Made& m = g_made[t];
        if (!AwaitsStaging(t)) continue;
        all = false;
        if (!m.ref.Alive()) continue;
        if (t == kHook || t == kHookLoading || t == kDingus) {   // the ones the rejoiner looks up by save key
            const std::wstring key = t == kDingus ? PR::GetInteractableKeyString(m.raw) : PR::GetActorSaveKeyString(m.raw);
            if (!CD::KeyRides(key)) continue;
            m.key = Narrow(key);
        }
        if (!Holds(t) || (t == kWisp && !Landed(m.raw))) continue;
        m.num = t == kEyer ? coop::owner_entity_sync::dev::OwnedSeq(m.raw)
                : t == kWisp ? static_cast<uint32_t>(coop::npc_sync::GetNpcIdForActor(m.raw))
                : t == kPine ? PineEid() : 0u;
        m.staged = true;
        UE_LOGI("host-keep: [H] THING %s staged: its lane holds it (number %u, key '%s')", kNames[t], m.num, m.key.c_str());
    }
    if (g_witnessKey.empty() && g_witness.Get()) {
        const std::wstring key = PR::GetInteractableKeyString(g_witness.Get());
        if (CD::KeyRides(key)) g_witnessKey = Narrow(key);
    }
    if ((!all || g_witnessKey.empty()) && !Elapsed(kStageBound)) return;
    bool staged[kThings] = {};
    bool any = false;
    for (int t = 0; t < kThings; ++t) {
        staged[t] = g_made[t].staged;
        any = any || staged[t];
        if (!staged[t] && g_made[t].raw)
            UE_LOGW("host-keep: [H] THING %s was not staged: in %lld s its lane did not hold it%s", kNames[t],
                    static_cast<long long>(kStageBound.count()), t == kWisp ? " landed" : "");
    }
    if (g_pair.tied && !g_wispTried)
        UE_LOGW("host-keep: [H] THING wisp was not staged: no client's body to be clear of, or no spot clear of it");
    if (!g_pair.tied || !g_pairLoading.tied)
        UE_LOGW("host-keep: [H] a hook was not staged: its cups never lay still, or the hook class did not resolve (the "
                "wisp waits for the first)");
    if (!any || g_witnessKey.empty()) {
        HostSaysInvalid(any ? "the witness cup never had a key, so no removal could be judged"
                            : "no thing at all was staged");
        return;
    }
    PS::Mark(kStagedSignal, "ok=" + Bits(staged) + " hk=" + g_made[kHook].key + " wk=" + g_witnessKey +
                                " ey=" + std::to_string(g_made[kEyer].num) + " wi=" + std::to_string(g_made[kWisp].num) +
                                " pc=" + std::to_string(g_made[kPine].num) + " dk=" + g_made[kDingus].key +
                                " h2=" + g_made[kHookLoading].key + " bk=" + g_made[kBoard].key);
    g_host = HostStep::Staged;
}

// The night eyes made with the host alone: no client watched them, and the rejoiner must be shown them all the same.
void MakeEyerAlone() {
    void* const me = coop::players::Registry::Get().Local();
    ue_wrap::FVector at{};
    if (!me || !E::TryGetActorLocation(me, at)) return;
    Keep(kEyerAlone, coop::dev::spawn_npc::SpawnAt(kEyerCls, Beside(me, at, -1500.f, 400.f, 0.f)));
    Made& m = g_made[kEyerAlone];
    m.staged = m.ref.Alive();
    m.num = m.staged ? coop::owner_entity_sync::dev::OwnedSeq(m.raw) : 0u;
    g_alone[kEyerAlone] = m.staged && Holds(kEyerAlone) ? 1 : 0;
    UE_LOGI("host-keep: [H] THING eyer-alone made with the host alone (made=%d, its lane holds it=%d, number %u)",
            m.staged ? 1 : 0, g_alone[kEyerAlone], m.num);
}

void RejoinStep() {
    bool staged[kThings] = {}, held[kThings] = {}, alive[kThings] = {};
    for (int t = 0; t < kThings; ++t) {
        const Made& m = g_made[t];
        staged[t] = m.staged;
        alive[t] = m.staged && m.ref.Alive();
        held[t] = alive[t] && Holds(t);
        UE_LOGI("host-keep: [H] THING %s before=%d alone=%d rejoined=%d", kNames[t], staged[t] ? 1 : 0, g_alone[t],
                held[t] ? 1 : 0);
    }
    // A record that was rebuilt may carry a new number; a record that is gone leaves the staged one.
    const uint32_t eyer = alive[kEyer] ? coop::owner_entity_sync::dev::OwnedSeq(g_made[kEyer].raw) : 0u;
    const EL::ElementId wisp = alive[kWisp] ? coop::npc_sync::GetNpcIdForActor(g_made[kWisp].raw) : EL::kInvalidId;
    const uint32_t pine = alive[kPine] ? PineEid() : 0u;
    const uint32_t eyerAlone = alive[kEyerAlone] ? coop::owner_entity_sync::dev::OwnedSeq(g_made[kEyerAlone].raw) : 0u;
    ue_wrap::FVector wispAt{};
    if (alive[kWisp]) E::TryGetActorLocation(g_made[kWisp].raw, wispAt);
    PS::Mark(kRejoinSignal,
             "held=" + Bits(held) + " alive=" + Bits(alive) + " ey=" + std::to_string(eyer ? eyer : g_made[kEyer].num) +
                 " wi=" + std::to_string(wisp == EL::kInvalidId ? g_made[kWisp].num : static_cast<uint32_t>(wisp)) +
                 " pc=" + std::to_string(pine ? pine : g_made[kPine].num) +
                 " e2=" + std::to_string(eyerAlone ? eyerAlone : g_made[kEyerAlone].num) +
                 " ea=" + (staged[kEyerAlone] ? "1" : "0") + " h2g=" + (g_loadingEnded ? "1" : "0") +
                 " wx=" + std::to_string(std::lround(wispAt.X)) + " wy=" + std::to_string(std::lround(wispAt.Y)) +
                 " wz=" + std::to_string(std::lround(wispAt.Z)));
    g_since = Clock::now();
    g_host = HostStep::AwaitJudged;
}

// The host takes down the hook by its actor's end, and the pinecone by the lifespan expiry it ends by on its own.
void RemoveThings() {
    if (g_made[kHook].staged && g_made[kHook].ref.Alive()) E::DestroyActor(g_made[kHook].raw);
    g_pineRemoved = 0;
    if (g_made[kPine].staged && g_made[kPine].ref.Alive()) {
        g_pineRemoved = PineEid();
        if (!E::SetActorLifeSpan(g_made[kPine].raw, 0.1f))
            UE_LOGW("host-keep: [H] the pinecone's lifespan could not be set");
    }
    UE_LOGI("host-keep: [H] the rejoiner judged what it holds; the host takes down its hook and ends its pinecone");
    g_since = Clock::now();
    g_host = HostStep::Removing;
}

// The witness cup goes only once every word the two removals could cause is behind the host: both actors are dead (the
// hook's end is handed out at the next tick's drain), the pinecone's lane row is spent and its element reaped. Its destroy
// rides the same ordered lane, so the client that no longer holds it has had whatever was sent about the other two.
void RemovingStep() {
    const bool hookDone = !g_made[kHook].staged || !g_made[kHook].ref.Alive();
    const bool pineDone = !g_made[kPine].staged ||
                          (!g_made[kPine].ref.Alive() &&
                           (!g_pineRemoved || (!coop::host_spawn_watcher::dev::Watches(g_pineRemoved) &&
                                               !EL::Registry::Get().Get(g_pineRemoved))));
    if (!hookDone || !pineDone) {
        if (Elapsed(kSightBound))
            HostSaysInvalid(std::string("the host's own removal did not finish: ") + (hookDone ? "pinecone" : "hook"));
        return;
    }
    if (g_witness.Get()) E::DestroyActor(g_witness.Get());
    PS::Mark(kRemovedSignal, "removed");
    g_host = HostStep::Done;
}

void HostTick(coop::net::Session& s) {
    std::string said;
    switch (g_host) {
    case HostStep::WaitJoin:
    case HostStep::WaitRejoin:
        for (int i = 1; i < static_cast<int>(coop::players::kMaxPeers); ++i)
            if (s.IsSlotWorldReady(i) && coop::prop_snapshot::IsBracketClosed(i)) {
                if (g_host == HostStep::WaitRejoin) {
                    RejoinStep();
                } else if (SpawnThings()) {
                    UE_LOGI("host-keep: [H] slot %d's join is over; the things are made beside the host", i);
                    g_since = Clock::now();
                    g_host = HostStep::Staging;
                }
                return;
            }
        if (g_host == HostStep::WaitRejoin && Elapsed(kPeerBound)) HostSaysInvalid("no client rejoined the lone host");
        return;
    case HostStep::Staging:
        StagingStep();
        return;
    case HostStep::ReadAlone:
        for (int t = 0; t < kThings; ++t) g_alone[t] = g_made[t].staged && g_made[t].ref.Alive() && Holds(t) ? 1 : 0;
        UE_LOGI("host-keep: [H] the host is alone; its lanes hold hook=%d eyer=%d wisp=%d pinecone=%d dingus=%d "
                "hook-loading=%d board=%d", g_alone[kHook], g_alone[kEyer], g_alone[kWisp], g_alone[kPine], g_alone[kDingus],
                g_alone[kHookLoading], g_alone[kBoard]);
        MakeEyerAlone();
        g_since = Clock::now();
        g_host = HostStep::WaitRejoin;
        return;
    case HostStep::AwaitJudged:
        if (PS::Peek(kJudgedSignal, said)) RemoveThings();
        else if (Elapsed(kPeerBound)) HostSaysInvalid("the rejoiner never said what it holds");
        return;
    case HostStep::Removing:
        RemovingStep();
        return;
    default:
        return;
    }
}

// ---- the client --------------------------------------------------------------------------------------------------------

bool IsOfClass(void* actor, const wchar_t* cls) { return actor && R::ClassNameOf(actor) == cls; }

// Whether this peer's world holds the thing the host named.
bool Shown(int t) {
    switch (t) {
    case kHook:
        return coop::hook_retrieve::FindHook(Widen(g_ids.hook)) != nullptr;
    case kHookLoading:
        return coop::hook_retrieve::FindHook(Widen(g_ids.hookLoading)) != nullptr;
    case kEyer:
        return coop::owner_entity_sync::dev::MirrorLive(0, static_cast<uint16_t>(g_ids.eyer));
    case kEyerAlone:
        return coop::owner_entity_sync::dev::MirrorLive(0, static_cast<uint16_t>(g_ids.eyerAlone));
    case kBoard:
        return DO::HolderOf(Widen(g_ids.board).c_str()) == 0;   // the host holds it, as this peer was told
    case kWisp:
        return IsOfClass(EL::LiveActorOfType(g_ids.wisp, EL::ElementType::Npc), kWispCls);
    case kPine:
        return IsOfClass(EL::LivePropActor(g_ids.pine), kPineCls);
    default: {
        void* const d = coop::prop_key_index::Find(Widen(g_ids.dingus));
        return d && D::IsDingus(d) && D::ReadFound(d) == 1;
    }
    }
}

bool WitnessHere() { return coop::prop_key_index::Find(Widen(g_ids.witness)) != nullptr; }

int LivePinecones() {
    int n = 0;
    if (void* const cls = OI::ClassByName(kPineCls))
        OI::ForEachInstance(cls, [](void* ctx, void* o, int32_t) {
            if (R::IsLive(o) && !R::NameStartsWith(R::NameOf(o), L"Default__")) ++*static_cast<int*>(ctx);
        }, &n);
    return n;
}

// How this peer got its hook: a mirror the lane built carries skipSave, one the joiner's save loaded does not.
const char* HookCopyKind() {
    void* const hook = coop::hook_retrieve::FindHook(Widen(g_ids.hook));
    int32_t off = -1;
    uint8_t mask = 0;
    if (!hook || !R::FindBoolProperty(R::ClassOf(hook), L"skipSave", off, mask) || off < 0) return "unread";
    return (static_cast<const uint8_t*>(hook)[off] & mask) ? "a mirror" : "loaded by the save";
}

// The first client: each staged thing is seen here, then the rig kills this client.
void SightStep() {
    bool all = true;
    for (int t = 0; t < kThings; ++t) {
        if (!g_staged[t] || g_seenFirst[t]) continue;
        g_seenFirst[t] = Shown(t);
        all = all && g_seenFirst[t];
    }
    g_witnessSeen = g_witnessSeen || WitnessHere();
    if ((!all || !g_witnessSeen) && !Elapsed(kSightBound)) return;
    for (int t = 0; t < kThings; ++t)
        if (g_staged[t] && !g_seenFirst[t])
            UE_LOGW("host-keep: [C] THING %s was never shown to the first client in %lld s", kNames[t],
                    static_cast<long long>(kSightBound.count()));
    PS::Mark(kShownSignal, "seen=" + Bits(g_seenFirst));
    UE_LOGI("host-keep: LIFE1 DONE -- this client shows the host's things, seen=%s (hook eyer wisp pinecone dingus "
            "eyer-alone hook-loading board); the rig kills this client", Bits(g_seenFirst).c_str());
    g_client = ClientStep::Done;
}

// Whether the second hook's end can be judged here: the host staged it, the first client showed it and the host ended it
// while this client loaded.
bool LoadingJudged() { return g_staged[kHookLoading] && g_seenFirst[kHookLoading] && g_hostEndedLoading; }

// The one line of the verdict: every thing lacking or kept past its removal, and every thing not measured.
void SayVerdict(const std::string& arm, int hookGone, int pineGone, int loadingGone) {
    std::string lacks, kept, unmeasured;
    const auto add = [](std::string& list, const char* what) { list += list.empty() ? what : std::string(", ") + what; };
    for (int t = 0; t < kThings; ++t) {
        if (t == kHookLoading) continue;   // judged by its absence, below
        if (g_rejoined[t] == 0) add(lacks, kNames[t]);
        else if (g_rejoined[t] < 0) add(unmeasured, kNames[t]);
    }
    if (g_rejoined[kHook] == 1 && hookGone == 0) add(kept, "hook");
    if (g_rejoined[kPine] == 1 && pineGone == 0) add(kept, "pinecone");
    if (g_rejoined[kHook] == 1 && hookGone < 0) add(unmeasured, "hook removal");
    if (g_rejoined[kPine] == 1 && pineGone < 0) add(unmeasured, "pinecone removal");
    if (loadingGone == 0) add(kept, "hook-loading");
    if (loadingGone < 0) add(unmeasured, "hook-loading removal");
    std::string why;
    if (!lacks.empty()) why += "the lone rejoiner lacks: " + lacks + ". ";
    if (!kept.empty()) why += "It still holds what the host removed: " + kept + ". ";
    if (!unmeasured.empty()) why += "Not measured: " + unmeasured + ".";
    if (!lacks.empty() || !kept.empty())
        RV::Say(kTag, RV::Outcome::Fail, "arm %s: %s", arm.c_str(), why.c_str());
    else if (!unmeasured.empty())
        RV::Say(kTag, RV::Outcome::Invalid, "arm %s: %s", arm.c_str(), why.c_str());
    else
        RV::Say(kTag, RV::Outcome::Pass, "arm %s: the lone rejoiner shows the hook, both eyes, the wisp, the pinecone and "
                "the dingus, reads the host as the board's holder, and the host's three removals reached it", arm.c_str());
    g_client = ClientStep::Done;
}

// How far this client's camera stands from the wisp: its copy here, else where the host said it is.
float DistanceToWisp() {
    ue_wrap::FVector wisp = g_wispAt;
    if (void* const copy = EL::LiveActorOfType(g_ids.wisp, EL::ElementType::Npc)) E::TryGetActorLocation(copy, wisp);
    const ue_wrap::FVector eye = E::GetCameraLocation();
    const float dx = wisp.X - eye.X, dy = wisp.Y - eye.Y, dz = wisp.Z - eye.Z;
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

// The rejoiner: a thing shown is shown; one not shown whose record the host no longer holds can never be sent, so it is
// lacking at once; one the host holds is waited for. The first thing found lacking decides the arm: the verdict is said
// then and no removal leg runs.
void JudgeStep(const std::string& arm) {
    // A wisp ends itself within 100 m of a camera, each machine's copy by its own: a rejoiner nearer says nothing of it.
    const float away = g_staged[kWisp] ? DistanceToWisp() : 0.f;
    const bool wispNear = g_staged[kWisp] && g_aliveOnHost[kWisp] && away < kWispNear;
    bool all = true, lacking = false;
    for (int t = 0; t < kThings; ++t) {
        const bool asked = t == kEyerAlone || g_seenFirst[t];
        if (t == kHookLoading || g_rejoined[t] >= 0 || !g_staged[t] || !asked || !g_aliveOnHost[t]) continue;
        if (t == kWisp && wispNear) continue;
        if (Shown(t)) g_rejoined[t] = 1;
        else if (!g_held[t]) g_rejoined[t] = 0;
        else all = false;
        lacking = lacking || g_rejoined[t] == 0;
    }
    g_witnessSeen = g_witnessSeen || WitnessHere();
    if (!lacking && (!all || !g_witnessSeen) && !Elapsed(kSightBound)) return;
    if (g_staged[kWisp]) UE_LOGI("host-keep: [C] the rejoiner stands %.0f m from the wisp", away / 100.f);
    for (int t = 0; t < kThings; ++t) {
        if (t == kHookLoading) continue;
        UE_LOGI("host-keep: [C] THING %s before=%d alone=-1 rejoined=%d", kNames[t], g_seenFirst[t] ? 1 : 0, g_rejoined[t]);
        if (g_rejoined[t] >= 0) continue;
        UE_LOGW("host-keep: [C] THING %s not measured: %s", kNames[t],
                !g_staged[t] ? "the host did not stage it"
                : t == kWisp && wispNear ? "this client stands under 100 m from it, where a wisp ends by its camera"
                : !g_seenFirst[t] && t != kEyerAlone ? "the first client never showed it"
                : !g_aliveOnHost[t] ? "it ended on the host before the rejoin"
                : lacking ? "another thing was found lacking before this client showed it"
                          : "the host holds it and this client never showed it");
    }
    UE_LOGI("host-keep: [C] the hook's copy here is %s; %d pinecone(s) live in this world", HookCopyKind(), LivePinecones());
    if (g_rejoined[kPine] == 1) g_pineCopy.Set(EL::LivePropActor(g_ids.pine));
    PS::Mark(kJudgedSignal, "judged");
    // The arm has failed already, or no removal can be judged here: nothing can change.
    if (lacking || (g_rejoined[kHook] != 1 && g_rejoined[kPine] != 1 && !LoadingJudged())) {
        SayVerdict(arm, -1, -1, -1);
        return;
    }
    g_since = Clock::now();
    g_client = ClientStep::AwaitRemoved;
}

void ClientTick(int life, const std::string& arm) {
    if (g_client == ClientStep::Done) return;
    if (g_client == ClientStep::Join) {
        if (!coop::net_pump::HasAnnouncedWorldReady() ||
            coop::join_progress::CurrentPhase() != coop::join_progress::Phase::Idle)
            return;
        g_since = Clock::now();
        g_client = life == 1 ? ClientStep::AwaitStaged : ClientStep::AwaitRejoin;
        return;
    }
    std::string text, first, staged;
    if (PS::Peek(kHostSaidSignal, text)) {
        UE_LOGI("host-keep: [C] the host judged %s -- this client's wait ends (life %d)", text.c_str(), life);
        g_client = ClientStep::Done;
        return;
    }
    switch (g_client) {
    case ClientStep::AwaitStaged:
    case ClientStep::AwaitRejoin: {
        const bool rejoin = g_client == ClientStep::AwaitRejoin;
        if (!PS::Peek(kStagedSignal, staged) ||
            (rejoin && (!PS::Peek(kShownSignal, first) || !PS::Peek(kRejoinSignal, text)))) {
            if (Elapsed(kPeerBound)) {
                RV::Say(kTag, RV::Outcome::Invalid, "the host's word of its things did not arrive (life %d)", life);
                g_client = ClientStep::Done;
            }
            return;
        }
        ReadBits(staged, "ok", g_staged);
        g_ids.hook = Field(staged, "hk");
        g_ids.witness = Field(staged, "wk");
        g_ids.dingus = Field(staged, "dk");
        g_ids.hookLoading = Field(staged, "h2");
        g_ids.board = Field(staged, "bk");
        const std::string& numbers = rejoin ? text : staged;
        g_ids.eyer = Number(numbers, "ey");
        g_ids.wisp = Number(numbers, "wi");
        g_ids.pine = Number(numbers, "pc");
        if (rejoin) {
            ReadBits(first, "seen", g_seenFirst);
            ReadBits(text, "held", g_held);
            ReadBits(text, "alive", g_aliveOnHost);
            for (int& r : g_rejoined) r = -1;
            g_staged[kEyerAlone] = Field(text, "ea") == "1";
            g_ids.eyerAlone = Number(text, "e2");
            g_hostEndedLoading = Field(text, "h2g") == "1";
            g_wispAt = {std::strtof(Field(text, "wx").c_str(), nullptr), std::strtof(Field(text, "wy").c_str(), nullptr),
                        std::strtof(Field(text, "wz").c_str(), nullptr)};
        }
        g_since = Clock::now();
        g_client = rejoin ? ClientStep::Judge : ClientStep::Sight;
        return;
    }
    case ClientStep::Sight:
        SightStep();
        return;
    case ClientStep::Judge:
        JudgeStep(arm);
        return;
    case ClientStep::AwaitRemoved:
        if (g_witnessSeen && PS::Peek(kRemovedSignal, text) && !WitnessHere()) {
            g_client = ClientStep::Removed;   // one more look, so the words that came with the witness's are applied
            return;
        }
        if (!g_witnessSeen || Elapsed(kSightBound)) {
            UE_LOGW("host-keep: [C] the removals are not judged: the witness cup %s",
                    g_witnessSeen ? "never went" : "never came");
            SayVerdict(arm, -1, -1, -1);
        }
        return;
    case ClientStep::Removed: {
        const int hookGone = g_rejoined[kHook] != 1 ? -1
                             : coop::hook_retrieve::FindHook(Widen(g_ids.hook)) ? 0 : 1;
        const int pineGone = g_rejoined[kPine] != 1 ? -1 : g_pineCopy.Alive() ? 0 : 1;
        const int loadingGone = !LoadingJudged() ? -1 : Shown(kHookLoading) ? 0 : 1;
        UE_LOGI("host-keep: [C] THING hook gone=%d", hookGone);
        UE_LOGI("host-keep: [C] THING pinecone gone=%d", pineGone);
        UE_LOGI("host-keep: [C] THING hook-loading gone=%d", loadingGone);
        SayVerdict(arm, hookGone, pineGone, loadingGone);
        return;
    }
    default:
        return;
    }
}

}  // namespace

void Tick(coop::net::Session& session, int life, const std::string& arm) {
    const auto now = Clock::now();
    if (now < g_next) return;
    g_next = now + kEvery;
    if (session.role() == coop::net::Role::Host) HostTick(session);
    else ClientTick(life, arm);
}

void NoteHostAlone() {
    if (g_host != HostStep::Staged) return;
    UE_LOGI("host-keep: [H] the last client left; what the lanes still hold is read after the teardown");
    g_host = HostStep::ReadAlone;
}

// The rejoiner's save holds the second hook and the rejoiner is loading it: the hook ends now.
void NoteCaptured() {
    Made& m = g_made[kHookLoading];
    if (g_host != HostStep::WaitRejoin || g_loadingEnded || !m.staged || !m.ref.Alive()) return;
    E::DestroyActor(m.raw);
    g_loadingEnded = true;
    UE_LOGI("host-keep: [H] the rejoiner's save is cut with the second hook in it; the host takes that hook down");
}

}  // namespace coop::dev::host_keep_things
