// coop/props/wire_sync.cpp -- see coop/props/wire_sync.h.
//
// 0.9.0n. prop_wire_C's playerHandUse_LMB spawns a wire_C and runs its attach_a on the player's aim; its
// playerHandRelease_LMB runs attach_b on the aim, or destroys the wire on no hit. attach_a/attach_b keep the hit
// actor and its root (a wire's coll_a/coll_b when the hit is another wire's end, which chains the two through
// `passtowire`), and add the wire to a battery's `connected` or call the part's wireConnected. wire_C's `pass` runs
// once a frame (`passed`), calls wirePass on actor_b and `pass` on passtowire; its actionOptionIndex destroys it.
// prop_wireSpark_C's LMB passes the aimed wire or calls the aimed part's wirePass, and its RMB keeps doing so each
// tick on `rmbac`; prop_wireComponent_button_C's action 4 passes its wire on its next tick.

#include "coop/props/wire_sync.h"

#include "coop/element/element.h"
#include "coop/element/registry.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"
#include "coop/player/players_registry.h"
#include "coop/session/teleport_client.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/fname_utils.h"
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
#include <unordered_set>
#include <vector>

namespace coop::wire_sync {
namespace {

namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace EL = coop::element;
namespace HR = ue_wrap::hit_result;
namespace sg = ue_wrap::script_gate;
using ue_wrap::FVector;

UE_FACT_FN(kRowPass, "wire_sync", L"wire_C", L"pass", Declared);
UE_FACT_FN(kRowPart, "wire_sync", nullptr, L"wirePass", AnyClass);
UE_FACT_FN(kRowTp, "wire_sync", L"prop_wireComponent_tpBeam_C", L"tp", Declared);
UE_FACT_FN(kRowTeleport, "wire_sync", L"mainPlayer_C", L"teleportWObackrooms", Declared);
UE_FACT_FN(kRowSparkL, "wire_sync", L"prop_wireSpark_C", L"playerHandUse_LMB", Declared);
UE_FACT_FN(kRowSparkR, "wire_sync", L"prop_wireSpark_C", L"playerHandUse_RMB", Declared);
UE_FACT_FN(kRowSparkUp, "wire_sync", L"prop_wireSpark_C", L"playerHandRelease_RMB", Declared);
UE_FACT_FN(kRowButton, "wire_sync", L"prop_wireComponent_button_C", L"actionOptionIndex", Declared);
UE_FACT_FN(kRowAttachA, "wire_sync", L"wire_C", L"attach_a", Declared);
UE_FACT_FN(kRowAttachB, "wire_sync", L"wire_C", L"attach_b", Declared);
UE_FACT_FN(kRowCut, "wire_sync", L"wire_C", L"actionOptionIndex", Declared);

struct Row { const ue_wrap::facts::Function* row; int tag; sg::PreFn pre; sg::PostFn post; };

constexpr uint64_t kOnForMs = 300;      // a part passed within this long is on (a steady circuit's passes: 110-220 ms apart)
constexpr uint64_t kPowerEveryMs = 50;  // HOST: how often the parts' edges go out
constexpr uint64_t kHoldForMs = 2500;   // HOST: a held spark not renewed within this long is let go
constexpr uint64_t kPendingMs = 4000;   // CLIENT: a drawn wire the host made no copy of within this long is taken down

N::Session* g_session = nullptr;
bool g_watched = false, g_settled = false;
bool g_applying = false;   // a wire, pass, part or cut this lane runs
uint32_t g_made = 0, g_cuts = 0, g_pulses = 0, g_partsOn = 0, g_refused = 0;

bool IsHost() { return g_session && g_session->running() && g_session->role() == N::Role::Host && g_session->connected(); }
bool IsClient() { return g_session && g_session->running() && g_session->role() == N::Role::Client && g_session->connected(); }

template <class T>
T* Field(void* o, const wchar_t* name) {
    const int32_t off = o ? R::FindPropertyOffset(R::ClassOf(o), name) : -1;
    return off >= 0 ? reinterpret_cast<T*>(static_cast<char*>(o) + off) : nullptr;
}

bool IsWire(void* o) { return o && R::IsLive(o) && R::NameEquals(R::NameOf(R::ClassOf(o)), L"wire_C"); }
bool IsPart(void* o) {
    if (!o || !R::IsLive(o)) return false;
    const R::FName& n = R::NameOf(R::ClassOf(o));
    return R::NameStartsWith(n, L"prop_wireComponent_") || R::NameStartsWith(n, L"prop_lightIntWall");
}

// What a client shows of a part its host says is on.
enum class Show : uint8_t { None, Replay, Jet, Turbine };
Show ShowOf(void* part) {
    static const wchar_t* const kReplay[] = {L"prop_wireComponent_bulb_C",      L"prop_wireComponent_pixel_C",
                                             L"prop_wireComponent_polarized_C", L"prop_wireComponent_polarizedRef_C",
                                             L"prop_wireComponent_piezo_C",     L"prop_wireComponent_laserSensor_C",
                                             L"prop_wireComponent_laser_C",     L"prop_wireComponent_tpBeam_C",
                                             L"prop_wireComponent_piston_C",    L"prop_wireComponent_axis_C"};
    const R::FName& n = R::NameOf(R::ClassOf(part));
    for (const wchar_t* c : kReplay)
        if (R::NameEquals(n, c)) return Show::Replay;
    if (R::NameEquals(n, L"prop_wireComponent_jet_C")) return Show::Jet;
    if (R::NameEquals(n, L"prop_wireComponent_turbine_C")) return Show::Turbine;
    return Show::None;
}

uint32_t EidOf(void* a) {
    const EL::ElementId eid = EL::Registry::Get().EidForActor(a);
    return eid == EL::kInvalidId ? 0u : static_cast<uint32_t>(eid);
}

// ---- keys ----

std::string Narrow(const std::wstring& w) {
    std::string s;
    for (wchar_t c : w) s.push_back(c < 128 ? static_cast<char>(c) : '?');
    return s;
}
std::string KeyOf(void* wire) {
    const R::FName* k = Field<R::FName>(wire, L"Key");
    if (!k || k->ComparisonIndex == 0) return {};
    std::string s = Narrow(R::ToString(*k));
    return s == "None" ? std::string{} : s;
}
void SetKey(void* wire, const char* key);
// The wire's key, given one when it has none yet: the game's own GetKey (lib_C::assignKey) hands one back without
// keeping it, so it is set here, and one of ours when even that is none.
std::string AssignKey(void* wire) {
    std::string k = KeyOf(wire);
    if (!k.empty()) return k;
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(wire), L"GetKey"));
    if (f.valid() && ue_wrap::Call(wire, f)) {
        const R::FName out = f.Get<R::FName>(L"key");
        if (out.ComparisonIndex != 0) k = Narrow(R::ToString(out));
    }
    if (k.empty() || k == "None") {
        static uint32_t s_n = 0;
        k = "mvwire_" + std::to_string(::GetTickCount64() % 100000000ull) + "_" + std::to_string(++s_n);
    }
    SetKey(wire, k.c_str());
    return KeyOf(wire);
}
void SetKey(void* wire, const char* key) {
    std::wstring w;
    for (const char* c = key; *c; ++c) w.push_back(static_cast<wchar_t>(*c));
    const R::FName n = ue_wrap::fname_utils::StringToFName(w);
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(wire), L"setKey"));
    if (f.valid() && f.Set<R::FName>(L"key", n)) ue_wrap::Call(wire, f);
}
void CopyKey(char (&dst)[N::kWireKeyChars], const std::string& k) {
    std::memset(dst, 0, sizeof(dst));
    std::strncpy(dst, k.c_str(), sizeof(dst) - 1);
}

