// coop/building/building_laid_ask.cpp -- see coop/building/building_laid_ask.h. The wire, the seams and the client's side; the
// host's judge is building_laid_judge.cpp.
//
// 0.9.0n. prop_rug_C::placeFromHand spawns the rug class at its spawnLoc component when the holder's hitResult blocks and ends
// the held rug (prop_rug_c_C's override calls it). prop_candle_C's, prop_faucet_C's and prop_stickers_C's playerHandUse_LMB
// spawn candle_C, faucet_C (above water) and sticker_C at the holder's hit; the candle and the faucet kit end themselves, the
// sticker sheet is kept. A laid rug's, faucet's and sticker's action 7 takes it up (a rug's item spawned into the hand, a
// faucet's kit and its hose's coil, a sticker peeled off); a candle's and a string of lights' every action does. MTA's
// server judges a client's change and sends the value back when it refuses
// (reference/mtasa-blue/Server/mods/deathmatch/logic/CGame.cpp:2715-2790); the judge is the project's own, as
// coop/props/prop_switch_sync. The grant is two-phase, as coop/props/butter_churn_sync's pour.

#include "coop/building/building_laid_ask.h"

#include "building_laid_ask_detail.h"

#include "coop/building/building_lifecycle.h"
#include "coop/building/building_state.h"
#include "coop/building/building_watch.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/element/element.h"
#include "coop/element/registry.h"
#include "coop/items/save_record_wire.h"
#include "coop/net/blob_chunks.h"
#include "coop/net/net_clock.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"
#include "coop/player/players_registry.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/hit_result.h"
#include "ue_wrap/facts/function_row.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <cwchar>
#include <string>
#include <vector>

namespace coop::building_laid_ask {
namespace detail {

namespace N  = coop::net;
namespace W  = coop::save_record_wire;
namespace R  = ue_wrap::reflection;
namespace SG = ue_wrap::script_gate;
namespace BL = coop::building_laid;
namespace E  = ue_wrap::engine;

namespace {

Counts g_counts;

bool Finite(float f) { return std::isfinite(f); }

}  // namespace

Counts& Mutable() { return g_counts; }

bool AskOff() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::building_laid_ask_off);
    return s;
}
bool CommitOff() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::building_laid_commit_off);
    return s;
}
bool GrantOff() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::building_laid_grant_off);
    return s;
}
bool ReachOff() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::building_laid_reach_off);
    return s;
}

const char* WhyName(Why w) {
    switch (w) {
    case Why::Dead:        return "the sender is dead";
    case Why::QueueFull:   return "the sender's queue is full";
    case Why::OutOfReach:  return "the place or the piece is out of the sender's reach";
    case Why::NoTarget:    return "the piece's place does not read, so its reach cannot be measured";
    case Why::NoPiece:     return "no live piece answers to the element id";
    case Why::NotLaid:     return "the piece is not of the kind asked";
    case Why::NoGrant:     return "a done the host did not grant";
    case Why::BadRecord:   return "the laid piece's record is not the kind's, or lies away from the granted place";
    case Why::NotLaidHere: return "the host could not lay the piece from the record";
    case Why::NotHeld:     return "the sender's hand holds no spool of lights, or no string is being laid for it";
    }
    return "?";
}

bool ClassOfKind(const std::wstring& cls, BL::Kind kind) { return kind != BL::Kind::None && BL::KindOfName(cls) == kind; }

bool Encode(const Message& m, std::vector<uint8_t>& out) {
    out.clear();
    W::AppU8(out, static_cast<uint8_t>(m.op));
    W::AppU32(out, m.seq);
    W::AppU8(out, static_cast<uint8_t>(m.act));
    W::AppU8(out, static_cast<uint8_t>(m.kind));
    if (m.op == Op::Ask) {
        if (m.act != Act::Take) {
            W::AppF32(out, m.place.X);
            W::AppF32(out, m.place.Y);
            W::AppF32(out, m.place.Z);
        } else {
            W::AppU32(out, m.eid);
        }
        return true;
    }
    if (m.act == Act::Put) {
        W::AppU8(out, m.laid ? 1 : 0);
        if (m.laid) W::SerSave(out, m.rec);
    }
    return true;
}

