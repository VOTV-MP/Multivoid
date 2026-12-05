// coop/props/joint_sync.cpp -- see coop/props/joint_sync.h. The watches, the client's asks, the host's words and a
// client's copies of them; the host's judge of an ask is joint_sync_judge.cpp.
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

#include "joint_sync_detail.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"  // the joint drill's red arms
#include "coop/element/element.h"
#include "coop/element/registry.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"
#include "coop/player/players_registry.h"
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
#include "ue_wrap/engine/hit_result.h"
#include "ue_wrap/facts/function_row.h"

#include <windows.h>

#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <unordered_map>
#include <vector>

namespace coop::joint_sync::detail {

N::Session* g_session = nullptr;
bool g_applying = false;
Counts g_counts;

bool IsHost() { return g_session && g_session->running() && g_session->role() == N::Role::Host && g_session->connected(); }
bool IsClient() { return g_session && g_session->running() && g_session->role() == N::Role::Client && g_session->connected(); }

namespace CR = coop::config_registry::rows;
#define JOINT_RED(fn, row)                                              \
    bool fn() {                                                         \
        static const bool s = coop::config::ResolveFlag(CR::row);       \
        return s;                                                       \
    }
JOINT_RED(WeldAskOff, joint_weld_ask_off)
JOINT_RED(WeldBornOff, joint_weld_born_off)
JOINT_RED(GstAskOff, joint_gst_ask_off)
JOINT_RED(GstTieOff, joint_gst_tie_off)
JOINT_RED(GlueBornOff, joint_glue_born_off)
JOINT_RED(GlueTickOff, joint_glue_tick_off)
JOINT_RED(GlueAskOff, joint_glue_ask_off)
JOINT_RED(JoinOff, joint_join_off)
JOINT_RED(JudgeOff, joint_judge_off)
#undef JOINT_RED

namespace EL = coop::element;

uint32_t PropEid(void* a) {
    if (!a || !R::IsLive(a)) return 0;
    const EL::ElementId eid = EL::Registry::Get().EidForActor(a);
    if (eid == EL::kInvalidId || EL::LiveActorOfType(eid, EL::ElementType::Prop) != a) return 0;
    return static_cast<uint32_t>(eid);
}
void* Prop(uint32_t eid) { return eid ? EL::LiveActorOfType(static_cast<EL::ElementId>(eid), EL::ElementType::Prop) : nullptr; }

bool RelValid(const float (&rel)[3]) {
    for (const float v : rel)
        if (!std::isfinite(v) || std::fabs(v) > 10000.f) return false;
    return true;
}

}  // namespace coop::joint_sync::detail

namespace coop::joint_sync {
namespace {

using namespace detail;
namespace E  = ue_wrap::engine;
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

constexpr size_t kMaxBorn = 4096;         // HOST: the welds, ties and points a joiner is told of
constexpr size_t kMaxHeld = 256;          // CLIENT: words held for a prop copy not here yet
constexpr uint64_t kEidWaitMs = 10000;    // HOST: a strut not given its eid within this long stays the host's alone

bool g_watched = false, g_settled = false;

template <class T>
T* Param(const sg::Call& c, const wchar_t* name) {
    const int32_t off = R::FindParamOffset(c.function, name);
    return off >= 0 ? reinterpret_cast<T*>(c.locals + off) : nullptr;
}
bool Is(void* o, const wchar_t* cls) { return o && R::IsLive(o) && R::NameEquals(R::NameOf(R::ClassOf(o)), cls); }

void* ClassOf(const wchar_t* name) {
    const CR::Resolved r = CR::ResolveClass(name, CR::AnyFamily(), CR::Load::Immediate);
    return r.state == CR::ClassState::Found ? r.cls : nullptr;
}
// The weld under `key`: a message's walk, never a tick's.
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
// A key off the wire, ended within its array.
std::string KeyText(const char (&src)[N::kWireKeyChars]) { return std::string(src, strnlen(src, sizeof(src))); }

template <class T>
void Hold(std::vector<T>& held, const T& p) {
    if (held.size() >= kMaxHeld) held.erase(held.begin());
    held.push_back(p);
}

// A client's verb is refused where it enters and asked of the host, as MTA's server judges a client's change and sends
// the value back when it cancels (CGame.cpp:2715-2790, Packet_CustomData); the judge is the project's own
// (joint_sync_judge.cpp). A joiner's joints ride their own messages at its world-ready, where MTA puts an entity's state
// in its add packet (CEntityAddPacket.cpp:178): a weld is no prop the prop lanes carry.

// ---- welds ----

bool RunWeld(void* weld, void* a, void* b, const FVector& at) {
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(weld), L"weld"));
    if (!f.valid() || !f.Set<void*>(L"weld_a", a) || !f.Set<void*>(L"weld_b", b) || !f.Set<FVector>(L"weldb", at)) return false;
    g_applying = true;
    ue_wrap::Call(weld, f);
    g_applying = false;
    return R::IsLive(weld);
}