std::unordered_map<std::string, void*> g_byKey;
void* FindWire(const std::string& key) {
    if (key.empty()) return nullptr;
    if (auto it = g_byKey.find(key); it != g_byKey.end() && IsWire(it->second) && KeyOf(it->second) == key) return it->second;
    g_byKey.clear();
    for (void* w : R::FindObjectsByClass(L"wire_C"))
        if (IsWire(w) && !R::NameStartsWith(R::NameOf(w), L"Default__")) {
            const std::string k = KeyOf(w);
            if (!k.empty()) g_byKey[k] = w;
        }
    auto it = g_byKey.find(key);
    return it == g_byKey.end() ? nullptr : it->second;
}

void Destroy(void* a) {
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(a), L"K2_DestroyActor"));
    if (!f.valid()) return;
    g_applying = true;
    ue_wrap::Call(a, f);
    g_applying = false;
}

// ---- ends: an actor's own frame ----

struct Axes { FVector x, y, z; };
Axes AxesOf(const ue_wrap::FRotator& r) {
    const float d = 3.14159265f / 180.f;
    const float sp = std::sin(r.Pitch * d), cp = std::cos(r.Pitch * d), sy = std::sin(r.Yaw * d), cy = std::cos(r.Yaw * d),
                sr = std::sin(r.Roll * d), cr = std::cos(r.Roll * d);
    return {{cp * cy, cp * sy, sp}, {sr * sp * cy - cr * sy, sr * sp * sy + cr * cy, -sr * cp}, {-(cr * sp * cy + sr * sy), cy * sr - cr * sp * sy, cr * cp}};
}
bool ToLocal(void* a, const FVector& w, float (&rel)[3]) {
    FVector at{};
    ue_wrap::FRotator rot{};
    if (!E::TryGetActorLocation(a, at) || !E::TryGetActorRotation(a, rot)) return false;
    const Axes ax = AxesOf(rot);
    const FVector d{w.X - at.X, w.Y - at.Y, w.Z - at.Z};
    rel[0] = d.X * ax.x.X + d.Y * ax.x.Y + d.Z * ax.x.Z;
    rel[1] = d.X * ax.y.X + d.Y * ax.y.Y + d.Z * ax.y.Z;
    rel[2] = d.X * ax.z.X + d.Y * ax.z.Y + d.Z * ax.z.Z;
    return true;
}
bool ToWorld(void* a, const float (&rel)[3], FVector& w) {
    FVector at{};
    ue_wrap::FRotator rot{};
    if (!E::TryGetActorLocation(a, at) || !E::TryGetActorRotation(a, rot)) return false;
    const Axes ax = AxesOf(rot);
    w = {at.X + ax.x.X * rel[0] + ax.y.X * rel[1] + ax.z.X * rel[2], at.Y + ax.x.Y * rel[0] + ax.y.Y * rel[1] + ax.z.Y * rel[2],
         at.Z + ax.x.Z * rel[0] + ax.y.Z * rel[1] + ax.z.Z * rel[2]};
    return true;
}

