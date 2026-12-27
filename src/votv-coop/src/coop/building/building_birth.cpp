// coop/building/building_birth.cpp -- see coop/building/building_birth.h.

#include "coop/building/building_birth.h"

#include "coop/building/building_enrol.h"
#include "coop/building/building_lifecycle.h"
#include "coop/building/building_nail.h"
#include "coop/building/building_watch.h"
#include "coop/building/laid_candle.h"
#include "coop/dev/building_state_drill.h"
#include "coop/element/mirror_managers.h"  // BuildingMirrors
#include "coop/element/registry.h"
#include "coop/net/blob_chunks.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/props/host_spawn_watcher.h"
#include "ue_wrap/actors/save_record.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/hot_path_guard.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/facts/function_row.h"

#include <cstdint>
#include <string>
#include <unordered_set>
#include <vector>

namespace coop::building_birth {
namespace {

namespace R   = ue_wrap::reflection;
namespace SG  = ue_wrap::script_gate;
namespace SR  = ue_wrap::save_record;
namespace BS  = coop::building_state;
namespace BE  = coop::building_enrol;
namespace BW  = coop::building_watch;
namespace BSD = coop::dev::building_state_drill;
namespace N   = coop::net;

// The bodies that change a piece's record. The wet and the radioactive wall inherit the damage and fix bodies, the
// posters inherit the poster's, and the custom rug inherits the rug's.
UE_FACT_FN(kRowDamage, "building_birth", L"customWall_C", L"damage", Declared);
UE_FACT_FN(kRowFix, "building_birth", L"customWall_C", L"fix", Declared);
// One literal on one line: the fact-row tools read a row's function name from a single string.
UE_FACT_FN(kRowOverlap, "building_birth", L"customWall_unfinished_C", L"BndEvt__customWall_unfinished_overlap_K2Node_ComponentBoundEvent_1_ComponentBeginOverlapSignature__DelegateSignature", Declared);
UE_FACT_FN(kRowPicker, "building_birth", L"poster_C", L"intComs_texturePickerApply", Declared);
UE_FACT_FN(kRowPosterAction, "building_birth", L"poster_C", L"actionOptionIndex", Declared);
UE_FACT_FN(kRowRugPicker, "building_birth", L"rug_C", L"intComs_texturePickerApply", Declared);
UE_FACT_FN(kRowCandleIgnite, "building_birth", L"candle_C", L"ignite", Declared);
UE_FACT_FN(kRowCandleAttempt, "building_birth", L"candle_C", L"attemptIgnite", Declared);

constexpr int kTagDamage = 0x42424430;  // 'BBD0'
constexpr int kTagFix = 0x42424431;
constexpr int kTagOverlap = 0x42424432;
constexpr int kTagPicker = 0x42424433;
constexpr int kTagAction = 0x42424434;
constexpr int kTagRugPicker = 0x42424435;
constexpr int kTagCandleIgnite = 0x42424436;
constexpr int kTagCandleAttempt = 0x42424437;
constexpr uint8_t kActionPicker = 4;  // the poster's change action: it opens the picker

constexpr size_t kPerTick = 8;        // births, and states, sent in one tick

// A piece queued for its birth, or marked changed: the actor held by slot and serial, and for a change whether it was a damage.
struct Queued {
    ue_wrap::CachedObjRef actor;
    bool                  damaged = false;
};
std::vector<Queued> g_births;
std::vector<Queued> g_dirty;
uint32_t g_seq = 1;  // one counter for every blob the host sends under the kind
unsigned long long g_oversize = 0, g_refusedSends = 0, g_unenrolled = 0, g_sent = 0, g_badEndKey = 0;
std::unordered_set<uint32_t> g_oversizeSaid, g_badEndKeySaid;
bool g_refusedSaid = false;
dev::SentFn g_sentHook = nullptr;

R::FName g_familyNames[BS::kFamilyCount];
bool g_familyBuilt = false;

std::wstring Widen(const std::string& s) {
    std::wstring w;
    w.reserve(s.size());
    for (char c : s) w.push_back(static_cast<wchar_t>(static_cast<unsigned char>(c)));
    return w;
}

bool Hit(std::vector<Queued>& into, void* actor, bool damaged) {
    for (Queued& e : into)
        if (e.actor.Get() == actor) {
            e.damaged = e.damaged || damaged;
            return true;
        }
    return false;
}

// One entry per actor: the dedupe is the bound, since a queue holds at most the pieces the world holds.
void Enqueue(std::vector<Queued>& into, void* actor, bool damaged) {
    Queued q;
    if (Hit(into, actor, damaged)) return;
    q.actor.Set(actor);
    q.damaged = damaged;
    into.push_back(std::move(q));
}

void OnDamagePost(const SG::Call& c) { MarkChanged(c.object, /*damaged=*/true); }
void OnFixPost(const SG::Call& c) { MarkChanged(c.object, false); }
void OnOverlapPost(const SG::Call& c) { MarkChanged(c.object, false); }
void OnPickerPost(const SG::Call& c) { MarkChanged(c.object, false); }

R::ParamOffset g_actionOff{L"action"};
void OnPosterActionPost(const SG::Call& c) {
    const int32_t off = g_actionOff.Of(c.function);
    if (off >= 0 && c.locals && c.locals[off] == kActionPicker) MarkChanged(c.object, false);
}

// A candle lit, or its burn time put up: `attemptIgnite` sets it to 1800 s and `ignite` raises it to the flame's fuel. A flame
// that stands beside a candle calls the first every tick, which only holds the time where it is: no change worth a send.
constexpr float kCandleGrewS = 1.f;
void* g_candle = nullptr;  // the candle whose body is about to run, by address alone, and its time then
float g_candleTime = 0.f;
SG::Verdict OnCandleLightPre(const SG::Call& c) {
    g_candle = c.object;
    g_candleTime = coop::laid_candle::TimeOf(c.object);
    return SG::Verdict::Run;
}
void OnCandleLightPost(const SG::Call& c) {
    if (c.object && c.object == g_candle && coop::laid_candle::TimeOf(c.object) > g_candleTime + kCandleGrewS)
        MarkChanged(c.object, false);
}

BW::Row g_rows[] = {
    {&kRowDamage, kTagDamage, nullptr, &OnDamagePost},
    {&kRowFix, kTagFix, nullptr, &OnFixPost},
    {&kRowOverlap, kTagOverlap, nullptr, &OnOverlapPost},
    {&kRowPicker, kTagPicker, nullptr, &OnPickerPost},
    {&kRowPosterAction, kTagAction, nullptr, &OnPosterActionPost},
    {&kRowRugPicker, kTagRugPicker, nullptr, &OnPickerPost},
    {&kRowCandleIgnite, kTagCandleIgnite, &OnCandleLightPre, &OnCandleLightPost},
    {&kRowCandleAttempt, kTagCandleAttempt, &OnCandleLightPre, &OnCandleLightPost},
};
BW::Set g_set{g_rows, sizeof(g_rows) / sizeof(g_rows[0]), "building_birth"};

void OnBirth(void* actor) {
    if (!actor || !coop::building_lifecycle::ActiveSession(N::Role::Host)) return;
    Enqueue(g_births, actor, false);
}

bool Capture(void* actor, SR::SaveRecord& rec) {
    void* const getFn = R::FindDispatchFunctionCached(R::ClassOf(actor), L"getData");
    return getFn && SR::CaptureRecordVia(actor, getFn, rec);
}

// One blob of the kind to every ready client. A record past the transport's ceiling is not sent, said once per piece; a
// send with a ready client that fails is a dying link, said once, and not retried.
bool Send(N::Session& s, std::vector<uint8_t>& blob, uint8_t op, uint32_t eid) {
    if (blob.size() > coop::blob_chunks::MaxBlobBytes()) {
        ++g_oversize;
        if (g_oversizeSaid.insert(eid).second)
            UE_LOGW("building_birth: the record of eid=%u is %zu bytes, past the %zu the transport carries -- this piece is "
                    "not synced",
                    eid, blob.size(), coop::blob_chunks::MaxBlobBytes());
        if (g_sentHook) g_sentHook(op, eid, dev::SendOutcome::NotWritten);
        return false;
    }
    const bool sent = coop::blob_chunks::SendBlob(&s, N::ReliableKind::BuildingState, g_seq++, blob);
    if (!sent) {
        ++g_refusedSends;
        if (!g_refusedSaid) {
            g_refusedSaid = true;
            UE_LOGW("building_birth: a send to the ready clients was refused (op %u eid=%u) -- not retried: a joiner is told "
                    "every piece at its replay", static_cast<unsigned>(op), eid);
        }
    } else {
        ++g_sent;
    }
    if (g_sentHook) g_sentHook(op, eid, sent ? dev::SendOutcome::Sent : dev::SendOutcome::Refused);
    return sent;
}

// The drill's red that skips a send: said once, and the sent hook told Skipped (op 0: no hook).
bool DevOff(BSD::Arm arm, const char* name, uint8_t op, uint32_t eid) {
    if (BSD::CurrentArm() != arm) return false;
    static bool sSaid[BSD::kArmCount] = {};
    static_assert(static_cast<size_t>(BSD::Arm::NailReplayStateOff) < BSD::kArmCount, "an arm past Count has no said-once latch");
    const size_t i = static_cast<size_t>(arm);
    if (!sSaid[i]) {
        sSaid[i] = true;
        UE_LOGW("building_birth: [dev] building_state_drill=%s -- the host skips that send", name);
    }
    if (op != 0 && g_sentHook) g_sentHook(op, eid, dev::SendOutcome::Skipped);
    return true;
}

// The row of `actor`: the one it holds, or one made now (a piece whose birth drained while no client was ready, or a level
// piece changed before any join). Null when the piece cannot be named on the wire.
coop::element::Building* RowOf(void* actor, uint32_t& eid) {
    eid = coop::element::Registry::Get().EidForActor(actor);
    if (eid == coop::element::kInvalidId) eid = BE::EnrolPiece(actor);
    if (eid == coop::element::kInvalidId) {
        ++g_unenrolled;
        return nullptr;
    }
    return coop::element::BuildingMirrors().Get(eid);
}

// FNV-1a over a state blob (its header carries the damage latch): what the clients hold of a piece, for the next state to
// be compared against. Never 0, which means none is known.
uint64_t Digest(const std::vector<uint8_t>& stateBlob) {
    uint64_t h = 14695981039346656037ull;
    for (uint8_t b : stateBlob) {
        h ^= b;
        h *= 1099511628211ull;
    }
    return h ? h : 1;
}

// What an op carries of a piece, read now: its record and, for a nail, its suffix.
struct Piece {
    SR::SaveRecord rec;
    BS::NailSuffix suffix;
    bool           nail = false;
    const BS::NailSuffix* Suffix() const { return nail ? &suffix : nullptr; }
};

bool ReadPiece(void* actor, const coop::element::Building& row, Piece& p) {
    p.nail = BS::IsNailName(Widen(row.GetTypeName()));
    return Capture(actor, p.rec) && (!p.nail || coop::building_nail::SuffixOf(actor, p.suffix));
}

// A nail whose end key no client could take (the receive edge refuses it, BS::NailEndKeyCarriable) is not sent: counted, and
// said once per piece, as an oversize record is.
bool EndKeysSendable(const Piece& p, uint32_t eid) {
    if (!p.nail || p.rec.names.empty()) return true;
    for (const std::wstring& key : p.rec.names[0]) {
        if (BS::NailEndKeyCarriable(key)) continue;
        ++g_badEndKey;
        if (g_badEndKeySaid.insert(eid).second)
            UE_LOGW("building_birth: the nail eid=%u has an end key of %zu characters or unprintable, which no client takes -- this "
                    "piece is not synced",
                    eid, key.size());
        return false;
    }
    return true;
}

void SendBirth(N::Session& s, void* actor, uint32_t eid, coop::element::Building& row) {
    if (DevOff(BSD::Arm::BirthOff, "birth_off", N::kBuildingStateBirth, eid) ||
        DevOff(BSD::Arm::RugBirthOff, "rug_birth_off", N::kBuildingStateBirth, eid) ||
        DevOff(BSD::Arm::NailBirthOff, "nail_birth_off", N::kBuildingStateBirth, eid))
        return;
    Piece p;
    std::vector<uint8_t> blob;
    const bool read = ReadPiece(actor, row, p);
    if (read && !EndKeysSendable(p, eid)) return;
    if (!read ||
        !BS::EncodeBirth(eid, row.DamagedSinceLoad(), Widen(row.GetName()), Widen(row.GetTypeName()), p.rec, p.Suffix(), blob)) {
        UE_LOGW("building_birth: the birth of '%s' eid=%u could not be written -- not sent", row.GetTypeName().c_str(), eid);
        if (g_sentHook) g_sentHook(N::kBuildingStateBirth, eid, dev::SendOutcome::NotWritten);
        return;
    }
    if (!Send(s, blob, N::kBuildingStateBirth, eid)) return;
    std::vector<uint8_t> asState;  // a birth carries the record a state would
    if (BS::EncodeState(eid, row.DamagedSinceLoad(), p.rec, p.Suffix(), asState)) row.SetSentDigest(Digest(asState));
}

// A piece whose record is what the clients were last sent is not sent again: a brick that rolls over an unfinished wall
// announces a change and changes nothing.
void SendState(N::Session& s, void* actor, uint32_t eid, coop::element::Building& row) {
    if (DevOff(BSD::Arm::RecordOff, "record_off", N::kBuildingStateState, eid) ||
        DevOff(BSD::Arm::NailStateOff, "nail_state_off", N::kBuildingStateState, eid))
        return;
    Piece p;
    std::vector<uint8_t> blob;
    const bool read = ReadPiece(actor, row, p);
    if (read && !EndKeysSendable(p, eid)) return;
    if (!read || !BS::EncodeState(eid, row.DamagedSinceLoad(), p.rec, p.Suffix(), blob)) {
        UE_LOGW("building_birth: the state of '%s' eid=%u could not be written -- not sent", row.GetTypeName().c_str(), eid);
        if (g_sentHook) g_sentHook(N::kBuildingStateState, eid, dev::SendOutcome::NotWritten);
        return;
    }
    const uint64_t digest = Digest(blob);
    if (digest == row.SentDigest()) return;
    if (Send(s, blob, N::kBuildingStateState, eid)) row.SetSentDigest(digest);
}

// Takes up to `limit` queued pieces off the front of `q` and calls `fn` for each that is still live. `fn` answers true for a
// piece that is not ready to be told: it goes back to the end of the queue for the next drain.
template <class Fn>
void Drain(std::vector<Queued>& q, size_t limit, Fn fn) {
    const size_t take = q.size() < limit ? q.size() : limit;
    std::vector<Queued> later;
    for (size_t i = 0; i < take; ++i) {
        void* const actor = q[i].actor.Get();
        if (actor && fn(actor, q[i].damaged)) later.push_back(std::move(q[i]));
    }
    q.erase(q.begin(), q.begin() + static_cast<std::ptrdiff_t>(take));
    for (Queued& e : later) q.push_back(std::move(e));
}

void OnDrain(N::Session* s) {
    UE_ASSERT_GAME_THREAD("building_birth::OnDrain");
    if (g_births.empty() && g_dirty.empty()) return;
    const bool ready = s->AnyWorldReadyPeer();
    // A nail whose end is a prop the host has not expressed yet waits for the next drain, in births and in states, so its
    // suffix names the end and the birth still precedes its state; an end that died meanwhile reads as no element.
    Drain(g_births, kPerTick, [&](void* actor, bool) {
        if (ready && coop::building_nail::EndPending(actor)) return true;
        uint32_t eid = coop::element::kInvalidId;
        coop::element::Building* row = RowOf(actor, eid);  // enrolled whether or not anyone is ready to hear of it
        if (row && ready) SendBirth(*s, actor, eid, *row);
        return false;
    });
    // With nobody to tell the whole dirty set is walked before it is dropped: a damage latches on its row whether or not it
    // is sent, since the joiner's replay carries the latch.
    Drain(g_dirty, ready ? kPerTick : g_dirty.size(), [&](void* actor, bool damaged) {
        if (ready && coop::building_nail::EndPending(actor)) return true;
        uint32_t eid = coop::element::kInvalidId;
        coop::element::Building* row = RowOf(actor, eid);
        if (!row) return false;
        if (damaged) row->SetDamagedSinceLoad();
        if (ready) {
            SendState(*s, actor, eid, *row);
        } else {
            row->SetSentDigest(0);  // a change nobody was told of: the next state must go whatever it digests to
        }
        return false;
    });
    if (!ready) {  // nobody to tell: a joiner gets every live piece through the replay
        g_births.clear();
        g_dirty.clear();
    }
}

}  // namespace

bool IsFamilyPiece(void* cls) {
    if (!cls) return false;
    if (!g_familyBuilt) {
        for (size_t i = 0; i < BS::kFamilyCount; ++i) {
            g_familyNames[i] = ue_wrap::fname_utils::StringToFName(BS::FamilyName(i));
            if (g_familyNames[i].ComparisonIndex == 0 && g_familyNames[i].Number == 0) return false;  // the name could not be made
        }
        g_familyBuilt = true;
    }
    const R::FName& n = R::NameOf(cls);
    for (const R::FName& f : g_familyNames)
        if (n.ComparisonIndex == f.ComparisonIndex && n.Number == f.Number) return true;
    return false;
}

void MarkChanged(void* actor, bool damaged) {
    if (!actor || !coop::building_lifecycle::ActiveSession(N::Role::Host)) return;
    if (!IsFamilyPiece(R::ClassOf(actor))) return;
    Enqueue(g_dirty, actor, damaged);
}

void Install() {
    coop::host_spawn_watcher::RegisterFamily(&IsFamilyPiece, &OnBirth, &OnDrain);
    BW::Register(g_set);
}

void OnPieceEnd(const coop::element::death_seam::Death& death) {
    if (death.mirror || death.streamedOut) return;  // a stream-out comes back as a new actor: nothing is said of it
    auto* s = coop::building_lifecycle::ActiveSession(N::Role::Host);
    if (!s) return;
    const coop::element::Building* row = coop::element::BuildingMirrors().Get(death.eid);
    if (!row || !BS::IsFamilyName(Widen(row->GetTypeName())) || !s->AnyWorldReadyPeer()) return;
    if (DevOff(BSD::Arm::DestroyOff, "destroy_off", N::kBuildingStateDestroy, death.eid) ||
        DevOff(BSD::Arm::NailDestroyOff, "nail_destroy_off", N::kBuildingStateDestroy, death.eid))
        return;
    // [dev] the swap's red: an unfinished wall the toolgun replaced is not announced as gone, a wall's destroy still is.
    if (BS::SameClassName(Widen(row->GetTypeName()), L"customWall_unfinished_C") &&
        DevOff(BSD::Arm::SwapDestroyOff, "swap_destroy_off", N::kBuildingStateDestroy, death.eid))
        return;
    std::vector<uint8_t> blob;
    BS::EncodeDestroy(death.eid, blob);
    Send(*s, blob, N::kBuildingStateDestroy, death.eid);
}

bool SendReplayState(N::Session& session, int slot, void* actor, const coop::element::Building& row) {
    if (DevOff(BSD::Arm::ReplayStateOff, "replay_state_off", 0, 0) ||
        DevOff(BSD::Arm::NailReplayStateOff, "nail_replay_state_off", 0, 0) ||
        (BS::IsRugName(Widen(row.GetTypeName())) && DevOff(BSD::Arm::RugReplayOff, "rug_replay_off", 0, 0)))
        return true;
    Piece p;
    std::vector<uint8_t> blob;
    const uint32_t eid = static_cast<uint32_t>(row.GetId());
    if (!ReadPiece(actor, row, p) || !EndKeysSendable(p, eid) ||
        !BS::EncodeState(eid, row.DamagedSinceLoad(), p.rec, p.Suffix(), blob))
        return false;
    if (blob.size() > coop::blob_chunks::MaxBlobBytes()) {
        ++g_oversize;
        if (g_oversizeSaid.insert(eid).second)
            UE_LOGW("building_birth: the record of eid=%u is %zu bytes, past the %zu the transport carries -- this piece is "
                    "not synced",
                    eid, blob.size(), coop::blob_chunks::MaxBlobBytes());
        return false;
    }
    return coop::blob_chunks::SendBlobToSlot(&session, slot, N::ReliableKind::BuildingState, g_seq++, blob);
}

void Clear() {
    g_births.clear();
    g_dirty.clear();
    g_oversizeSaid.clear();
    g_badEndKeySaid.clear();
    if (g_sent || g_oversize || g_unenrolled || g_refusedSends || g_badEndKey)
        UE_LOGI("building_birth: %llu op(s) sent, %llu record(s) past the blob ceiling, %llu piece(s) that could not be named, "
                "%llu send(s) the transport refused, %llu nail op(s) with an end key no client takes", g_sent, g_oversize,
                g_unenrolled, g_refusedSends, g_badEndKey);
    g_sent = g_oversize = g_unenrolled = g_refusedSends = g_badEndKey = 0;
}

namespace dev {
SentFn& SentHook() { return g_sentHook; }

bool SendMark(uint32_t eid, const coop::building_state::Mark& mark) {
    auto* s = coop::building_lifecycle::ActiveSession(N::Role::Host);
    if (!s || BSD::CurrentArm() == BSD::Arm::Off) return false;
    std::vector<uint8_t> blob;
    if (!BS::EncodeMark(eid, mark, blob)) return false;
    return coop::blob_chunks::SendBlob(s, N::ReliableKind::BuildingState, g_seq++, blob);
}

bool SendNailMark(const coop::building_state::NailMark& mark) {
    auto* s = coop::building_lifecycle::ActiveSession(N::Role::Host);
    if (!s || BSD::CurrentArm() == BSD::Arm::Off) return false;
    std::vector<uint8_t> blob;
    if (!BS::EncodeNailMark(mark, blob)) return false;
    return coop::blob_chunks::SendBlob(s, N::ReliableKind::BuildingState, g_seq++, blob);
}
}  // namespace dev

}  // namespace coop::building_birth
