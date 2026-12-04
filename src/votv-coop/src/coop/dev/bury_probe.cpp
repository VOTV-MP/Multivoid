// coop/dev/bury_probe.cpp -- [dev] the bury lane's measure probe (the bury_probe row, both peers). Every line is said once per
// event and starts `bury-probe:`:
//   M1  at this peer's world-ready: each live undergroundGarbageSpawner_C with its aroundPlayer, duration, spawnRadius and
//       skipLandscape; or `spawner none`.
//   M2  every 60 s: the gamemode's allDirtholeItems, held now, new and gone since the last scan, the classes held.
//   M3  host only, every 30 s: each puppet's body asked the mound's own question (SphereOverlapActors, radius 50, Pawn
//       objects, class mainPlayer_C): is the puppet in the answer.
//   M5  at world-ready: the class held by the ChildActorComponent `hole` of the first five susDirtHole_C.
// The host says `rig: VERDICT bury-probe DONE` once M1 and M5 and two M2 and two M3 lines are said, and the contract's INVALID
// naming what is missing when 300 s after its world-ready they are not (a time bound only says INVALID).

#include "coop/dev/bury_probe.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/world/world_singleton.h"

#include <windows.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace coop::dev::bury_probe {
namespace {

namespace R = ue_wrap::reflection;
namespace OI = ue_wrap::object_index;
namespace E = ue_wrap::engine;
using ue_wrap::FVector;

constexpr const char* kTag = "bury-probe";
constexpr uint64_t kMoundEveryMs = 60000;
constexpr uint64_t kOverlapEveryMs = 30000;
constexpr uint64_t kPuppetRetryMs = 1000;   // no puppet is registered yet: ask again soon, nothing said
constexpr uint64_t kBoundMs = 300000;       // from world-ready; past it the host says INVALID and never DONE
constexpr int kSusHoles = 5;
constexpr int32_t kMaxMounds = 65536;       // a corrupt TArray count never drives a runaway loop
constexpr float kOverlapRadius = 50.f;
constexpr uint8_t kObjectTypePawn = 2;      // EObjectTypeQuery: 0 WorldStatic, 1 WorldDynamic, 2 Pawn, 3 PhysicsBody

uint64_t Now() { return ::GetTickCount64(); }

bool Enabled() {
    static const bool on = ::coop::config::ResolveFlag(::coop::config_registry::rows::bury_probe);
    return on;
}

R::InstanceOffset g_durationOff{L"duration"};
R::InstanceOffset g_radiusOff{L"spawnRadius"};
R::BoolOffset g_aroundOff{L"aroundPlayer"};
R::BoolOffset g_skipOff{L"skipLandscape"};
R::InstanceOffset g_moundsOff{L"allDirtholeItems"};
R::InstanceOffset g_holeOff{L"hole"};
R::InstanceOffset g_childOff{L"ChildActor"};

bool BoolAt(void* obj, R::BoolOffset& off, bool& out) {
    int32_t byteOff = -1;
    uint8_t mask = 0;
    if (!obj || !off.Of(obj, byteOff, mask) || byteOff < 0) return false;
    out = (static_cast<const uint8_t*>(obj)[byteOff] & mask) != 0;
    return true;
}

template <class T>
bool ReadAt(void* obj, R::InstanceOffset& off, T& out) {
    const int32_t o = obj ? off.Of(obj) : -1;
    if (o < 0) return false;
    std::memcpy(&out, static_cast<const uint8_t*>(obj) + o, sizeof(T));
    return true;
}

// A live object reached through a pointer field of `obj`, or null.
void* ObjectAt(void* obj, R::InstanceOffset& off) {
    void* p = nullptr;
    return (ReadAt(obj, off, p) && p && R::IsLive(p)) ? p : nullptr;
}

// Every live instance of exactly `cls`, up to `max`, in `out` (the class default objects left out).
void Instances(const wchar_t* cls, std::vector<void*>& out, size_t max) {
    OI::DrainAll();
    void* c = OI::ClassByName(cls);
    if (!c) return;
    struct Ctx { std::vector<void*>* out; size_t max; } ctx{&out, max};
    OI::ForEachInstance(c, [](void* p, void* o, int32_t) {
        auto* x = static_cast<Ctx*>(p);
        if (o && x->out->size() < x->max && R::IsLive(o) && !R::NameStartsWith(R::NameOf(o), L"Default__")) x->out->push_back(o);
    }, &ctx);
}

enum class Mode { None, Host, Client };
Mode g_armed = Mode::None;
bool g_done = false;
uint64_t g_startMs = 0, g_nextMound = 0, g_nextOverlap = 0;
bool g_m1 = false, g_m5 = false;
int g_m2Lines = 0, g_m3Lines = 0;
std::vector<std::pair<uintptr_t, int32_t>> g_lastMounds;   // (address, slot serial), sorted: the last scan's entries

// This peer's world is up and past its join; the host's: with a client's world ready.
bool WorldUp(coop::net::Session& s, bool host) {
    if (OI::Backlog() != 0 || !coop::players::Registry::Get().Local()) return false;
    if (host) {
        for (int slot = 1; slot < coop::net::kMaxPeers; ++slot)
            if (s.IsSlotWorldReady(slot)) return true;
        return false;
    }
    return coop::net_pump::HasAnnouncedWorldReady() && coop::join_progress::CurrentPhase() == coop::join_progress::Phase::Idle;
}

// M1.
void SaySpawners() {
    std::vector<void*> all;
    Instances(L"undergroundGarbageSpawner_C", all, 16);
    g_m1 = true;
    if (all.empty()) { UE_LOGI("%s: spawner none", kTag); return; }
    for (void* sp : all) {
        bool around = false, skip = false;
        float duration = 0.f, radius[2] = {0.f, 0.f};
        const bool ok = BoolAt(sp, g_aroundOff, around) && BoolAt(sp, g_skipOff, skip) && ReadAt(sp, g_durationOff, duration) &&
                        ReadAt(sp, g_radiusOff, radius);
        if (!ok) {
            UE_LOGI("%s: spawner %ls unreadable (a field of aroundPlayer, duration, spawnRadius, skipLandscape is missing)", kTag,
                    R::ToString(R::NameOf(sp)).c_str());
            continue;
        }
        UE_LOGI("%s: spawner %ls aroundPlayer=%d duration=%.3f spawnRadius=%.0f,%.0f skipLandscape=%d", kTag,
                R::ToString(R::NameOf(sp)).c_str(), around ? 1 : 0, static_cast<double>(duration),
                static_cast<double>(radius[0]), static_cast<double>(radius[1]), skip ? 1 : 0);
    }
}

// M5.
void SaySusHoles() {
    std::vector<void*> all;
    Instances(L"susDirtHole_C", all, kSusHoles);
    g_m5 = true;
    if (all.empty()) { UE_LOGI("%s: susDirtHole none", kTag); return; }
    for (void* h : all) {
        void* comp = ObjectAt(h, g_holeOff);
        void* child = ObjectAt(comp, g_childOff);
        UE_LOGI("%s: susDirtHole %ls child=%ls", kTag, R::ToString(R::NameOf(h)).c_str(),
                child ? R::ClassNameOf(child).c_str() : (comp ? L"none" : L"none (the hole component does not read)"));
    }
}

// M2. The array is a UPROPERTY of the gamemode, so the collector nulls an entry whose actor is pending kill and an entry
// still set is mapped on this thread: IsLive reads it safely. An entry is identified by address and slot serial, so a new
// tenant at a freed address is a new mound.
void SayMounds() {
    void* const gm = ue_wrap::world_singleton::Gamemode();
    struct { void** data; int32_t num, max; } arr{};
    if (!ReadAt(gm, g_moundsOff, arr) || arr.num < 0 || arr.num > kMaxMounds || (arr.num > 0 && !arr.data)) {
        UE_LOGI("%s: mounds unreadable (the gamemode, allDirtholeItems or its count does not read)", kTag);
        return;
    }
    std::vector<std::pair<uintptr_t, int32_t>> now;
    std::map<std::wstring, int> classes;
    for (int32_t i = 0; i < arr.num; ++i) {
        void* p = arr.data[i];
        if (!p || !R::IsLive(p)) continue;
        now.emplace_back(reinterpret_cast<uintptr_t>(p), R::AllocateSlotSerial(R::InternalIndexOf(p)));
        ++classes[R::ClassNameOf(p)];
    }
    std::sort(now.begin(), now.end());
    int fresh = 0, gone = 0;
    for (const auto& e : now) if (!std::binary_search(g_lastMounds.begin(), g_lastMounds.end(), e)) ++fresh;
    for (const auto& e : g_lastMounds) if (!std::binary_search(now.begin(), now.end(), e)) ++gone;
    std::wstring names;
    for (const auto& c : classes) names += (names.empty() ? L"" : L",") + c.first + L":" + std::to_wstring(c.second);
    UE_LOGI("%s: mounds held=%zu new=%d gone=%d classes=%ls", kTag, now.size(), fresh, gone, names.empty() ? L"none" : names.c_str());
    g_lastMounds.swap(now);
    ++g_m2Lines;
}

// M3: the mound's own call, from the puppet's place. False with `why` when the call could not be made or read.
bool OverlapAt(void* worldCtx, const FVector& at, void* puppetActor, int& found, bool& foundPuppet, const char*& why) {
    void* const cdo = R::FindClassDefaultObject(L"KismetSystemLibrary");
    void* const cls = R::FindClass(L"KismetSystemLibrary");
    void* const fn = cls ? R::FindFunction(cls, L"SphereOverlapActors") : nullptr;
    void* const player = R::FindClass(L"mainPlayer_C");
    if (!cdo || !fn || !player) { why = "KismetSystemLibrary::SphereOverlapActors or mainPlayer_C does not resolve"; return false; }
    ue_wrap::ParamFrame f(fn);
    struct { const uint8_t* data; int32_t num, max; } types{&kObjectTypePawn, 1, 1};
    if (!f.valid() || !f.Set<void*>(L"WorldContextObject", worldCtx) || !f.Set<FVector>(L"SpherePos", at) ||
        !f.Set<float>(L"SphereRadius", kOverlapRadius) || !f.SetRaw(L"ObjectTypes", &types, sizeof(types)) ||
        !f.Set<void*>(L"ActorClassFilter", player)) {
        why = "the call's frame does not take its arguments";
        return false;
    }
    if (!ue_wrap::Call(cdo, f)) { why = "the call failed"; return false; }
    struct { void** data; int32_t num, max; } out{};
    if (!f.GetRaw(L"OutActors", &out, sizeof(out))) { why = "OutActors does not read"; return false; }
    found = out.num;
    foundPuppet = false;
    for (int32_t i = 0; i < out.num && i < 64; ++i) foundPuppet = foundPuppet || (out.data && out.data[i] == puppetActor);
    if (out.data) R::EngineFree(out.data);   // the engine allocated the out array
    return true;
}

// Each registered puppet; the count of puppets asked. Said lines count toward the verdict only when read.
int SayOverlaps() {
    void* const me = coop::players::Registry::Get().Local();
    int asked = 0;
    for (uint8_t slot = 0; slot < coop::players::kMaxPeers; ++slot) {
        coop::RemotePlayer* r = coop::players::Registry::Get().Puppet(slot);
        FVector at{};
        if (!r || !r->valid() || !r->actor()) continue;
        ++asked;
        int found = 0;
        bool puppet = false;
        const char* why = nullptr;
        if (!E::TryGetActorLocation(r->actor(), at)) { UE_LOGI("%s: overlap slot=%d unreadable (the puppet's place does not read)", kTag, slot); continue; }
        if (!OverlapAt(me, at, r->actor(), found, puppet, why)) { UE_LOGI("%s: overlap slot=%d unreadable (%s)", kTag, slot, why); continue; }
        UE_LOGI("%s: overlap slot=%d found_puppet=%d found=%d", kTag, slot, puppet ? 1 : 0, found);
        ++g_m3Lines;
    }
    return asked;
}

// What the verdict still lacks, or empty.
std::string Missing() {
    std::string m;
    auto add = [&m](const char* s) { m += (m.empty() ? "" : ", "); m += s; };
    if (!g_m1) add("the spawner line");
    if (!g_m5) add("the susDirtHole line");
    if (g_m2Lines < 2) add("two mounds lines");
    if (g_m3Lines < 2) add("two overlap lines");
    return m;
}

}  // namespace