// The end a hit names: false for an actor no peer can name (the level's own geometry, a creature).
bool EndOf(const HR::Hit& h, N::WireEnd& e) {
    e = N::WireEnd{};
    if (!h.blocking || !h.actor || !R::IsLive(h.actor)) return false;
    if (IsWire(h.actor)) {
        const std::string k = AssignKey(h.actor);
        if (k.empty()) return false;
        e.kind = N::kWireEndWire;
        CopyKey(e.key, k);
        void** ca = Field<void*>(h.actor, L"coll_a");
        void** cb = Field<void*>(h.actor, L"coll_b");
        e.comp = ca && *ca == h.component ? 1 : cb && *cb == h.component ? 2 : 0;
    } else {
        const uint32_t eid = EidOf(h.actor);
        if (!eid) return false;
        if (EL::LiveActorOfType(eid, EL::ElementType::Prop) == h.actor) e.kind = N::kWireEndProp;
        else if (EL::LiveActorOfType(eid, EL::ElementType::Building) == h.actor) e.kind = N::kWireEndBuilding;
        else return false;
        e.eid = eid;
    }
    return ToLocal(h.actor, h.location, e.rel);
}

// The actor, component and place an end names on this peer.
bool Resolve(const N::WireEnd& e, void*& actor, void*& comp, FVector& at) {
    actor = comp = nullptr;
    if (e.kind == N::kWireEndProp) actor = EL::LiveActorOfType(e.eid, EL::ElementType::Prop);
    else if (e.kind == N::kWireEndBuilding) actor = EL::LiveActorOfType(e.eid, EL::ElementType::Building);
    else if (e.kind == N::kWireEndWire) {
        char k[N::kWireKeyChars];
        std::memcpy(k, e.key, sizeof(k));
        k[sizeof(k) - 1] = 0;
        actor = FindWire(k);
    }
    if (!actor || !R::IsLive(actor)) return false;
    if (e.kind == N::kWireEndWire && e.comp) {
        void** c = Field<void*>(actor, e.comp == 1 ? L"coll_a" : L"coll_b");
        comp = c ? *c : nullptr;
    } else {
        comp = E::RootComponentOf(actor);
    }
    return comp && ToWorld(actor, e.rel, at);
}

// This peer's copy of a wire between two ends, made as the wire tool makes one; null when an end is not here or the
// wire's own attach took it down.
void* MakeWire(const N::WireEnd& a, const N::WireEnd& b) {
    void* const me = coop::players::Registry::Get().Local();
    void *aa, *ca, *ab, *cb;
    FVector la{}, lb{};
    if (!me || !Resolve(a, aa, ca, la) || !Resolve(b, ab, cb, lb)) return nullptr;
    void* const cls = R::FindClass(L"wire_C");
    void* const wire = cls ? E::SpawnActor(cls, la) : nullptr;
    if (!wire) return nullptr;
    g_applying = true;
    ue_wrap::ParamFrame fa(R::FindDispatchFunctionCached(R::ClassOf(wire), L"attach_a"));
    if (fa.valid() && HR::Write(fa, L"hit", aa, ca, la) && fa.Set<void*>(L"player", me)) ue_wrap::Call(wire, fa);
    if (R::IsLive(wire)) {
        ue_wrap::ParamFrame fb(R::FindDispatchFunctionCached(R::ClassOf(wire), L"attach_b"));
        if (fb.valid() && HR::Write(fb, L"hit", ab, cb, lb) && fb.Set<void*>(L"player", me)) ue_wrap::Call(wire, fb);
    }
    g_applying = false;
    return R::IsLive(wire) ? wire : nullptr;
}

// ---- the host's wires and cuts this session, for a joiner ----

struct Born { std::string key; N::WireEnd a, b; };
std::vector<Born> g_born;                  // HOST
std::unordered_set<std::string> g_cutKeys;  // HOST
bool g_ready[N::kMaxPeers] = {};            // HOST