// This peer's weld of two props at the places in their frames, made as the welder makes one. Null when a prop is not
// here or the weld refused itself.
void* WeldHere(uint32_t eidA, const float (&relA)[3], uint32_t eidB, const float (&relB)[3]) {
    void* const a = Prop(eidA);
    void* const b = Prop(eidB);
    FVector wa{}, wb{};
    if (!a || !b || !AF::ToWorld(a, relA, wa) || !AF::ToWorld(b, relB, wb)) return nullptr;
    void* const cls = ClassOf(L"weld_C");
    void* const weld = cls ? E::SpawnActor(cls, wa) : nullptr;
    if (!weld) return nullptr;
    return RunWeld(weld, a, b, wb) ? weld : nullptr;
}

struct HostWeldRun { void* weld = nullptr; N::WeldBornPayload p{}; };
HostWeldRun g_hostRun;   // HOST: the weld body running now
uint16_t g_nonce = 0;    // CLIENT

// The weld's own body. The host's runs and is sent at its end; a client's weld is taken down here and its two props and
// places are asked of the host, whose WeldBorn makes this machine's copy as every other's.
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
        g_hostRun = {};
        if (ok) {
            g_hostRun.weld = c.object;
            g_hostRun.p.asker = 0xFF;
            g_hostRun.p.eidA = ea;
            g_hostRun.p.eidB = eb;
            std::memcpy(g_hostRun.p.relA, relA, sizeof(relA));
            std::memcpy(g_hostRun.p.relB, relB, sizeof(relB));
        }
        return sg::Verdict::Run;
    }
    if (!ok) {
        UE_LOGI("joint_sync: CLIENT a weld of something no other player can name -- taken down");
    } else if (!WeldAskOff()) {
        N::WeldAskPayload p{};
        p.nonce = ++g_nonce;
        p.eidA = ea;
        p.eidB = eb;
        std::memcpy(p.relA, relA, sizeof(relA));
        std::memcpy(p.relB, relB, sizeof(relB));
        if (g_session->SendReliable(N::ReliableKind::WeldAsk, &p, sizeof(p))) ++g_counts.asked;
        UE_LOGI("joint_sync: CLIENT its weld %u of eid %u to eid %u taken down and asked of the host", p.nonce, ea, eb);
    }
    Destroy(c.object);
    return sg::Verdict::Cancel;
}

struct Weld { void* weld; N::WeldBornPayload p; };
std::vector<Weld> g_hostWelds;   // HOST: every weld made this session, for a joiner

void OnWeldPost(const sg::Call& c) {
    if (g_applying || !IsHost() || c.object != g_hostRun.weld) return;
    g_hostRun.weld = nullptr;
    if (R::IsLive(c.object)) SendWeld(c.object, g_hostRun.p);
}

std::vector<N::WeldBornPayload> g_heldWelds;   // CLIENT

