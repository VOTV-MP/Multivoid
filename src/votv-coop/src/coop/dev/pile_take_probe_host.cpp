// coop/dev/pile_take_probe_host.cpp -- what the host prints while a guest is in its world: each keyed pile that changes or ends,
// the pile states, destroys and prop births that reach it, and one brick it spawns in front of each guest's puppet. With no
// guest it prints nothing. See coop/dev/pile_take_probe.h.

#include "pile_take_probe_detail.h"

#include "coop/dev/drill_marker.h"
#include "coop/element/registry.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"

#include "ue_wrap/actors/item_spawn.h"
#include "ue_wrap/actors/prop.h"
#include "ue_wrap/actors/spawner_stamp.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"

#include <string>
#include <unordered_map>
#include <vector>

namespace coop::dev::pile_take_probe::detail {
namespace {

namespace R = ue_wrap::reflection;
namespace E = ue_wrap::engine;
namespace OI = ue_wrap::object_index;
namespace UP = ue_wrap::prop;
namespace DM = coop::dev::drill_marker;

constexpr uint64_t kFindEveryMs = 1000;
constexpr uint64_t kReadEveryMs = 100;
constexpr uint64_t kCountAfterMs = 2000;    // a pile's destroy count is printed this long after its first destroy
constexpr uint64_t kStillBoundMs = 120000;  // the guest's puppet never stands still: INVALID
constexpr uint64_t kEidBoundMs = 30000;     // the brick never takes an element id: INVALID
constexpr int      kStillFrames = 60;
constexpr float    kStillCm = 5.f;
constexpr float    kBrickAheadCm = 150.f;

struct HostPile {
    std::wstring key;
    ue_wrap::CachedObjRef ref;
    int a = 0, b = 0;
    bool ended = false;
};
struct Destroys {
    int n = 0;
    uint64_t firstMs = 0;
    bool counted = false;
};
struct Guest {
    uint64_t readyMs = 0, spawnMs = 0, spawnWall = 0;
    ue_wrap::FVector at{};
    int still = 0;
    bool gave = false, worded = false;
    ue_wrap::CachedObjRef brick;
};
struct Seen {
    void* obj;
    int32_t idx;
};

std::vector<HostPile> g_piles;                     // every keyed pile; two may share a key
std::unordered_map<int32_t, void*> g_known;        // the pile objects already filed, by slot
std::unordered_map<std::wstring, int> g_sender;    // the last guest that sent anything of a pile
std::unordered_map<std::wstring, Destroys> g_destroys;
std::vector<Seen> g_found;
Guest g_guests[coop::net::kMaxPeers];
uint64_t g_nextFind = 0, g_nextRead = 0;

std::wstring SenderText(const std::wstring& key) {
    const auto it = g_sender.find(key);
    return it == g_sender.end() ? std::wstring(L"slot=none") : L"slot=" + std::to_wstring(it->second);
}

// The live piles filed under `key`, the first of them into `one`.
int PilesOf(const std::wstring& key, void*& one) {
    int n = 0;
    one = nullptr;
    for (const HostPile& p : g_piles) {
        void* const pile = p.key == key ? p.ref.Get() : nullptr;
        if (!pile) continue;
        if (!one) one = pile;
        ++n;
    }
    return n;
}

void Found(void*, void* obj, int32_t index) { g_found.push_back({obj, index}); }

void FindPiles() {
    void* const cls = UP::TrashBitsPileClass();
    if (!cls) return;
    g_found.clear();
    OI::ForEachInstanceOfKind(cls, &Found, nullptr);
    for (const Seen& f : g_found) {
        const auto it = g_known.find(f.idx);
        if (it != g_known.end() && it->second == f.obj) continue;
        if (!R::IsLive(f.obj) || R::NameStartsWith(R::NameOf(f.obj), L"Default__")) continue;
        HostPile p;
        p.key = PileKey(f.obj);
        if (p.key.empty() || !UP::ReadTrashPileAmounts(f.obj, p.a, p.b)) continue;
        g_known[f.idx] = f.obj;
        p.ref.Set(f.obj);
        g_piles.push_back(std::move(p));
    }
}

void ReadPiles() {
    for (HostPile& p : g_piles) {
        if (p.ended) continue;
        void* const pile = p.ref.Get();
        int a = 0, b = 0;
        if (!pile) {
            p.ended = true;
            Say("host: pile ended key=%ls, last A=%d B=%d, last sender %ls", p.key.c_str(), p.a, p.b,
                SenderText(p.key).c_str());
            continue;
        }
        if (!UP::ReadTrashPileAmounts(pile, a, b) || (a == p.a && b == p.b)) continue;
        Say("host: pile changed key=%ls A=%d->%d B=%d->%d, last sender %ls", p.key.c_str(), p.a, a, p.b, b,
            SenderText(p.key).c_str());
        p.a = a;
        p.b = b;
    }
}

void CountDestroys(uint64_t now) {
    for (auto& [key, d] : g_destroys) {
        if (d.counted || now - d.firstMs < kCountAfterMs) continue;
        d.counted = true;
        Say("host: destroy count key=%ls n=%d, 2 s after the first", key.c_str(), d.n);
    }
}

void NameBrick(void* actor) {
    UP::WritePropName(actor, ue_wrap::fname_utils::StringToFName(kBrickRow));
}

void* SpawnBrick(const ue_wrap::FVector& at) {
    void* const cls = ue_wrap::item_spawn::LoadedClass(L"prop_C");
    if (!cls) return nullptr;
    void* const a = E::BeginDeferredSpawn(cls, at, ue_wrap::FRotator{});
    if (!a) return nullptr;
    NameBrick(a);
    ue_wrap::spawner_stamp::Stamp(cls, a);
    return E::FinishDeferredSpawn(a, at, ue_wrap::FRotator{}) ? a : nullptr;
}

void BrickFor(coop::net::Session& s, int slot, uint64_t now) {
    Guest& g = g_guests[slot];
    if (g.worded || Stopped()) return;
    if (!g.readyMs) g.readyMs = now;
    if (!g.gave) {
        coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(static_cast<uint8_t>(slot));
        void* const body = rp && rp->valid() ? rp->GetActor() : nullptr;
        ue_wrap::FVector at{};
        if (!body || !E::TryGetActorLocation(body, at)) {
            g.still = 0;
        } else {
            const float dx = at.X - g.at.X, dy = at.Y - g.at.Y, dz = at.Z - g.at.Z;
            if (dx * dx + dy * dy + dz * dz > kStillCm * kStillCm) {
                g.still = 0;
                g.at = at;
            } else {
                ++g.still;
            }
        }
        if (g.still < kStillFrames) {
            if (now - g.readyMs > kStillBoundMs)
                Invalid("hostborn", "the puppet of the guest in slot %d never stood still", slot);
            return;
        }
        const ue_wrap::FVector fwd = E::GetActorForwardVector(body);
        const ue_wrap::FVector to{at.X + fwd.X * kBrickAheadCm, at.Y + fwd.Y * kBrickAheadCm, at.Z};
        g.spawnWall = WallMs();
        void* const brick = SpawnBrick(to);
        if (!brick) return Invalid("hostborn", "the host could not spawn a brick");
        g.brick.Set(brick);
        g.spawnMs = now;
        g.gave = true;
        return;
    }
    const uint32_t eid = EidOf(g.brick.Get());
    if (!eid) {
        if (now - g.spawnMs > kEidBoundMs) Invalid("hostborn", "the spawned brick never took an element id");
        return;
    }
    DM::SendToSlot(s, slot, DM::Tag::kPileTake, static_cast<uint32_t>(g.spawnWall));
    DM::SendToSlot(s, slot, DM::Tag::kPileTake, eid);
    g.worded = true;
    Say("host: brick spawned for slot %d, %ls, wall clock %llu ms", slot, EidText(eid).c_str(),
        static_cast<unsigned long long>(g.spawnWall));
}

}  // namespace

void HostTick(coop::net::Session& s) {
    const uint64_t now = NowMs();
    CountDestroys(now);
    bool any = false;
    for (int slot = 1; slot < coop::net::kMaxPeers; ++slot) {
        if (s.IsSlotWorldReady(slot)) any = true;
        else g_guests[slot] = Guest{};   // a guest that comes back is given a brick again
    }
    if (!any) return;
    if (now >= g_nextFind) {
        g_nextFind = now + kFindEveryMs;
        FindPiles();
    }
    if (now >= g_nextRead) {
        g_nextRead = now + kReadEveryMs;
        ReadPiles();
    }
    for (int slot = 1; slot < coop::net::kMaxPeers; ++slot)
        if (s.IsSlotWorldReady(slot)) BrickFor(s, slot, now);
}

void HostNotePileState(const coop::net::TrashPileStatePayload& p, int senderSlot) {
    const std::wstring key = ProbeWireText(p.key.data, p.key.len, sizeof(p.key.data));
    g_sender[key] = senderSlot;
    void* pile = nullptr;
    const int held = PilesOf(key, pile);
    int a = 0, b = 0;
    if (pile && UP::ReadTrashPileAmounts(pile, a, b))
        Say("host: pile state received key=%ls A=%d B=%d from slot %d, this peer's pile holds A=%d B=%d (piles of this key %d)",
            key.c_str(), p.amountA, p.amountB, senderSlot, a, b, held);
    else
        Say("host: pile state received key=%ls A=%d B=%d from slot %d, this peer has no such pile", key.c_str(), p.amountA,
            p.amountB, senderSlot);
}

void HostNoteDestroy(const coop::net::PropDestroyPayload& p, int senderSlot) {
    const std::wstring key = ProbeWireText(p.key.data, p.key.len, sizeof(p.key.data));
    // A pile that has already ended keeps its row, so a later destroy of its key still counts.
    bool pile = false;
    for (const HostPile& h : g_piles) pile = pile || h.key == key;
    Say("host: destroy received key=%ls %ls from slot %d, a pile's key=%d", key.empty() ? L"-" : key.c_str(),
        EidText(p.elementId).c_str(), senderSlot, pile ? 1 : 0);
    if (!pile) return;
    g_sender[key] = senderSlot;
    Destroys& d = g_destroys[key];
    if (++d.n == 1) d.firstMs = NowMs();
    if (d.counted) Say("host: destroy count key=%ls n=%d, one more after the count", key.c_str(), d.n);
}

void HostNoteSpawn(const coop::net::PropSpawnPayload& p, int senderSlot) {
    const std::wstring cls = ProbeWireText(p.className.data, p.className.len, sizeof(p.className.data));
    const std::wstring row = ProbeWireText(p.propName.data, p.propName.len, sizeof(p.propName.data));
    const bool here = p.elementId && coop::element::LivePropActor(static_cast<coop::element::ElementId>(p.elementId));
    Say("host: prop born from slot %d: class=%ls name=%ls %ls, here=%d", senderSlot, cls.c_str(), row.empty() ? L"-" : row.c_str(),
        EidText(p.elementId).c_str(), here ? 1 : 0);
}

void HostReset() {
    g_piles.clear();
    g_known.clear();
    g_sender.clear();
    g_destroys.clear();
    for (Guest& g : g_guests) g = Guest{};
    g_nextFind = g_nextRead = 0;
}

}  // namespace coop::dev::pile_take_probe::detail
