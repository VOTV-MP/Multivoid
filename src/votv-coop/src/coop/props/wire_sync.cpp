// coop/props/wire_sync.cpp -- see coop/props/wire_sync.h. The watches, the client's asks, and what each wire message does.
//
// 0.9.0n. prop_wire_C's playerHandUse_LMB spawns a wire_C and runs its attach_a on the player's aim; its
// playerHandRelease_LMB runs attach_b on the aim, or destroys the wire on no hit, and forgets the wire either way.
// attach_a and attach_b keep the hit actor and its root. On another wire's end they chain the two through `passtowire`
// and take that wire's actor on the far side as their own. Every action of a wire's menu destroys it, and so does the
// destruction of either end, which every peer sees of its own copy of that end. A save keeps a wire's class, place and key
// and neither of its ends, and the wire's own GetKey hands back none: a loaded wire is loose, a joiner's every one.

#include "coop/props/wire_sync.h"

#include "wire_sync_detail.h"

#include "coop/element/bind_wait.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/props/save_key.h"
#include "coop/requester_feedback/requester_feedback.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine_audio.h"
#include "ue_wrap/engine/hit_result.h"
#include "ue_wrap/engine/world_identity.h"
#include "ue_wrap/facts/function_row.h"

#include <cstdint>
#include <cstring>
#include <string>
#include <unordered_map>
#include <vector>

