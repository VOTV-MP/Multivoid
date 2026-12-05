// coop/props/wire_sync.cpp -- see coop/props/wire_sync.h. The watches, the client's asks, and the host's words.
//
// 0.9.0n. prop_wire_C's playerHandUse_LMB spawns a wire_C and runs its attach_a on the player's aim; its
// playerHandRelease_LMB runs attach_b on the aim, or destroys the wire on no hit, and forgets the wire either way.
// attach_a/attach_b keep the hit actor and its root (a wire's coll_a/coll_b when the hit is another wire's end, which
// chains the two through `passtowire`), and add the wire to a battery's `connected` or call the part's wireConnected.
// wire_C's `pass` runs once a frame (`passed`): it calls wirePass on actor_b, then `pass` on passtowire unless that
// wirePass set `passed` (a switch that is off does); every action of its menu destroys it, and so does either end's
// destruction. prop_wireSpark_C's LMB passes the aimed wire or calls the aimed part's wirePass, and its RMB keeps doing
// so each tick on `rmbac`; prop_wireComponent_button_C's action 4 passes its wire on its next tick;
// prop_wireComponent_switch_C's action 5 flips `active` and its sprite. The switch has no save record of its own, so a
// loaded copy starts at its class's default (on) and a joiner is sent the host's.

#include "coop/props/wire_sync.h"

#include "wire_sync_detail.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"  // the wire drill's red arms
#include "coop/element/element.h"
#include "coop/element/registry.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"
#include "coop/player/players_registry.h"
#include "coop/session/teleport_client.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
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

namespace coop::wire_sync::detail {

N::Session* g_session = nullptr;
bool g_applying = false;
Counts g_counts;

bool IsHost() { return g_session && g_session->running() && g_session->role() == N::Role::Host && g_session->connected(); }
bool IsClient() { return g_session && g_session->running() && g_session->role() == N::Role::Client && g_session->connected(); }

namespace CR = coop::config_registry::rows;
#define WIRE_RED(fn, row)                                               \
    bool fn() {                                                         \
        static const bool s = coop::config::ResolveFlag(CR::row);       \
        return s;                                                       \
    }
WIRE_RED(DrawAskOff, wire_draw_ask_off)
WIRE_RED(CutAskOff, wire_cut_ask_off)
WIRE_RED(SparkAskOff, wire_spark_ask_off)
WIRE_RED(ButtonAskOff, wire_button_ask_off)
WIRE_RED(SwitchAskOff, wire_switch_ask_off)
WIRE_RED(SwitchStateOff, wire_switch_state_off)
WIRE_RED(PowerOff, wire_power_off)
WIRE_RED(JoinOff, wire_join_off)
WIRE_RED(JudgeOff, wire_judge_off)
WIRE_RED(PartsReplayOff, wire_parts_replay_off)
WIRE_RED(TpOrderOff, wire_tp_order_off)
#undef WIRE_RED

}  // namespace coop::wire_sync::detail