void SendBorn(const Born& w, uint8_t asker, uint16_t nonce, int toSlot) {
    N::WireBornPayload p{};
    p.asker = asker;
    p.nonce = nonce;
    p.join = toSlot >= 0 ? 1 : 0;
    CopyKey(p.key, w.key);
    p.a = w.a;
    p.b = w.b;
    if (toSlot >= 0) g_session->SendReliableToSlot(toSlot, N::ReliableKind::WireBorn, &p, sizeof(p));
    else g_session->SendReliable(N::ReliableKind::WireBorn, &p, sizeof(p));
}
void SendCut(const std::string& key, int toSlot) {
    N::WireCutPayload p{};
    CopyKey(p.key, key);
    if (toSlot >= 0) g_session->SendReliableToSlot(toSlot, N::ReliableKind::WireCut, &p, sizeof(p));
    else g_session->SendReliable(N::ReliableKind::WireCut, &p, sizeof(p));
}
void HostRecord(void* wire, const N::WireEnd& a, const N::WireEnd& b, uint8_t asker, uint16_t nonce) {
    const std::string key = AssignKey(wire);
    if (key.empty()) {
        UE_LOGW("wire_sync: HOST a wire with no key -- it stays the host's alone");
        return;
    }
    g_cutKeys.erase(key);
    g_born.push_back({key, a, b});
    g_byKey[key] = wire;
    SendBorn(g_born.back(), asker, nonce, -1);
    if (++g_made <= 8) UE_LOGI("wire_sync: HOST wire %s made%s -- sent", key.c_str(), asker == 0xFF ? "" : " for a client");
}

// ---- the drawing hooks ----

struct Capture { void* wire; N::WireEnd a; bool okA; };
std::vector<Capture> g_capture;
struct Pending { uint16_t nonce; void* wire; uint64_t at; };
std::vector<Pending> g_pending;  // CLIENT
uint16_t g_nonce = 0;

bool HitArg(const sg::Call& c, HR::Hit& h) {
    const int32_t off = R::FindParamOffset(c.function, L"hit");
    return off >= 0 && HR::Parse(c.locals + off, 0x88, &h);
}

sg::Verdict OnAttachAPre(const sg::Call& c) {
    if (g_applying || !(IsHost() || IsClient()) || !IsWire(c.object)) return sg::Verdict::Run;
    HR::Hit h{};
    Capture cap{c.object, {}, false};
    if (HitArg(c, h)) cap.okA = EndOf(h, cap.a);
    for (Capture& x : g_capture)
        if (x.wire == c.object) { x = cap; return sg::Verdict::Run; }
    if (g_capture.size() > 16) g_capture.erase(g_capture.begin());
    g_capture.push_back(cap);
    return sg::Verdict::Run;
}

N::WireEnd g_endB{};
bool g_okB = false;
sg::Verdict OnAttachBPre(const sg::Call& c) {
    g_okB = false;
    if (g_applying || !(IsHost() || IsClient()) || !IsWire(c.object)) return sg::Verdict::Run;
    HR::Hit h{};
    g_okB = HitArg(c, h) && EndOf(h, g_endB);
    return sg::Verdict::Run;
}

void OnAttachBPost(const sg::Call& c) {
    if (g_applying || !(IsHost() || IsClient()) || !IsWire(c.object)) return;
    void* const wire = c.object;
    Capture cap{};
    for (size_t i = 0; i < g_capture.size(); ++i)
        if (g_capture[i].wire == wire) {
            cap = g_capture[i];
            g_capture.erase(g_capture.begin() + static_cast<ptrdiff_t>(i));
            break;
        }
    if (!R::IsLive(wire)) return;
    if (!cap.okA || !g_okB) {
        UE_LOGW("wire_sync: %s a wire to something no other player can name -- taken down", IsHost() ? "HOST" : "CLIENT");
        Destroy(wire);
        return;
    }
    if (IsHost()) {
        HostRecord(wire, cap.a, g_endB, 0xFF, 0);
        return;
    }
    N::WireAskPayload p{};
    p.nonce = ++g_nonce;
    p.a = cap.a;
    p.b = g_endB;
    if (g_session->SendReliable(N::ReliableKind::WireAsk, &p, sizeof(p))) {
        g_pending.push_back({p.nonce, wire, ::GetTickCount64()});
        UE_LOGI("wire_sync: CLIENT its wire %u asked of the host", p.nonce);
    }
}

sg::Verdict OnCutPre(const sg::Call& c) {
    if (g_applying || !(IsHost() || IsClient()) || !IsWire(c.object)) return sg::Verdict::Run;
    const std::string key = KeyOf(c.object);
    if (IsHost()) {
        if (!key.empty()) {
            g_cutKeys.insert(key);
            SendCut(key, -1);
            if (++g_cuts <= 8) UE_LOGI("wire_sync: HOST wire %s cut -- sent", key.c_str());
        }
        return sg::Verdict::Run;
    }
    if (key.empty()) return sg::Verdict::Run;   // a wire the host has no word of: the client's own
    SendCut(key, -1);
    UE_LOGI("wire_sync: CLIENT its cut of wire %s asked of the host", key.c_str());
    return sg::Verdict::Cancel;
}

// ---- the circuit ----

sg::Verdict OnPassPre(const sg::Call& c) {
    if (g_applying || !IsClient()) return sg::Verdict::Run;
    ++g_refused;
    return sg::Verdict::Cancel;
}

