// coop/props/joint_sync.cpp -- see coop/props/joint_sync.h.
//
// 0.9.0n. prop_welder_C's LMB spawns a weld_C at the aim and attaches it to the aimed actor (`weld a`); its release
// runs the weld's weld(weld_a, weld_b, weldb), which refuses (destroys itself) a pair that is one object or one tree,
// else attaches A to B and keeps both keys for its save. prop_gstMaker_C's RMB keeps the aimed actor (`hitactor_a`,
// `fix a`) and shows its ghost; its release spawns a prop_gst_C at the ghost with actor_a, actor_b (the aim's),
// loc_b, fix_a and fix_b set and calls its `attach`, which ties its two constraints. prop_glue_C's tick sphere-traces
// from its nozzle and, on a new hit (`glued`), spawns a gluePoint_C there with `glueda` the hit actor, attached to it;
// two glue points that overlap tie their actors with a constraint. A client's own bottle in its hand glues as the game
// does; the point it left on a prop is taken away there and asked of the host, whose point goes to all.

#include "coop/props/joint_sync.h"

#include "coop/element/element.h"
#include "coop/element/registry.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/props/actor_frame.h"
#include "coop/props/save_key.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/class_resolve.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_attach.h"
#include "ue_wrap/engine/engine_pawn.h"
#include "ue_wrap/engine/hit_result.h"
#include "ue_wrap/facts/function_row.h"

#include <windows.h>

#include <cstdint>
#include <cstring>
#include <string>
#include <unordered_map>
#include <vector>

namespace coop::joint_sync {
namespace {

namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace EL = coop::element;
namespace CR = ue_wrap::class_resolve;
namespace HR = ue_wrap::hit_result;
namespace sg = ue_wrap::script_gate;
namespace AF = coop::actor_frame;
namespace SK = coop::save_key;
using ue_wrap::FVector;

UE_FACT_FN(kRowWeld, "joint_sync", L"weld_C", L"weld", Declared);
UE_FACT_FN(kRowGstUp, "joint_sync", L"prop_gstMaker_C", L"playerHandRelease_RMB", Declared);
UE_FACT_FN(kRowGstTie, "joint_sync", L"prop_gst_C", L"attach", Declared);
UE_FACT_FN(kRowGlue, "joint_sync", L"prop_glue_C", L"ReceiveTick", Declared);
constexpr int kTagWeld = 0x4A4E5431, kTagGstUp = 0x4A4E5432, kTagGstTie = 0x4A4E5433, kTagGlue = 0x4A4E5434;  // 'JNT1'..

constexpr uint64_t kPendingMs = 4000;   // CLIENT: an own weld the host made no copy of within this long goes
constexpr uint64_t kParkMs = 10000;     // a tie or glue for a prop not here yet waits this long

N::Session* g_session = nullptr;
bool g_watched = false, g_settled = false;
bool g_applying = false;
uint32_t g_welds = 0, g_ties = 0, g_glues = 0, g_refused = 0;

bool IsHost() { return g_session && g_session->running() && g_session->role() == N::Role::Host && g_session->connected(); }
bool IsClient() { return g_session && g_session->running() && g_session->role() == N::Role::Client && g_session->connected(); }

template <class T>
T* Field(void* o, const wchar_t* name) {
    const int32_t off = o ? R::FindPropertyOffset(R::ClassOf(o), name) : -1;
    return off >= 0 ? reinterpret_cast<T*>(static_cast<char*>(o) + off) : nullptr;
}
template <class T>
T* Param(const sg::Call& c, const wchar_t* name) {
    const int32_t off = R::FindParamOffset(c.function, name);
    return off >= 0 ? reinterpret_cast<T*>(c.locals + off) : nullptr;
}
bool Is(void* o, const wchar_t* cls) { return o && R::IsLive(o) && R::NameEquals(R::NameOf(R::ClassOf(o)), cls); }

// A prop's eid, 0 for anything else (the level, a creature, a building piece).
uint32_t PropEid(void* a) {
    if (!a || !R::IsLive(a)) return 0;
    const EL::ElementId eid = EL::Registry::Get().EidForActor(a);
    if (eid == EL::kInvalidId || EL::LiveActorOfType(eid, EL::ElementType::Prop) != a) return 0;
    return static_cast<uint32_t>(eid);
}
void* Prop(uint32_t eid) { return eid ? EL::LiveActorOfType(eid, EL::ElementType::Prop) : nullptr; }

void* ClassOf(const wchar_t* name) {
    const CR::Resolved r = CR::ResolveClass(name, CR::AnyFamily(), CR::Load::Immediate);
    return r.state == CR::ClassState::Found ? r.cls : nullptr;
}
void* FindByKey(const wchar_t* cls, const std::string& key) {
    if (key.empty()) return nullptr;
    for (void* o : R::FindObjectsByClass(cls))
        if (o && R::IsLive(o) && !R::NameStartsWith(R::NameOf(o), L"Default__") && SK::KeyOf(o) == key) return o;
    return nullptr;
}
void Destroy(void* a) {
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(a), L"K2_DestroyActor"));
    if (!f.valid()) return;
    g_applying = true;
    ue_wrap::Call(a, f);
    g_applying = false;
}
void CopyKey(char (&dst)[N::kWireKeyChars], const std::string& k) {
    std::memset(dst, 0, sizeof(dst));
    std::strncpy(dst, k.c_str(), sizeof(dst) - 1);
}