namespace coop::wire_sync {
namespace {

using namespace detail;
namespace EL = coop::element;
namespace HR = ue_wrap::hit_result;
namespace sg = ue_wrap::script_gate;

UE_FACT_FN(kRowPass, "wire_sync", L"wire_C", L"pass", Declared);
UE_FACT_FN(kRowPart, "wire_sync", nullptr, L"wirePass", AnyClass);
UE_FACT_FN(kRowTp, "wire_sync", L"prop_wireComponent_tpBeam_C", L"tp", Declared);
UE_FACT_FN(kRowTeleport, "wire_sync", L"mainPlayer_C", L"teleportWObackrooms", Declared);
UE_FACT_FN(kRowSparkL, "wire_sync", L"prop_wireSpark_C", L"playerHandUse_LMB", Declared);
UE_FACT_FN(kRowSparkR, "wire_sync", L"prop_wireSpark_C", L"playerHandUse_RMB", Declared);
UE_FACT_FN(kRowSparkUp, "wire_sync", L"prop_wireSpark_C", L"playerHandRelease_RMB", Declared);
UE_FACT_FN(kRowButton, "wire_sync", L"prop_wireComponent_button_C", L"actionOptionIndex", Declared);
UE_FACT_FN(kRowSwitch, "wire_sync", L"prop_wireComponent_switch_C", L"actionOptionIndex", Declared);
UE_FACT_FN(kRowAttachA, "wire_sync", L"wire_C", L"attach_a", Declared);
UE_FACT_FN(kRowAttachB, "wire_sync", L"wire_C", L"attach_b", Declared);
UE_FACT_FN(kRowCut, "wire_sync", L"wire_C", L"actionOptionIndex", Declared);

struct Row { const ue_wrap::facts::Function* row; int tag; sg::PreFn pre; sg::PostFn post; };

constexpr size_t kMaxBorn = 4096;      // HOST: the wires made this session a joiner is told of, and the keys cut
constexpr size_t kMaxHeldBorn = 256;   // CLIENT: births held for an end not here yet
constexpr size_t kMaxHeldSwitch = 1024;

bool g_watched = false, g_settled = false;
uint64_t g_frame = 0;   // the lane's ticks

// The end a hit names.
bool EndOf(const HR::Hit& h, N::WireEnd& e) {
    e = N::WireEnd{};
    return h.blocking && EndOfHit(h.actor, h.component, h.location, e);
}

// ---- the host's wires and cuts this session, for a joiner ----

struct Born { std::string key; N::WireEnd a, b; };
std::vector<Born> g_born;                  // HOST
std::unordered_set<std::string> g_cutKeys;  // HOST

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

// ---- the drawing hooks ----

// A client's verb is refused where it enters and asked of the host, as MTA's server judges a client's change and sends
// the value back when it cancels (CGame.cpp:2715-2790, Packet_CustomData); the judge is the project's own
// (wire_sync_judge.cpp). A joiner's wires and switches ride their own messages at its world-ready, where MTA puts an
// entity's state in its add packet (CEntityAddPacket.cpp:178): a wire is no prop the prop lanes carry.

struct Capture { void* wire; N::WireEnd a; bool okA; };
std::vector<Capture> g_capture;
uint16_t g_nonce = 0;
N::WireEnd g_endB{};   // HOST: the end attach_b names, for its post
bool g_okB = false;

bool HitArg(const sg::Call& c, HR::Hit& h) {
    const int32_t off = R::FindParamOffset(c.function, L"hit");
    return off >= 0 && HR::Parse(c.locals + off, 0x88, &h);
}

bool TakeCapture(void* wire, Capture& out) {
    for (size_t i = 0; i < g_capture.size(); ++i)
        if (g_capture[i].wire == wire) {
            out = g_capture[i];
            g_capture.erase(g_capture.begin() + static_cast<ptrdiff_t>(i));
            return true;
        }
    return false;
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

// The draw's end. A client's wire is taken down before its second end attaches, and its two ends are asked of the host,
// whose WireBorn makes this machine's copy as every other's. The wire tool forgets its wire here either way.
sg::Verdict OnAttachBPre(const sg::Call& c) {
    g_okB = false;
    if (g_applying || !(IsHost() || IsClient()) || !IsWire(c.object)) return sg::Verdict::Run;
    HR::Hit h{};
    g_okB = HitArg(c, h) && EndOf(h, g_endB);
    if (IsHost()) return sg::Verdict::Run;
    Capture cap{};
    const bool okA = TakeCapture(c.object, cap) && cap.okA;
    if (okA && g_okB && !DrawAskOff()) {
        N::WireAskPayload p{};
        p.nonce = ++g_nonce;
        p.a = cap.a;
        p.b = g_endB;
        if (g_session->SendReliable(N::ReliableKind::WireAsk, &p, sizeof(p))) ++g_counts.asked;
        UE_LOGI("wire_sync: CLIENT its wire %u taken down and asked of the host", p.nonce);
    } else if (!okA || !g_okB) {
        UE_LOGI("wire_sync: CLIENT a wire to something no other player can name -- taken down");
    }
    Destroy(c.object);
    return sg::Verdict::Cancel;
}

void OnAttachBPost(const sg::Call& c) {
    if (g_applying || !IsHost() || !IsWire(c.object)) return;
    void* const wire = c.object;
    Capture cap{};
    const bool have = TakeCapture(wire, cap);
    if (!R::IsLive(wire)) return;
    if (!have || !cap.okA || !g_okB) {
        UE_LOGI("wire_sync: HOST a wire to something no other player can name -- taken down");
        Destroy(wire);
        return;
    }
    HostRecord(wire, cap.a, g_endB, 0xFF, 0);
}

// Every action of a wire's menu destroys it. The host's own is sent; a client's is refused on its copy and asked.
sg::Verdict OnCutPre(const sg::Call& c) {
    if (g_applying || !(IsHost() || IsClient()) || !IsWire(c.object)) return sg::Verdict::Run;
    const std::string key = KeyOf(c.object);
    if (IsHost()) {
        if (!key.empty()) HostCut(key, -1);
        return sg::Verdict::Run;
    }
    if (key.empty() || CutAskOff()) return sg::Verdict::Run;   // a wire no peer shares is the client's own
    N::WireCutPayload p{};
    CopyKey(p.key, key);
    if (g_session->SendReliable(N::ReliableKind::WireCut, &p, sizeof(p))) ++g_counts.asked;
    UE_LOGI("wire_sync: CLIENT its cut of wire %s refused here and asked of the host", key.c_str());
    return sg::Verdict::Cancel;
}

// ---- the circuit ----

sg::Verdict OnPassPre(const sg::Call&) {
    if (g_applying || !IsClient()) return sg::Verdict::Run;
    ++g_counts.passRefused;
    return sg::Verdict::Cancel;
}

sg::Verdict OnPartPre(const sg::Call& c) {
    if (g_applying || !IsClient() || !IsPart(c.object)) return sg::Verdict::Run;
    ++g_counts.passRefused;
    return sg::Verdict::Cancel;
}
void OnPartPost(const sg::Call& c) { NotePassed(c.object); }

// A teleport beam's `tp` moves what stands in it, the host's alone: a client's copy (its look replayed) moves nothing,
// and the host's beam moving another player's body there is that player's teleport, ordered to its machine.
sg::Verdict OnTpPre(const sg::Call&) { return IsClient() ? sg::Verdict::Cancel : sg::Verdict::Run; }
// A beam's trip ends nowhere the game says: its tp runs every frame a body stands in it, so a slot's orders are one a
// second, read from the clock at the call, the only thing that tells one trip from the next.
uint64_t g_tpAt[N::kMaxPeers] = {};
sg::Verdict OnTeleportPre(const sg::Call& c) {
    // A teleport beam, or a class that descends from one (the teleport orb).
    if (!IsHost() || !IsA(c.callerObject, L"prop_wireComponent_tpBeam_C")) return sg::Verdict::Run;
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
    ++g_counts.tpSeen;
    if (TpOrderOff()) return sg::Verdict::Cancel;
    const ue_wrap::FVector to{xf[4], xf[5], xf[6]};
    if (coop::teleport_client::OrderToPose(*g_session, slot, to, ue_wrap::FRotator{0.f, yaw, 0.f}) && ++g_counts.tpOrdered <= 6)
        UE_LOGI("wire_sync: HOST a teleport beam moved slot %u -- ordered to (%.0f, %.0f, %.0f), yaw %.0f", slot, to.X, to.Y,
                to.Z, yaw);
    return sg::Verdict::Cancel;
}

// The pulse a spark's aim or `rmbac` names.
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

bool Ask(const N::WirePulsePayload& p) {
    if (!g_session->SendReliable(N::ReliableKind::WirePulse, &p, sizeof(p))) return false;
    ++g_counts.asked;
    return true;
}

bool g_holding = false;   // CLIENT: its held spark's hold was asked

bool OwnSpark(void* o) { return o && o == coop::hand_item::LocalHandActor(); }

// A client's spark tool runs on its copy (its look and sound are the holder's); every pass it makes there is refused at
// the gates above, and its target is asked of the host instead.
sg::Verdict OnSparkLmbPre(const sg::Call& c) {
    if (!IsClient() || !OwnSpark(c.object) || SparkAskOff()) return sg::Verdict::Run;
    HR::Hit h{};
    N::WirePulsePayload p{};
    if (HR::ReadField(coop::players::Registry::Get().Local(), L"hitresult", &h) && h.blocking &&
        PulseFor(h.actor, N::kWirePulseWire, p))
        Ask(p);
    return sg::Verdict::Run;
}
void OnSparkRmbPost(const sg::Call& c) {
    if (!IsClient() || !OwnSpark(c.object) || SparkAskOff()) return;
    void** t = Field<void*>(c.object, L"rmbac");
    N::WirePulsePayload p{};
    if (t && PulseFor(*t, N::kWirePulseHold, p) && Ask(p)) g_holding = true;
}
void OnSparkUpPost(const sg::Call& c) {
    if (!IsClient() || !OwnSpark(c.object) || !g_holding) return;
    g_holding = false;
    N::WirePulsePayload p{};
    p.mode = N::kWirePulseLetGo;
    Ask(p);
}

uint8_t ActionOf(const sg::Call& c) {
    const int32_t off = R::FindParamOffset(c.function, L"action");
    return off >= 0 ? c.locals[off] : 0;
}

sg::Verdict OnButtonPre(const sg::Call& c) {
    if (g_applying || !IsClient() || ActionOf(c) != kButtonAction || ButtonAskOff()) return sg::Verdict::Run;
    N::WirePulsePayload p{};
    p.mode = N::kWirePulseButton;
    p.eid = EidOf(c.object);
    if (p.eid) Ask(p);
    return sg::Verdict::Cancel;
}

// ---- the switch ----

std::unordered_map<uint32_t, bool> g_askedSwitch;    // CLIENT: the state a flip asked and not answered yet would leave
std::unordered_map<uint32_t, bool> g_heldSwitch;     // CLIENT: the host's state for a copy not bound yet

sg::Verdict OnSwitchPre(const sg::Call& c) {
    if (g_applying || !IsClient() || ActionOf(c) != kSwitchAction || SwitchAskOff()) return sg::Verdict::Run;
    bool cur = false;
    const uint32_t eid = EidOf(c.object);
    if (!eid || !SwitchActive(c.object, cur)) return sg::Verdict::Cancel;
    const auto it = g_askedSwitch.find(eid);
    N::WirePulsePayload p{};
    p.mode = N::kWirePulseSwitch;
    p.eid = eid;
    p.on = (it != g_askedSwitch.end() ? it->second : cur) ? 0 : 1;
    if (Ask(p)) g_askedSwitch[eid] = p.on != 0;
    UE_LOGI("wire_sync: CLIENT its flip of switch eid %u to %s refused here and asked of the host", eid, p.on ? "on" : "off");
    return sg::Verdict::Cancel;
}

// HOST: the switch's own flip ended (a host player's press, or a client's the judge ran): every peer is told.
void OnSwitchPost(const sg::Call& c) {
    if (!IsHost() || ActionOf(c) != kSwitchAction || SwitchStateOff()) return;
    bool on = false;
    if (!SendSwitch(c.object, -1)) return;
    if (++g_counts.flips <= 8 && SwitchActive(c.object, on))
        UE_LOGI("wire_sync: HOST switch eid %u flipped %s -- sent", EidOf(c.object), on ? "on" : "off");
}

// CLIENT: the host's state on this copy, by the switch's own flip. False when the copy is not here.
bool TakeSwitch(uint32_t eid, bool on) {
    void* const sw = EL::LiveActorOfType(static_cast<EL::ElementId>(eid), EL::ElementType::Prop);
    bool cur = false;
    if (!IsA(sw, kSwitchClass) || !SwitchActive(sw, cur)) return false;
    g_askedSwitch.erase(eid);
    if (cur != on) {
        ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(sw), L"actionOptionIndex"));
        g_applying = true;
        if (f.valid() && f.Set<uint8_t>(L"action", kSwitchAction)) ue_wrap::Call(sw, f);
        g_applying = false;
    }
    ++g_counts.flips;
    return true;
}

// ---- a client's births held for an end not here yet ----

std::vector<N::WireBornPayload> g_heldBorn;

enum class Made : uint8_t { Ok, Here, NoEnd, Down };
Made MakeBorn(const N::WireBornPayload& in) {
    const std::string key = KeyText(in.key);
    void* const ea = EndActor(in.a);
    void* const eb = EndActor(in.b);
    if (void* const have = FindWire(key)) {
        void** const aa = Field<void*>(have, L"actor_a");
        void** const ab = Field<void*>(have, L"actor_b");
        if (aa && ab && *aa == ea && *ab == eb && ea && eb) return Made::Here;
        // A copy under the key whose ends are not this world's copies of the host's (a joiner's save held the wire but
        // not the props it ends on): taken down, and made again from the host's word.
        UE_LOGI("wire_sync: CLIENT wire %s here is not on the host's ends -- made again", key.c_str());
        Destroy(have);
        ForgetWires();
    }
    if (!ea || !eb) return Made::NoEnd;
    void* const w = MakeWire(in.a, in.b);
    if (!w) return Made::Down;
    SetKey(w, key.c_str());
    NoteWire(key, w);
    if (++g_counts.made <= 8) UE_LOGI("wire_sync: CLIENT wire %s made%s", key.c_str(), in.join ? " (join)" : "");
    return Made::Ok;
}

void RetryHeldBorn() {
    for (size_t i = 0; i < g_heldBorn.size();) {
        if (MakeBorn(g_heldBorn[i]) == Made::NoEnd) ++i;
        else g_heldBorn.erase(g_heldBorn.begin() + static_cast<ptrdiff_t>(i));
    }
}

}  // namespace

