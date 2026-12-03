// coop/world/plant_sync.cpp -- see coop/world/plant_sync.h.

#include "coop/world/plant_sync.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/net/wire_key_util.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"
#include "coop/world/plant_edit_gate.h"

#include "ue_wrap/actors/growing_plant.h"
#include "ue_wrap/core/class_resolve.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/world_identity.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <cwchar>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace coop::plant_sync {
namespace {

namespace GP = ue_wrap::growing_plant;
namespace E = ue_wrap::engine;
namespace R = ue_wrap::reflection;
namespace OI = ue_wrap::object_index;
using Clock = std::chrono::steady_clock;
using Payload = coop::net::PlantStatePayload;

constexpr auto  kPoll = std::chrono::milliseconds(250);
constexpr auto  kGradual = std::chrono::seconds(5);     // how often a plant's slow change goes out
constexpr int   kSendsPerPoll = 32;

std::atomic<coop::net::Session*> g_session{nullptr};
Clock::time_point g_nextPoll{};
uint32_t g_world = 0;

// The edges a viewer sees at once; the rest of a plant's change is gradual.
bool Edge(const GP::Values& a, const GP::Values& b) {
    return (a.grow >= 1.f) != (b.grow >= 1.f) || (a.fruitGrow >= 1.f) != (b.fruitGrow >= 1.f) || a.amount != b.amount ||
           (a.water > 0.f) != (b.water > 0.f) || (a.fertilizer > 0.f) != (b.fertilizer > 0.f) || (a.dryness < 0.f) != (b.dryness < 0.f);
}

bool Same(const GP::Values& a, const GP::Values& b) {
    return a.grow == b.grow && a.fertilizer == b.fertilizer && a.water == b.water && a.fruitGrow == b.fruitGrow &&
           a.dryness == b.dryness && a.amount == b.amount;
}

uint8_t EditMask(const GP::Values& was, const GP::Values& now, bool rowChanged) {
    namespace PE = coop::net::plant_edit;
    uint8_t m = rowChanged ? PE::kRow : 0;
    if (was.grow != now.grow) m |= PE::kGrow;
    if (was.fertilizer != now.fertilizer) m |= PE::kFertilizer;
    if (was.water != now.water) m |= PE::kWater;
    if (was.fruitGrow != now.fruitGrow) m |= PE::kFruitGrow;
    if (was.dryness != now.dryness) m |= PE::kDryness;
    if (was.amount != now.amount) m |= PE::kAmount;
    return m;
}

void ClassNameFromString(const std::wstring& s, coop::net::WireClassName& out) {
    std::memset(&out, 0, sizeof(out));
    const size_t n = (std::min)(s.size(), sizeof(out.data));
    for (size_t i = 0; i < n; ++i) out.data[i] = static_cast<char>(s[i] & 0xFF);
    out.len = static_cast<uint8_t>(n);
}

// False when the plant cannot be read yet.
bool Describe(void* plant, const std::wstring& key, const GP::Values& v, Payload& p) {
    ue_wrap::FVector at{};
    ue_wrap::FRotator rot{};
    if (!E::TryGetActorLocation(plant, at) || !E::TryGetActorRotation(plant, rot)) return false;
    p = Payload{};
    coop::net::WireKeyFromString(key, p.key);
    ClassNameFromString(R::ToString(R::NameOf(R::ClassOf(plant))), p.cls);
    coop::net::WireKeyFromString(GP::Row(plant), p.row);
    coop::net::WireKeyFromString(GP::AttachParent(plant), p.attachParent);
    p.x = at.X;
    p.y = at.Y;
    p.z = at.Z;
    p.pitch = rot.Pitch;
    p.yaw = rot.Yaw;
    p.roll = rot.Roll;
    p.grow = v.grow;
    p.fertilizer = v.fertilizer;
    p.water = v.water;
    p.fruitGrow = v.fruitGrow;
    p.dryness = v.dryness;
    p.amount = v.amount;
    p.alive = 1;
    p.hideDirt = GP::HideDirt(plant) ? 1 : 0;
    return true;
}

// The class a host's state names, on a client: the resolver's, which loads it from its asset when this peer has none yet
// (a plant class loads with the first plant of it, and the host's may be the first here). The name is the host's, so the
// load is one the host asked for, and the plant family is the resolver's bound. The poll applies a state in place and the
// host sends a plant that does not change only once, so the load is not parked. A client's planting on the host loads
// nothing: its class is its row's (GP::FarmRowPlantClass).
void* HostStateClass(const std::wstring& name) {
    void* cls = ue_wrap::class_resolve::ResolveClass(name.c_str(), GP::PlantFamily(),
                                                     ue_wrap::class_resolve::Load::Immediate).cls;
    return (cls && GP::IsPlantClass(cls)) ? cls : nullptr;
}

// HOST: what each plant last sent.
struct Sent {
    GP::Values v{};
    std::wstring row;
    Clock::time_point at{};
    bool pending = true;   // has to go out whatever it changed
    Payload last{};        // what its end sends
    bool everSent = false;
};
std::unordered_map<std::wstring, Sent> g_sent;

void HostPoll(coop::net::Session& s, Clock::time_point now) {
    std::vector<void*> plants;
    GP::List(plants);
    std::unordered_map<std::wstring, void*> index;
    for (void* a : plants) {
        std::wstring key = GP::Key(a);
        if (!key.empty()) index[key] = a;
    }
    std::vector<std::wstring> changed;
    coop::plant_edit_gate::ApplyEdits(s, index, changed);
    for (const std::wstring& key : changed) g_sent[key].pending = true;

    int sends = 0;
    for (const auto& entry : index) {
        if (sends >= kSendsPerPoll) break;
        GP::Values v;
        if (!R::IsLive(entry.second) || !GP::Read(entry.second, v)) continue;
        const std::wstring row = GP::Row(entry.second);
        Sent& sent = g_sent[entry.first];
        const bool due = sent.pending || !sent.everSent || sent.row != row || Edge(sent.v, v) ||
                         (!Same(sent.v, v) && now - sent.at >= kGradual);
        if (!due) continue;
        Payload p;
        if (!Describe(entry.second, entry.first, v, p)) continue;
        if (!s.SendReliable(coop::net::ReliableKind::PlantState, &p, sizeof(p))) continue;
        ++sends;
        sent.v = v;
        sent.row = row;
        sent.at = now;
        sent.pending = false;
        sent.everSent = true;
        sent.last = p;
    }
    for (auto it = g_sent.begin(); it != g_sent.end();) {
        if (index.count(it->first)) {
            ++it;
            continue;
        }
        if (it->second.everSent) {
            Payload end = it->second.last;
            end.alive = 0;
            if (!s.SendReliable(coop::net::ReliableKind::PlantState, &end, sizeof(end))) {
                ++it;
                continue;
            }
            UE_LOGI("plant_sync: plant '%ls' ended", it->first.c_str());
        }
        it = g_sent.erase(it);
    }
}

// CLIENT: each plant this client knows is the host's, and what it last wrote there.
struct Copy {
    void* actor = nullptr;
    GP::Values applied{};
    std::wstring row;
    GP::Values host{};   // the host's last values the inbox applied here, whatever this player did since
    bool hostSeen = false;
};
std::unordered_map<std::wstring, Copy> g_copies;
std::unordered_set<std::wstring> g_gone;      // removed here; ignored until the host's end arrives
std::unordered_set<void*> g_loaded;           // what the load brought and the host has not named yet
bool g_loadedRead = false;
std::vector<Payload> g_inbox;
// A plant state is 212 bytes; the cap is a few times the plants of a late save, and the host sends a changing plant again.
constexpr size_t kInboxCap = 2048;
bool g_inboxFullSaid = false;

void ApplyInbox(std::unordered_map<std::wstring, void*>& index) {
    std::vector<Payload> inbox;
    inbox.swap(g_inbox);
    for (const Payload& p : inbox) {
        const std::wstring key = coop::net::StringFromWireKey(p.key);
        auto it = index.find(key);
        if (!p.alive) {
            // A crop another player harvested whole: its sound, which only the harvester's game played. One this player
            // removed (g_gone) or never had sounds nothing.
            const bool removedHere = g_gone.erase(key) != 0;
            g_copies.erase(key);
            if (it != index.end()) {
                if (!removedHere && GP::HarvestTakesPlant(it->second)) PlayHarvestSound(it->second);
                GP::Destroy(it->second);
            }
            index.erase(key);
            UE_LOGI("plant_sync: plant '%ls' ended here", key.c_str());
            continue;
        }
        if (g_gone.count(key)) continue;
        void* plant = it == index.end() ? nullptr : it->second;
        if (!plant) {
            plant = Materialize(p, HostStateClass(StringFromClassName(p.cls)));
            if (!plant) {
                UE_LOGW("plant_sync: plant '%ls' of '%ls' did not spawn", key.c_str(), StringFromClassName(p.cls).c_str());
                continue;
            }
            index[key] = plant;
            UE_LOGI("plant_sync: plant '%ls' row '%ls' stands here", key.c_str(), coop::net::StringFromWireKey(p.row).c_str());
        }
        const std::wstring row = coop::net::StringFromWireKey(p.row);
        // A bush emptied by another player: its berries' sound. This player's own pick has emptied its copy already.
        GP::Values had;
        const bool picked = GP::Read(plant, had) && had.amount > 0 && p.amount == 0;
        GP::Apply(plant, row, ValuesOf(p));
        if (picked) PlayHarvestSound(plant);
        g_loaded.erase(plant);
        Copy& c = g_copies[key];
        c.actor = plant;
        c.row = row;
        c.host = ValuesOf(p);
        c.hostSeen = true;
        GP::Read(plant, c.applied);
    }
}

void ClientPoll(coop::net::Session& s) {
    // A join's load makes and unmakes plants for its own reasons; none of that was this player.
    if (!coop::net_pump::HasAnnouncedWorldReady() || coop::join_progress::CurrentPhase() != coop::join_progress::Phase::Idle) return;
    std::vector<void*> plants;
    GP::List(plants);
    if (!g_loadedRead) {
        g_loadedRead = true;
        g_loaded.insert(plants.begin(), plants.end());
        UE_LOGI("plant_sync: the load brought %zu plants", g_loaded.size());
    }
    std::unordered_map<std::wstring, void*> index;
    for (void* a : plants) {
        std::wstring key = GP::Key(a);
        if (!key.empty()) index[key] = a;
    }
    // What this player did is read before the host's states are applied: a state applied first writes its values over the
    // copy, and a change the player made since the last poll would then read as no change and never be sent.

    for (auto it = g_copies.begin(); it != g_copies.end();) {
        auto live = index.find(it->first);
        if (live == index.end()) {
            // Its end came from no message, so this player took it.
            Payload end{};
            coop::net::WireKeyFromString(it->first, end.key);
            end.alive = 0;
            if (!s.SendReliable(coop::net::ReliableKind::PlantEdit, &end, sizeof(end))) {
                ++it;
                continue;
            }
            g_gone.insert(it->first);
            UE_LOGI("plant_sync: this player removed plant '%ls'", it->first.c_str());
            it = g_copies.erase(it);
            continue;
        }
        GP::Values now;
        const std::wstring row = GP::Row(live->second);
        if (GP::Read(live->second, now) && (!Same(now, it->second.applied) || row != it->second.row)) {
            Payload p;
            const bool described = Describe(live->second, it->first, now, p);
            p.editMask = EditMask(it->second.applied, now, row != it->second.row);
            if (described && s.SendReliable(coop::net::ReliableKind::PlantEdit, &p, sizeof(p))) {
                it->second.applied = now;
                it->second.row = row;
                UE_LOGI("plant_sync: this player changed plant '%ls' water=%.0f grow=%.2f amount=%d", it->first.c_str(), now.water, now.grow, now.amount);
            }
        }
        ++it;
    }

    // One the load did not bring and the host never named was planted here.
    for (const auto& entry : index) {
        if (g_copies.count(entry.first) || g_loaded.count(entry.second) || g_gone.count(entry.first)) continue;
        GP::Values v;
        Payload p;
        if (!GP::Read(entry.second, v) || !Describe(entry.second, entry.first, v, p)) continue;
        if (!s.SendReliable(coop::net::ReliableKind::PlantEdit, &p, sizeof(p))) continue;
        Copy& c = g_copies[entry.first];
        c.actor = entry.second;
        c.applied = v;
        c.row = GP::Row(entry.second);
        UE_LOGI("plant_sync: this player planted '%ls'", entry.first.c_str());
    }
    ApplyInbox(index);
}

void ResetClient() {
    g_copies.clear();
    g_gone.clear();
    g_loaded.clear();
    g_loadedRead = false;
    g_inbox.clear();
    g_inboxFullSaid = false;
}

}  // namespace