// A part is on while its circuit passed it within kOnForMs or within the last kOnForFrames host frames: a host frame that
// stalls past kOnForMs (a save, a load) is not a power lost, which would blink every lit part off and on for the clients.
constexpr uint64_t kOnForFrames = 4;
uint64_t g_frame = 0;   // HOST: the lane's ticks
struct Lit { uint64_t last; bool sent; uint64_t lastFrame; };
std::unordered_map<uint32_t, Lit> g_lit;   // HOST: the parts that show, by eid

sg::Verdict OnPartPre(const sg::Call& c) {
    if (g_applying || !IsClient() || !IsPart(c.object)) return sg::Verdict::Run;
    ++g_refused;
    return sg::Verdict::Cancel;
}
void OnPartPost(const sg::Call& c) {
    if (!IsHost() || !IsPart(c.object) || ShowOf(c.object) == Show::None) return;
    if (const uint32_t eid = EidOf(c.object)) {
        Lit& l = g_lit[eid];
        const uint64_t now = ::GetTickCount64();
        l.last = now;
        l.lastFrame = g_frame;
    }
}

// A teleport beam's `tp` moves what stands in it, the host's alone: a client's copy (its look replayed) moves nothing,
// and the host's beam moving another player's body there is that player's teleport, ordered to its machine.
sg::Verdict OnTpPre(const sg::Call&) { return IsClient() ? sg::Verdict::Cancel : sg::Verdict::Run; }
uint64_t g_tpAt[N::kMaxPeers] = {};
uint32_t g_tpSent = 0;
sg::Verdict OnTeleportPre(const sg::Call& c) {
    if (!IsHost() || !c.callerObject || !R::NameEquals(R::NameOf(R::ClassOf(c.callerObject)), L"prop_wireComponent_tpBeam_C"))
        return sg::Verdict::Run;
    const uint8_t slot = coop::players::Registry::Get().PeerIdOfActor(c.object);
    if (slot == 0 || slot >= N::kMaxPeers) return sg::Verdict::Run;   // the host's own player, or no player's
    const int32_t ot = R::FindPropertyOffset(c.function, L"newTransform");
    const float* const xf = ot >= 0 ? reinterpret_cast<const float*>(sg::OutParamPtr(c, ot)) : nullptr;
    if (!xf) return sg::Verdict::Cancel;
    // FTransform: its rotation's quaternion (x, y, z, w), then its translation.
    const float qx = xf[0], qy = xf[1], qz = xf[2], qw = xf[3];
    const float yaw = std::atan2(2.f * (qw * qz + qx * qy), 1.f - 2.f * (qy * qy + qz * qz)) * 57.2957795f;
    const uint64_t now = ::GetTickCount64();
    if (g_tpAt[slot] && now < g_tpAt[slot] + 1000) return sg::Verdict::Cancel;   // a beam passes each frame: one order
    g_tpAt[slot] = now;
    const ue_wrap::FVector to{xf[4], xf[5], xf[6]};
    if (coop::teleport_client::OrderToPose(*g_session, slot, to, ue_wrap::FRotator{0.f, yaw, 0.f}) && ++g_tpSent <= 6)
        UE_LOGI("wire_sync: HOST a teleport beam moved slot %u -- ordered to (%.0f, %.0f, %.0f), yaw %.0f (scale %.2f %.2f %.2f)",
                slot, to.X, to.Y, to.Z, yaw, xf[8], xf[9], xf[10]);
    return sg::Verdict::Cancel;
}

void RunPass(void* wire) {
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(wire), L"pass"));
    if (f.valid()) ue_wrap::Call(wire, f);
}
void RunPart(void* part) {
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(part), L"wirePass"));
    if (!f.valid()) return;
    f.Set<void*>(L"wire", nullptr);
    ue_wrap::Call(part, f);
}

// The target a spark's aim or `rmbac` names, as a pulse.
bool PulseFor(void* target, uint8_t mode, N::WirePulsePayload& p) {
    p = N::WirePulsePayload{};
    p.mode = mode;
    if (IsWire(target)) {
        const std::string k = KeyOf(target);
        if (k.empty()) return false;
        CopyKey(p.key, k);
        if (mode == N::kWirePulsePart) p.mode = N::kWirePulseWire;
        return true;
    }
    if (!IsPart(target)) return false;
    p.eid = EidOf(target);
    if (mode == N::kWirePulseWire) p.mode = N::kWirePulsePart;
    return p.eid != 0;
}

void* g_holdTarget = nullptr;   // CLIENT: the wire or part its held spark is on
uint64_t g_holdSent = 0;

bool OwnSpark(void* o) { return o && o == coop::hand_item::LocalHandActor(); }