// ---- welds ----

struct Pending { uint16_t nonce; void* weld; uint64_t at; };
std::vector<Pending> g_pending;     // CLIENT
std::vector<void*> g_takeDown;      // CLIENT: own welds the host cannot name, taken down next tick
uint16_t g_nonce = 0;
struct HostWeld { void* weld = nullptr; N::WeldBornPayload p{}; };
HostWeld g_hostWeld;                 // HOST: the weld body running now

bool RunWeld(void* weld, void* a, void* b, const FVector& at) {
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(weld), L"weld"));
    if (!f.valid() || !f.Set<void*>(L"weld_a", a) || !f.Set<void*>(L"weld_b", b) || !f.Set<FVector>(L"weldb", at)) return false;
    g_applying = true;
    ue_wrap::Call(weld, f);
    g_applying = false;
    return R::IsLive(weld);
}

// This peer's weld of a born weld's props: on `weld` when given (the asker's own), else a new one. Null when a prop is
// not here or the weld refused itself.
void* WeldHere(void* weld, uint32_t eidA, const float (&relA)[3], uint32_t eidB, const float (&relB)[3]) {
    void* const a = Prop(eidA);
    void* const b = Prop(eidB);
    FVector wa{}, wb{};
    if (!a || !b || !AF::ToWorld(a, relA, wa) || !AF::ToWorld(b, relB, wb)) return nullptr;
    if (!weld) {
        void* const cls = ClassOf(L"weld_C");
        weld = cls ? E::SpawnActor(cls, wa) : nullptr;
        if (!weld) return nullptr;
    }
    return RunWeld(weld, a, b, wb) ? weld : nullptr;
}

sg::Verdict OnWeldPre(const sg::Call& c) {
    if (g_applying || !(IsHost() || IsClient()) || !Is(c.object, L"weld_C")) return sg::Verdict::Run;
    void** pa = Param<void*>(c, L"weld_a");
    void** pb = Param<void*>(c, L"weld_b");
    FVector* pw = Param<FVector>(c, L"weldb");
    const uint32_t ea = pa ? PropEid(*pa) : 0, eb = pb ? PropEid(*pb) : 0;
    FVector at{};
    float relA[3] = {}, relB[3] = {};
    const bool ok = ea && eb && pw && E::TryGetActorLocation(c.object, at) && AF::ToLocal(*pa, at, relA) &&
                    AF::ToLocal(*pb, *pw, relB);
    if (IsHost()) {
        g_hostWeld = {};
        if (ok) {
            g_hostWeld.weld = c.object;
            g_hostWeld.p.asker = 0xFF;
            g_hostWeld.p.eidA = ea;
            g_hostWeld.p.eidB = eb;
            std::memcpy(g_hostWeld.p.relA, relA, sizeof(relA));
            std::memcpy(g_hostWeld.p.relB, relB, sizeof(relB));
        }
        return sg::Verdict::Run;
    }
    if (!ok) {
        UE_LOGW("joint_sync: CLIENT a weld of something no other player can name -- taken down");
        g_takeDown.push_back(c.object);
        return sg::Verdict::Cancel;
    }
    N::WeldAskPayload p{};
    p.nonce = ++g_nonce;
    p.eidA = ea;
    p.eidB = eb;
    std::memcpy(p.relA, relA, sizeof(relA));
    std::memcpy(p.relB, relB, sizeof(relB));
    if (g_session->SendReliable(N::ReliableKind::WeldAsk, &p, sizeof(p))) {
        g_pending.push_back({p.nonce, c.object, ::GetTickCount64()});
        UE_LOGI("joint_sync: CLIENT its weld %u of eid %u to eid %u asked of the host", p.nonce, ea, eb);
    }
    return sg::Verdict::Cancel;
}

