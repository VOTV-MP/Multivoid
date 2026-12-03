// coop/building/building_ask.cpp -- see coop/building/building_ask.h.
//
// 0.9.0n. prop_wallbuilder_C::addWall spawns `actorbuild` at the `rot` component's world transform with `shape` and
// `material` set between the begin and the finish, and a cheat builder's runs its buildWall(true). prop_poster_C::put
// spawns `posterClass` at the decal's world transform with type, filename and custom, when the holder's hitResult blocks
// on what does not simulate, and ends the item. poster_C's action 7 spawns its item, puts it into the player's hand and
// ends the poster. nail_C's addDamage ends a nail with a second end, else nails it again; customWall_C's addDamage runs
// its Damage(damage, location, rotation); its fix (isFine out) adds to health up to the maximum.

#include "coop/building/building_ask.h"

#include "coop/building/building_inert.h"
#include "coop/building/building_state.h"
#include "coop/element/registry.h"
#include "coop/items/save_record_wire.h"
#include "coop/net/blob_chunks.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"

#include "ue_wrap/actors/nail.h"
#include "ue_wrap/actors/save_record.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/class_resolve.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_attach.h"
#include "ue_wrap/engine/engine_component.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/engine/engine_pawn.h"
#include "ue_wrap/engine/hit_result.h"
#include "ue_wrap/facts/function_row.h"

#include <windows.h>

#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <unordered_set>
#include <vector>