enum class Made : uint8_t { Ok, Here, NoProp, Down };
Made MakeWeld(const N::WeldBornPayload& in) {
    const std::string key = KeyText(in.key);
    if (FindByKey(L"weld_C", key)) return Made::Here;   // a joiner's save holds it already
    if (!Prop(in.eidA) || !Prop(in.eidB)) return Made::NoProp;
    void* const w = WeldHere(in.eidA, in.relA, in.eidB, in.relB);
    if (!w) return Made::Down;
    SK::SetKey(w, key.c_str());
    if (++g_counts.welds <= 8) UE_LOGI("joint_sync: CLIENT weld %s of eid %u to eid %u made", key.c_str(), in.eidA, in.eidB);
    return Made::Ok;
}

// ---- struts ----

struct Tie { void* gst; N::GstTiePayload p; };
std::vector<Tie> g_hostTies;   // HOST: every strut tied this session, for a joiner
struct Unsent { void* gst; N::GstTiePayload p; uint64_t at; };
std::vector<Unsent> g_unsent;   // HOST: ties whose strut has no eid yet
std::vector<N::GstTiePayload> g_heldTies;   // CLIENT

bool OwnHand(void* o) { return o && o == coop::hand_item::LocalHandActor(); }

template <class T>
T CompCall(void* comp, const wchar_t* fn) {
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(comp), fn));
    return f.valid() && ue_wrap::Call(comp, f) ? f.Get<T>(L"ReturnValue") : T{};
}

// The strut maker's release on a client: refused, its strut asked of the host, and the release's own ends run without
// its spawn (the maker's tick off, the ghost hidden, its player let go).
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
    if (!GstAskOff()) {
        if (g_session->SendReliable(N::ReliableKind::GstAsk, &p, sizeof(p))) ++g_counts.asked;
        UE_LOGI("joint_sync: CLIENT its strut from eid %u to eid %u refused here and asked of the host", p.eidA, p.eidB);
    }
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

// A client's own `attach` is refused: its copy is tied by the host's word alone.
sg::Verdict OnGstTiePre(const sg::Call&) {
    if (g_applying || !IsClient()) return sg::Verdict::Run;
    ++g_counts.tickRefused;
    return sg::Verdict::Cancel;
}
void OnGstTiePost(const sg::Call& c) {
    if (g_applying || !IsHost() || !Is(c.object, L"prop_gst_C")) return;
    Unsent u{c.object, {}, ::GetTickCount64()};
    void** a = Field<void*>(c.object, L"actor_a");
    void** b = Field<void*>(c.object, L"actor_b");
    bool* fa = Field<bool>(c.object, L"fix_a");
    bool* fb = Field<bool>(c.object, L"fix_b");
    FVector* lb = Field<FVector>(c.object, L"loc_b");
    u.p.eidA = a ? PropEid(*a) : 0;
    u.p.eidB = b ? PropEid(*b) : 0;
    u.p.fixA = fa && *fa ? 1 : 0;
    u.p.fixB = fb && *fb ? 1 : 0;
    if (lb) { u.p.locB[0] = lb->X; u.p.locB[1] = lb->Y; u.p.locB[2] = lb->Z; }
    g_unsent.push_back(u);
}