std::wstring StringFromClassName(const coop::net::WireClassName& c) {
    const size_t n = (std::min)(static_cast<size_t>(c.len), sizeof(c.data));
    std::wstring out;
    for (size_t i = 0; i < n; ++i) out.push_back(static_cast<wchar_t>(static_cast<unsigned char>(c.data[i])));
    return out;
}

GP::Values ValuesOf(const coop::net::PlantStatePayload& p) {
    return GP::Values{p.grow, p.fertilizer, p.water, p.fruitGrow, p.dryness, p.amount};
}

void* Materialize(const coop::net::PlantStatePayload& p, void* cls) {
    return GP::Spawn(cls, coop::net::StringFromWireKey(p.key), coop::net::StringFromWireKey(p.row),
                     coop::net::StringFromWireKey(p.attachParent), p.hideDirt != 0, {p.x, p.y, p.z}, {p.pitch, p.yaw, p.roll});
}

// CLIENT: a ripe crop's harvest. The game's body drops the yield into the world and ends the plant, and a prop born that way on
// a client reaches no other peer, so the body is refused here and the harvest is asked of the host (plant_edit::kHarvest),
// which runs the plant's own harvest: the yield is the host's births, and the plant's end reaches every peer. A bush's berries
// go to the harvester's inventory, and a discard or a tree's no-op changes only the plant: those run here and reach the host
// as the poll's edits. The any-class row the door, toggle and coin lanes already watch; the callback keeps plants alone.
UE_FACT_FN(kRowAction, "plant_sync", nullptr, L"actionOptionIndex", AnyClass);
constexpr int kActionTag = 0x504C4856;   // 'PLHV'
constexpr uint64_t kHarvestRepeatMs = 2000;
bool g_watchRegistered = false, g_watchSettled = false;
std::unordered_map<std::wstring, uint64_t> g_harvestAsked;   // a crop asked of the host, and when
uint64_t g_harvestPresses = 0, g_harvestSent = 0;            // this player's ripe-crop presses the watch took, and asks sent
uint64_t g_harvestSounds = 0;                                // another player's harvests heard here

