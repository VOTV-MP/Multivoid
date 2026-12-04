// coop/interactables/grime_census.cpp -- see coop/interactables/grime_census.h.

#include "coop/interactables/grime_census.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"

#include "coop/player/item_activate.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/devices/grime.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/world_identity.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <tuple>
#include <unordered_map>

namespace coop::grime_census {
namespace {

namespace R = ue_wrap::reflection;
namespace G = ue_wrap::grime;

// Two decals of a key whose dirt differs by more than this are told apart: one stroke can end the dirtier and spare the other.
constexpr float kDifferingProcess = 0.5f;

// A decal's class and dirt, as `<class>=<value>` ('?' for a dirt that does not read).
std::wstring Entry(const Decal& d, float& value, bool& read) {
    read = d.live && G::ReadProcess(d.actor, value);
    wchar_t num[32];
    if (read) std::swprintf(num, sizeof(num) / sizeof(num[0]), L"%.2f", static_cast<double>(value));
    else std::swprintf(num, sizeof(num) / sizeof(num[0]), L"?");
    return (d.live ? R::ClassNameOf(d.actor) : std::wstring(L"(gone)")) + L"=" + num;
}

// ---- the bind key's measure -------------------------------------------------------------------------------------------------

namespace E = ue_wrap::engine;

constexpr size_t kStreamedMax = 256;   // the stream-outs kept to wait for their decal's return
constexpr size_t kRotdiffMax = 20;     // the rotdiff lines said for a world
constexpr float kReturnCm = 2.f;       // a decal this near a streamed-out one's place, of its class, is that decal come back

struct Spot {   // one decal as the key sees it: the hash of its class name and its location's float bits
    uint32_t cls = 0, x = 0, y = 0, z = 0;
    bool operator==(const Spot& o) const { return cls == o.cls && x == o.x && y == o.y && z == o.z; }
    bool operator<(const Spot& o) const { return std::tie(cls, x, y, z) < std::tie(o.cls, o.x, o.y, o.z); }
};

struct Streamed {   // a decal a stream-out ended, and the decals that stood at its place, its twins, when it did
    std::wstring cls;
    Spot at;
    std::vector<Spot> others;
};

std::vector<Spot> g_last;   // the last full pass's decals
std::vector<Streamed> g_streamed;
uint32_t g_world = 0;
Tally g_tally;

uint32_t BitsOf(float f) {
    uint32_t b;
    std::memcpy(&b, &f, sizeof(b));
    return b;
}

float FloatOf(uint32_t b) {
    float f;
    std::memcpy(&f, &b, sizeof(f));
    return f;
}

uint32_t ClassHashOf(const std::wstring& cls) { return coop::item_activate::HashClassName(cls.c_str()); }

// The measure's state is one world's: a new world forgets the last pass and the stream-outs.
void WorldIs() {
    const uint32_t now = ue_wrap::world_identity::Generation();
    if (now == g_world) return;
    g_world = now;
    g_last.clear();
    g_streamed.clear();
}

// Spot `s` lies within kReturnCm of `at`; an unread class (hash 0) matches any class.
bool Returns(const Spot& s, const Spot& at) {
    if (at.cls != 0 && s.cls != at.cls) return false;
    const float dx = FloatOf(s.x) - FloatOf(at.x), dy = FloatOf(s.y) - FloatOf(at.y), dz = FloatOf(s.z) - FloatOf(at.z);
    return dx * dx + dy * dy + dz * dz <= kReturnCm * kReturnCm;
}

// FNV-1a 64 over the decals sorted by (class hash, x, y, z), each fed as its four 32-bit words, little end first.
uint64_t DigestOf(std::vector<Spot> spots) {
    std::sort(spots.begin(), spots.end());
    uint64_t h = 1469598103934665603ull;
    for (const Spot& s : spots)
        for (const uint32_t w : {s.cls, s.x, s.y, s.z})
            for (int i = 0; i < 4; ++i) h = (h ^ ((w >> (8 * i)) & 0xFFu)) * 1099511628211ull;
    return h;
}

void SayDigest(const char* where, const std::vector<Spot>& spots) {
    UE_LOGI("grime-key: %s n=%zu digest=%016llX", where, spots.size(), static_cast<unsigned long long>(DigestOf(spots)));
}

// A decal's rotation and scale as float bits (pitch, yaw, roll, then the three of the scale); false when the rotation does not read.
struct Pose {
    uint32_t v[6] = {};
    bool ok = false;
    bool operator==(const Pose& o) const { return std::memcmp(v, o.v, sizeof(v)) == 0; }
};

Pose PoseOf(void* actor) {
    Pose p;
    ue_wrap::FRotator r;
    p.ok = E::TryGetActorRotation(actor, r);
    const ue_wrap::FVector s = E::GetActorScale3D(actor);
    const float f[6] = {r.Pitch, r.Yaw, r.Roll, s.X, s.Y, s.Z};
    for (int i = 0; i < 6; ++i) p.v[i] = BitsOf(f[i]);
    return p;
}

// The decals that share a class and a place, and of those the groups whose members' rotation or scale differ.
void SayGroups(const std::vector<Spot>& spots, const std::vector<void*>& actors) {
    std::map<Spot, std::vector<size_t>> groups;
    for (size_t i = 0; i < spots.size(); ++i) groups[spots[i]].push_back(i);
    size_t multi = 0, rotdiff = 0, unread = 0;
    struct Line { std::wstring cls; std::string tail; };
    std::vector<Line> lines;
    for (const auto& g : groups) {
        if (g.second.size() < 2) continue;
        ++multi;
        std::vector<Pose> poses;
        for (const size_t i : g.second) poses.push_back(PoseOf(actors[i]));
        std::string rot, scale;
        bool differ = false;
        char b[64];
        for (const Pose& p : poses) {
            if (!p.ok) ++unread;
            differ = differ || !(p == poses.front());
            std::snprintf(b, sizeof(b), "%s%08X,%08X,%08X", rot.empty() ? "" : ";", p.v[0], p.v[1], p.v[2]);
            rot += b;
            std::snprintf(b, sizeof(b), "%s%08X,%08X,%08X", scale.empty() ? "" : ";", p.v[3], p.v[4], p.v[5]);
            scale += b;
        }
        if (!differ) continue;
        ++rotdiff;
        if (lines.size() >= kRotdiffMax) continue;
        std::snprintf(b, sizeof(b), "%08X %08X %08X", g.first.x, g.first.y, g.first.z);
        lines.push_back({R::ClassNameOf(actors[g.second.front()]), std::string(b) + " rot=" + rot + " scale=" + scale});
    }
    UE_LOGI("grime-key: groups=%zu rotdiff=%zu", multi, rotdiff);
    if (unread) UE_LOGI("grime-key: %zu group decal(s) whose rotation did not read", unread);
    for (const Line& l : lines) UE_LOGI("grime-key: rotdiff cls=%ls loc=%s", l.cls.c_str(), l.tail.c_str());
}

// The decals whose level is not the world's persistent one: an actor's Outer is its ULevel, and a level's Outer is the UWorld it
// was made in, which is the running world's for the persistent level only (a streamed sublevel was made in its own).
void SaySublevels(const std::vector<void*>& actors) {
    void* const world = ue_wrap::world_identity::CurrentWorld();
    size_t sub = 0;
    void* checked = nullptr;
    bool readable = world != nullptr;
    for (void* a : actors) {
        if (!readable) break;
        void* const level = R::OuterOf(a);
        if (!level) {   // no Outer: unreadable, never an Outer read of null
            readable = false;
            break;
        }
        if (level != checked) {
            readable = level && R::ClassNameOf(level) == L"Level";
            checked = level;
        }
        if (readable && R::OuterOf(level) != world) ++sub;
    }
    if (readable) UE_LOGI("grime-key: sublevel=%zu", sub);
    else UE_LOGI("grime-key: sublevel=unreadable");
}

// A streamed-out decal comes back when, at a full pass, a decal of its class stands at its place beyond the twins it had.
void SayReturns(const std::vector<Spot>& now) {
    for (auto it = g_streamed.begin(); it != g_streamed.end();) {
        std::vector<Spot> near;
        for (const Spot& s : now)
            if (Returns(s, it->at)) near.push_back(s);
        for (const Spot& o : it->others) {
            const auto twin = std::find(near.begin(), near.end(), o);
            if (twin != near.end()) near.erase(twin);
        }
        if (near.empty()) {
            ++it;
            continue;
        }
        const Spot& back = near.front();
        const bool equal = back.x == it->at.x && back.y == it->at.y && back.z == it->at.z;
        ++g_tally.restream;
        if (equal) ++g_tally.equal;
        UE_LOGI("grime-key: restream cls=%ls old=%08X %08X %08X new=%08X %08X %08X equal=%d", it->cls.c_str(), it->at.x, it->at.y,
                it->at.z, back.x, back.y, back.z, equal ? 1 : 0);
        it = g_streamed.erase(it);
    }
}

std::vector<void*> g_edge;   // the decals the connect snapshot's index holds, as `each` adds them
void AddEdgeActor(void* actor) { g_edge.push_back(actor); }

}  // namespace

void Report(const std::vector<Decal>& decals, const Limits& limits) {
    static const bool s_perKey = ::coop::config::ResolveFlag(::coop::config_registry::rows::grime_log);
    std::unordered_map<std::wstring, std::vector<const Decal*>> byKey;
    size_t longest = 0;
    for (const Decal& d : decals) {
        byKey[*d.key].push_back(&d);
        longest = std::max(longest, d.key->size());
    }
    std::vector<const std::wstring*> multi;
    size_t extra = 0;
    for (const auto& kv : byKey)
        if (kv.second.size() > 1) {
            multi.push_back(&kv.first);
            extra += kv.second.size() - 1;
        }
    UE_LOGI("grime: key census -- %zu decal(s) on %zu key(s): %zu place(s) hold more than one decal (%zu extra, twins "
            "that share their place's key); the longest key is %zu of the wire's %zu characters (the longest ever made: "
            "%zu; %u refused as too long, %u spawn-time twin(s) kept out)", decals.size(), byKey.size(), multi.size(),
            extra, longest, limits.wireChars, limits.longestEver, limits.refused, limits.spawnTwins);
    std::sort(multi.begin(), multi.end(), [](const std::wstring* a, const std::wstring* b) { return *a < *b; });
    size_t differing = 0;
    for (const std::wstring* key : multi) {
        const auto& group = byKey[*key];
        std::wstring line;
        float lo = 0.f, hi = 0.f;
        bool any = false;
        for (const Decal* d : group) {
            float v = 0.f;
            bool read = false;
            const std::wstring e = Entry(*d, v, read);
            line += (line.empty() ? L"" : L", ") + e;
            if (!read) continue;
            lo = any ? std::min(lo, v) : v;
            hi = any ? std::max(hi, v) : v;
            any = true;
        }
        const bool differs = any && hi - lo > kDifferingProcess;
        if (differs) ++differing;
        if (s_perKey) UE_LOGI("grime: key %ls holds %zu: %ls", key->c_str(), group.size(), line.c_str());
    }
    UE_LOGI("grime: %zu multi-decal keys, %zu of them with differing values (> 0.5 apart)", multi.size(), differing);
}

bool Measuring() {
    static const bool on = ::coop::config::ResolveFlag(::coop::config_registry::rows::grime_key_measure);
    return on;
}

void MeasurePass(const std::vector<Decal>& decals, bool firstOfWorld) {
    if (!Measuring()) return;
    WorldIs();
    std::vector<Spot> now;
    std::vector<void*> actors;
    now.reserve(decals.size());
    actors.reserve(decals.size());
    for (const Decal& d : decals) {
        if (!d.live) continue;
        now.push_back({ClassHashOf(R::ClassNameOf(d.actor)), d.x, d.y, d.z});
        actors.push_back(d.actor);
    }
    ++g_tally.fullPasses;
    SayDigest("full-pass", now);
    if (firstOfWorld) {
        SayGroups(now, actors);
        SaySublevels(actors);
    }
    SayReturns(now);
    g_last = std::move(now);
}

void MeasureEdge(int peerSlot, void (*each)(void (*add)(void*))) {
    if (!Measuring()) return;
    WorldIs();
    g_edge.clear();
    each(&AddEdgeActor);
    std::vector<Spot> index;
    index.reserve(g_edge.size());
    for (void* a : g_edge) {
        ue_wrap::FVector at{};
        if (E::TryGetActorLocation(a, at)) index.push_back({ClassHashOf(R::ClassNameOf(a)), BitsOf(at.X), BitsOf(at.Y), BitsOf(at.Z)});
    }
    char where[32];
    std::snprintf(where, sizeof(where), "edge slot=%d", peerSlot);
    SayDigest(where, index);
}

void MeasureStreamOut(void* actor, uint32_t x, uint32_t y, uint32_t z) {
    if (!Measuring()) return;
    WorldIs();
    ++g_tally.streamedOut;
    Streamed s;
    s.cls = actor ? R::ClassNameOf(actor) : std::wstring(L"?");
    s.at = {actor ? ClassHashOf(s.cls) : 0u, x, y, z};
    bool self = false;
    for (const Spot& o : g_last) {
        if (!Returns(o, s.at)) continue;
        if (!self && o.x == x && o.y == y && o.z == z) self = true;   // the decal itself, in the pass before it left
        else s.others.push_back(o);
    }
    UE_LOGI("grime-key: streamedOut cls=%ls loc=%08X %08X %08X", s.cls.c_str(), x, y, z);
    if (g_streamed.size() >= kStreamedMax) g_streamed.erase(g_streamed.begin());
    g_streamed.push_back(std::move(s));
}

void MeasureBirth(void* decal, bool host, const char* via) {
    if (!Measuring()) return;
    ue_wrap::FVector at{};
    const std::wstring cls = R::ClassNameOf(decal);
    if (!E::TryGetActorLocation(decal, at)) {
        UE_LOGI("grime-key: birth %s class=%ls location unreadable", host ? "host" : "client", cls.c_str());
        return;
    }
    const uint32_t x = BitsOf(at.X), y = BitsOf(at.Y), z = BitsOf(at.Z);
    if (host) UE_LOGI("grime-key: birth host cls=%08X loc=%08X %08X %08X class=%ls", ClassHashOf(cls), x, y, z, cls.c_str());
    else UE_LOGI("grime-key: birth client cls=%08X loc=%08X %08X %08X class=%ls via=%s", ClassHashOf(cls), x, y, z, cls.c_str(), via);
}

Tally Tallies() { return g_tally; }

}  // namespace coop::grime_census