// ---- the host's words ----

namespace detail {

void HostRecord(void* wire, const N::WireEnd& a, const N::WireEnd& b, uint8_t asker, uint16_t nonce) {
    const std::string key = AssignKey(wire);
    if (key.empty()) {
        UE_LOGW("wire_sync: HOST a wire with no key -- it stays the host's alone");
        return;
    }
    g_cutKeys.erase(key);
    if (g_born.size() < kMaxBorn) g_born.push_back({key, a, b});
    NoteWire(key, wire);
    SendBorn({key, a, b}, asker, nonce, -1);
    if (++g_counts.made <= 8) UE_LOGI("wire_sync: HOST wire %s made%s -- sent", key.c_str(), asker == 0xFF ? "" : " for a client");
}

void HostCut(const std::string& key, int slot) {
    N::WireCutPayload p{};
    CopyKey(p.key, key);
    if (slot >= 0) {
        g_session->SendReliableToSlot(slot, N::ReliableKind::WireCut, &p, sizeof(p));
        return;
    }
    for (size_t i = 0; i < g_born.size(); ++i)
        if (g_born[i].key == key) {
            g_born.erase(g_born.begin() + static_cast<ptrdiff_t>(i));
            break;
        }
    if (g_cutKeys.size() < kMaxBorn) g_cutKeys.insert(key);
    g_session->SendReliable(N::ReliableKind::WireCut, &p, sizeof(p));
    if (++g_counts.cuts <= 8) UE_LOGI("wire_sync: HOST wire %s cut -- sent", key.c_str());
}

bool SendSwitch(void* sw, int slot) {
    bool on = false;
    N::PropSwitchPayload p{};
    p.eid = EidOf(sw);
    if (!p.eid || !SwitchActive(sw, on)) return false;
    p.on = on ? 1 : 0;
    return slot >= 0 ? g_session->SendReliableToSlot(slot, N::ReliableKind::WireSwitchState, &p, sizeof(p))
                     : g_session->SendReliable(N::ReliableKind::WireSwitchState, &p, sizeof(p));
}

void RunPart(void* part) {
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(part), L"wirePass"));
    if (!f.valid()) return;
    f.Set<void*>(L"wire", nullptr);
    ue_wrap::Call(part, f);
}