uint64_t NowMs() {
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now().time_since_epoch()).count());
}

ue_wrap::script_gate::Verdict OnActionPre(const ue_wrap::script_gate::Call& c) {
    using V = ue_wrap::script_gate::Verdict;
    coop::net::Session* s = g_session.load();
    if (!s || s->role() != coop::net::Role::Client || !c.object || !c.locals) return V::Run;
    if (!GP::IsPlantClass(R::ClassOf(c.object))) return V::Run;
    const int32_t off = R::FindParamOffset(c.function, L"action");
    if (off < 0 || c.locals[off] != 4 || !GP::HarvestTakesPlant(c.object)) return V::Run;
    const std::wstring key = GP::Key(c.object);
    if (key.empty()) return V::Run;
    const uint64_t now = NowMs();
    ++g_harvestPresses;
    if (auto it = g_harvestAsked.find(key); it != g_harvestAsked.end() && now - it->second < kHarvestRepeatMs) return V::Cancel;
    GP::Values v;
    Payload p{};
    if (!GP::Read(c.object, v) || !Describe(c.object, key, v, p)) {
        UE_LOGW("plant_sync: this player's harvest of plant '%ls' could not be described -- not taken", key.c_str());
        return V::Cancel;
    }
    p.editMask = coop::net::plant_edit::kHarvest;
    if (!s->SendReliable(coop::net::ReliableKind::PlantEdit, &p, sizeof(p))) {
        UE_LOGW("plant_sync: this player's harvest of plant '%ls' was not sent -- harvest it again", key.c_str());
        return V::Cancel;
    }
    g_harvestAsked[key] = now;
    ++g_harvestSent;
    UE_LOGI("plant_sync: this player harvested plant '%ls' -- the host runs it", key.c_str());
    return V::Cancel;
}