sg::Verdict OnSparkLmbPre(const sg::Call& c) {
    if (!IsClient() || !OwnSpark(c.object)) return sg::Verdict::Run;
    HR::Hit h{};
    N::WirePulsePayload p{};
    if (HR::ReadField(coop::players::Registry::Get().Local(), L"hitresult", &h) && h.blocking &&
        PulseFor(h.actor, N::kWirePulseWire, p))
        g_session->SendReliable(N::ReliableKind::WirePulse, &p, sizeof(p));
    return sg::Verdict::Run;
}
void OnSparkRmbPost(const sg::Call& c) {
    if (!IsClient() || !OwnSpark(c.object)) return;
    void** t = Field<void*>(c.object, L"rmbac");
    N::WirePulsePayload p{};
    if (!t || !PulseFor(*t, N::kWirePulseHold, p)) return;
    g_holdTarget = *t;
    g_holdSent = ::GetTickCount64();
    g_session->SendReliable(N::ReliableKind::WirePulse, &p, sizeof(p));
}
void LetGo() {
    if (!g_holdTarget) return;
    g_holdTarget = nullptr;
    N::WirePulsePayload p{};
    p.mode = N::kWirePulseLetGo;
    g_session->SendReliable(N::ReliableKind::WirePulse, &p, sizeof(p));
}
void OnSparkUpPost(const sg::Call& c) {
    if (IsClient() && OwnSpark(c.object)) LetGo();
}

sg::Verdict OnButtonPre(const sg::Call& c) {
    if (g_applying || !IsClient()) return sg::Verdict::Run;
    const int32_t off = R::FindParamOffset(c.function, L"action");
    if (off < 0 || c.locals[off] != 4) return sg::Verdict::Run;
    N::WirePulsePayload p{};
    p.mode = N::kWirePulseButton;
    p.eid = EidOf(c.object);
    if (p.eid) g_session->SendReliable(N::ReliableKind::WirePulse, &p, sizeof(p));
    return sg::Verdict::Cancel;
}

struct Hold { N::WirePulsePayload p; uint64_t until; };
Hold g_hold[N::kMaxPeers] = {};   // HOST

bool RunPulse(const N::WirePulsePayload& p) {
    char k[N::kWireKeyChars];
    std::memcpy(k, p.key, sizeof(k));
    k[sizeof(k) - 1] = 0;
    if (k[0]) {
        void* const w = FindWire(k);
        if (!w) return false;
        RunPass(w);
        return true;
    }
    void* const a = EL::LiveActorOfType(p.eid, EL::ElementType::Prop);
    if (!IsPart(a)) return false;
    RunPart(a);
    return true;
}

// ---- a client's parts ----

struct Shown { Show show; };
std::unordered_map<uint32_t, Shown> g_on;   // CLIENT: the parts the host says are on

void Effects(void* part, Show s, bool on) {
    const wchar_t* comps[2] = {L"particlesystem", s == Show::Jet ? L"rozbeam_loop" : L"underwaterloop"};
    if (on && s == Show::Turbine) {
        const bool* uw = Field<bool>(part, L"underwater");
        if (uw && !*uw) return;
    }
    for (const wchar_t* name : comps) {
        void** c = Field<void*>(part, name);
        if (!c || !*c || !R::IsLive(*c)) continue;
        ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(*c), on ? L"Activate" : L"Deactivate"));
        if (!f.valid()) continue;
        if (on) f.Set<bool>(L"bReset", false);
        ue_wrap::Call(*c, f);
    }
}

}  // namespace

void Install(N::Session* session) {
    g_session = session;
    if (g_watched) return;
    g_watched = true;
    static const Row kRows[] = {
        {&kRowPass, 0x57495231, &OnPassPre, nullptr},          {&kRowPart, 0x57495232, &OnPartPre, &OnPartPost},
        {&kRowTp, 0x57495233, &OnTpPre, nullptr},              {&kRowSparkL, 0x57495234, &OnSparkLmbPre, nullptr},
        {&kRowSparkR, 0x57495235, nullptr, &OnSparkRmbPost},   {&kRowSparkUp, 0x57495236, nullptr, &OnSparkUpPost},
        {&kRowButton, 0x57495237, &OnButtonPre, nullptr},      {&kRowAttachA, 0x57495238, &OnAttachAPre, nullptr},
        {&kRowAttachB, 0x57495239, &OnAttachBPre, &OnAttachBPost}, {&kRowCut, 0x5749523A, &OnCutPre, nullptr},
        {&kRowTeleport, 0x5749523B, &OnTeleportPre, nullptr}};   // 'WIR1'..
    for (const Row& r : kRows)
        if (!sg::WatchName(*r.row, r.tag, r.pre, r.post)) UE_LOGE("wire_sync: a watch on a wire's verbs was refused");
}

