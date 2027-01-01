// src/coop/dev/small_things_kit.cpp -- see small_things_kit.h.

#include "small_things_kit.h"

#include "coop/dev/drill_hand.h"
#include "coop/dev/drill_hold.h"
#include "coop/element/element.h"
#include "coop/element/registry.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/world/sound_catalog.h"
#include "coop/world/sound_relay.h"

#include "ue_wrap/actors/prop.h"
#include "ue_wrap/actors/prop_use.h"
#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/component_calls.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/engine/world_identity.h"
#include "ue_wrap/world/world_instances.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <set>
#include <unordered_map>

namespace coop::dev::small_things {
namespace {

namespace E  = ue_wrap::engine;
namespace EL = coop::element;
namespace R  = ue_wrap::reflection;
namespace SC = coop::sound_catalog;
using ue_wrap::FRotator;
using ue_wrap::FVector;

bool g_guest = false;
std::vector<ue_wrap::CachedObjRef> g_stood;   // HOST
std::vector<uint32_t> g_ids;
std::unordered_map<void*, R::SlotId> g_marked;
FVector g_centre{};
bool g_away = false;
FVector g_homeAt{};
int g_startInvinc = -1;
coop::sound_relay::Counts g_counts;
std::set<uint16_t> g_heardPeer, g_heardOwn;

// The players' own spawners drop cones and sticks round them all the time; none is an act's.
bool Litter(void* prop) {
    const std::wstring row = ue_wrap::prop::GetPropNameString(prop);
    return row.rfind(L"pinec", 0) == 0 || row.rfind(L"stick", 0) == 0;
}
void* GuestBody() {
    if (g_guest) return Me();
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(1);
    return rp && rp->valid() ? rp->GetActor() : nullptr;
}
bool InAHandHere(void* prop) {
    if (prop == Held()) return true;
    // Another player's hand item stands on its body here: it is no prop of the world's.
    return coop::element::Registry::Get().EidForActor(prop) == EL::kInvalidId &&
           (R::NameStartsWith(R::NameOf(R::ClassOf(prop)), L"prop_funGun") ||
            R::NameStartsWith(R::NameOf(R::ClassOf(prop)), L"prop_toolgun") ||
            R::NameStartsWith(R::NameOf(R::ClassOf(prop)), L"prop_erieHold"));
}

}  // namespace

bool IsGuest() { return g_guest; }
void SetGuest(bool guest) { g_guest = guest; }
void* Me() { return coop::players::Registry::Get().Local(); }
uint64_t Now() { return ::GetTickCount64(); }
void* Held() {
    E::MainPlayerGrabState g{};
    return Me() && E::ReadMainPlayerGrabState(Me(), g) ? g.holdingActor : nullptr;
}

bool TakeInHand(const wchar_t* cls, const wchar_t* path, std::string& why) {
    void* const loaded = ue_wrap::asset_load::LoadObjectByPath(path);
    void* const cdo = loaded ? R::FindClassDefaultObject(cls) : nullptr;
    R::FName row{};
    if (!cdo || !Get(cdo, L"name", row) || !coop::dev::drill_hand::TakeIntoHandNow(R::ToString(row).c_str(), cls)) {
        why = "the hand took no " + Narrow(cls);
        return false;
    }
    return true;
}
void EmptyHand() { if (Held()) coop::dev::drill_hand::TakeIntoHandNow(L"None", nullptr); }

void KeepAlive(bool on) {
    if (on) coop::dev::drill_hold::Hold(Me(), L"startInvinc", g_startInvinc, -1, "[SMALL-DRILL]");
    else coop::dev::drill_hold::Put(Me(), L"startInvinc", g_startInvinc, "[SMALL-DRILL]");
}

bool Go(const FVector& at) {
    if (!Me()) return false;
    if (!g_away) g_away = E::TryGetActorLocation(Me(), g_homeAt);
    return E::TeleportTo(Me(), at, FRotator{}) || E::SetActorLocation(Me(), at);
}
void GoHome() {
    if (g_away && Me()) Go(g_homeAt);
    g_away = false;
}

void* Stand(const wchar_t* path, const FVector& at, const wchar_t* row) {
    void* const cls = ue_wrap::asset_load::LoadObjectByPath(path);
    struct Ctx { const wchar_t* row; } ctx{row};
    void* const prop = cls ? E::SpawnActor(cls, at, false, [](void* c, void* a) {
        const auto* const r = static_cast<const Ctx*>(c);
        if (r->row) Put(a, L"name", ue_wrap::fname_utils::StringToFName(r->row));
    }, &ctx) : nullptr;
    if (prop) Adopt(prop);
    return prop;
}
void Adopt(void* prop) {
    g_stood.emplace_back();
    g_stood.back().Set(prop);
}
void* Thing(int i) {
    if (i < 0) return nullptr;
    const auto at = static_cast<size_t>(i);
    if (!g_guest && at < g_stood.size()) return g_stood[at].Get();
    return at < g_ids.size() && g_ids[at] ? EL::LivePropActor(g_ids[at]) : nullptr;
}
int Things() { return static_cast<int>(g_guest ? g_ids.size() : g_stood.size()); }
bool ThingIds(std::string& ids) {
    g_ids.clear();
    ids.clear();
    for (const auto& s : g_stood) {
        void* const a = s.Get();
        const EL::ElementId eid = a ? EL::Registry::Get().EidForActor(a) : EL::kInvalidId;
        if (eid == EL::kInvalidId) return false;
        g_ids.push_back(static_cast<uint32_t>(eid));
        ids += " " + std::to_string(g_ids.back());
    }
    return true;
}
void SetThings(const std::vector<uint32_t>& ids) { g_ids = ids; }
void DropThings(bool destroy) {
    if (destroy && !g_guest)
        for (auto& s : g_stood)
            if (void* const a = s.Get()) E::DestroyActor(a);
    g_stood.clear();
    g_ids.clear();
}
bool ByGuest(float ahead, float side, FVector& at) {
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(1);
    if (!rp || !rp->valid() || !E::TryGetActorLocation(rp->GetActor(), at)) return false;
    const FVector f = E::GetActorForwardVector(rp->GetActor());
    const float len = std::sqrt(f.X * f.X + f.Y * f.Y);
    const float x = len > 0.01f ? f.X / len : 1.f, y = len > 0.01f ? f.Y / len : 0.f;
    at = {at.X + x * ahead - y * side, at.Y + y * ahead + x * side, at.Z + 20.f};
    return true;
}

void Mark() {
    g_marked.clear();
    for (void* const o : OfKind(L"prop_C")) g_marked[o] = R::SlotOf(o);
    void* const about = Thing(0) ? Thing(0) : GuestBody();
    if (about) E::TryGetActorLocation(about, g_centre);
}
void MarkAround(const FVector& at) { g_centre = at; }
const FVector& Centre() { return g_centre; }
std::vector<Born> NewProps(float cm) {
    std::vector<Born> out;
    for (void* const o : OfKind(L"prop_C")) {
        const auto was = g_marked.find(o);
        FVector at{};
        if ((was != g_marked.end() && was->second == R::SlotOf(o)) || InAHandHere(o) || !E::TryGetActorLocation(o, at) ||
            Apart(at, g_centre) > cm || Litter(o))
            continue;
        const EL::ElementId eid = EL::Registry::Get().EidForActor(o);
        out.push_back({o, eid == EL::kInvalidId ? 0u : static_cast<uint32_t>(eid), R::ToString(R::NameOf(R::ClassOf(o)))});
    }
    std::sort(out.begin(), out.end(), [](const Born& a, const Born& b) { return a.eid != b.eid ? a.eid < b.eid : a.cls < b.cls; });
    return out;
}
std::string Line(const std::vector<Born>& born) {
    std::string s = std::to_string(born.size());
    for (const Born& b : born) s += " " + std::to_string(b.eid) + ":" + Narrow(b.cls);
    return s;
}

std::vector<void*> Live(const wchar_t* cls) {
    std::vector<void*> out;
    for (void* const o : R::FindObjectsByClass(cls))
        if (o && R::IsLive(o) && !R::IsDefaultObject(o)) out.push_back(o);
    return out;
}
std::vector<void*> OfKind(const wchar_t* cls) {
    std::vector<void*> out;
    if (void* const base = ue_wrap::object_index::ClassByName(cls))
        ue_wrap::object_index::ForEachInstanceOfKind(base, [](void* to, void* o, int32_t index) {
            if (ue_wrap::world_instances::IsTakeable(o, index, true, ue_wrap::world_identity::CurrentWorld()))
                static_cast<std::vector<void*>*>(to)->push_back(o);
        }, &out);
    return out;
}
std::string Narrow(const std::wstring& w) {
    std::string s;
    for (const wchar_t c : w) s.push_back(c > 0 && c < 128 ? static_cast<char>(c) : '?');
    return s;
}
float Apart(const FVector& a, const FVector& b) {
    return std::sqrt((a.X - b.X) * (a.X - b.X) + (a.Y - b.Y) * (a.Y - b.Y) + (a.Z - b.Z) * (a.Z - b.Z));
}
bool Flag(void* obj, const wchar_t* name) {
    int32_t off = -1;
    uint8_t mask = 0;
    return obj && R::FindBoolProperty(R::ClassOf(obj), name, off, mask) && off >= 0 && (static_cast<const uint8_t*>(obj)[off] & mask) != 0;
}
bool PutFlag(void* obj, const wchar_t* name, bool v) {
    int32_t off = -1;
    uint8_t mask = 0;
    if (!obj || !R::FindBoolProperty(R::ClassOf(obj), name, off, mask) || off < 0) return false;
    uint8_t& b = static_cast<uint8_t*>(obj)[off];
    b = static_cast<uint8_t>(v ? b | mask : b & ~mask);
    return true;
}
void* Ref(void* obj, const wchar_t* name) {
    void* p = nullptr;
    return Get(obj, name, p) && p && R::IsLive(p) ? p : nullptr;
}
bool Use(void* prop, uint8_t action) {
    FVector at{};
    return prop && E::TryGetActorLocation(prop, at) && ue_wrap::prop_use::CallActionOptionIndex(prop, Me(), nullptr, at, action, nullptr);
}
bool CallWithMe(void* obj, const wchar_t* fn) {
    ue_wrap::ParamFrame f(obj ? R::FindDispatchFunctionCached(R::ClassOf(obj), fn) : nullptr);
    return f.valid() && f.Set<void*>(L"player", Me()) && ue_wrap::Call(obj, f);
}
bool CallBare(void* obj, const wchar_t* fn) { return obj && ue_wrap::component_calls::CallParamlessNamed(obj, fn); }

void HearFrom() {
    g_counts = coop::sound_relay::GetCounts();
    g_heardPeer.clear();
    g_heardOwn.clear();
}
void Hear() {
    const coop::sound_relay::Counts c = coop::sound_relay::GetCounts();
    if (c.played != g_counts.played) g_heardPeer.insert(c.lastPlayed);
    if (c.playedHere != g_counts.playedHere) g_heardOwn.insert(c.lastPlayedHere);
    g_counts = c;
}
bool HeardPeer(const wchar_t* path) { return SC::IndexOf(path) != 0 && g_heardPeer.count(SC::IndexOf(path)) != 0; }
bool HeardOwn(const wchar_t* path) { return SC::IndexOf(path) != 0 && g_heardOwn.count(SC::IndexOf(path)) != 0; }

}  // namespace coop::dev::small_things