bool Decode(const std::vector<uint8_t>& b, Message& m, const char*& why) {
    size_t o = 0;
    uint8_t op = 0, act = 0, kind = 0;
    if (!W::RdU8(b, o, op) || !W::RdU32(b, o, m.seq) || !W::RdU8(b, o, act) || !W::RdU8(b, o, kind)) return why = "cut short", false;
    if (op < 1 || op > 2 || act < 1 || act > 4 || kind < 1 || kind > static_cast<uint8_t>(BL::Kind::Candle))
        return why = "an op, act or kind out of range", false;
    m.op = static_cast<Op>(op);
    m.act = static_cast<Act>(act);
    m.kind = static_cast<BL::Kind>(kind);
    if ((m.act == Act::Lay || m.act == Act::Finish) && m.kind != BL::Kind::Lights) return why = "a lay of no string of lights", false;
    if (m.op == Op::Ask) {
        if (m.act != Act::Take) {
            if (!W::RdF32(b, o, m.place.X) || !W::RdF32(b, o, m.place.Y) || !W::RdF32(b, o, m.place.Z)) return why = "cut short", false;
            for (float f : {m.place.X, m.place.Y, m.place.Z})
                if (!Finite(f) || std::fabs(f) > N::kMaxCoord) return why = "a place outside the world", false;
        } else if (!W::RdU32(b, o, m.eid) || m.eid == 0) {
            return why = "a take that names no piece", false;
        }
    } else if (m.act == Act::Put) {
        uint8_t laid = 0;
        if (!W::RdU8(b, o, laid) || laid > 1) return why = "a laid flag out of range", false;
        m.laid = laid != 0;
        if (m.laid) {
            if (!W::DeSave(b, o, m.rec)) return why = "a record that does not read", false;
            if (!ClassOfKind(m.rec.className, m.kind)) return why = "a record of another class than the kind's", false;
            for (float f : m.rec.xform)
                if (!Finite(f)) return why = "a record transform that is not finite", false;
            for (int i = 4; i < 7; ++i)
                if (std::fabs(m.rec.xform[static_cast<size_t>(i)]) > N::kMaxCoord) return why = "a record outside the world", false;
            for (int i = 7; i < 10; ++i)
                if (!(m.rec.xform[static_cast<size_t>(i)] > 0.f) || m.rec.xform[static_cast<size_t>(i)] > 100.f)
                    return why = "a record scale outside (0, 100]", false;
            if (!m.rec.signals.empty()) return why = "a record with signal rows", false;
        }
    }
    if (o != b.size()) return why = "bytes left over", false;
    return true;
}

}  // namespace detail