struct Weld { void* weld; N::WeldBornPayload p; };
std::vector<Weld> g_hostWelds;   // HOST: every weld made this session, for a joiner

void SendWeld(void* weld, N::WeldBornPayload p) {
    CopyKey(p.key, SK::AssignKey(weld, "mvweld"));
    if (!p.key[0]) return;
    g_session->SendReliable(N::ReliableKind::WeldBorn, &p, sizeof(p));
    N::WeldBornPayload j = p;
    j.asker = 0xFF;
    g_hostWelds.push_back({weld, j});
    if (++g_welds <= 8) UE_LOGI("joint_sync: HOST weld %s of eid %u to eid %u -- sent", p.key, p.eidA, p.eidB);
}

void OnWeldPost(const sg::Call& c) {
    if (g_applying || !IsHost() || c.object != g_hostWeld.weld) return;
    g_hostWeld.weld = nullptr;
    if (R::IsLive(c.object)) SendWeld(c.object, g_hostWeld.p);
}

// ---- struts ----

struct Tie { void* gst; N::GstTiePayload p; bool sent; uint64_t at; };
std::vector<Tie> g_hostTies;   // HOST: every strut tied this session
struct Parked { N::GstTiePayload p; uint64_t at; };
std::vector<Parked> g_parkedTies;   // CLIENT

bool OwnHand(void* o) { return o && o == coop::hand_item::LocalHandActor(); }

template <class T>
T CompCall(void* comp, const wchar_t* fn) {
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(comp), fn));
    return f.valid() && ue_wrap::Call(comp, f) ? f.Get<T>(L"ReturnValue") : T{};
}

sg::Verdict OnGstUpPre(const sg::Call& c) {
    if (g_applying || !IsClient() || !OwnHand(c.object)) return sg::Verdict::Run;
    void* const maker = c.object;
    void** ghost = Field<void*>(maker, L"ghost");
    void** hitA = Field<void*>(maker, L"hitactor_a");
    bool* fixA = Field<bool>(maker, L"fix a");
    FVector* locB = Field<FVector>(maker, L"loc");
    if (!ghost || !*ghost || !R::IsLive(*ghost)) return sg::Verdict::Run;
    HR::Hit h{};
    HR::ReadField(coop::players::Registry::Get().Local(), L"hitresult", &h);
    N::GstAskPayload p{};
    const FVector at = CompCall<FVector>(*ghost, L"K2_GetComponentLocation");
    const ue_wrap::FRotator rot = CompCall<ue_wrap::FRotator>(*ghost, L"K2_GetComponentRotation");
    const FVector sc = CompCall<FVector>(*ghost, L"K2_GetComponentScale");
    p.loc[0] = at.X; p.loc[1] = at.Y; p.loc[2] = at.Z;
    p.rot[0] = rot.Pitch; p.rot[1] = rot.Yaw; p.rot[2] = rot.Roll;
    p.scale[0] = sc.X; p.scale[1] = sc.Y; p.scale[2] = sc.Z;
    if (locB) { p.locB[0] = locB->X; p.locB[1] = locB->Y; p.locB[2] = locB->Z; }
    p.eidA = hitA ? PropEid(*hitA) : 0;
    p.eidB = h.blocking ? PropEid(h.actor) : 0;
    p.fixA = fixA && *fixA ? 1 : 0;
    p.fixB = h.blocking ? 1 : 0;
    g_session->SendReliable(N::ReliableKind::GstAsk, &p, sizeof(p));
    UE_LOGI("joint_sync: CLIENT its strut from eid %u to eid %u asked of the host", p.eidA, p.eidB);
    // The release's own ends, without its spawn: the maker's tick off, the ghost hidden, its player let go.
    ue_wrap::ParamFrame t(R::FindDispatchFunctionCached(R::ClassOf(maker), L"SetActorTickEnabled"));
    if (t.valid() && t.Set<bool>(L"bEnabled", false)) ue_wrap::Call(maker, t);
    ue_wrap::ParamFrame v(R::FindDispatchFunctionCached(R::ClassOf(*ghost), L"SetVisibility"));
    if (v.valid() && v.Set<bool>(L"bNewVisibility", false)) ue_wrap::Call(*ghost, v);
    if (void** pl = Field<void*>(maker, L"player")) *pl = nullptr;
    return sg::Verdict::Cancel;
}