// HOST: a strut's tie goes once the strut has its eid. The prop lane's spawn drain gives it a frame or more after its
// `attach`, and nothing tells this lane when, so the few ties not yet sent are read here each frame.
void SendTies() {
    const uint64_t now = ::GetTickCount64();
    for (size_t i = 0; i < g_unsent.size();) {
        Unsent& u = g_unsent[i];
        u.p.eid = R::IsLive(u.gst) ? PropEid(u.gst) : 0;
        if (!u.p.eid && R::IsLive(u.gst) && now <= u.at + kEidWaitMs) {
            ++i;
            continue;
        }
        if (u.p.eid) {
            if (g_hostTies.size() < kMaxBorn) g_hostTies.push_back({u.gst, u.p});
            if (!GstTieOff()) g_session->SendReliable(N::ReliableKind::GstTie, &u.p, sizeof(u.p));
            if (++g_counts.struts <= 8)
                UE_LOGI("joint_sync: HOST strut eid %u tied to eid %u and eid %u -- sent", u.p.eid, u.p.eidA, u.p.eidB);
        }
        g_unsent.erase(g_unsent.begin() + static_cast<ptrdiff_t>(i));
    }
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
    if (++g_counts.struts <= 8) UE_LOGI("joint_sync: CLIENT strut eid %u tied, as the host's", p.eid);
    return true;
}

// ---- glue ----

struct Point { void* actor; N::GlueBornPayload p; };
// HOST: every glue point this session (eid 0: on the level, the host's alone). CLIENT: the host's points made here and
// this player's own on the level, which its next glue does not take for new.
std::vector<Point> g_points;
std::unordered_map<void*, bool> g_wasGlued;   // each running bottle's `glued` before its tick
std::vector<N::GlueBornPayload> g_heldGlue;   // CLIENT

// CLIENT: a bottle in this player's own hand glues as the game does (its point is asked of the host below); every other
// copy's tick is refused, the host's bottles being the host's.
bool MineInHand(void* bottle) { return bottle && bottle == coop::hand_item::LocalHandActor(); }

sg::Verdict OnGluePre(const sg::Call& c) {
    if (IsClient() && !MineInHand(c.object) && !GlueTickOff()) {
        ++g_counts.tickRefused;
        return sg::Verdict::Cancel;
    }
    if (IsHost() || IsClient()) {
        const bool* g = Field<bool>(c.object, L"glued");
        g_wasGlued[c.object] = g && *g;
    }
    return sg::Verdict::Run;
}

bool Known(void* point) {
    for (const Point& q : g_points)
        if (q.actor == point) return true;
    return false;
}

// CLIENT: the point this player's bottle just left on a prop is the host's: it goes, and its place is asked.
void ClientGlued() {
    for (void* o : R::FindObjectsByClass(L"gluePoint_C")) {
        if (!o || !R::IsLive(o) || R::NameStartsWith(R::NameOf(o), L"Default__") || Known(o)) continue;
        void** on = Field<void*>(o, L"glueda");
        const uint32_t eid = on ? PropEid(*on) : 0;
        FVector at{};
        N::GlueBornPayload p{};
        if (!eid || !E::TryGetActorLocation(o, at) || !AF::ToLocal(*on, at, p.rel)) {
            if (g_points.size() < kMaxBorn) g_points.push_back({o, {}});   // on the level or a creature: this player's alone
            continue;
        }
        p.eid = eid;
        Destroy(o);
        if (GlueAskOff()) continue;
        if (g_session->SendReliable(N::ReliableKind::GlueAsk, &p, sizeof(p))) ++g_counts.asked;
        UE_LOGI("joint_sync: CLIENT this player's glue on eid %u taken away and asked of the host", eid);
    }
}

// The tick that set `glued` left one point: the host's goes to all, a client's own is asked. Nothing names it, so the
// points are walked here: on that edge alone, never on a tick that glued nothing.
void OnGluePost(const sg::Call& c) {
    if (!IsHost() && !IsClient()) return;
    const bool* g = Field<bool>(c.object, L"glued");
    if (!g || !*g || g_wasGlued[c.object]) return;
    if (IsClient()) {
        if (MineInHand(c.object)) ClientGlued();
        return;
    }
    for (void* o : R::FindObjectsByClass(L"gluePoint_C")) {
        if (!o || !R::IsLive(o) || R::NameStartsWith(R::NameOf(o), L"Default__")) continue;
        if (Known(o) || g_points.size() >= kMaxBorn) continue;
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
        if (!GlueBornOff()) g_session->SendReliable(N::ReliableKind::GlueBorn, &pt.p, sizeof(pt.p));
        if (++g_counts.glues <= 8) UE_LOGI("joint_sync: HOST glue point on eid %u -- sent", eid);
    }
}