namespace {

using namespace detail;
namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace SG = ue_wrap::script_gate;
namespace BL = coop::building_laid;
namespace E  = ue_wrap::engine;

// The seams: a put's entry on the held item, a take's on the laid piece (its action menu's number, or any).
UE_FACT_FN(kRowRugPut, "building_laid_ask", L"prop_rug_C", L"placeFromHand", Declared);
UE_FACT_FN(kRowCandlePut, "building_laid_ask", L"prop_candle_C", L"playerHandUse_LMB", Declared);
UE_FACT_FN(kRowFaucetPut, "building_laid_ask", L"prop_faucet_C", L"playerHandUse_LMB", Declared);
UE_FACT_FN(kRowStickerPut, "building_laid_ask", L"prop_stickers_C", L"playerHandUse_LMB", Declared);
UE_FACT_FN(kRowLightsLay, "building_laid_ask", L"prop_xmaslights_C", L"playerHandUse_LMB", Declared);
UE_FACT_FN(kRowLightsFinish, "building_laid_ask", L"prop_xmaslights_C", L"playerHandUse_RMB", Declared);
UE_FACT_FN(kRowRugTake, "building_laid_ask", L"rug_C", L"actionOptionIndex", Declared);
UE_FACT_FN(kRowCandleTake, "building_laid_ask", L"candle_C", L"actionOptionIndex", Declared);
UE_FACT_FN(kRowFaucetTake, "building_laid_ask", L"faucet_C", L"actionOptionIndex", Declared);
UE_FACT_FN(kRowStickerTake, "building_laid_ask", L"sticker_C", L"actionOptionIndex", Declared);
UE_FACT_FN(kRowLightsTake, "building_laid_ask", L"xmaslight_C", L"actionOptionIndex", Declared);

struct Seam {
    Act act;
    BL::Kind kind;
    int action;  // a take's action menu number, -1 for any
};
// In the watch rows' order below.
const Seam kSeams[] = {
    {Act::Put, BL::Kind::Rug, -1},     {Act::Put, BL::Kind::Candle, -1},   {Act::Put, BL::Kind::Faucet, -1},
    {Act::Put, BL::Kind::Sticker, -1}, {Act::Take, BL::Kind::Rug, 7},     {Act::Take, BL::Kind::Candle, -1},
    {Act::Take, BL::Kind::Faucet, 7},  {Act::Take, BL::Kind::Sticker, 7}, {Act::Take, BL::Kind::Lights, -1},
    {Act::Lay, BL::Kind::Lights, -1},  {Act::Finish, BL::Kind::Lights, -1},
};
constexpr int kTagBase = 0x424C4100;  // 'BLA' + the seam's index

N::Session* g_session = nullptr;
coop::blob_chunks::Assembler g_asm;
std::chrono::steady_clock::time_point g_nextSweep{};
uint32_t g_seq = 0, g_blobSeq = 0;
void* g_running = nullptr;  // the object a granted act is running on: its own seam passes

// CLIENT: the one act asked and not yet answered: its call, kept to run when granted.
struct Pending {
    bool live = false;
    uint32_t seq = 0;
    size_t seam = 0;
    ue_wrap::CachedObjRef obj;
    void* function = nullptr;
    std::vector<uint8_t> params;
    ue_wrap::hit_result::Hit hit;  // a put's holder's hit, written back before the run
    bool haveHit = false;
};
Pending g_pending;

const char* ActName(Act a) { return a == Act::Put ? "put" : a == Act::Take ? "take" : a == Act::Lay ? "light" : "finish"; }

bool IsClient() { return g_session && g_session->running() && g_session->role() == N::Role::Client; }

bool SendMessage(const Message& m) {
    std::vector<uint8_t> blob;
    return Encode(m, blob) && coop::blob_chunks::SendBlob(g_session, N::ReliableKind::BuildPieceAsk, ++g_blobSeq, blob);
}

uint32_t BuildingEid(void* actor) {
    const coop::element::ElementId eid = coop::element::Registry::Get().EidForActor(actor);
    return eid == coop::element::kInvalidId ? 0u : static_cast<uint32_t>(eid);
}

// The seam's entry on a client: refused and asked of the host, its call kept for the grant.
SG::Verdict OnSeamPre(const SG::Call& c) {
    const int i = c.tag - kTagBase;
    if (!IsClient() || !c.object || c.object == g_running || AskOff() || i < 0 || i >= static_cast<int>(std::size(kSeams)))
        return SG::Verdict::Run;
    const Seam& seam = kSeams[i];
    if (seam.action >= 0) {
        const int32_t off = R::FindParamOffset(c.function, L"action");
        if (off < 0 || c.locals[off] != seam.action) return SG::Verdict::Run;
    }
    if (g_pending.live) return SG::Verdict::Cancel;  // one act at a time: a second press waits for the first's answer
    Message m;
    m.op = Op::Ask;
    m.seq = ++g_seq;
    m.act = seam.act;
    m.kind = seam.kind;
    Pending p;
    void* const me = coop::players::Registry::Get().Local();
    if (seam.act == Act::Put || seam.act == Act::Lay) {
        p.haveHit = me && ue_wrap::hit_result::ReadField(me, L"hitResult", &p.hit) && p.hit.blocking;
        if (!p.haveHit) return SG::Verdict::Run;  // the body's own refusal of an unblocked hit: nothing to ask
        m.place = p.hit.location;
    } else if (seam.act == Act::Finish) {
        if (!me || !E::TryGetActorLocation(me, m.place)) return SG::Verdict::Cancel;
    } else if ((m.eid = BuildingEid(c.object)) == 0) {
        return SG::Verdict::Cancel;  // a piece the host does not name is no copy of the host's
    }
    const int32_t size = R::FunctionFrameSize(c.function);
    p.live = true;
    p.seq = m.seq;
    p.seam = static_cast<size_t>(i);
    p.obj.Set(c.object);
    p.function = c.function;
    if (size > 0 && c.locals) p.params.assign(c.locals, c.locals + size);
    // A spool's ask is judged by the hand the host holds for this player: the hold goes ahead of it on the one ordered lane.
    if (seam.kind == BL::Kind::Lights && seam.act != Act::Take && me) coop::hand_item::AnnounceHeldNow(*g_session, me, c.object);
    if (!SendMessage(m)) return SG::Verdict::Cancel;
    g_pending = std::move(p);
    ++g_counts.asked;
    UE_LOGI("building_laid_ask: CLIENT a %s of a %d asked of the host (seq %u)", ActName(seam.act), static_cast<int>(seam.kind),
            m.seq);
    return SG::Verdict::Cancel;
}

// The laid pieces of a kind standing here, for a put's run to find the one it laid: an object-array walk, once per granted put
// (the object index lists a birth only at its next drain, after the run).
void Pieces(BL::Kind kind, std::vector<void*>& out) {
    out.clear();
    for (const wchar_t* cls : {L"rug_C", L"rug_c_C", L"candle_C", L"faucet_C", L"sticker_C"}) {
        if (BL::KindOfName(cls) != kind) continue;
        for (void* obj : R::FindObjectsByClass(cls))
            if (obj && R::IsLive(obj) && !R::NameStartsWith(R::NameOf(obj), L"Default__")) out.push_back(obj);
    }
}

// The granted act, run on this copy as the game's own body runs it, then its done.
void RunGranted() {
    Pending p = std::move(g_pending);
    g_pending = Pending{};
    void* const obj = p.obj.Get();
    const Seam& seam = kSeams[p.seam];
    Message done;
    done.op = Op::Done;
    done.seq = p.seq;
    done.act = seam.act;
    done.kind = seam.kind;
    std::vector<void*> before, after;
    if (seam.act == Act::Put) Pieces(seam.kind, before);
    if (obj && p.function) {
        void* const me = coop::players::Registry::Get().Local();
        if (p.haveHit && me) ue_wrap::hit_result::WriteField(me, L"hitResult", p.hit.actor, p.hit.component, p.hit.location);
        ue_wrap::ParamFrame f(p.function);
        if (f.valid() && f.data() && !p.params.empty())
            std::memcpy(f.data(), p.params.data(), std::min<size_t>(p.params.size(), static_cast<size_t>(R::FunctionFrameSize(p.function))));
        // A spool's own string here is its preview: the host lays the string every peer holds, so a finished one goes.
        void* localString = nullptr;
        if (seam.act == Act::Finish) {
            const int32_t off = R::FindPropertyOffset(R::ClassOf(obj), L"xmaslights");
            localString = off >= 0 ? *reinterpret_cast<void**>(static_cast<uint8_t*>(obj) + off) : nullptr;
        }
        g_running = obj;
        ue_wrap::Call(obj, f);
        g_running = nullptr;
        if (localString && R::IsLive(localString)) E::DestroyActor(localString);
    }
    if (seam.act == Act::Put) {
        Pieces(seam.kind, after);
        for (void* a : after) {
            if (std::find(before.begin(), before.end(), a) != before.end()) continue;
            void* const getFn = R::FindDispatchFunctionCached(R::ClassOf(a), L"getData");
            done.laid = getFn && ue_wrap::save_record::CaptureRecordVia(a, getFn, done.rec);  // getData keys it
            E::DestroyActor(a);  // the host's piece, born from this record, is the one every peer holds
            break;
        }
    }
    const bool sent = SendMessage(done);
    ++g_counts.ran;
    UE_LOGI("building_laid_ask: CLIENT the granted %s (seq %u) ran here -- done sent (laid=%d, pieces %zu -> %zu, ok=%d)",
            ActName(seam.act), p.seq, done.laid ? 1 : 0, before.size(), after.size(), sent ? 1 : 0);
}

coop::building_watch::Row g_rows[] = {
    {&kRowRugPut, kTagBase + 0, &OnSeamPre, nullptr},     {&kRowCandlePut, kTagBase + 1, &OnSeamPre, nullptr},
    {&kRowFaucetPut, kTagBase + 2, &OnSeamPre, nullptr},  {&kRowStickerPut, kTagBase + 3, &OnSeamPre, nullptr},
    {&kRowRugTake, kTagBase + 4, &OnSeamPre, nullptr},    {&kRowCandleTake, kTagBase + 5, &OnSeamPre, nullptr},
    {&kRowFaucetTake, kTagBase + 6, &OnSeamPre, nullptr}, {&kRowStickerTake, kTagBase + 7, &OnSeamPre, nullptr},
    {&kRowLightsTake, kTagBase + 8, &OnSeamPre, nullptr}, {&kRowLightsLay, kTagBase + 9, &OnSeamPre, nullptr},
    {&kRowLightsFinish, kTagBase + 10, &OnSeamPre, nullptr},
};
coop::building_watch::Set g_set{g_rows, sizeof(g_rows) / sizeof(g_rows[0]), "building_laid_ask"};

}  // namespace