void SetTieFields(void* gst, const N::GstTiePayload& p) {
    if (void** a = Field<void*>(gst, L"actor_a")) *a = Prop(p.eidA);
    if (void** b = Field<void*>(gst, L"actor_b")) *b = Prop(p.eidB);
    if (bool* f = Field<bool>(gst, L"fix_a")) *f = p.fixA != 0;
    if (bool* f = Field<bool>(gst, L"fix_b")) *f = p.fixB != 0;
    if (FVector* l = Field<FVector>(gst, L"loc_b")) *l = FVector{p.locB[0], p.locB[1], p.locB[2]};
}

sg::Verdict OnGstTiePre(const sg::Call& c) {
    if (g_applying || !IsClient()) return sg::Verdict::Run;
    ++g_refused;
    return sg::Verdict::Cancel;
}
void OnGstTiePost(const sg::Call& c) {
    if (g_applying || !IsHost() || !Is(c.object, L"prop_gst_C")) return;
    Tie t{c.object, {}, false, ::GetTickCount64()};
    void** a = Field<void*>(c.object, L"actor_a");
    void** b = Field<void*>(c.object, L"actor_b");
    bool* fa = Field<bool>(c.object, L"fix_a");
    bool* fb = Field<bool>(c.object, L"fix_b");
    FVector* lb = Field<FVector>(c.object, L"loc_b");
    t.p.eidA = a ? PropEid(*a) : 0;
    t.p.eidB = b ? PropEid(*b) : 0;
    t.p.fixA = fa && *fa ? 1 : 0;
    t.p.fixB = fb && *fb ? 1 : 0;
    if (lb) { t.p.locB[0] = lb->X; t.p.locB[1] = lb->Y; t.p.locB[2] = lb->Z; }
    g_hostTies.push_back(t);
}

bool TieHere(const N::GstTiePayload& p) {
    void* const gst = Prop(p.eid);
    if (!Is(gst, L"prop_gst_C") || (p.eidA && !Prop(p.eidA)) || (p.eidB && !Prop(p.eidB))) return false;
    SetTieFields(gst, p);
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(gst), L"attach"));
    if (!f.valid()) return true;
    g_applying = true;
    ue_wrap::Call(gst, f);
    g_applying = false;
    if (++g_ties <= 8) UE_LOGI("joint_sync: CLIENT strut eid %u tied, as the host's", p.eid);
    return true;
}

// ---- glue ----

struct Point { void* actor; N::GlueBornPayload p; };
std::vector<Point> g_points;   // HOST: every glue point on a prop this session
std::unordered_map<void*, bool> g_wasGlued;   // HOST: each bottle's `glued` before its tick
struct ParkedGlue { N::GlueBornPayload p; uint64_t at; };
std::vector<ParkedGlue> g_parkedGlue;   // CLIENT