// This peer's glue point on a prop at the place in its frame, as a bottle's tick makes one: null when the prop is not
// here or the point did not stand. Filed as known, so no bottle's next glue takes it for new.
void* PointHere(const N::GlueBornPayload& p) {
    void* const on = Prop(p.eid);
    FVector at{};
    if (!on || !AF::ToWorld(on, p.rel, at)) return nullptr;
    void* const cls = ClassOf(L"gluePoint_C");
    void* const pt = cls ? E::BeginDeferredSpawn(cls, at, ue_wrap::FRotator{}) : nullptr;
    if (!pt) return nullptr;
    if (void** g = Field<void*>(pt, L"glueda")) *g = on;
    if (!E::FinishDeferredSpawn(pt, at, ue_wrap::FRotator{})) return nullptr;
    E::AttachActorToActorKeepWorld(pt, on, false);
    if (g_points.size() < kMaxBorn) g_points.push_back({pt, p});
    return pt;
}

// CLIENT: the host's point; false only for a prop not here yet (held for its bind).
bool GlueHere(const N::GlueBornPayload& p) {
    if (!Prop(p.eid)) return false;
    if (PointHere(p) && ++g_counts.glues <= 8) UE_LOGI("joint_sync: CLIENT glue point on eid %u made, as the host's", p.eid);
    return true;
}

template <class T, class Fn>
void Retry(std::vector<T>& held, Fn&& made) {
    for (size_t i = 0; i < held.size();) {
        if (made(held[i])) held.erase(held.begin() + static_cast<ptrdiff_t>(i));
        else ++i;
    }
}

}  // namespace

// ---- the host's makings ----

namespace detail {

void* HostWeld(const N::WeldAskPayload& p) { return WeldHere(p.eidA, p.relA, p.eidB, p.relB); }

void SendWeld(void* weld, const N::WeldBornPayload& in) {
    N::WeldBornPayload p = in;
    CopyKey(p.key, SK::AssignKey(weld, "mvweld"));
    if (!p.key[0]) {
        UE_LOGW("joint_sync: HOST a weld with no key -- it stays the host's alone");
        return;
    }
    if (!WeldBornOff()) g_session->SendReliable(N::ReliableKind::WeldBorn, &p, sizeof(p));
    N::WeldBornPayload j = p;
    j.asker = 0xFF;
    j.nonce = 0;
    if (g_hostWelds.size() < kMaxBorn) g_hostWelds.push_back({weld, j});
    if (++g_counts.welds <= 8) UE_LOGI("joint_sync: HOST weld %s of eid %u to eid %u -- sent", p.key, p.eidA, p.eidB);
}

bool HostStrut(const N::GstAskPayload& p) {
    void* const cls = ClassOf(L"prop_gst_C");
    const FVector at{p.loc[0], p.loc[1], p.loc[2]};
    const ue_wrap::FRotator rot{p.rot[0], p.rot[1], p.rot[2]};
    void* const gst = cls ? E::BeginDeferredSpawn(cls, at, rot) : nullptr;
    if (!gst) return false;
    N::GstTiePayload t{};
    t.eidA = p.eidA;
    t.eidB = p.eidB;
    t.fixA = p.fixA;
    t.fixB = p.fixB;
    std::memcpy(t.locB, p.locB, sizeof(p.locB));
    SetTieFields(gst, t);
    if (!E::FinishDeferredSpawn(gst, at, rot)) return false;
    E::SetActorScale3D(gst, FVector{p.scale[0], p.scale[1], p.scale[2]});
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(gst), L"attach"));
    if (f.valid()) ue_wrap::Call(gst, f);   // its Post files the tie
    return R::IsLive(gst);
}