void Install(N::Session* session) { g_session = session; }

void Tick() {
    coop::building_watch::Drive(g_set);
    const auto now = std::chrono::steady_clock::now();
    if (now >= g_nextSweep) {
        g_nextSweep = now + std::chrono::seconds(1);
        g_asm.Sweep(now, std::chrono::seconds(10));
    }
    if (coop::building_lifecycle::ActiveSession(N::Role::Host)) HostServe();
}

void OnChunk(const N::BlobChunkPayload& chunk, int senderSlot) {
    if (!coop::building_lifecycle::ActiveSession(N::Role::Host) || senderSlot <= 0 ||
        senderSlot >= static_cast<int>(N::kMaxPeers))
        return;
    std::vector<uint8_t> blob;
    if (!g_asm.OnChunk(chunk, static_cast<uint8_t>(senderSlot), blob)) return;
    Message m;
    const char* why = "";
    if (!Decode(blob, m, why)) {
        UE_LOGW("building_laid_ask: HOST slot %d's message dropped (%s)", senderSlot, why);
        return;
    }
    if (m.op == Op::Ask) HostPush(static_cast<uint8_t>(senderSlot), std::move(m));
    else HostDone(static_cast<uint8_t>(senderSlot), m);
}

void OnAnswer(const N::BuildPieceAnswerPayload& p) {
    if (!IsClient() || !g_pending.live || p.seq != g_pending.seq) return;
    if (p.granted) {
        RunGranted();
        return;
    }
    ++g_counts.denied;
    UE_LOGI("building_laid_ask: CLIENT the host refused seq %u -- %s; nothing ran here", p.seq,
            WhyName(static_cast<Why>(p.why)));
    g_pending = Pending{};
}

void Clear() {
    g_pending = Pending{};
    g_asm.Clear();
    HostClear();
}

Counts Read() { return g_counts; }

namespace dev {
void* LastLaid() { return detail::LastLaidPiece(); }

bool SendForgedDone(void* piece) {
    void* const getFn = piece ? R::FindDispatchFunctionCached(R::ClassOf(piece), L"getData") : nullptr;
    Message m;
    m.op = Op::Done;
    m.seq = ++g_seq;
    m.act = Act::Put;
    m.kind = BL::KindOfName(R::ToString(R::NameOf(R::ClassOf(piece))));
    m.laid = getFn && ue_wrap::save_record::CaptureRecordVia(piece, getFn, m.rec);
    return m.laid && m.kind != BL::Kind::None && g_session && SendMessage(m);
}
}  // namespace dev

}  // namespace coop::building_laid_ask