void RunPass(void* wire) {
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(wire), L"pass"));
    if (f.valid()) ue_wrap::Call(wire, f);
}

void* PulseTarget(const N::WirePulsePayload& p) {
    const std::string k = KeyText(p.key);
    if (!k.empty()) return FindWire(k);
    void* const a = EL::LiveActorOfType(static_cast<EL::ElementId>(p.eid), EL::ElementType::Prop);
    return IsPart(a) ? a : nullptr;
}

}  // namespace detail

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
        {&kRowSwitch, 0x5749523C, &OnSwitchPre, &OnSwitchPost},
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
            {&kRowAttachB, 0x57495239}, {&kRowCut, 0x5749523A}, {&kRowSwitch, 0x5749523C},
            {&kRowTeleport, 0x5749523B}};
        bool settled = true, live = true;
        for (const auto& r : kRows) {
            settled = settled && sg::NameWatchSettled(*r.row, r.tag);
            live = live && sg::NameWatchLive(*r.row, r.tag);
        }
        if (settled) {
            g_settled = true;
            if (live) UE_LOGI("wire_sync: the watches on the wires, their circuit, their parts and switches are live");
            else UE_LOGE("wire_sync: a wire watch is not live -- wires and circuits stay each machine's own");
        }
    }
    if (IsHost()) JudgeTick();
    PowerTick(g_frame);
}