void Tick(coop::net::Session* session) {
    if (!Enabled() || g_done || !session || !session->running() || !session->connected()) return;
    const bool host = session->role() == coop::net::Role::Host;
    if (g_armed == Mode::None) {
        if (!WorldUp(*session, host)) return;
        g_armed = host ? Mode::Host : Mode::Client;
        g_startMs = g_nextMound = g_nextOverlap = Now();
        UE_LOGI("%s: armed on the %s", kTag, host ? "host" : "client");
        SaySpawners();
        SaySusHoles();
    }
    const uint64_t now = Now();
    if (now >= g_nextMound) { g_nextMound = now + kMoundEveryMs; SayMounds(); }
    if (!host) return;
    if (now >= g_nextOverlap) g_nextOverlap = now + (SayOverlaps() > 0 ? kOverlapEveryMs : kPuppetRetryMs);
    if (g_m1 && g_m5 && g_m2Lines >= 2 && g_m3Lines >= 2) {
        g_done = true;
        UE_LOGI("rig: VERDICT %s DONE", kTag);   // the probe's own end: the contract's PASS|FAIL|INVALID say a drill's verdict
    } else if (now - g_startMs > kBoundMs) {
        g_done = true;
        coop::rig_verdict::Say(kTag, coop::rig_verdict::Outcome::Invalid, "missing after %llu s: %s",
                               static_cast<unsigned long long>(kBoundMs / 1000), Missing().c_str());
    }
}

}  // namespace coop::dev::bury_probe