// CLIENT: a bottle in this player's own hand glues as the game does (its point is asked of the host below); every other
// copy's tick is refused, the host's bottles being the host's.
bool MineInHand(void* bottle) { return bottle && bottle == coop::hand_item::LocalHandActor(); }
uint64_t g_glueAskAt[N::kMaxPeers] = {};   // HOST: each slot's last glue ask taken
uint32_t g_glueAsked = 0;                  // CLIENT
sg::Verdict OnGluePre(const sg::Call& c) {
    if (IsClient() && !MineInHand(c.object)) {
        ++g_refused;
        return sg::Verdict::Cancel;
    }
    if (IsHost() || IsClient()) {
        const bool* g = Field<bool>(c.object, L"glued");
        g_wasGlued[c.object] = g && *g;
    }
    return sg::Verdict::Run;
}
// CLIENT: the point this player's bottle just left on a prop is the host's: it goes, and its place is asked.
void ClientGlued() {
    for (void* o : R::FindObjectsByClass(L"gluePoint_C")) {
        if (!o || !R::IsLive(o) || R::NameStartsWith(R::NameOf(o), L"Default__")) continue;
        bool known = false;
        for (const Point& q : g_points) known = known || q.actor == o;
        if (known) continue;
        void** on = Field<void*>(o, L"glueda");
        const uint32_t eid = on ? PropEid(*on) : 0;
        FVector at{};
        N::GlueBornPayload p{};
        if (!eid || !E::TryGetActorLocation(o, at) || !AF::ToLocal(*on, at, p.rel)) {
            g_points.push_back({o, {}});   // on the level or a creature: this player's alone, as before
            continue;
        }
        p.eid = eid;
        E::DestroyActor(o);
        if (g_session->SendReliable(N::ReliableKind::GlueAsk, &p, sizeof(p)) && ++g_glueAsked <= 8)
            UE_LOGI("joint_sync: CLIENT this player's glue on eid %u -- asked of the host", eid);
    }
}
void OnGluePost(const sg::Call& c) {
    if (!IsHost() && !IsClient()) return;
    const bool* g = Field<bool>(c.object, L"glued");
    if (!g || !*g || g_wasGlued[c.object]) return;
    if (IsClient()) {
        ClientGlued();
        return;
    }
    for (void* o : R::FindObjectsByClass(L"gluePoint_C")) {
        if (!o || !R::IsLive(o) || R::NameStartsWith(R::NameOf(o), L"Default__")) continue;
        bool known = false;
        for (const Point& q : g_points) known = known || q.actor == o;
        if (known) continue;
        void** on = Field<void*>(o, L"glueda");
        const uint32_t eid = on ? PropEid(*on) : 0;
        Point pt{o, {}};
        FVector at{};
        if (!eid || !E::TryGetActorLocation(o, at) || !AF::ToLocal(*on, at, pt.p.rel)) {
            g_points.push_back({o, {}});   // on the level or a creature: the host's alone
            continue;
        }
        pt.p.eid = eid;
        g_points.push_back(pt);
        g_session->SendReliable(N::ReliableKind::GlueBorn, &pt.p, sizeof(pt.p));
        if (++g_glues <= 8) UE_LOGI("joint_sync: HOST glue point on eid %u -- sent", eid);
    }
}

bool GlueHere(const N::GlueBornPayload& p) {
    void* const on = Prop(p.eid);
    FVector at{};
    if (!on || !AF::ToWorld(on, p.rel, at)) return false;
    void* const cls = ClassOf(L"gluePoint_C");
    void* const pt = cls ? E::BeginDeferredSpawn(cls, at, ue_wrap::FRotator{}) : nullptr;
    if (!pt) return true;
    if (void** g = Field<void*>(pt, L"glueda")) *g = on;
    if (E::FinishDeferredSpawn(pt, at, ue_wrap::FRotator{})) E::AttachActorToActorKeepWorld(pt, on, false);
    g_points.push_back({pt, p});   // the host's: this player's next glue does not take it for its own
    if (++g_glues <= 8) UE_LOGI("joint_sync: CLIENT glue point on eid %u made, as the host's", p.eid);
    return true;
}