void Tick() {
    ++g_frame;
    if (g_watched && !g_settled) {
        sg::ResolvePendingNames();
        static const struct { const ue_wrap::facts::Function* row; int tag; } kRows[] = {
            {&kRowPass, 0x57495231}, {&kRowPart, 0x57495232}, {&kRowTp, 0x57495233}, {&kRowSparkL, 0x57495234},
            {&kRowSparkR, 0x57495235}, {&kRowSparkUp, 0x57495236}, {&kRowButton, 0x57495237}, {&kRowAttachA, 0x57495238},
            {&kRowAttachB, 0x57495239}, {&kRowCut, 0x5749523A}};
        bool settled = true, live = true;
        for (const auto& r : kRows) {
            settled = settled && sg::NameWatchSettled(*r.row, r.tag);
            live = live && sg::NameWatchLive(*r.row, r.tag);
        }
        if (settled) {
            g_settled = true;
            if (live) UE_LOGI("wire_sync: the watches on the wires, their circuit and their parts are live");
            else UE_LOGE("wire_sync: a wire watch is not live -- wires and circuits stay each machine's own");
        }
    }
    const uint64_t now = ::GetTickCount64();
    if (IsClient()) {
        for (size_t i = 0; i < g_pending.size();) {
            if (!R::IsLive(g_pending[i].wire)) { g_pending.erase(g_pending.begin() + static_cast<ptrdiff_t>(i)); continue; }
            if (now > g_pending[i].at + kPendingMs) {
                UE_LOGW("wire_sync: CLIENT its wire %u got no copy from the host -- taken down", g_pending[i].nonce);
                Destroy(g_pending[i].wire);
                g_pending.erase(g_pending.begin() + static_cast<ptrdiff_t>(i));
                continue;
            }
            ++i;
        }
        if (g_holdTarget) {
            void* const hand = coop::hand_item::LocalHandActor();
            if (!hand || !R::IsLive(g_holdTarget) || !R::NameEquals(R::NameOf(R::ClassOf(hand)), L"prop_wireSpark_C")) LetGo();
            else if (now > g_holdSent + 1000) {
                N::WirePulsePayload p{};
                if (PulseFor(g_holdTarget, N::kWirePulseHold, p)) g_session->SendReliable(N::ReliableKind::WirePulse, &p, sizeof(p));
                g_holdSent = now;
            }
        }
        g_applying = true;
        for (const auto& [eid, s] : g_on) {
            if (s.show != Show::Replay) continue;
            void* const a = EL::LiveActorOfType(eid, EL::ElementType::Prop);
            if (IsPart(a)) RunPart(a);
        }
        g_applying = false;
        return;
    }
    if (!IsHost()) return;
    for (int j = 1; j < static_cast<int>(N::kMaxPeers); ++j) {
        const bool ready = g_session->IsSlotWorldReady(j);
        if (ready && !g_ready[j]) {
            for (const std::string& k : g_cutKeys) SendCut(k, j);
            size_t sent = 0;
            for (const Born& w : g_born)
                if (FindWire(w.key)) { SendBorn(w, 0xFF, 0, j); ++sent; }
            N::WirePowerPayload p{};
            for (const auto& [eid, l] : g_lit)
                if (l.sent && p.n < N::kWirePowerMax) { p.eid[p.n] = eid; p.on[p.n++] = 1; }
            if (p.n) g_session->SendReliableToSlot(j, N::ReliableKind::WirePower, &p, sizeof(p));
            UE_LOGI("wire_sync: HOST slot %d told %zu cuts, %zu wires and %u parts on", j, g_cutKeys.size(), sent, p.n);
        }
        g_ready[j] = ready;
    }
    for (int s = 1; s < static_cast<int>(N::kMaxPeers); ++s) {
        Hold& h = g_hold[s];
        if (!h.until) continue;
        if (now > h.until || !RunPulse(h.p)) h.until = 0;
    }
    static uint64_t s_next = 0;
    if (now < s_next) return;
    s_next = now + kPowerEveryMs;
    N::WirePowerPayload p{};
    for (auto it = g_lit.begin(); it != g_lit.end();) {
        const bool on = now < it->second.last + kOnForMs || g_frame <= it->second.lastFrame + kOnForFrames;
        if (on != it->second.sent) {
            if (p.n == N::kWirePowerMax) {
                g_session->SendReliable(N::ReliableKind::WirePower, &p, sizeof(p));
                p = N::WirePowerPayload{};
            }
            p.eid[p.n] = it->first;
            p.on[p.n++] = on ? 1 : 0;
            it->second.sent = on;
            if (on) ++g_partsOn;
        }
        if (!on && now > it->second.last + 10000) it = g_lit.erase(it);
        else ++it;
    }
    if (p.n) g_session->SendReliable(N::ReliableKind::WirePower, &p, sizeof(p));
}

void OnAsk(int senderSlot, const N::WireAskPayload& p) {
    if (!IsHost() || senderSlot <= 0 || senderSlot >= static_cast<int>(N::kMaxPeers)) return;
    void* const wire = MakeWire(p.a, p.b);
    if (!wire) {
        UE_LOGW("wire_sync: HOST slot %d's wire %u has an end not here, or its attach took it down -- refused", senderSlot,
                p.nonce);
        return;
    }
    HostRecord(wire, p.a, p.b, static_cast<uint8_t>(senderSlot), p.nonce);
}