void OnAsk(int senderSlot, const N::WireAskPayload& p) {
    if (!IsHost() || senderSlot <= 0 || senderSlot >= static_cast<int>(N::kMaxPeers)) return;
    const uint8_t slot = static_cast<uint8_t>(senderSlot);
    if (p._pad[0] || p._pad[1] || !EndValid(p.a) || !EndValid(p.b)) return RefuseAtDoor(slot, Why::BadField);
    QueueAsk(slot, p);
}

void OnBorn(int senderSlot, const N::WireBornPayload& in) {
    if (!IsClient() || senderSlot != 0) return;
    if ((in.asker != 0xFF && in.asker >= N::kMaxPeers) || in.join > 1 || KeyText(in.key).empty() || !EndValid(in.a) ||
        !EndValid(in.b))
        return;
    const Made m = MakeBorn(in);
    if (m == Made::Here) UE_LOGI("wire_sync: CLIENT wire %s is here already", KeyText(in.key).c_str());
    else if (m == Made::Down) UE_LOGW("wire_sync: CLIENT wire %s -- its own attach took it down", KeyText(in.key).c_str());
    else if (m == Made::NoEnd) {
        if (g_heldBorn.size() >= kMaxHeldBorn) g_heldBorn.erase(g_heldBorn.begin());
        g_heldBorn.push_back(in);
        UE_LOGI("wire_sync: CLIENT wire %s waits for an end not here yet", KeyText(in.key).c_str());
    }
}

