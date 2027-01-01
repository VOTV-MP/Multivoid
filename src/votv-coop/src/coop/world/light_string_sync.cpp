// coop/world/light_string_sync.cpp -- the string-of-lights lane on top of its parts: the watches on the game, the
// strings a player finished and the dispatch to the host's and the guest's half. See coop/world/light_string_sync.h.

#include "coop/world/light_string_sync.h"

#include "light_string_internal.h"

#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/session/net_pump.h"

#include "ue_wrap/actors/light_string.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/world_identity.h"
#include "ue_wrap/facts/function_row.h"

#include <chrono>

namespace coop::light_string_sync {
namespace {

namespace DS = coop::element::death_seam;
namespace LS = ue_wrap::light_string;
namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace sg = ue_wrap::script_gate;
namespace D  = detail;
using Clock = std::chrono::steady_clock;

UE_FACT_FN(kRowFinish, "light_string", L"xmaslight_C", L"finish", Declared);
UE_FACT_FN(kRowAction, "light_string", L"xmaslight_C", L"actionOptionIndex", Declared);
constexpr int kTagFinish = 0x4C535446;   // 'LSTF'
constexpr int kTagAction = 0x4C535441;   // 'LSTA'
constexpr auto kAssemblyTtl = std::chrono::seconds(20);

bool g_installed = false, g_endsHeard = false;
coop::blob_chunks::Assembler g_asmState, g_asmAsk;
Clock::time_point g_lastSweep{};

// The load's finish is no player's, and its strings are the save's on every peer.
void OnFinishPost(const sg::Call& c) {
    if (D::g_building > 0 || !c.object || (c.callerFunction && R::NameEquals(R::NameOf(c.callerFunction), L"loadData"))) return;
    N::Session* const s = D::Bound();
    if (!s || !s->running()) return;
    // The host keys it now, a guest there or not, as its save would. One the finish itself ended is not keyed.
    if (s->role() == N::Role::Host && R::IsLive(c.object)) LS::EnsureKey(c.object);
    ue_wrap::CachedObjRef ref;
    ref.Set(c.object);
    D::g_finished.push_back(ref);
}

void TellFinished(N::Session& s) {
    const bool host = s.role() == N::Role::Host;
    // The host hears no ask of a guest's before its world is announced: the queue waits for that.
    if (!host && !coop::net_pump::HasAnnouncedWorldReady()) return;
    std::vector<ue_wrap::CachedObjRef> finished;
    finished.swap(D::g_finished);
    if (dev::RedIs(dev::Red::Silent)) return;
    for (const ue_wrap::CachedObjRef& ref : finished) {
        void* const string = ref.Get();
        if (!string || !LS::IsFinished(string)) continue;   // one click alone makes no string: the game ended it
        D::String mine;
        if (!D::Read(string, mine)) {
            UE_LOGW("light_string: a string of %zu points cannot cross", LS::Points(string).size());
            continue;
        }
        UE_LOGI("light_string: this player hung '%ls' (%zu points)", mine.key.c_str(), mine.points.size());
        if (host)
            D::host::Broadcast(s, D::Blob(D::kHave, mine));
        else
            D::client::Hung(mine);
    }
}

void Summary() {
    const Counters c = ReadCounters();
    uint32_t refused = 0;
    for (const uint32_t n : c.refused) refused += n;
    if (c.laid || c.taken || c.given || c.kept || refused || c.answersSent || c.answersDropped)
        UE_LOGI("light_string: session end -- laid %u, taken %u, given %u, kept %u, refused %u, answered %u, unanswered %u",
                c.laid, c.taken, c.given, c.kept, refused, c.answersSent, c.answersDropped);
}

// What is this world's: the queue, the guest's asks and the host's words.
void ResetWorld(coop::subsystems::DisconnectEdge edge) {
    D::g_finished.clear();
    D::client::Reset();
    D::host::Reset(edge);
}

void OnWorldChange() noexcept { ResetWorld(coop::subsystems::DisconnectEdge::SessionEnd); }

void HearEnds() {
    if (!g_endsHeard) g_endsHeard = DS::Install() && DS::SubscribeClass(L"xmaslight_C", &D::host::OnEnd, &D::host::KeyNote);
}

}  // namespace

Counters ReadCounters() {
    Counters c = D::g_counters;
    c.owed = D::host::Owed();
    return c;
}

void Install(coop::net::Session* session) {
    D::SetSession(session);
    HearEnds();
    if (g_installed) return;
    g_installed = true;
    if (!sg::WatchName(kRowFinish, kTagFinish, nullptr, &OnFinishPost))
        UE_LOGE("light_string: no watch on a string's finish -- one a player hangs reaches nobody");
    if (!sg::WatchName(kRowAction, kTagAction, &D::client::OnActionPre, nullptr))
        UE_LOGE("light_string: no watch on a string's take -- a guest's take stays on its own screen");
    ue_wrap::world_identity::AddWorldChangeListener(&OnWorldChange);
}

void Tick() {
    HearEnds();
    N::Session* const s = D::Bound();
    if (!s) return;
    const bool host = s->role() == N::Role::Host;
    if (host) D::host::FlushLog();
    if (!s->connected()) {
        D::g_finished.clear();
        return;
    }
    if (!D::g_finished.empty()) TellFinished(*s);
    if (host)
        D::host::Tick(*s);
    else
        D::client::Tick(*s);
    const Clock::time_point now = Clock::now();
    if (now - g_lastSweep < std::chrono::seconds(1)) return;
    g_lastSweep = now;
    if (!g_asmState.Idle()) g_asmState.Sweep(now, kAssemblyTtl);
    if (!g_asmAsk.Idle()) g_asmAsk.Sweep(now, kAssemblyTtl);
}

void OnStateChunk(const coop::net::BlobChunkPayload& p, int senderSlot) {
    std::vector<uint8_t> b;
    if (!D::Live(N::Role::Client) || senderSlot != 0 || !g_asmState.OnChunk(p, 0, b)) return;
    D::client::OnWord(b);
}

void OnAskChunk(const coop::net::BlobChunkPayload& p, int senderSlot) {
    N::Session* const s = D::Live(N::Role::Host);
    if (!s || senderSlot <= 0 || senderSlot >= static_cast<int>(N::kMaxPeers)) return;
    std::vector<uint8_t> b;
    if (g_asmAsk.OnChunk(p, static_cast<uint8_t>(senderSlot), b)) D::host::OnAsk(*s, senderSlot, b);
}

void QueueConnectBroadcastForSlot(int slot) {
    if (D::Live(N::Role::Host) && slot > 0 && slot < static_cast<int>(N::kMaxPeers)) D::host::QueueJoin(slot);
}

void OnPeerLeftSlot(int slot) {
    if (slot <= 0 || slot >= static_cast<int>(N::kMaxPeers)) return;
    D::host::OnPeerLeft(slot);
    g_asmAsk.ClearSlot(static_cast<uint8_t>(slot));
}

void OnDisconnect(coop::subsystems::DisconnectEdge edge) {
    const bool over = edge == coop::subsystems::DisconnectEdge::SessionEnd;
    if (over) Summary();
    ResetWorld(edge);
    g_asmState.Clear();
    g_asmAsk.Clear();
    if (over) {
        D::g_counters = {};
        D::SetSession(nullptr);
    }
}

namespace dev {

bool Drained() {
    const N::Session* const s = D::Bound();
    if (!s || !D::g_finished.empty()) return false;
    return s->role() == N::Role::Host ? D::host::Idle() : D::client::Idle();
}

void ResetBudgets(int slot) { D::host::ResetBudgets(slot); }
void PresetShare(int slot, size_t strings) { D::host::PresetShare(slot, strings); }
size_t ShareOf(int slot) { return D::host::ShareOf(slot); }
void SetWireBound(size_t points) { D::SetWireBound(points); }
void SayGrantTwice(bool on) { D::host::SayGrantTwice(on); }
void HoldWords(bool on) { D::client::HoldWords(on); }
void HoldAsks(bool on) { D::client::HoldAsks(on); }
size_t AsksWaiting() { return D::client::AsksWaiting(); }

bool SendLay(const std::wstring& key, bool noLight, const std::vector<ue_wrap::FVector>& points) {
    N::Session* const s = D::Live(N::Role::Client);
    return s && coop::blob_chunks::SendBlob(s, N::ReliableKind::LightStringAsk, D::NextSeq(),
                                            D::Blob(D::kLay, D::String{key, noLight, points}));
}

bool SendTake(const std::wstring& key) {
    N::Session* const s = D::Live(N::Role::Client);
    return s && coop::blob_chunks::SendBlob(s, N::ReliableKind::LightStringAsk, D::NextSeq(), D::Blob(D::kTake, key));
}

}  // namespace dev

}  // namespace coop::light_string_sync