namespace coop::wire_sync {
namespace {

using namespace detail;
namespace BW = coop::element::bind_wait;
namespace HR = ue_wrap::hit_result;
namespace SG = ue_wrap::script_gate;

UE_FACT_FN(kRowAttachA, "wire_sync", L"wire_C", L"attach_a", Declared);
UE_FACT_FN(kRowAttachB, "wire_sync", L"wire_C", L"attach_b", Declared);
UE_FACT_FN(kRowCut, "wire_sync", L"wire_C", L"actionOptionIndex", Declared);

constexpr int kTag = 0x57495231;  // 'WIR1'
constexpr uint16_t kBornKind = static_cast<uint16_t>(N::ReliableKind::WireBorn);
constexpr size_t kMaxDrawing = 16;

bool g_watched = false;

// ---- the drawing ----

// A client's verb is refused where it enters and asked of the host, as MTA's server judges a client's change and sends
// the value back when it cancels (CGame.cpp:2715-2790, Packet_CustomData). A joiner's wires ride their own messages at
// its world-ready, where MTA puts an entity's state in its add packet (CEntityAddPacket.cpp:178): a wire is no prop the
// prop lanes carry.

// The first end of a wire being drawn, from its attach_a to its attach_b.
struct Drawing { ue_wrap::CachedObjRef wire; N::WireEnd a; bool named; };
std::vector<Drawing> g_drawing;
N::WireEnd g_endB{};  // HOST: the end attach_b names, for its post
bool g_namedB = false;

bool EndOfCall(const SG::Call& c, N::WireEnd& e) {
    const int32_t off = R::FindParamOffset(c.function, L"hit");
    HR::Hit h{};
    return off >= 0 && HR::Parse(c.locals + off, 0x88, &h) && h.blocking && EndOfHit(h.actor, h.component, h.location, e);
}

bool TakeDrawing(void* wire, Drawing& out) {
    for (size_t i = 0; i < g_drawing.size(); ++i)
        if (g_drawing[i].wire.Is(wire)) {
            out = g_drawing[i];
            g_drawing.erase(g_drawing.begin() + static_cast<ptrdiff_t>(i));
            return true;
        }
    return false;
}

// A world that is this machine's own: the host's, or one with no session. Its wires are kept for whoever joins it.
bool OwnsWorld() { return !g_session || !g_session->running() || g_session->role() == N::Role::Host; }

bool Watches(const SG::Call& c) { return !g_applying && (OwnsWorld() || IsClient()) && IsWire(c.object); }

SG::Verdict OnAttachAPre(const SG::Call& c) {
    if (!Watches(c)) return SG::Verdict::Run;
    Drawing d{};
    TakeDrawing(c.object, d);
    d = Drawing{};
    d.wire.Set(c.object);
    d.named = EndOfCall(c, d.a);
    if (g_drawing.size() >= kMaxDrawing) g_drawing.erase(g_drawing.begin());
    g_drawing.push_back(d);
    return SG::Verdict::Run;
}

// The draw's end. A client's wire is taken down before its second end attaches, and its two ends are asked of the host,
// whose WireBorn makes this machine's copy as every other's. The wire tool forgets its wire here either way.
// The game's refusal sound, for a drawing this machine itself takes down unasked.
void DenyHere() {
    void* const me = coop::players::Registry::Get().Local();
    void* const cue = me ? coop::requester_feedback::DenyCue() : nullptr;
    if (cue) ue_wrap::engine::PlaySound2D(me, cue, 1.f, 1.f, 0.f, true);
}

SG::Verdict OnAttachBPre(const SG::Call& c) {
    if (!Watches(c)) return SG::Verdict::Run;
    g_namedB = EndOfCall(c, g_endB);
    if (OwnsWorld()) return SG::Verdict::Run;
    Drawing d{};
    const bool named = TakeDrawing(c.object, d) && d.named && g_namedB;
    if (!named) {
        UE_LOGI("wire_sync: CLIENT a wire to something no other player can name -- taken down");
        DenyHere();
    } else if (!Red("ask")) {
        N::WireAskPayload p{};
        p.a = d.a;
        p.b = g_endB;
        if (g_session->SendReliable(N::ReliableKind::WireAsk, &p, sizeof(p))) ++g_counts.asked;
    }
    Destroy(c.object);
    return SG::Verdict::Cancel;
}

void OnAttachBPost(const SG::Call& c) {
    if (g_applying || !OwnsWorld()) return;
    Drawing d{};
    const bool had = TakeDrawing(c.object, d);
    if (!IsWire(c.object)) return;  // its own attach took it down
    if (!had || !d.named || !g_namedB) {
        UE_LOGI("wire_sync: HOST a wire to something no other player can name -- it stays the host's alone");
        return;
    }
    HostRecord(c.object, d.a, g_endB);
}

// Every action of a wire's menu destroys it. The host's own is sent; a client's is refused on its copy and asked.
SG::Verdict OnCutPre(const SG::Call& c) {
    if (!Watches(c)) return SG::Verdict::Run;
    const std::string key = coop::save_key::KeyOf(c.object);
    if (key.empty()) return SG::Verdict::Run;  // a wire no peer shares is this machine's own
    if (OwnsWorld()) {
        if (IsHost()) HostCut(key, -1);
        return SG::Verdict::Run;
    }
    if (Red("cut")) return SG::Verdict::Run;
    N::WireCutPayload p{};
    CopyKey(p.key, key);
    if (g_session->SendReliable(N::ReliableKind::WireCut, &p, sizeof(p))) ++g_counts.asked;
    return SG::Verdict::Cancel;
}

// ---- a client's copies ----

std::unordered_map<std::string, std::vector<N::WireBornPayload>> g_onWire;  // CLIENT: births whose end is a wire not here yet

void MakeBorn(const N::WireBornPayload& in);

void ReplayBorn(const uint8_t* bytes, size_t n, int /*senderSlot*/) {
    N::WireBornPayload p{};
    if (n != sizeof(p) || !IsClient()) return;
    std::memcpy(&p, bytes, sizeof(p));
    MakeBorn(p);
}

// A birth whose end has no actor here yet waits for it: a prop's or a piece's bind, or the birth of the wire it is on.
void HoldFor(const N::WireEnd& e, const N::WireBornPayload& in) {
    if (e.kind == N::kWireEndWire) {
        std::vector<N::WireBornPayload>& held = g_onWire[KeyText(e.key)];
        if (held.size() < kMaxDrawing) held.push_back(in);
    } else if (!BW::Hold(e.eid, kBornKind, /*senderSlot=*/0, &ReplayBorn, &in, sizeof(in), /*coalesce=*/false)) {
        BW::NoteNeverBound(kBornKind, e.eid);
    }
}

void MakeBorn(const N::WireBornPayload& in) {
    const std::string key = KeyText(in.key);
    if (WasCut(key)) return;  // cut while it waited
    for (const N::WireEnd* e : {&in.a, &in.b})
        if (!EndActor(*e)) return HoldFor(*e, in);
    if (void* const have = FindWire(key)) {
        if (RunsBetween(have, in.a, in.b)) return;
        // The loose copy a joiner's save load leaves: no save keeps a wire's ends.
        UE_LOGI("wire_sync: CLIENT wire %s here is not on the host's ends -- made again", key.c_str());
        Destroy(have);
    }
    void* const wire = MakeWire(in.a, in.b);
    if (!wire) {
        UE_LOGW("wire_sync: CLIENT wire %s -- its own attach took it down", key.c_str());
        return;
    }
    coop::save_key::SetKey(wire, key.c_str());
    NoteWire(key, wire);
    if (++g_counts.made <= 8) UE_LOGI("wire_sync: CLIENT wire %s made", key.c_str());
    const auto it = g_onWire.find(key);
    if (it == g_onWire.end()) return;
    const std::vector<N::WireBornPayload> chained = std::move(it->second);
    g_onWire.erase(it);
    for (const N::WireBornPayload& p : chained) MakeBorn(p);
}

// Everything here names the old world's actors, or its elements' ids.
void OnWorldChange() noexcept {
    g_drawing.clear();
    g_onWire.clear();
    ForgetBook();
}

}  // namespace

void Install(N::Session* session) {
    g_session = session;
    if (g_watched) return;
    g_watched = true;
    ue_wrap::world_identity::AddWorldChangeListener(&OnWorldChange);
    const bool ok = SG::WatchName(kRowAttachA, kTag, &OnAttachAPre, nullptr) &
                    SG::WatchName(kRowAttachB, kTag, &OnAttachBPre, &OnAttachBPost) &
                    SG::WatchName(kRowCut, kTag, &OnCutPre, nullptr);
    if (!ok) UE_LOGE("wire_sync: a watch on a wire's verbs was refused");
}

void Tick() {
    if (IsHost()) JudgeTick();
}

void OnAsk(int senderSlot, const N::WireAskPayload& p) {
    if (!IsHost() || senderSlot <= 0 || senderSlot >= static_cast<int>(N::kMaxPeers)) return;
    const uint8_t slot = static_cast<uint8_t>(senderSlot);
    if (!EndValid(p.a) || !EndValid(p.b)) return RefuseAtDoor(slot, Why::BadField);
    QueueAsk(slot, p);
}

void OnBorn(int senderSlot, const N::WireBornPayload& in) {
    if (!IsClient() || senderSlot != 0 || KeyText(in.key).empty() || !EndValid(in.a) || !EndValid(in.b)) return;
    MakeBorn(in);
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
    NoteCut(key);
    g_onWire.erase(key);
    if (void* const wire = FindWire(key)) {
        Destroy(wire);
        if (++g_counts.cuts <= 8) UE_LOGI("wire_sync: CLIENT wire %s cut, as the host's", key.c_str());
    }
}

void SendJoinSnapshotForSlot(int slot) {
    if (!IsHost() || slot <= 0 || slot >= static_cast<int>(N::kMaxPeers) || Red("join")) return;
    TellJoiner(slot);
}

Counts Read() { return g_counts; }

void OnDisconnect() {
    const Counts& c = g_counts;
    if (c.made || c.cuts || c.asked || c.refused)
        UE_LOGI("wire_sync: session end -- wires made %u, cuts %u, asked %u, asks refused %u", c.made, c.cuts, c.asked,
                c.refused);
    g_counts = Counts{};
    g_drawing.clear();
    g_onWire.clear();
    ForgetWires();
}

}  // namespace coop::wire_sync