void OnCut(int senderSlot, const N::WireCutPayload& in) {
    const std::string key = KeyText(in.key);
    if (IsHost()) {
        if (senderSlot <= 0 || senderSlot >= static_cast<int>(N::kMaxPeers)) return;
        if (key.empty()) return RefuseAtDoor(static_cast<uint8_t>(senderSlot), Why::BadField);
        QueueCut(static_cast<uint8_t>(senderSlot), in);
        return;
    }
    if (!IsClient() || senderSlot != 0 || key.empty()) return;
    for (size_t i = 0; i < g_heldBorn.size(); ++i)
        if (KeyText(g_heldBorn[i].key) == key) {
            g_heldBorn.erase(g_heldBorn.begin() + static_cast<ptrdiff_t>(i));
            break;
        }
    if (void* const w = FindWire(key)) {
        Destroy(w);
        if (++g_counts.cuts <= 8) UE_LOGI("wire_sync: CLIENT wire %s cut, as the host's", key.c_str());
    }
}

void OnPulse(int senderSlot, const N::WirePulsePayload& p) {
    if (!IsHost() || senderSlot <= 0 || senderSlot >= static_cast<int>(N::kMaxPeers)) return;
    const uint8_t slot = static_cast<uint8_t>(senderSlot);
    if (p.mode > N::kWirePulseLast || p.on > 1 || p._pad[0] || p._pad[1] || (p.mode != N::kWirePulseSwitch && p.on))
        return RefuseAtDoor(slot, Why::BadField);
    QueuePulse(slot, p);
}

void OnPower(int senderSlot, const N::WirePowerPayload& p) {
    if (!IsClient() || senderSlot != 0 || p.n > N::kWirePowerMax) return;
    for (int i = 0; i < p.n; ++i)
        if (p.on[i] > 1) return;
    OnPowerMsg(p);
}

void OnSwitchState(int senderSlot, const N::PropSwitchPayload& p) {
    if (!IsClient() || senderSlot != 0 || p.on > 1 || p.head || p.level || p.pad || !p.eid) return;
    if (TakeSwitch(p.eid, p.on != 0)) {
        g_heldSwitch.erase(p.eid);
        return;
    }
    if (g_heldSwitch.size() >= kMaxHeldSwitch && !g_heldSwitch.count(p.eid)) return;   // a world holds far fewer switches
    g_heldSwitch[p.eid] = p.on != 0;
}

