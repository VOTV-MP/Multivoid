// coop/dev/zombie_drill.cpp -- see coop/dev/zombie_drill.h.

#include "coop/dev/zombie_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_chat.h"
#include "coop/dev/restore_vitals.h"
#include "coop/dev/spawn_npc.h"
#include "coop/element/mirror_managers.h"
#include "coop/element/npc.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/session/host_world_settle.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"

#include "ue_wrap/actors/zombie.h"
#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_component.h"

#include <windows.h>

#include <cstdint>
#include <cstdio>
#include <map>
#include <string>
#include <vector>

namespace coop::dev::zombie_drill {
namespace {

namespace P  = ue_wrap::profile;
namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace Z  = ue_wrap::zombie;
namespace DC = coop::dev::drill_chat;
namespace RV = coop::rig_verdict;

constexpr const char* kVerdict = "zombie";
constexpr const char* kHead    = "[ZOMBIE-DRILL] ";
constexpr const wchar_t* kPath = L"/Game/objects/npc/npc_zombie.npc_zombie_C";
constexpr int kCount           = 6;        // two skins at least: six alike by chance is one in 64
constexpr float kUp            = 1500.f;   // under two seconds of fall: the copy is born before the landing
constexpr float kBesideRun     = 1000.f;   // cm from slot 1
constexpr float kBesideJoin    = 3000.f;   // cm from the host
constexpr float kApart         = 250.f;
constexpr float kBelowCm       = -50.f;    // a mesh lower than this is still in the ground (it starts 300 below)
constexpr float kUpCm          = -1.f;     // and higher than this it stands
constexpr uint64_t kSettleMs   = 3000;     // the last rise to the client's read
constexpr uint64_t kBoundMs    = 240000;   // any wait; past it the run says INVALID

enum class Arm : uint8_t { Off, Run, Join };
Arm Mode() {
    static const std::string v = coop::config::ResolveEnum(::coop::config_registry::rows::zombie_drill);
    static const Arm arm = v == "run" ? Arm::Run : v == "join" ? Arm::Join : Arm::Off;
    return arm;
}

enum class Step : uint8_t { Arm, Rise, Settle, Await, Done };
Step g_step = Step::Arm;
uint64_t g_stepMs = 0, g_vitalsMs = 0;

// What a peer saw of one zombie, kept past the zombie's own end.
struct Seen {
    int skin = -1;
    bool hid = false, below = false, stood = false;
};
std::map<uint32_t, Seen> g_seen;   // by element id
bool g_named = false;              // CLIENT: the zombies are said

void Next(Step s) { g_step = s; g_stepMs = ::GetTickCount64(); }
uint64_t InStep() { return ::GetTickCount64() - g_stepMs; }
bool Expired() { return InStep() > kBoundMs; }
std::string W(const std::string& s) { return kHead + s; }

void Look() {
    static std::vector<coop::element::Npc*> elems;
    coop::element::NpcMirrors().Snapshot(elems);
    for (coop::element::Npc* el : elems) {
        void* const z = el ? el->GetActor() : nullptr;
        if (!z || !R::IsLive(z) || !Z::IsZombie(z)) continue;
        const int32_t off = R::FindPropertyOffset(R::ClassOf(z), L"Mesh");
        void* const mesh = off >= 0 ? *reinterpret_cast<void**>(static_cast<uint8_t*>(z) + off) : nullptr;
        if (!mesh || !R::IsLive(mesh)) continue;
        Seen& s = g_seen[static_cast<uint32_t>(el->GetId())];
        s.skin = Z::SkinIndex(z);
        const float height = E::GetComponentRelativeLocation(mesh).Z;
        if (Z::IsHidden(z)) s.hid = true;
        else if (height < kBelowCm) s.below = true;
        s.stood = !Z::IsHidden(z) && height > kUpCm;
    }
}

int Standing() {
    int n = 0;
    for (const auto& kv : g_seen) n += kv.second.stood ? 1 : 0;
    return n;
}

// The zombies reach for the players: both peers' vitals are kept full.
void KeepAlive() {
    if (::GetTickCount64() - g_vitalsMs < 1000) return;
    g_vitalsMs = ::GetTickCount64();
    coop::dev::restore_vitals::ApplyLocally();
}

void HostEnds(RV::Outcome o, const std::string& why) {
    UE_LOGI("%shost: %s", kHead, why.c_str());
    RV::Say(kVerdict, o, "%s", why.c_str());
    std::vector<coop::element::Npc*> elems;
    coop::element::NpcMirrors().Snapshot(elems);
    std::vector<void*> ours;
    for (coop::element::Npc* el : elems)
        if (el && g_seen.count(static_cast<uint32_t>(el->GetId())) && el->GetActor()) ours.push_back(el->GetActor());
    for (void* z : ours)
        if (R::IsLive(z)) E::DestroyActor(z);
    Next(Step::Done);
}

int SpawnBeside(void* body, float beside) {
    ue_wrap::FVector at{};
    if (!body || !E::TryGetActorLocation(body, at)) return 0;
    if (!ue_wrap::object_index::ClassByName(P::name::NpcClass_Zombie)) ue_wrap::asset_load::LoadObjectByPath(kPath);
    int n = 0;
    for (int i = 0; i < kCount; ++i)
        n += coop::dev::spawn_npc::SpawnAt(P::name::NpcClass_Zombie, ue_wrap::FVector{at.X + beside, at.Y + kApart * (i - kCount / 2), at.Z + kUp}) ? 1 : 0;
    return n;
}

void* Slot1Body() {
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(1);
    return rp && rp->valid() && rp->HasPose() ? rp->GetActor() : nullptr;
}

void HostJudges() {
    std::vector<std::string> lines;
    DC::SeenRestsOf(W("c1 z="), &lines);
    std::map<uint32_t, Seen> theirs;
    for (const std::string& l : lines) {
        unsigned eid = 0;
        int skin = -1, hid = 0, below = 0, stood = 0;
        if (std::sscanf(l.c_str(), "%u %d %d %d %d", &eid, &skin, &hid, &below, &stood) == 5)
            theirs[eid] = Seen{skin, hid != 0, below != 0, stood != 0};
    }
    int here = 0, skins = 0, hid = 0, rose = 0, stood = 0, listed = 0;
    for (const auto& kv : g_seen) {
        listed += kv.second.skin >= 0 ? 1 : 0;
        const auto it = theirs.find(kv.first);
        if (it == theirs.end()) continue;
        ++here;
        skins += it->second.skin == kv.second.skin ? 1 : 0;
        hid += it->second.hid ? 1 : 0;
        rose += it->second.below ? 1 : 0;
        stood += it->second.stood ? 1 : 0;
    }
    const bool join = Mode() == Arm::Join;
    const int n = static_cast<int>(g_seen.size());
    char why[240];
    if (join) std::snprintf(why, sizeof(why), "%d zombies up before slot 1: %d copies there, %d in the host's skin, %d standing", n, here, skins, stood);
    else std::snprintf(why, sizeof(why), "%d zombies: %d copies at slot 1, %d in the host's skin, %d hid, %d rose from below, %d stood up", n, here, skins, hid, rose, stood);
    const bool good = skins == n && stood == n && (join || (hid == n && rose == n));
    HostEnds(here < n || listed < n ? RV::Outcome::Invalid : good ? RV::Outcome::Pass : RV::Outcome::Fail, why);
}

void HostTick(coop::net::Session* s) {
    const bool join = Mode() == Arm::Join;
    if (g_step != Step::Arm) Look();
    switch (g_step) {
    case Step::Arm: {
        if (Expired()) return HostEnds(RV::Outcome::Invalid, "slot 1 never got ready, or the zombies did not spawn");
        const bool ready = coop::host_world_settle::Settled() && (join || (s->IsSlotWorldReady(1) && DC::SeenHas(W("c1 ready"))));
        void* const body = !ready ? nullptr : join ? coop::players::Registry::Get().Local() : Slot1Body();
        if (!body) return;
        const int n = SpawnBeside(body, join ? kBesideJoin : kBesideRun);
        if (n != kCount) return HostEnds(RV::Outcome::Invalid, "a zombie did not spawn");
        UE_LOGI("%shost: %d zombies dropped", kHead, n);
        return Next(Step::Rise);
    }
    case Step::Rise:
        if (Standing() >= kCount) {
            if (join && s->IsSlotWorldReady(1)) return HostEnds(RV::Outcome::Invalid, "slot 1 was in before the zombies were up");
            UE_LOGI("%shost: the zombies are up", kHead);
            return Next(join ? Step::Await : Step::Settle);
        }
        if (Expired()) HostEnds(RV::Outcome::Invalid, "the host's zombies never all stood up");
        return;
    case Step::Settle:
        if (InStep() < kSettleMs) return;
        DC::Say(W("host end"));
        return Next(Step::Await);
    case Step::Await:
        if (DC::SeenHas(W("c1 done"))) return HostJudges();
        if (Expired()) HostEnds(RV::Outcome::Invalid, "the client never reported");
        return;
    default:
        return;
    }
}

void ClientTick(uint8_t me) {
    if (me != 1 || !coop::net_pump::HasAnnouncedWorldReady()) return;
    Look();
    if (g_step == Step::Arm) {
        if (Mode() == Arm::Run) DC::Say(W("c1 ready"));
        return Next(Step::Await);
    }
    if (g_step == Step::Await) {
        if (Mode() == Arm::Join ? static_cast<int>(g_seen.size()) >= kCount : DC::SeenHas(W("host end"))) Next(Step::Settle);
        return;
    }
    if (g_step != Step::Settle || InStep() < kSettleMs || g_named) return;
    g_named = true;
    for (const auto& kv : g_seen) {
        char line[96];
        std::snprintf(line, sizeof(line), "c1 z=%u %d %d %d %d", static_cast<unsigned>(kv.first), kv.second.skin,
                      kv.second.hid ? 1 : 0, kv.second.below ? 1 : 0, kv.second.stood ? 1 : 0);
        UE_LOGI("%sclient: %s", kHead, line);
        DC::Say(W(line));
    }
    DC::Say(W("c1 done"));
    Next(Step::Done);
}

}  // namespace

void Tick(coop::net::Session* s) {
    if (Mode() == Arm::Off || !s || !s->running() || g_step == Step::Done) return;
    if (!g_stepMs) g_stepMs = ::GetTickCount64();
    KeepAlive();
    if (s->role() == coop::net::Role::Host) HostTick(s);
    else if (s->connected()) ClientTick(coop::players::Registry::Get().LocalPeerId());
}

void OnDisconnect() {
    if (g_step == Step::Done) return;
    g_step = Step::Arm;
    g_stepMs = 0;
    g_seen.clear();
    g_named = false;
}

}  // namespace coop::dev::zombie_drill
