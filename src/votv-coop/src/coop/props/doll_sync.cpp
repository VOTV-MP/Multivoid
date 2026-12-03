// coop/props/doll_sync.cpp -- see coop/props/doll_sync.h.

#include "coop/props/doll_sync.h"

#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/net/wire_key_util.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/props/prop_synth_key.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/class_resolve.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_component.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/engine/engine_pawn.h"

#include <cmath>
#include <string>
#include <unordered_map>
#include <vector>
#include <windows.h>

namespace coop::doll_sync {
namespace {

namespace R = ue_wrap::reflection;
namespace E = ue_wrap::engine;
namespace N = coop::net;

constexpr const wchar_t* kDoll = L"ragdoll_bunnydoll_C";
constexpr uint8_t kHeld = 1, kGone = 2;
constexpr uint64_t kSendMs = 100;          // a doll's place, ten times a second at most
constexpr float kStrayCm = 30.f;           // CLIENT: a copy this far from the host's place is put there
constexpr float kReachCm = 600.f;          // HOST: a dragging client's body within this of the doll

coop::net::Session* g_session = nullptr;
uint64_t g_next = 0;

bool IsHost() { return g_session && g_session->role() == N::Role::Host; }
bool IsClient() { return g_session && g_session->role() == N::Role::Client; }

struct Sent {
    ue_wrap::FVector at{};
    ue_wrap::FRotator rot{};
    bool live = false;
};
std::unordered_map<std::wstring, Sent> g_sent;        // HOST: each doll's last sent place, by key
std::unordered_map<std::wstring, int> g_heldBy;       // HOST: a doll a client drags now, by key
std::wstring g_dragging;                              // CLIENT: the doll this player drags

std::vector<void*> Dolls() {
    std::vector<void*> out;
    for (void* o : R::FindObjectsByClass(kDoll))
        if (o && R::IsLive(o) && !R::NameStartsWith(R::NameOf(o), L"Default__")) out.push_back(o);
    return out;
}
// A ragdoll keeps its save key in its own `key` (an FName), which the prop key reader does not know. A doll with none (a
// new one) takes a random key, which its save keeps.
R::FName* KeyField(void* doll) {
    const int32_t off = doll ? R::FindPropertyOffset(R::ClassOf(doll), L"key") : -1;
    return off >= 0 ? reinterpret_cast<R::FName*>(static_cast<char*>(doll) + off) : nullptr;
}
// The ragdoll's own setKey is empty, so the field is written.
bool SetKey(void* doll, const std::wstring& key) {
    R::FName* const f = KeyField(doll);
    const R::FName name = ue_wrap::fname_utils::StringToFName(key);
    if (!f || name.ComparisonIndex == 0) return false;
    *f = name;
    return true;
}
std::wstring KeyOf(void* doll, bool mint) {
    const R::FName* const f = KeyField(doll);
    std::wstring k = f ? R::ToString(*f) : std::wstring{};
    if ((k.empty() || k == L"None") && mint && SetKey(doll, coop::prop_synth_key::RandomKeyString())) {
        k = f ? R::ToString(*f) : std::wstring{};
        UE_LOGI("doll_sync: HOST a doll with no key took '%ls'", k.c_str());
    }
    return k.empty() || k == L"None" || k.size() >= sizeof(N::WireKey::data) ? std::wstring{} : k;
}
// A ragdoll's place is its simulating skeletal mesh's: its actor stays where it was made while the body falls.
void* MeshOf(void* doll) {
    const int32_t off = doll ? R::FindPropertyOffset(R::ClassOf(doll), L"skeletalMesh") : -1;
    void* const m = off >= 0 ? *reinterpret_cast<void* const*>(static_cast<const char*>(doll) + off) : nullptr;
    return m && R::IsLive(m) ? m : nullptr;
}
bool ReadPlace(void* doll, ue_wrap::FVector& at, ue_wrap::FRotator& rot) {
    void* const m = MeshOf(doll);
    return m && ue_wrap::engine::TryGetComponentLocation(m, at) && E::TryGetComponentWorldRotation(m, rot);
}
bool Teleport(void* doll, const ue_wrap::FVector& at, const ue_wrap::FRotator& rot) {
    void* const m = MeshOf(doll);
    static void* s_fn = nullptr;
    if (!s_fn)
        if (void* const sc = R::FindClass(L"SceneComponent")) s_fn = R::FindFunction(sc, L"K2_SetWorldLocationAndRotation");
    ue_wrap::ParamFrame f(s_fn);
    return m && f.valid() && f.Set<ue_wrap::FVector>(L"NewLocation", at) && f.Set<ue_wrap::FRotator>(L"NewRotation", rot) &&
           f.Set<bool>(L"bSweep", false) && f.Set<bool>(L"bTeleport", true) && ue_wrap::Call(m, f);
}

void* Find(const std::wstring& key) {
    for (void* d : Dolls())
        if (KeyOf(d, false) == key) return d;
    return nullptr;
}
bool Moved(const Sent& s, const ue_wrap::FVector& at, const ue_wrap::FRotator& rot) {
    const float dx = at.X - s.at.X, dy = at.Y - s.at.Y, dz = at.Z - s.at.Z;
    return dx * dx + dy * dy + dz * dz > 1.f || std::fabs(rot.Yaw - s.rot.Yaw) > 1.f || std::fabs(rot.Pitch - s.rot.Pitch) > 1.f ||
           std::fabs(rot.Roll - s.rot.Roll) > 1.f;
}
N::DollPosePayload Make(const std::wstring& key, const ue_wrap::FVector& at, const ue_wrap::FRotator& rot, uint8_t flags) {
    N::DollPosePayload p{};
    N::WireKeyFromString(key, p.key);
    p.x = at.X;
    p.y = at.Y;
    p.z = at.Z;
    p.pitch = rot.Pitch;
    p.yaw = rot.Yaw;
    p.roll = rot.Roll;
    p.flags = flags;
    return p;
}
// The actor goes with its body, so nothing of the doll's own pulls the body back to where the actor stood.
void Place(void* doll, const N::DollPosePayload& p) {
    E::SetActorLocation(doll, ue_wrap::FVector{p.x, p.y, p.z});
    Teleport(doll, ue_wrap::FVector{p.x, p.y, p.z}, ue_wrap::FRotator{p.pitch, p.yaw, p.roll});
}

void HostTick() {
    std::unordered_map<std::wstring, bool> seen;
    for (void* d : Dolls()) {
        const std::wstring key = KeyOf(d, true);
        if (key.empty()) continue;
        seen[key] = true;
        ue_wrap::FVector at{};
        ue_wrap::FRotator rot{};
        if (!ReadPlace(d, at, rot)) continue;
        Sent& s = g_sent[key];
        if (s.live && !Moved(s, at, rot)) continue;
        const N::DollPosePayload p = Make(key, at, rot, 0);
        if (g_session->SendReliable(N::ReliableKind::DollPose, &p, sizeof(p))) {
            if (!s.live) UE_LOGI("doll_sync: HOST doll '%ls' at (%.0f, %.0f, %.0f) -- sent to every client", key.c_str(), at.X, at.Y, at.Z);
            s = Sent{at, rot, true};
        }
    }
    // A doll that ended (bought back, burnt, broken): its end to every client.
    for (auto it = g_sent.begin(); it != g_sent.end();) {
        if (seen.count(it->first)) {
            ++it;
            continue;
        }
        const N::DollPosePayload p = Make(it->first, {}, {}, kGone);
        g_session->SendReliable(N::ReliableKind::DollPose, &p, sizeof(p));
        UE_LOGI("doll_sync: HOST doll '%ls' ended -- told every client", it->first.c_str());
        g_heldBy.erase(it->first);
        it = g_sent.erase(it);
    }
}

void ClientTick() {
    // The doll this player drags: its place to the host while it holds it, and its release once.
    void* const me = coop::players::Registry::Get().Local();
    E::MainPlayerGrabState gs{};
    void* const held = me && E::ReadMainPlayerGrabState(me, gs) ? gs.grabbingActor : nullptr;
    const bool isDoll = held && R::IsLive(held) && R::NameEquals(R::NameOf(R::ClassOf(held)), kDoll);
    const std::wstring key = isDoll ? KeyOf(held, false) : std::wstring{};
    if (!key.empty()) {
        ue_wrap::FVector at{};
        ue_wrap::FRotator rot{};
        if (ReadPlace(held, at, rot)) {
            const N::DollPosePayload p = Make(key, at, rot, kHeld);
            g_session->SendReliable(N::ReliableKind::DollPose, &p, sizeof(p));
            if (g_dragging != key) UE_LOGI("doll_sync: CLIENT drags doll '%ls' -- its place to the host", key.c_str());
        }
        g_dragging = key;
        return;
    }
    if (!g_dragging.empty()) {
        if (void* const d = Find(g_dragging)) {
            ue_wrap::FVector at{};
            ue_wrap::FRotator rot{};
            if (ReadPlace(d, at, rot)) {
                const N::DollPosePayload p = Make(g_dragging, at, rot, 0);
                g_session->SendReliable(N::ReliableKind::DollPose, &p, sizeof(p));
            }
        }
        UE_LOGI("doll_sync: CLIENT let go of doll '%ls'", g_dragging.c_str());
        g_dragging.clear();
    }
}

}  // namespace

void Install(coop::net::Session* session) { g_session = session; }

void Tick(coop::net::Session& session) {
    if (!session.connected()) return;
    const uint64_t now = ::GetTickCount64();
    if (now < g_next) return;
    g_next = now + kSendMs;
    if (IsHost()) HostTick();
    else if (IsClient()) ClientTick();
}

void OnPose(const N::DollPosePayload& p, int senderSlot) {
    const std::wstring key = N::StringFromWireKey(p.key);
    if (key.empty()) return;
    const float v[] = {p.x, p.y, p.z, p.pitch, p.yaw, p.roll};
    for (float x : v)
        if (!std::isfinite(x) || std::fabs(x) > N::kMaxCoord) return;
    if (IsHost()) {
        // A client's drag: within reach of its body, onto the host's doll, which the stream then sends on.
        if (senderSlot <= 0 || senderSlot >= static_cast<int>(N::kMaxPeers) || (p.flags & kGone)) return;
        void* const d = Find(key);
        coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(static_cast<uint8_t>(senderSlot));
        ue_wrap::FVector body{};
        if (!d || !rp || !rp->valid() || !E::TryGetActorLocation(rp->GetActor(), body)) return;
        const float dx = p.x - body.X, dy = p.y - body.Y, dz = p.z - body.Z;
        if (dx * dx + dy * dy + dz * dz > kReachCm * kReachCm) return;
        if (p.flags & kHeld) {
            if (!g_heldBy.count(key)) UE_LOGI("doll_sync: HOST slot %d drags doll '%ls'", senderSlot, key.c_str());
            g_heldBy[key] = senderSlot;
        } else {
            g_heldBy.erase(key);
        }
        Place(d, p);
        return;
    }
    if (!IsClient() || senderSlot != 0) return;
    void* d = Find(key);
    if (p.flags & kGone) {
        if (d) E::DestroyActor(d);
        return;
    }
    if (key == g_dragging) return;   // this player drives the doll it drags
    if (!d) {
        // The doll's class loads here if this peer has none yet (a joiner with no doll of its own).
        namespace CR = ue_wrap::class_resolve;
        const CR::Resolved r = CR::ResolveClass(kDoll, CR::AnyFamily(), CR::Load::Immediate);
        const ue_wrap::FVector at{p.x, p.y, p.z};
        const ue_wrap::FRotator rot{p.pitch, p.yaw, p.roll};
        d = r.state == CR::ClassState::Found && r.cls ? E::BeginDeferredSpawn(r.cls, at, rot) : nullptr;
        if (!d || !E::FinishDeferredSpawn(d, at, rot)) {
            UE_LOGW("doll_sync: CLIENT could not make the host's doll '%ls'", key.c_str());
            return;
        }
        const bool keyed = SetKey(d, key);
        UE_LOGI("doll_sync: CLIENT made the host's doll '%ls' (keyed=%d)", key.c_str(), keyed ? 1 : 0);
        return;
    }
    ue_wrap::FVector at{};
    ue_wrap::FRotator rot{};
    ReadPlace(d, at, rot);
    const float dx = p.x - at.X, dy = p.y - at.Y, dz = p.z - at.Z;
    if (dx * dx + dy * dy + dz * dz > kStrayCm * kStrayCm) {
        Place(d, p);
        static int s_said = 0;
        if (++s_said <= 6) UE_LOGI("doll_sync: CLIENT doll '%ls' put at the host's place (%.0f cm off)", key.c_str(), std::sqrt(dx * dx + dy * dy + dz * dz));
    }
}

void SendJoin(int slot) {
    if (!IsHost()) return;
    int sent = 0;
    for (void* d : Dolls()) {
        const std::wstring key = KeyOf(d, true);
        ue_wrap::FVector at{};
        ue_wrap::FRotator rot{};
        if (key.empty() || !ReadPlace(d, at, rot)) continue;
        const N::DollPosePayload p = Make(key, at, rot, 0);
        if (g_session->SendReliableToSlot(slot, N::ReliableKind::DollPose, &p, sizeof(p))) ++sent;
    }
    if (sent) UE_LOGI("doll_sync: %d doll(s) sent to joiner slot %d", sent, slot);
}

void OnDisconnect() {
    g_sent.clear();
    g_heldBy.clear();
    g_dragging.clear();
    g_next = 0;
}

}  // namespace coop::doll_sync
