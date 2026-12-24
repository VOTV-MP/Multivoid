// coop/dev/mirror_sim_census.cpp -- see coop/dev/mirror_sim_census.h.

#include "coop/dev/mirror_sim_census.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_chat.h"
#include "coop/dev/drill_props.h"
#include "coop/element/element.h"
#include "coop/element/registry.h"
#include "coop/net/net_clock.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/props/join_membership_sweep.h"
#include "coop/props/prop_drive_stream.h"
#include "coop/props/remote_prop.h"
#include "coop/session/host_world_settle.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"
#include "coop/text/utf8_codec.h"
#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/sdk_profile_names.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_attach.h"
#include "ue_wrap/engine/engine_physics.h"
#include "ue_wrap/engine/world_identity.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace coop::dev::mirror_sim_census {
namespace {

namespace E  = ue_wrap::engine;
namespace R  = ue_wrap::reflection;
namespace P  = ue_wrap::prop;
namespace PN = ue_wrap::profile::name;

constexpr uint64_t kSettledBoundMs = 120000;  // to the settled world: from the first client tick, and past count 2's time
constexpr uint64_t kSecondAfterMs = 60000;
constexpr int      kMinProps = 100;
constexpr size_t   kClassLines = 40;
constexpr uint64_t kRestBoundMs = 120000;     // HOST: the spawn to both props lying still
constexpr uint64_t kRestEveryMs = 250;
constexpr int      kRestReads = 4;
constexpr float    kRestMoveCm = 1.f;
constexpr const char* kKeysLine = "mirror_sim props ";

// ---- One prop, as the census reads it ----

struct Reads {
    bool root, mesh, isStatic, frozen, sleep, parked, driven, attached, child;
    bool Sim() const { return root || mesh; }
    bool Explained() const { return isStatic || frozen || sleep || parked || driven || attached; }
};

Reads ReadProp(void* actor) {
    Reads r{};
    r.root = E::IsActorRootSimulatingPhysics(actor);
    r.mesh = E::IsComponentSimulatingPhysics(P::GetStaticMesh(actor));
    r.isStatic = P::IsStatic(actor);
    r.frozen = P::IsFrozen(actor);
    r.sleep = P::IsSleeping(actor);
    r.parked = coop::prop_drive_stream::IsParked(actor);
    r.driven = coop::remote_prop::IsActorUnderAnyDrive(actor);
    void* parent = nullptr;
    r.attached = E::GetAttachParentActor(actor, parent) && parent;
    r.child = E::IsChildActor(actor);
    return r;
}

// The props of one class in one list, with the first of them as its example.
struct Tally {
    int      n = 0, simulating = 0, isStatic = 0, frozen = 0, sleep = 0, parked = 0, driven = 0, attached = 0, child = 0;
    uint32_t eid = 0;
    void*    example = nullptr;