bool g_ready[N::kMaxPeers] = {};   // HOST

// HOST: a client's glue point, within reach of its player's body (its bottle is in its hand), two a second at most.
constexpr float kGlueReachCm = 400.f;
constexpr uint64_t kGlueGapMs = 500;

}  // namespace

void OnGlueAsk(int senderSlot, const N::GlueBornPayload& p) {
    if (!IsHost() || senderSlot <= 0 || senderSlot >= static_cast<int>(N::kMaxPeers)) return;
    void* const on = Prop(p.eid);
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(static_cast<uint8_t>(senderSlot));
    void* const body = rp && rp->valid() ? rp->GetActor() : nullptr;
    FVector at{}, by{};
    const uint64_t now = ::GetTickCount64();
    const char* why = !on                                                             ? "no such prop here"
                      : !body || !AF::ToWorld(on, p.rel, at) || !E::TryGetActorLocation(body, by) ? "its body or the prop did not read"
                      : (at.X - by.X) * (at.X - by.X) + (at.Y - by.Y) * (at.Y - by.Y) + (at.Z - by.Z) * (at.Z - by.Z) >
                                kGlueReachCm * kGlueReachCm                            ? "out of its reach"
                      : g_glueAskAt[senderSlot] && now < g_glueAskAt[senderSlot] + kGlueGapMs ? "too soon"
                                                                                       : nullptr;
    if (why) {
        if (++g_refused <= 8) UE_LOGW("joint_sync: HOST slot %d's glue on eid %u refused (%s)", senderSlot, p.eid, why);
        return;
    }
    g_glueAskAt[senderSlot] = now;
    void* const cls = ClassOf(L"gluePoint_C");
    void* const pt = cls ? E::BeginDeferredSpawn(cls, at, ue_wrap::FRotator{}) : nullptr;
    if (!pt) return;
    if (void** g = Field<void*>(pt, L"glueda")) *g = on;
    if (E::FinishDeferredSpawn(pt, at, ue_wrap::FRotator{})) E::AttachActorToActorKeepWorld(pt, on, false);
    g_points.push_back({pt, p});
    g_session->SendReliable(N::ReliableKind::GlueBorn, &p, sizeof(p));
    if (++g_glues <= 8) UE_LOGI("joint_sync: HOST slot %d's glue point on eid %u made -- sent", senderSlot, p.eid);
}

void Install(N::Session* session) {
    g_session = session;
    if (g_watched) return;
    g_watched = true;
    if (!sg::WatchName(kRowWeld, kTagWeld, &OnWeldPre, &OnWeldPost) || !sg::WatchName(kRowGstUp, kTagGstUp, &OnGstUpPre, nullptr) ||
        !sg::WatchName(kRowGstTie, kTagGstTie, &OnGstTiePre, &OnGstTiePost) ||
        !sg::WatchName(kRowGlue, kTagGlue, &OnGluePre, &OnGluePost))
        UE_LOGE("joint_sync: a watch on the weld, the strut or the glue was refused");
}