bool HostGlue(const N::GlueBornPayload& p) {
    if (!PointHere(p)) return false;
    if (!GlueBornOff()) g_session->SendReliable(N::ReliableKind::GlueBorn, &p, sizeof(p));
    if (++g_counts.glues <= 8) UE_LOGI("joint_sync: HOST glue point on eid %u made for a client -- sent", p.eid);
    return true;
}

}  // namespace detail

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
    if (!IsHost()) return;
    JudgeTick();
    if (!g_unsent.empty()) SendTies();
}

void OnWeldAsk(int senderSlot, const N::WeldAskPayload& p) {
    if (!IsHost() || senderSlot <= 0 || senderSlot >= static_cast<int>(N::kMaxPeers)) return;
    const uint8_t slot = static_cast<uint8_t>(senderSlot);
    if (p._pad[0] || p._pad[1] || !p.eidA || !p.eidB || p.eidA == p.eidB || !RelValid(p.relA) || !RelValid(p.relB))
        return RefuseAtDoor(slot, Why::BadField);
    QueueWeld(slot, p);
}

void OnWeldBorn(int senderSlot, const N::WeldBornPayload& in) {
    if (!IsClient() || senderSlot != 0) return;
    if ((in.asker != 0xFF && in.asker >= N::kMaxPeers) || in._pad || KeyText(in.key).empty() ||
        KeyText(in.key).size() >= N::kWireKeyChars || !in.eidA || !in.eidB || !RelValid(in.relA) || !RelValid(in.relB))
        return;
    const Made m = MakeWeld(in);
    if (m == Made::Here) UE_LOGI("joint_sync: CLIENT weld %s is here already", KeyText(in.key).c_str());
    else if (m == Made::Down) UE_LOGW("joint_sync: CLIENT weld %s -- the game's own weld refused it", KeyText(in.key).c_str());
    else if (m == Made::NoProp) {
        Hold(g_heldWelds, in);
        UE_LOGI("joint_sync: CLIENT weld %s waits for a prop not here yet", KeyText(in.key).c_str());
    }
}

void OnGstAsk(int senderSlot, const N::GstAskPayload& p) {
    if (!IsHost() || senderSlot <= 0 || senderSlot >= static_cast<int>(N::kMaxPeers)) return;
    const uint8_t slot = static_cast<uint8_t>(senderSlot);
    bool ok = p.fixA <= 1 && p.fixB <= 1 && !p._pad[0] && !p._pad[1] && (!p.eidA || p.eidA != p.eidB);
    for (int i = 0; i < 3; ++i)
        ok = ok && std::isfinite(p.loc[i]) && std::isfinite(p.rot[i]) && std::isfinite(p.scale[i]) && std::isfinite(p.locB[i]) &&
             std::fabs(p.loc[i]) <= N::kMaxCoord && std::fabs(p.locB[i]) <= N::kMaxCoord && std::fabs(p.scale[i]) <= 1000.f;
    if (!ok) return RefuseAtDoor(slot, Why::BadField);
    QueueGst(slot, p);
}

void OnGstTie(int senderSlot, const N::GstTiePayload& p) {
    if (!IsClient() || senderSlot != 0 || !p.eid || p.fixA > 1 || p.fixB > 1 || p._pad[0] || p._pad[1]) return;
    for (const float v : p.locB)
        if (!std::isfinite(v) || std::fabs(v) > N::kMaxCoord) return;
    if (!TieHere(p)) Hold(g_heldTies, p);
}

void OnGlueBorn(int senderSlot, const N::GlueBornPayload& p) {
    if (!IsClient() || senderSlot != 0 || !p.eid || !RelValid(p.rel)) return;
    if (!GlueHere(p)) Hold(g_heldGlue, p);
}