void OnBorn(const N::WireBornPayload& in) {
    if (!IsClient()) return;
    char key[N::kWireKeyChars];
    std::memcpy(key, in.key, sizeof(key));
    key[sizeof(key) - 1] = 0;
    if (!key[0]) return;
    const uint8_t me = static_cast<uint8_t>(coop::players::Registry::Get().LocalPeerId());
    if (in.asker == me)
        for (size_t i = 0; i < g_pending.size(); ++i)
            if (g_pending[i].nonce == in.nonce) {
                void* const w = g_pending[i].wire;
                g_pending.erase(g_pending.begin() + static_cast<ptrdiff_t>(i));
                if (R::IsLive(w)) {
                    SetKey(w, key);
                    g_byKey[key] = w;
                    if (++g_made <= 8) UE_LOGI("wire_sync: CLIENT its wire %u is the host's %s", in.nonce, key);
                    return;
                }
                break;
            }
    if (FindWire(key)) {
        UE_LOGI("wire_sync: CLIENT wire %s is here already", key);
        return;
    }
    void* const w = MakeWire(in.a, in.b);
    if (!w) {
        UE_LOGW("wire_sync: CLIENT wire %s has an end not here -- not made", key);
        return;
    }
    SetKey(w, key);
    g_byKey[key] = w;
    if (++g_made <= 8) UE_LOGI("wire_sync: CLIENT wire %s made%s", key, in.join ? " (join)" : "");
}

void OnCut(int senderSlot, const N::WireCutPayload& in) {
    char key[N::kWireKeyChars];
    std::memcpy(key, in.key, sizeof(key));
    key[sizeof(key) - 1] = 0;
    if (!key[0]) return;
    if (IsHost()) {
        if (senderSlot <= 0) return;
        void* const w = FindWire(key);
        if (!w) return;
        Destroy(w);
        g_cutKeys.insert(key);
        SendCut(key, -1);
        if (++g_cuts <= 8) UE_LOGI("wire_sync: HOST slot %d cut wire %s", senderSlot, key);
        return;
    }
    if (!IsClient() || senderSlot != 0) return;
    if (void* const w = FindWire(key)) {
        Destroy(w);
        if (++g_cuts <= 8) UE_LOGI("wire_sync: CLIENT wire %s cut, as the host's", key);
    }
}

void OnPulse(int senderSlot, const N::WirePulsePayload& p) {
    if (!IsHost() || senderSlot <= 0 || senderSlot >= static_cast<int>(N::kMaxPeers)) return;
    Hold& h = g_hold[senderSlot];
    switch (p.mode) {
    case N::kWirePulseWire:
    case N::kWirePulsePart:
        if (RunPulse(p) && ++g_pulses <= 8) UE_LOGI("wire_sync: HOST slot %d's spark run", senderSlot);
        break;
    case N::kWirePulseHold:
        h.p = p;
        h.until = ::GetTickCount64() + kHoldForMs;
        if (++g_pulses <= 8) UE_LOGI("wire_sync: HOST slot %d's spark held", senderSlot);
        break;
    case N::kWirePulseLetGo:
        h.until = 0;
        break;
    case N::kWirePulseButton: {
        void* const b = EL::LiveActorOfType(p.eid, EL::ElementType::Prop);
        if (!b || !R::NameEquals(R::NameOf(R::ClassOf(b)), L"prop_wireComponent_button_C")) break;
        ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(b), L"actionOptionIndex"));
        if (f.valid() && f.Set<uint8_t>(L"action", 4) && ue_wrap::Call(b, f) && ++g_pulses <= 8)
            UE_LOGI("wire_sync: HOST slot %d's button press run", senderSlot);
        break;
    }
    default:
        break;
    }
}

void OnPower(const N::WirePowerPayload& p) {
    if (!IsClient()) return;
    for (int i = 0; i < p.n && i < N::kWirePowerMax; ++i) {
        void* const a = EL::LiveActorOfType(p.eid[i], EL::ElementType::Prop);
        const Show s = IsPart(a) ? ShowOf(a) : Show::None;
        if (p.on[i]) {
            g_on[p.eid[i]] = {s};
            if (s == Show::Jet || s == Show::Turbine) Effects(a, s, true);
            if (++g_partsOn <= 8) UE_LOGI("wire_sync: CLIENT part eid %u on", p.eid[i]);
        } else {
            g_on.erase(p.eid[i]);
            if (s == Show::Jet || s == Show::Turbine) Effects(a, s, false);
        }
    }
}

void OnDisconnect() {
    if (g_made || g_cuts || g_pulses || g_partsOn || g_refused)
        UE_LOGI("wire_sync: session end -- wires made %u, cuts %u, pulses %u, parts on %u, refused %u", g_made, g_cuts,
                g_pulses, g_partsOn, g_refused);
    g_made = g_cuts = g_pulses = g_partsOn = g_refused = 0;
    g_born.clear();
    g_cutKeys.clear();
    g_lit.clear();
    g_on.clear();
    g_pending.clear();
    g_capture.clear();
    g_byKey.clear();
    g_holdTarget = nullptr;
    for (bool& b : g_ready) b = false;
    for (Hold& h : g_hold) h = Hold{};
}

}  // namespace coop::wire_sync