void Tick() {
    if (g_watched && !g_settled) {
        sg::ResolvePendingNames();
        if (sg::NameWatchSettled(kRowWeld, kTagWeld) && sg::NameWatchSettled(kRowGstUp, kTagGstUp) &&
            sg::NameWatchSettled(kRowGstTie, kTagGstTie) && sg::NameWatchSettled(kRowGlue, kTagGlue)) {
            g_settled = true;
            if (sg::NameWatchLive(kRowWeld, kTagWeld) && sg::NameWatchLive(kRowGstUp, kTagGstUp) &&
                sg::NameWatchLive(kRowGstTie, kTagGstTie) && sg::NameWatchLive(kRowGlue, kTagGlue))
                UE_LOGI("joint_sync: the watches on the weld, the strut and the glue are live");
            else
                UE_LOGE("joint_sync: a joint watch is not live -- welds, struts and glue stay each machine's own");
        }
    }
    const uint64_t now = ::GetTickCount64();
    if (IsClient()) {
        for (void* w : g_takeDown)
            if (R::IsLive(w)) Destroy(w);
        g_takeDown.clear();
        for (size_t i = 0; i < g_pending.size();) {
            if (R::IsLive(g_pending[i].weld) && now <= g_pending[i].at + kPendingMs) { ++i; continue; }
            if (R::IsLive(g_pending[i].weld)) {
                UE_LOGW("joint_sync: CLIENT its weld %u got no copy from the host -- taken down", g_pending[i].nonce);
                Destroy(g_pending[i].weld);
            }
            g_pending.erase(g_pending.begin() + static_cast<ptrdiff_t>(i));
        }
        for (size_t i = 0; i < g_parkedTies.size();) {
            if (TieHere(g_parkedTies[i].p) || now > g_parkedTies[i].at + kParkMs) g_parkedTies.erase(g_parkedTies.begin() + static_cast<ptrdiff_t>(i));
            else ++i;
        }
        for (size_t i = 0; i < g_parkedGlue.size();) {
            if (GlueHere(g_parkedGlue[i].p) || now > g_parkedGlue[i].at + kParkMs) g_parkedGlue.erase(g_parkedGlue.begin() + static_cast<ptrdiff_t>(i));
            else ++i;
        }
        return;
    }
    if (!IsHost()) return;
    // A strut's tie goes once the strut has its eid.
    for (size_t i = 0; i < g_hostTies.size();) {
        Tie& t = g_hostTies[i];
        if (!R::IsLive(t.gst)) { g_hostTies.erase(g_hostTies.begin() + static_cast<ptrdiff_t>(i)); continue; }
        if (!t.sent) {
            t.p.eid = PropEid(t.gst);
            if (t.p.eid) {
                t.sent = true;
                g_session->SendReliable(N::ReliableKind::GstTie, &t.p, sizeof(t.p));
                if (++g_ties <= 8) UE_LOGI("joint_sync: HOST strut eid %u tied to eid %u and eid %u -- sent", t.p.eid, t.p.eidA, t.p.eidB);
            } else if (now > t.at + kParkMs) {
                t.sent = true;   // never keyed: the host's alone
            }
        }
        ++i;
    }
    for (int j = 1; j < static_cast<int>(N::kMaxPeers); ++j) {
        const bool ready = g_session->IsSlotWorldReady(j);
        if (ready && !g_ready[j]) {
            size_t ties = 0, glues = 0, welds = 0;
            for (const Weld& w : g_hostWelds)
                if (R::IsLive(w.weld)) { g_session->SendReliableToSlot(j, N::ReliableKind::WeldBorn, &w.p, sizeof(w.p)); ++welds; }
            for (const Tie& t : g_hostTies)
                if (t.sent && t.p.eid) { g_session->SendReliableToSlot(j, N::ReliableKind::GstTie, &t.p, sizeof(t.p)); ++ties; }
            for (const Point& q : g_points)
                if (q.p.eid && R::IsLive(q.actor)) { g_session->SendReliableToSlot(j, N::ReliableKind::GlueBorn, &q.p, sizeof(q.p)); ++glues; }
            if (ties || glues || welds)
                UE_LOGI("joint_sync: HOST slot %d told %zu welds, %zu struts and %zu glue points", j, welds, ties, glues);
        }
        g_ready[j] = ready;
    }
}

void OnWeldAsk(int senderSlot, const N::WeldAskPayload& p) {
    if (!IsHost() || senderSlot <= 0 || senderSlot >= static_cast<int>(N::kMaxPeers)) return;
    void* const w = WeldHere(nullptr, p.eidA, p.relA, p.eidB, p.relB);
    if (!w) {
        UE_LOGW("joint_sync: HOST slot %d's weld %u has a prop not here, or the weld refused itself", senderSlot, p.nonce);
        return;
    }
    N::WeldBornPayload b{};
    b.asker = static_cast<uint8_t>(senderSlot);
    b.nonce = p.nonce;
    b.eidA = p.eidA;
    b.eidB = p.eidB;
    std::memcpy(b.relA, p.relA, sizeof(p.relA));
    std::memcpy(b.relB, p.relB, sizeof(p.relB));
    SendWeld(w, b);
}