namespace coop::building_ask {
namespace {

namespace BI = coop::building_inert;
namespace BS = coop::building_state;
namespace CR = ue_wrap::class_resolve;
namespace E  = ue_wrap::engine;
namespace EL = coop::element;
namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace SG = ue_wrap::script_gate;
namespace SR = ue_wrap::save_record;
namespace W  = coop::save_record_wire;
using ue_wrap::FRotator;
using ue_wrap::FVector;

UE_FACT_FN(kRowWallHit, "building_ask", L"customWall_C", L"addDamage", Declared);
constexpr int kTagWallHit = 0x42415348;  // 'BASH'

enum Op : uint8_t { kWall = 1, kPosterPut = 2, kPosterTake = 3, kNail = 4, kNailHit = 5, kWallHit = 6, kWallFix = 7 };

// How far the asker's puppet may stand from what it asks about: a wall builder and a nailgun reach far, a hand near.
constexpr float kFarCm = 3000.f;
constexpr float kNearCm = 800.f;
constexpr float kMaxDamage = 100000.f;
constexpr uint64_t kNailWaitMs = 3000;   // a nail act's nail is looked for this long
constexpr uint64_t kNailSettleMs = 250;  // and read this long after it is first seen, once its ends are set

N::Session* g_session = nullptr;
coop::blob_chunks::Assembler g_asm;
uint32_t g_seq = 0;
bool g_hookSet = false, g_wallWatched = false;
uint32_t g_sent = 0, g_done = 0, g_refused = 0;

bool IsClient() { return g_session && g_session->connected() && g_session->role() == N::Role::Client; }
bool IsHost() { return g_session && g_session->running() && g_session->role() == N::Role::Host; }
uint64_t NowMs() { return ::GetTickCount64(); }

// ---- fields ----

template <class T>
bool ReadField(void* obj, const wchar_t* name, T& out) {
    const int32_t off = obj ? R::FindPropertyOffset(R::ClassOf(obj), name) : -1;
    if (off < 0) return false;
    std::memcpy(&out, static_cast<const uint8_t*>(obj) + off, sizeof(out));
    return true;
}
template <class T>
bool WriteField(void* obj, const wchar_t* name, const T& v) {
    const int32_t off = obj ? R::FindPropertyOffset(R::ClassOf(obj), name) : -1;
    if (off < 0) return false;
    std::memcpy(static_cast<uint8_t*>(obj) + off, &v, sizeof(v));
    return true;
}
bool ReadFlag(void* obj, const wchar_t* name) {
    int32_t off = -1;
    uint8_t mask = 0;
    return obj && R::FindBoolProperty(R::ClassOf(obj), name, off, mask) && off >= 0 &&
           (static_cast<const uint8_t*>(obj)[off] & mask) != 0;
}
void WriteFlag(void* obj, const wchar_t* name, bool on) {
    int32_t off = -1;
    uint8_t mask = 0;
    if (!obj || !R::FindBoolProperty(R::ClassOf(obj), name, off, mask) || off < 0) return;
    uint8_t& b = static_cast<uint8_t*>(obj)[off];
    b = on ? static_cast<uint8_t>(b | mask) : static_cast<uint8_t>(b & ~mask);
}
void* LiveField(void* obj, const wchar_t* name) {
    void* v = nullptr;
    return ReadField(obj, name, v) && v && R::IsLive(v) ? v : nullptr;
}
bool CallNoArgs(void* obj, const wchar_t* name) {
    void* fn = obj ? R::FindDispatchFunctionCached(R::ClassOf(obj), name) : nullptr;
    if (!fn) return false;
    ue_wrap::ParamFrame f(fn);
    return f.valid() && ue_wrap::Call(obj, f);
}
bool Finite(const FVector& v) { return std::isfinite(v.X) && std::isfinite(v.Y) && std::isfinite(v.Z); }

// A component's world transform.
struct Xform {
    FVector at{};
    FRotator rot{};
    FVector scale{1.f, 1.f, 1.f};
};
bool XformOf(void* comp, Xform& x) {
    return comp && E::TryGetComponentLocation(comp, x.at) && E::TryGetComponentWorldRotation(comp, x.rot) &&
           E::TryGetComponentWorldScale(comp, x.scale);
}

// ---- the wire: [u8 op][u32 eid][u32 eid2][wstr class][f32 x9][i32 a][i32 b][u8 flags][wstr name][f32 amount][record?] ----

struct Ask {
    uint8_t op = 0;
    uint32_t eid = 0, eid2 = 0;
    std::wstring cls;
    Xform x;
    int32_t a = 0, b = 0;
    uint8_t flags = 0;
    std::wstring name;
    float amount = 0.f;
    SR::SaveRecord rec;
};

void AppX(std::vector<uint8_t>& b, const Xform& x) {
    for (float v : {x.at.X, x.at.Y, x.at.Z, x.rot.Pitch, x.rot.Yaw, x.rot.Roll, x.scale.X, x.scale.Y, x.scale.Z})
        W::AppF32(b, v);
}
bool RdX(const std::vector<uint8_t>& b, size_t& o, Xform& x) {
    float* const f[9] = {&x.at.X, &x.at.Y, &x.at.Z, &x.rot.Pitch, &x.rot.Yaw, &x.rot.Roll, &x.scale.X, &x.scale.Y, &x.scale.Z};
    for (float* p : f)
        if (!W::RdF32(b, o, *p) || !std::isfinite(*p)) return false;
    return std::fabs(x.at.X) <= N::kMaxCoord && std::fabs(x.at.Y) <= N::kMaxCoord && std::fabs(x.at.Z) <= N::kMaxCoord;
}

std::vector<uint8_t> Encode(const Ask& k) {
    std::vector<uint8_t> b;
    W::AppU8(b, k.op);
    W::AppU32(b, k.eid);
    W::AppU32(b, k.eid2);
    W::AppWStr(b, k.cls);
    AppX(b, k.x);
    W::AppI32(b, k.a);
    W::AppI32(b, k.b);
    W::AppU8(b, k.flags);
    W::AppWStr(b, k.name);
    W::AppF32(b, k.amount);
    if (k.op == kNail) W::SerSave(b, k.rec);
    return b;
}

bool Decode(const std::vector<uint8_t>& b, Ask& k) {
    size_t o = 0;
    if (!W::RdU8(b, o, k.op) || k.op < kWall || k.op > kWallFix || !W::RdU32(b, o, k.eid) || !W::RdU32(b, o, k.eid2) ||
        !W::RdWStr(b, o, k.cls) || k.cls.size() > 64 || !RdX(b, o, k.x) || !W::RdI32(b, o, k.a) || !W::RdI32(b, o, k.b) ||
        !W::RdU8(b, o, k.flags) || !W::RdWStr(b, o, k.name) || k.name.size() > 128 || !W::RdF32(b, o, k.amount) ||
        !std::isfinite(k.amount) || std::fabs(k.amount) > kMaxDamage)
        return false;
    if (k.op == kNail && !W::DeSave(b, o, k.rec)) return false;
    return o == b.size();
}

bool Send(const Ask& k, const char* what) {
    if (!IsClient()) return false;
    if (!coop::blob_chunks::SendBlob(g_session, N::ReliableKind::BuildingAsk, ++g_seq, Encode(k))) return false;
    ++g_sent;
    UE_LOGI("building_ask: CLIENT asked the host: %s", what);
    return true;
}

uint32_t EidOf(void* actor) {
    const EL::ElementId e = actor ? EL::Registry::Get().EidForActor(actor) : EL::kInvalidId;
    return e == EL::kInvalidId ? 0u : static_cast<uint32_t>(e);
}

// ---- CLIENT: the acts ----

void* Me() { return coop::players::Registry::Get().Local(); }

BI::AskAnswer AskWall(void* tool) {
    void* const cube = LiveField(tool, L"cube");
    FVector cs{};
    // A zero size is the tool's own refusal: its addWall says so and spawns nothing.
    if (!cube || !E::TryGetComponentWorldScale(cube, cs) || std::fmin(cs.X, std::fmin(cs.Y, cs.Z)) <= 0.f)
        return BI::AskAnswer::Run;
    void* cls = nullptr;
    Ask k;
    k.op = kWall;
    if (!ReadField(tool, L"actorbuild", cls) || !cls || !XformOf(LiveField(tool, L"rot"), k.x) ||
        !ReadField(tool, L"shape", k.a) || !ReadField(tool, L"material", k.b))
        return BI::AskAnswer::None;
    k.cls = R::ToString(R::NameOf(cls));
    k.flags = ReadFlag(tool, L"cheat") ? 1 : 0;
    Send(k, "a wall builder's wall");
    return BI::AskAnswer::Cancel;
}

BI::AskAnswer AskPosterPut(void* item) {
    void* const player = LiveField(item, L"holdingPlayer");
    ue_wrap::hit_result::Hit hit;
    if (!player || !ue_wrap::hit_result::ReadField(player, L"hitResult", &hit)) return BI::AskAnswer::None;
    // The put's own refusals: no blocking hit, or a hit on what simulates.
    if (!hit.blocking || (hit.component && E::IsComponentSimulatingPhysics(hit.component))) return BI::AskAnswer::Cancel;
    void* cls = nullptr;
    R::FName file{};
    Ask k;
    k.op = kPosterPut;
    if (!ReadField(item, L"posterClass", cls) || !cls || !XformOf(LiveField(item, L"decal"), k.x) ||
        !ReadField(item, L"type", k.a))
        return BI::AskAnswer::None;
    ReadField(item, L"filename", file);
    k.cls = R::ToString(R::NameOf(cls));
    k.name = R::ToString(file);
    k.flags = ReadFlag(item, L"custom") ? 1 : 0;
    k.eid2 = EidOf(item);
    Send(k, "a poster put up");
    return BI::AskAnswer::Cancel;
}

BI::AskAnswer AskPosterTake(void* poster) {
    Ask k;
    k.op = kPosterTake;
    k.eid = EidOf(poster);
    if (!k.eid || !Send(k, "a poster taken down")) return BI::AskAnswer::None;
    return BI::AskAnswer::Run;   // the take runs here: this hand takes the item, this copy goes
}

// The nails this player's act may make: the live nails no element names when the act ran are left alone.
std::unordered_set<void*> g_nailsBefore;
uint64_t g_nailUntil = 0;
struct Seen {
    void* nail;
    uint64_t at;
};
std::vector<Seen> g_seen;

void CollectUnbound(void* ctx, void* nail) {
    if (!EidOf(nail)) static_cast<std::unordered_set<void*>*>(ctx)->insert(nail);
}

BI::AskAnswer AskNailAct() {
    if (!g_nailUntil || NowMs() > g_nailUntil) {
        g_nailsBefore.clear();
        ue_wrap::nail::ForEachLiveNail(&CollectUnbound, &g_nailsBefore);
    }
    g_nailUntil = NowMs() + kNailWaitMs;
    return BI::AskAnswer::Run;
}

// The nail this player's act made, read once its ends are set, sent, and ended here without its drop.
void SendNail(void* nail) {
    Ask k;
    k.op = kNail;
    void* const getData = R::FindDispatchFunctionCached(R::ClassOf(nail), L"getData");
    if (!getData || !SR::CaptureRecordVia(nail, getData, k.rec)) {
        UE_LOGW("building_ask: CLIENT this player's nail could not be read -- it stays here alone");
        return;
    }
    k.cls = R::ToString(R::NameOf(R::ClassOf(nail)));
    if (Send(k, "a nail this player put in")) {
        WriteField(nail, L"nailDrop", static_cast<void*>(nullptr));
        E::DestroyActor(nail);
    }
}

void TickNails() {
    if (!g_nailUntil) return;
    const uint64_t now = NowMs();
    struct Ctx {
        std::vector<Seen>* seen;
        uint64_t now;
    } ctx{&g_seen, now};
    ue_wrap::nail::ForEachLiveNail(
        [](void* c, void* nail) {
            auto* x = static_cast<Ctx*>(c);
            if (g_nailsBefore.count(nail) || EidOf(nail)) return;
            for (const Seen& s : *x->seen)
                if (s.nail == nail) return;
            x->seen->push_back({nail, x->now});
        },
        &ctx);
    for (auto it = g_seen.begin(); it != g_seen.end();) {
        void* a = nullptr;
        void* b = nullptr;
        if (!R::IsLive(it->nail) || EidOf(it->nail)) {
            it = g_seen.erase(it);
            continue;
        }
        if (now - it->at < kNailSettleMs || (!ue_wrap::nail::EndActors(it->nail, a, b) && now - it->at < kNailWaitMs)) {
            ++it;
            continue;
        }
        g_nailsBefore.insert(it->nail);
        SendNail(it->nail);
        it = g_seen.erase(it);
    }
    if (now > g_nailUntil && g_seen.empty()) g_nailUntil = 0;
}

R::ParamOffset g_damageOff{L"damage"};
R::ParamOffset g_actorOff{L"actor"};
R::ParamOffset g_isFineOff{L"isFine"};

BI::AskAnswer AskNailHit(const SG::Call& c) {
    const int32_t off = g_damageOff.Of(c.function);
    Ask k;
    k.op = kNailHit;
    k.eid = EidOf(c.object);
    if (!k.eid || off < 0 || !c.locals) return BI::AskAnswer::None;
    std::memcpy(&k.amount, c.locals + off, sizeof(float));
    Send(k, "a hit on a nail");
    return BI::AskAnswer::Cancel;
}

BI::AskAnswer AskFix(const SG::Call& c) {
    if (!c.object || !BS::IsHealthWallName(R::ToString(R::NameOf(R::ClassOf(c.object))))) return BI::AskAnswer::None;
    float h = 0.f, m = 0.f;
    if (!ReadField(c.object, L"health", h) || !ReadField(c.object, L"maxHealth", m)) return BI::AskAnswer::None;
    const bool fine = h >= m;
    const int32_t off = g_isFineOff.Of(c.function);
    if (uint8_t* out = off >= 0 ? SG::OutParamPtr(c, off) : nullptr) *out = fine ? 1 : 0;
    Ask k;
    k.op = kWallFix;
    k.eid = EidOf(c.object);
    if (!fine && k.eid) Send(k, "a wall fixed");
    return BI::AskAnswer::Cancel;
}

BI::AskAnswer OnAct(BI::AskAct act, const SG::Call& c) {
    if (!IsClient() || !c.object) return BI::AskAnswer::None;
    switch (act) {
    case BI::AskAct::BuilderAdd: return AskWall(c.object);
    case BI::AskAct::PosterPut: return AskPosterPut(c.object);
    case BI::AskAct::PosterTake: return AskPosterTake(c.object);
    case BI::AskAct::PosterPicker: return BI::AskAnswer::Run;
    case BI::AskAct::NailUse:
    case BI::AskAct::TryGetNail: return AskNailAct();
    case BI::AskAct::WallFix: return AskFix(c);
    case BI::AskAct::NailHit: return AskNailHit(c);
    }
    return BI::AskAnswer::None;
}

// CLIENT: a hit on a wall copy by this player or what it holds goes to the host. The copy's Damage, which the hit's body
// runs, is the lane's to cancel.
SG::Verdict OnWallHitPre(const SG::Call& c) {
    if (c.tag != kTagWallHit || !IsClient() || !c.object || !c.locals) return SG::Verdict::Run;
    const int32_t aOff = g_actorOff.Of(c.function), dOff = g_damageOff.Of(c.function);
    if (aOff < 0 || dOff < 0) return SG::Verdict::Run;
    void* causer = nullptr;
    std::memcpy(&causer, c.locals + aOff, sizeof(void*));
    void* const me = Me();
    E::MainPlayerGrabState grab{};
    const bool mine = causer && (causer == me || (E::ReadMainPlayerGrabState(me, grab) && causer == grab.grabbingActor));
    Ask k;
    k.op = kWallHit;
    k.eid = EidOf(c.object);
    std::memcpy(&k.amount, c.locals + dOff, sizeof(float));
    if (mine && k.eid && k.amount > 0.f && E::TryGetActorLocation(c.object, k.x.at)) Send(k, "a hit on a wall");
    return SG::Verdict::Run;
}

// ---- HOST ----

void* Puppet(int slot) {
    coop::RemotePlayer* rp = coop::players::Registry::Get().Puppet(static_cast<uint8_t>(slot));
    void* body = rp && rp->valid() ? rp->GetActor() : nullptr;
    return body && R::IsLive(body) ? body : nullptr;
}

bool Within(int slot, const FVector& at, float reach) {
    FVector p{};
    void* const body = Puppet(slot);
    if (!body || !E::TryGetActorLocation(body, p)) return false;
    const float dx = p.X - at.X, dy = p.Y - at.Y, dz = p.Z - at.Z;
    return dx * dx + dy * dy + dz * dz <= reach * reach;
}

void* PieceOf(uint32_t eid) { return eid ? EL::LiveActorOfType(static_cast<EL::ElementId>(eid), EL::ElementType::Building) : nullptr; }

void* ClassOf(const std::wstring& name) {
    const CR::Resolved r = CR::ResolveClass(name.c_str(), CR::AnyFamily(), CR::Load::Immediate);
    return r.state == CR::ClassState::Found ? r.cls : nullptr;
}

// The family's own spelling of a class name, matched without case as the engine's names are (a class's name prints with
// whichever spelling its name entry was first made with: poster_C reads "poster_c"). Empty when it is none of the family.
std::wstring FamilyName(const std::wstring& name) {
    for (size_t i = 0; i < BS::kFamilyCount; ++i)
        if (const wchar_t* f = BS::FamilyName(i); f && _wcsicmp(f, name.c_str()) == 0) return f;
    return {};
}
bool IsPoster(const std::wstring& family) { return family.rfind(L"poster", 0) == 0; }

bool Refuse(int slot, const Ask& k, const char* why) {
    ++g_refused;
    FVector p{};
    if (void* const body = Puppet(slot)) E::TryGetActorLocation(body, p);
    UE_LOGW("building_ask: HOST slot %d's ask (op %u, class '%ls', at (%.0f,%.0f,%.0f), its body at (%.0f,%.0f,%.0f)) "
            "refused: %s", slot, static_cast<unsigned>(k.op), k.cls.c_str(), k.x.at.X, k.x.at.Y, k.x.at.Z, p.X, p.Y, p.Z, why);
    return false;
}

bool DoWall(int slot, const Ask& k) {
    const std::wstring fam = FamilyName(k.cls);
    if (fam.empty() || BS::IsNailName(fam) || IsPoster(fam)) return Refuse(slot, k, "not a wall");
    if (!Within(slot, k.x.at, kFarCm)) return Refuse(slot, k, "out of reach");
    void* const cls = ClassOf(fam);
    void* const w = cls ? E::BeginDeferredSpawn(cls, k.x.at, k.x.rot, 1, &k.x.scale) : nullptr;
    if (!w) return Refuse(slot, k, "the class did not spawn");
    WriteField(w, L"shape", k.a);
    WriteField(w, L"material", k.b);
    if (!E::FinishDeferredSpawn(w, k.x.at, k.x.rot, &k.x.scale)) return Refuse(slot, k, "the spawn did not finish");
    if (k.flags & 1) {
        void* fn = R::FindDispatchFunctionCached(R::ClassOf(w), L"buildWall");
        ue_wrap::ParamFrame f(fn);
        if (fn && f.valid()) {
            f.Set<bool>(L"cheat", true);
            ue_wrap::Call(w, f);
        }
    }
    return true;
}

bool DoPosterPut(int slot, const Ask& k) {
    const std::wstring fam = FamilyName(k.cls);
    if (!IsPoster(fam)) return Refuse(slot, k, "not a poster");
    if (!Within(slot, k.x.at, kNearCm)) return Refuse(slot, k, "out of reach");
    void* const cls = ClassOf(fam);
    void* const p = cls ? E::BeginDeferredSpawn(cls, k.x.at, k.x.rot, 1, &k.x.scale) : nullptr;
    if (!p) return Refuse(slot, k, "the class did not spawn");
    WriteField(p, L"type", k.a);
    WriteField(p, L"filename", ue_wrap::fname_utils::StringToFName(k.name));
    WriteFlag(p, L"custom", (k.flags & 1) != 0);
    if (!E::FinishDeferredSpawn(p, k.x.at, k.x.rot, &k.x.scale)) return Refuse(slot, k, "the spawn did not finish");
    if (void* const item = k.eid2 ? EL::LiveActorOfType(static_cast<EL::ElementId>(k.eid2), EL::ElementType::Prop) : nullptr)
        E::DestroyActor(item);   // the put ends the held poster, as the game's does
    return true;
}

bool DoPosterTake(int slot, const Ask& k) {
    void* const poster = PieceOf(k.eid);
    FVector at{};
    if (!poster || !E::TryGetActorLocation(poster, at)) return Refuse(slot, k, "no such poster");
    if (!Within(slot, at, kNearCm)) return Refuse(slot, k, "out of reach");
    return E::DestroyActor(poster);
}

bool DoNail(int slot, const Ask& k) {
    const std::wstring fam = FamilyName(k.cls);
    if (!BS::IsNailName(fam) || _wcsicmp(k.rec.className.c_str(), k.cls.c_str()) != 0) return Refuse(slot, k, "not a nail");
    const FVector at{k.rec.xform[4], k.rec.xform[5], k.rec.xform[6]};
    if (!Finite(at) || !Within(slot, at, kFarCm)) return Refuse(slot, k, "out of reach");
    void* const cls = ClassOf(fam);
    const FRotator rot{};
    const FVector scale{k.rec.xform[7], k.rec.xform[8], k.rec.xform[9]};
    void* const nail = cls ? E::BeginDeferredSpawn(cls, at, rot, 1, &scale) : nullptr;
    if (!nail || !E::FinishDeferredSpawn(nail, at, rot, &scale)) return Refuse(slot, k, "the nail did not spawn");
    void* const loadFn = R::FindDispatchFunctionCached(R::ClassOf(nail), L"loadData");
    if (!loadFn || !SR::ApplyRecordVia(nail, loadFn, k.rec, SR::ClassLoad::Immediate, CR::AnyFamily())) {
        E::DestroyActor(nail);
        return Refuse(slot, k, "the record did not load");
    }
    ue_wrap::nail::ProcessKeys(nail);   // its ends by their keys, then aea's attach and tie, as the save's load
    return true;
}

bool DoNailHit(int slot, const Ask& k) {
    void* const nail = PieceOf(k.eid);
    FVector at{};
    if (!nail || !E::TryGetActorLocation(nail, at)) return Refuse(slot, k, "no such nail");
    if (!Within(slot, at, kNearCm)) return Refuse(slot, k, "out of reach");
    void* const fn = R::FindDispatchFunctionCached(R::ClassOf(nail), L"addDamage");
    ue_wrap::ParamFrame f(fn);
    if (!fn || !f.valid()) return Refuse(slot, k, "addDamage did not resolve");
    f.Set<void*>(L"actor", Puppet(slot));
    f.Set<float>(L"damage", k.amount);
    ue_wrap::hit_result::Write(f, L"hit", nail, E::RootComponentOf(nail), at);
    return ue_wrap::Call(nail, f);
}

bool DoWallHit(int slot, const Ask& k) {
    void* const wall = PieceOf(k.eid);
    FVector at{};
    if (!wall || !E::TryGetActorLocation(wall, at)) return Refuse(slot, k, "no such wall");
    if (!Within(slot, at, kNearCm) || k.amount <= 0.f) return Refuse(slot, k, "out of reach");
    void* const fn = R::FindDispatchFunctionCached(R::ClassOf(wall), L"Damage");
    ue_wrap::ParamFrame f(fn);
    if (!fn || !f.valid()) return Refuse(slot, k, "Damage did not resolve");
    f.Set<float>(L"damage", k.amount);
    f.Set(L"location", k.x.at);
    return ue_wrap::Call(wall, f);
}

bool DoWallFix(int slot, const Ask& k) {
    void* const wall = PieceOf(k.eid);
    FVector at{};
    if (!wall || !E::TryGetActorLocation(wall, at)) return Refuse(slot, k, "no such wall");
    if (!Within(slot, at, kNearCm)) return Refuse(slot, k, "out of reach");
    return CallNoArgs(wall, L"fix");
}

}  // namespace

void Install(N::Session* session) {
    g_session = session;
    if (!g_hookSet) {
        BI::SetAskHook(&OnAct);
        g_hookSet = true;
    }
}

void Tick() {
    if (!g_session || !g_session->running()) return;
    if (!g_wallWatched && SG::WatchName(kRowWallHit, kTagWallHit, &OnWallHitPre, nullptr)) g_wallWatched = true;
    static auto s_lastSweep = std::chrono::steady_clock::now();
    const auto now = std::chrono::steady_clock::now();
    if (now - s_lastSweep >= std::chrono::seconds(1)) {
        s_lastSweep = now;
        g_asm.Sweep(now, std::chrono::seconds(20));
    }
    if (IsClient()) TickNails();
}

void OnChunk(const N::BlobChunkPayload& p, int senderSlot) {
    if (!IsHost() || senderSlot <= 0 || senderSlot >= static_cast<int>(N::kMaxPeers)) return;
    std::vector<uint8_t> blob;
    if (!g_asm.OnChunk(p, static_cast<uint8_t>(senderSlot), blob)) return;
    Ask k;
    if (!Decode(blob, k)) {
        UE_LOGW("building_ask: HOST a malformed ask from slot %d -- dropped", senderSlot);
        return;
    }
    if (!g_session->IsSlotWorldReady(senderSlot)) return;
    bool ok = false;
    switch (k.op) {
    case kWall: ok = DoWall(senderSlot, k); break;
    case kPosterPut: ok = DoPosterPut(senderSlot, k); break;
    case kPosterTake: ok = DoPosterTake(senderSlot, k); break;
    case kNail: ok = DoNail(senderSlot, k); break;
    case kNailHit: ok = DoNailHit(senderSlot, k); break;
    case kWallHit: ok = DoWallHit(senderSlot, k); break;
    case kWallFix: ok = DoWallFix(senderSlot, k); break;
    default: break;
    }
    if (ok) {
        ++g_done;
        UE_LOGI("building_ask: HOST did slot %d's ask (op %u)", senderSlot, static_cast<unsigned>(k.op));
    }
}

void OnPeerLeftSlot(int slot) {
    if (slot > 0 && slot < static_cast<int>(N::kMaxPeers)) g_asm.ClearSlot(static_cast<uint8_t>(slot));
}

void OnDisconnect() {
    if (g_sent || g_done || g_refused)
        UE_LOGI("building_ask: session end -- asked %u, done %u, refused %u", g_sent, g_done, g_refused);
    g_sent = g_done = g_refused = 0;
    g_asm.Clear();
    g_nailsBefore.clear();
    g_seen.clear();
    g_nailUntil = 0;
    g_session = nullptr;
}

}  // namespace coop::building_ask