    void Add(const Reads& r, uint32_t id, void* actor) {
        if (n++ == 0) {
            eid = id;
            example = actor;
        }
        simulating += r.Sim();
        isStatic += r.isStatic;
        frozen += r.frozen;
        sleep += r.sleep;
        parked += r.parked;
        driven += r.driven;
        attached += r.attached;
        child += r.child;
    }
};
using Classes = std::map<std::wstring, Tally>;

// The largest classes first, at most kClassLines of them, then how many were cut. In the tick that filled `classes`.
void PrintClasses(int count, const char* list, const Classes& classes) {
    std::vector<std::pair<std::wstring, Tally>> rows(classes.begin(), classes.end());
    std::stable_sort(rows.begin(), rows.end(), [](const auto& a, const auto& b) { return a.second.n > b.second.n; });
    for (size_t i = 0; i < rows.size() && i < kClassLines; ++i) {
        const Tally& t = rows[i].second;
        UE_LOGI("mirror_sim: count=%d %s class=%ls n=%d simulating=%d static=%d frozen=%d sleep=%d parked=%d driven=%d "
                "attached=%d child=%d eid=%u key=%ls", count, list, rows[i].first.c_str(), t.n, t.simulating, t.isStatic,
                t.frozen, t.sleep, t.parked, t.driven, t.attached, t.child, t.eid, P::GetKeyString(t.example).c_str());
    }
    if (rows.size() > kClassLines)
        UE_LOGI("mirror_sim: count=%d %s classes cut=%zu", count, list, rows.size() - kClassLines);
}

// ---- The two staged props ----

struct Staged {
    const char*    name;
    const wchar_t* path;
    float          dx, dy;  // from the KPP gate anchor
};
// 5 and 6 m from the anchor, at right angles to its line to the world's origin, to be out of a walker's way.
constexpr Staged kStaged[2] = {
    {"pack", L"/Game/objects/prop_backpack.prop_backpack_C", 440.f, 237.f},
    {"glasses", L"/Game/objects/prop_equipment_nightGlasses.prop_equipment_nightGlasses_C", 528.f, 284.f},
};

// ---- HOST: stands the two, waits for them to lie still, tells a world-ready guest their keys ----

enum class HostStep : uint8_t { Wait, Rest, Tell, Done };
struct Host {  // one per world: the two stay stood for a rejoin, told again as each guest's world is ready
    uint32_t              world = 0;
    HostStep              step = HostStep::Wait;
    uint64_t              startMs = 0, nextMs = 0;
    ue_wrap::CachedObjRef actor[2];
    ue_wrap::FVector      last[2]{};
    int                   rest[2] = {0, 0};
    std::string           line;
    bool                  told[coop::net::kMaxPeers] = {};
};
Host g_host;

void HostInvalid(const std::string& why) {
    UE_LOGW("mirror_sim: DONE INVALID %s", why.c_str());
    g_host.step = HostStep::Done;
}

void HostStand() {
    void* const me = coop::players::Registry::Get().Local();
    if (!me) return;
    for (int i = 0; i < 2; ++i) {
        void* const cls = ue_wrap::asset_load::LoadObjectByPath(kStaged[i].path);
        if (!cls) return HostInvalid(std::string("the class of the ") + kStaged[i].name + " does not load");
        void* actor = nullptr;
        const auto drop = coop::dev::drill_props::DropOnFloor(me, cls, nullptr, PN::kKPPSpawnX + kStaged[i].dx,
                                                              PN::kKPPSpawnY + kStaged[i].dy, PN::kKPPSpawnZ + 200.f,
                                                              600.f, 40.f, 30.f, &actor);
        if (drop != coop::dev::drill_props::Drop::Spawned)
            return HostInvalid(std::string(drop == coop::dev::drill_props::Drop::NoFloor ? "no floor under the "
                                                                                         : "no spawn of the ") +
                               kStaged[i].name);
        g_host.actor[i].Set(actor);
    }
    g_host.startMs = coop::net::NowMs();
    g_host.step = HostStep::Rest;
}

// Both lie still once kRestReads reads in a row find no body awake and the actor where it was, each with its eid and key.
void HostRest() {
    const uint64_t now = coop::net::NowMs();
    if (now < g_host.nextMs) return;
    g_host.nextMs = now + kRestEveryMs;
    uint32_t eid[2] = {0, 0};
    std::wstring key[2];
    bool still = true;
    for (int i = 0; i < 2; ++i) {
        void* const actor = g_host.actor[i].Get();
        ue_wrap::FVector at{};
        if (!actor || !E::TryGetActorLocation(actor, at))
            return HostInvalid(std::string("the ") + kStaged[i].name + " is gone");
        const float moved = std::hypot(at.X - g_host.last[i].X, at.Y - g_host.last[i].Y, at.Z - g_host.last[i].Z);
        g_host.last[i] = at;
        g_host.rest[i] = E::ReadActorRootBodyAwake(actor) == 0 && moved < kRestMoveCm ? g_host.rest[i] + 1 : 0;
        eid[i] = coop::element::Registry::Get().EidForActor(actor);
        key[i] = P::GetKeyString(actor);
        still = still && g_host.rest[i] >= kRestReads && eid[i] != coop::element::kInvalidId && !key[i].empty() &&
                key[i] != L"None";
    }
    if (!still) {
        if (now - g_host.startMs > kRestBoundMs) HostInvalid("the two props never lay still with an eid and a key");
        return;
    }
    // A body that does not simulate reads as at rest too: the guest's copy of such a prop would answer nothing.
    for (int i = 0; i < 2; ++i)
        if (!ReadProp(g_host.actor[i].Get()).Sim())
            return HostInvalid(std::string("the host's own ") + kStaged[i].name + " does not simulate");
    UE_LOGI("mirror_sim: host stood pack eid=%u key=%ls glasses eid=%u key=%ls at rest", eid[0], key[0].c_str(), eid[1],
            key[1].c_str());
    g_host.line = std::string(kKeysLine) + "pack=" + coop::text::ToUtf8(key[0]) + " glasses=" + coop::text::ToUtf8(key[1]);
    g_host.step = HostStep::Tell;
}

void HostTick(coop::net::Session& s) {
    const uint32_t world = ue_wrap::world_identity::Generation();
    if (g_host.world != world) {
        g_host = Host{};
        g_host.world = world;
    }
    if (g_host.step == HostStep::Done) return;
    if (g_host.step != HostStep::Tell && s.connectedPeerCount() > 0)
        return HostInvalid("the peer came before the props lay still");
    switch (g_host.step) {
    case HostStep::Wait:
        if (coop::host_world_settle::Settled()) HostStand();
        return;
    case HostStep::Rest:
        return HostRest();
    case HostStep::Tell:
        for (int slot = 1; slot < coop::net::kMaxPeers; ++slot) {
            const bool ready = s.IsSlotWorldReady(slot);
            if (ready && !g_host.told[slot]) coop::dev::drill_chat::Say(g_host.line);
            g_host.told[slot] = ready;
        }
        return;
    case HostStep::Done:
        return;
    }
}

// ---- CLIENT: the two counts ----

struct Client {
    bool         started = false, done = false;
    uint64_t     startMs = 0, firstMs = 0;
    int          counts = 0;
    int          unexplained[2] = {-1, -1};  // -1: that count was not taken
    std::wstring keys[2];                    // the host's staged props; empty until its line is seen
    std::string  dead;                       // the staged props found not simulating
    std::string  missing;                    // why a staged prop was not read
};
Client g_client;

// The verdict, once. A failure already measured stands over a later reason to be invalid.
void Finish(const std::string& invalid) {
    g_client.done = true;
    const bool failed = g_client.unexplained[0] > 0 || g_client.unexplained[1] > 0 || !g_client.dead.empty();
    const std::string why = invalid.empty() ? g_client.missing : invalid;
    if (failed)
        UE_LOGW("mirror_sim: DONE FAIL UNEXPLAINED count1=%d count2=%d%s", g_client.unexplained[0],
                g_client.unexplained[1], g_client.dead.c_str());
    else if (!why.empty())
        UE_LOGW("mirror_sim: DONE INVALID %s", why.c_str());
    else
        UE_LOGI("mirror_sim: DONE PASS UNEXPLAINED is 0 in both counts, the pack and the glasses simulate");
}

void ReadKeys() {
    std::string rest;
    if (!g_client.keys[0].empty() || !coop::dev::drill_chat::SeenRestOf(kKeysLine, &rest)) return;
    const size_t pack = rest.find("pack=");
    const size_t glasses = rest.find(" glasses=");
    if (pack != 0 || glasses == std::string::npos) return;
    const auto wide = [](const std::string& s) { return std::wstring(s.begin(), s.end()); };  // a key is ASCII
    g_client.keys[0] = wide(rest.substr(5, glasses - 5));
    g_client.keys[1] = wide(rest.substr(glasses + 9));
}

void Count() {
    const int count = ++g_client.counts;
    ReadKeys();
    std::vector<coop::element::Registry::ActorIdPair> pairs;
    coop::element::Registry::Get().SnapshotActorsByType(coop::element::ElementType::Prop, pairs);
    void* const packBase = ue_wrap::object_index::ClassByName(L"prop_backpack_C");
    void* const equipBase = ue_wrap::object_index::ClassByName(L"prop_equipment_C");

    Tally notSim;  // the props that do not simulate, by reason
    int props = 0, simulating = 0, unexplained = 0, rootOnly = 0, meshOnly = 0;
    Classes loose, parked, driven, equip;
    bool found[2] = {false, false};
    Reads staged[2] = {};
    for (const auto& a : pairs) {
        if (!a.actor || !R::IsLiveByIndex(a.actor, a.internalIdx) || !P::IsDescendantOfProp(a.actor)) continue;
        ++props;
        const Reads r = ReadProp(a.actor);
        void* const cls = R::ClassOf(a.actor);
        const std::wstring className = R::ClassNameOf(a.actor);
        rootOnly += r.root && !r.mesh;
        meshOnly += r.mesh && !r.root;
        if (r.Sim()) {
            ++simulating;
        } else {
            notSim.Add(r, a.id, a.actor);
            if (!r.Explained()) {
                ++unexplained;
                loose[className].Add(r, a.id, a.actor);
            }
        }
        if (r.parked) parked[className].Add(r, a.id, a.actor);
        if (r.driven) driven[className].Add(r, a.id, a.actor);
        if (P::WalksToBase(cls, packBase) || P::WalksToBase(cls, equipBase)) equip[className].Add(r, a.id, a.actor);
        if (!g_client.keys[0].empty()) {
            const std::wstring key = P::GetKeyString(a.actor);
            for (int i = 0; i < 2; ++i)
                if (key == g_client.keys[i]) {
                    found[i] = true;
                    staged[i] = r;
                }
        }
    }
    g_client.unexplained[count - 1] = unexplained;

    UE_LOGI("mirror_sim: count=%d props=%d simulating=%d not=%d (static=%d frozen=%d sleep=%d parked=%d driven=%d "
            "attached=%d) UNEXPLAINED=%d", count, props, simulating, notSim.n, notSim.isStatic, notSim.frozen,
            notSim.sleep, notSim.parked, notSim.driven, notSim.attached, unexplained);
    UE_LOGI("mirror_sim: count=%d reads differ: root_only=%d mesh_only=%d", count, rootOnly, meshOnly);
    PrintClasses(count, "unexplained", loose);
    PrintClasses(count, "equip", equip);
    if (count == 2) {
        PrintClasses(count, "parked", parked);
        PrintClasses(count, "driven", driven);
    }
    for (int i = 0; i < 2; ++i) {
        const char* const name = kStaged[i].name;
        if (!found[i]) {
            g_client.missing = g_client.keys[0].empty() ? std::string("the host's two keys never arrived")
                                                        : std::string("no copy of the ") + name + " was found by its key";
            UE_LOGI("mirror_sim: count=%d %s not read: %s", count, name, g_client.missing.c_str());
            continue;
        }
        const Reads& r = staged[i];
        UE_LOGI("mirror_sim: %s settled before the join: simulating=%d static=%d frozen=%d sleep=%d parked=%d driven=%d",
                name, r.Sim(), r.isStatic, r.frozen, r.sleep, r.parked, r.driven);
        if (!r.Sim()) g_client.dead += std::string(", ") + name + " does not simulate at count " + std::to_string(count);
    }
    if (props < kMinProps) Finish("count " + std::to_string(count) + " saw only " + std::to_string(props) + " props");
}

bool Settled() {
    return coop::net_pump::HasAnnouncedWorldReady() &&
           coop::join_progress::CurrentPhase() == coop::join_progress::Phase::Idle &&
           coop::net_pump::IsWorldSettled() && coop::join_membership_sweep::HasLoadTailQuiesced();
}

void ClientTick() {
    if (g_client.done) return;
    const uint64_t now = coop::net::NowMs();
    if (!g_client.started) {
        g_client.started = true;
        g_client.startMs = now;
        ReadKeys();  // the chat's history records from its first read on
    }
    if (g_client.counts == 0) {
        if (!Settled()) {
            if (now - g_client.startMs > kSettledBoundMs) Finish("no settled world within 120 s");
            return;
        }
        g_client.firstMs = now;
        Count();
        return;
    }
    if (now - g_client.firstMs < kSecondAfterMs) return;
    if (!Settled()) {
        if (now - g_client.firstMs > kSecondAfterMs + kSettledBoundMs) Finish("the world did not settle for count 2");
        return;
    }
    Count();
    if (!g_client.done) Finish({});
}

}  // namespace

void Tick(coop::net::Session& session) {
    static const bool s_on = coop::config::ResolveFlag(::coop::config_registry::rows::mirror_sim_census);
    if (!s_on) return;
    if (session.role() == coop::net::Role::Host) HostTick(session);
    else if (session.role() == coop::net::Role::Client && session.connected()) ClientTick();
}

void OnDisconnect() {
    if (g_client.started && !g_client.done) Finish("the session ended before both counts");
    g_client = Client{};
    for (bool& told : g_host.told) told = false;
}

}  // namespace coop::dev::mirror_sim_census