void SettleWatch() {
    namespace SG = ue_wrap::script_gate;
    if (g_watchSettled) return;
    if (!g_watchRegistered) {
        // The farm harvest drill's red (farm_harvest_ask_off): the watch is left out, so a client's crop harvest runs natively.
        if (coop::config::ResolveFlag(coop::config_registry::rows::farm_harvest_ask_off)) {
            g_watchSettled = true;
            UE_LOGI("plant_sync: red arm -- the harvest watch on %ls is left out", kRowAction.Name());
            return;
        }
        g_watchRegistered = SG::WatchName(kRowAction, kActionTag, &OnActionPre, nullptr);
        if (!g_watchRegistered) {
            g_watchSettled = true;
            UE_LOGE("plant_sync: the gate took no watch on %ls -- a client's crop harvest stays on its own screen",
                    kRowAction.Name());
            return;
        }
    }
    SG::ResolvePendingNames();
    if (!SG::NameWatchSettled(kRowAction, kActionTag)) return;
    g_watchSettled = true;
    if (SG::NameWatchLive(kRowAction, kActionTag)) UE_LOGI("plant_sync: the harvest watch on %ls is live", kRowAction.Name());
    else UE_LOGE("plant_sync: the harvest watch on %ls settled dead -- a client's crop harvest stays on its own screen",
                 kRowAction.Name());
}