void OnGlueAsk(int senderSlot, const N::GlueBornPayload& p) {
    if (!IsHost() || senderSlot <= 0 || senderSlot >= static_cast<int>(N::kMaxPeers)) return;
    const uint8_t slot = static_cast<uint8_t>(senderSlot);
    if (!p.eid || !RelValid(p.rel)) return RefuseAtDoor(slot, Why::BadField);
    QueueGlue(slot, p);
}

void SendJoinSnapshotForSlot(int slot) {
    if (!IsHost() || slot <= 0 || slot >= static_cast<int>(N::kMaxPeers)) return;
    if (JoinOff()) {
        UE_LOGI("joint_sync: HOST joint_join_off -- joining slot %d is told no weld, strut or glue point", slot);
        return;
    }
    size_t welds = 0, ties = 0, glues = 0;
    for (const Weld& w : g_hostWelds)
        if (R::IsLive(w.weld) && g_session->SendReliableToSlot(slot, N::ReliableKind::WeldBorn, &w.p, sizeof(w.p))) ++welds;
    for (const Tie& t : g_hostTies)
        if (R::IsLive(t.gst) && g_session->SendReliableToSlot(slot, N::ReliableKind::GstTie, &t.p, sizeof(t.p))) ++ties;
    for (const Point& q : g_points)
        if (q.p.eid && R::IsLive(q.actor) && g_session->SendReliableToSlot(slot, N::ReliableKind::GlueBorn, &q.p, sizeof(q.p)))
            ++glues;
    UE_LOGI("joint_sync: HOST joining slot %d told %zu welds, %zu struts and %zu glue points", slot, welds, ties, glues);
}

void OnBound(uint32_t, void*) {
    if (!IsClient()) return;
    if (!g_heldWelds.empty()) Retry(g_heldWelds, [](const N::WeldBornPayload& p) { return MakeWeld(p) != Made::NoProp; });
    if (!g_heldTies.empty()) Retry(g_heldTies, [](const N::GstTiePayload& p) { return TieHere(p); });
    if (!g_heldGlue.empty()) Retry(g_heldGlue, [](const N::GlueBornPayload& p) { return GlueHere(p); });
}

Counts Read() {
    Counts c = g_counts;
    c.held = static_cast<uint32_t>(g_heldWelds.size() + g_heldTies.size() + g_heldGlue.size());
    if (IsHost()) c.queued = Queued();
    return c;
}

const char* WhyName(Why w) {
    switch (w) {
    case Why::Dead:       return "the sender is dead";
    case Why::QueueFull:  return "the sender's queue is full";
    case Why::BadField:   return "a field is out of its range";
    case Why::NoProp:     return "a prop the ask names is not here";
    case Why::OutOfReach: return "the place is out of the sender's reach";
    case Why::NoPlace:    return "the prop's place does not read, so its reach cannot be measured";
    case Why::NoMaker:    return "the sender's hand holds no strut maker";
    case Why::NoBottle:   return "the sender's hand holds no glue bottle";
    case Why::NotMade:    return "the game's own weld or spawn did not make it";
    case Why::Count:      break;
    }
    return "?";
}

void OnDisconnect() {
    const Counts& c = g_counts;
    int most = 0;   // the reason most of this session's refusals gave
    for (int w = 1; w < static_cast<int>(Why::Count); ++w)
        if (c.why[w] > c.why[most]) most = w;
    if (c.welds || c.struts || c.glues || c.refused || c.tickRefused)
        UE_LOGI("joint_sync: session end -- welds %u, struts %u, glue points %u, asks refused %u (most: %s), ticks refused %u",
                c.welds, c.struts, c.glues, c.refused, c.refused ? WhyName(static_cast<Why>(most)) : "none", c.tickRefused);
    g_counts = Counts{};
    g_hostRun = {};
    g_hostWelds.clear();
    g_hostTies.clear();
    g_unsent.clear();
    g_heldWelds.clear();
    g_heldTies.clear();
    g_heldGlue.clear();
    g_points.clear();
    g_wasGlued.clear();
}

}  // namespace coop::joint_sync