void SendJoinSnapshotForSlot(int slot) {
    if (!IsHost() || slot <= 0 || slot >= static_cast<int>(N::kMaxPeers)) return;
    if (JoinOff()) {
        UE_LOGI("wire_sync: HOST wire_join_off -- joining slot %d is told no wire, part or switch", slot);
        return;
    }
    for (const std::string& k : g_cutKeys) HostCut(k, slot);
    size_t sent = 0, switches = 0;
    for (const Born& w : g_born)
        if (FindWire(w.key)) {
            SendBorn(w, 0xFF, 0, slot);
            ++sent;
        }
    SendPowerTo(slot);
    // The switches' walk is the join's, once per joiner: nothing in a save holds `active`, so a joiner's copies start on.
    for (void* sw : R::FindObjectsByClass(kSwitchClass))
        if (sw && R::IsLive(sw) && !R::NameStartsWith(R::NameOf(sw), L"Default__") && SendSwitch(sw, slot)) ++switches;
    UE_LOGI("wire_sync: HOST joining slot %d told %zu cuts, %zu wires and %zu switches", slot, g_cutKeys.size(), sent,
            switches);
}

void OnBound(uint32_t eid, void* actor) {
    if (!IsClient() || !actor) return;
    if (const auto it = g_heldSwitch.find(eid); it != g_heldSwitch.end() && TakeSwitch(eid, it->second))
        g_heldSwitch.erase(it);
    PowerOnBound(eid, actor);
    if (!g_heldBorn.empty()) RetryHeldBorn();
}

Counts Read() {
    Counts c = g_counts;
    c.held = static_cast<uint32_t>(g_heldBorn.size() + g_heldSwitch.size());
    c.ticks = g_frame;
    if (IsHost()) c.queued = Queued();
    return c;
}

bool PartShown(uint32_t eid) { return PowerShown(eid); }

const char* WhyName(Why w) {
    switch (w) {
    case Why::Dead:       return "the sender is dead";
    case Why::QueueFull:  return "the sender's queue is full";
    case Why::BadField:   return "a field is out of its range";
    case Why::NoEnd:      return "a wire's end names nothing here";
    case Why::NoWire:     return "no wire answers to the key";
    case Why::NoTarget:   return "no wire or part answers to the ask";
    case Why::WrongKind:  return "the target is not the kind the ask names";
    case Why::OutOfReach: return "the target is out of the sender's reach";
    case Why::NoPlace:    return "the target's place does not read, so its reach cannot be measured";
    case Why::NoSpark:    return "the sender's hand holds no spark";
    case Why::NotMade:    return "the wire's own attach took it down";
    case Why::NotRun:     return "the switch's own body left it as it was";
    case Why::Count:      break;
    }
    return "?";
}

bool SwitchActive(void* sw, bool& on) {
    int32_t off = -1;
    uint8_t mask = 0;
    if (!sw || !R::IsLive(sw) || !R::FindBoolProperty(R::ClassOf(sw), L"active", off, mask) || off < 0) return false;
    on = (*(static_cast<uint8_t*>(sw) + off) & mask) != 0;
    return true;
}

void OnDisconnect() {
    const Counts& c = g_counts;
    int most = 0;   // the reason most of this session's refusals gave
    for (int w = 1; w < static_cast<int>(Why::Count); ++w)
        if (c.why[w] > c.why[most]) most = w;
    if (c.made || c.cuts || c.pulses || c.partsOn || c.passRefused || c.refused || c.flips)
        UE_LOGI("wire_sync: session end -- wires made %u, cuts %u, pulses %u, parts on %u, passes refused %u, asks refused %u "
                "(most: %s), switch flips %u", c.made, c.cuts, c.pulses, c.partsOn, c.passRefused, c.refused,
                c.refused ? WhyName(static_cast<Why>(most)) : "none", c.flips);
    g_counts = Counts{};
    g_born.clear();
    g_cutKeys.clear();
    PowerReset();
    g_capture.clear();
    g_heldBorn.clear();
    g_heldSwitch.clear();
    g_askedSwitch.clear();
    ForgetWires();
    for (uint64_t& t : g_tpAt) t = 0;
    g_holding = false;
}

}  // namespace coop::wire_sync