void Install(coop::net::Session* session) { g_session.store(session); }

HarvestCounts GetHarvestCounts() { return HarvestCounts{g_harvestPresses, g_harvestSent, g_harvestSounds}; }

void PlayHarvestSound(void* plant) {
    static const bool s_off = coop::config::ResolveFlag(coop::config_registry::rows::plant_harvest_sound_off);
    if (!s_off && GP::HarvestSound(plant)) ++g_harvestSounds;
}

void Tick() {
    coop::net::Session* s = g_session.load();
    if (!s) return;
    const Clock::time_point now = Clock::now();
    if (now < g_nextPoll) return;
    g_nextPoll = now + kPoll;
    const uint32_t world = ue_wrap::world_identity::Generation();
    if (world != g_world) {
        g_world = world;
        g_harvestAsked.clear();
        ResetClient();
        g_sent.clear();
        coop::plant_edit_gate::OnWorldChange();
    }
    SettleWatch();
    if (s->role() == coop::net::Role::Host) HostPoll(*s, now);
    else if (s->role() == coop::net::Role::Client) ClientPoll(*s);
}

void OnState(const coop::net::PlantStatePayload& p) {
    if (g_inbox.size() >= kInboxCap) {
        if (!g_inboxFullSaid) {
            g_inboxFullSaid = true;
            UE_LOGW("plant_sync: %zu plant states wait to be applied; later ones are dropped until the inbox drains (the host "
                    "sends each changing plant again)", g_inbox.size());
        }
        return;
    }
    g_inbox.push_back(p);
}

bool LastHostValues(const std::wstring& key, GP::Values& out) {
    const auto it = g_copies.find(key);
    if (it == g_copies.end() || !it->second.hostSeen) return false;
    out = it->second.host;
    return true;
}

void QueueConnectBroadcastForSlot(int /*slot*/) {
    for (auto& entry : g_sent) entry.second.pending = true;
}

void OnDisconnect() {
    ResetClient();
    g_sent.clear();
    coop::plant_edit_gate::OnDisconnect();
    g_session.store(nullptr);
}

}  // namespace coop::plant_sync