void OnWeldBorn(const N::WeldBornPayload& in) {
    if (!IsClient()) return;
    char key[N::kWireKeyChars];
    std::memcpy(key, in.key, sizeof(key));
    key[sizeof(key) - 1] = 0;
    if (!key[0]) return;
    void* own = nullptr;
    if (in.asker == static_cast<uint8_t>(coop::players::Registry::Get().LocalPeerId()))
        for (size_t i = 0; i < g_pending.size(); ++i)
            if (g_pending[i].nonce == in.nonce) {
                own = R::IsLive(g_pending[i].weld) ? g_pending[i].weld : nullptr;
                g_pending.erase(g_pending.begin() + static_cast<ptrdiff_t>(i));
                break;
            }
    if (!own && FindByKey(L"weld_C", key)) {
        UE_LOGI("joint_sync: CLIENT weld %s is here already", key);
        return;
    }
    void* const w = WeldHere(own, in.eidA, in.relA, in.eidB, in.relB);
    if (!w) {
        UE_LOGW("joint_sync: CLIENT weld %s has a prop not here -- not made", key);
        if (own) Destroy(own);
        return;
    }
    SK::SetKey(w, key);
    if (++g_welds <= 8) UE_LOGI("joint_sync: CLIENT weld %s of eid %u to eid %u made%s", key, in.eidA, in.eidB, own ? " (its own)" : "");
}

void OnGstAsk(int senderSlot, const N::GstAskPayload& p) {
    if (!IsHost() || senderSlot <= 0 || senderSlot >= static_cast<int>(N::kMaxPeers)) return;
    if ((p.eidA && !Prop(p.eidA)) || (p.eidB && !Prop(p.eidB))) {
        UE_LOGW("joint_sync: HOST slot %d's strut has an end not here -- refused", senderSlot);
        return;
    }
    void* const cls = ClassOf(L"prop_gst_C");
    const FVector at{p.loc[0], p.loc[1], p.loc[2]};
    const ue_wrap::FRotator rot{p.rot[0], p.rot[1], p.rot[2]};
    void* const gst = cls ? E::BeginDeferredSpawn(cls, at, rot) : nullptr;
    if (!gst) return;
    N::GstTiePayload t{};
    t.eidA = p.eidA;
    t.eidB = p.eidB;
    t.fixA = p.fixA;
    t.fixB = p.fixB;
    std::memcpy(t.locB, p.locB, sizeof(p.locB));
    SetTieFields(gst, t);
    if (!E::FinishDeferredSpawn(gst, at, rot)) return;
    E::SetActorScale3D(gst, FVector{p.scale[0], p.scale[1], p.scale[2]});
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(gst), L"attach"));
    if (f.valid()) ue_wrap::Call(gst, f);   // its Post files the tie
    UE_LOGI("joint_sync: HOST slot %d's strut from eid %u to eid %u made", senderSlot, p.eidA, p.eidB);
}

void OnGstTie(const N::GstTiePayload& p) {
    if (!IsClient()) return;
    if (!TieHere(p)) g_parkedTies.push_back({p, ::GetTickCount64()});
}

void OnGlueBorn(const N::GlueBornPayload& p) {
    if (!IsClient()) return;
    if (!GlueHere(p)) g_parkedGlue.push_back({p, ::GetTickCount64()});
}

void OnDisconnect() {
    if (g_welds || g_ties || g_glues || g_refused)
        UE_LOGI("joint_sync: session end -- welds %u, struts tied %u, glue points %u, refused %u", g_welds, g_ties, g_glues,
                g_refused);
    g_welds = g_ties = g_glues = g_refused = 0;
    g_pending.clear();
    g_takeDown.clear();
    g_hostWeld = {};
    g_hostWelds.clear();
    g_hostTies.clear();
    g_parkedTies.clear();
    g_points.clear();
    g_wasGlued.clear();
    g_parkedGlue.clear();
    for (bool& b : g_ready) b = false;
}

}  // namespace coop::joint_sync
