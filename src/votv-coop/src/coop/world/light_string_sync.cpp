// coop/world/light_string_sync.cpp -- the core of the string-of-lights lane: the session, the watches on the game, the
// strings a player finished and the dispatch to the host's and the guest's half. See coop/world/light_string_sync.h.

#include "coop/world/light_string_sync.h"

#include "light_string_internal.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/requester_feedback/requester_feedback.h"
#include "coop/session/net_pump.h"

#include "ue_wrap/actors/light_string.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/world_identity.h"
#include "ue_wrap/facts/function_row.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>

namespace coop::light_string_sync {
namespace detail {

Counters g_counters;

}  // namespace detail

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

std::atomic<N::Session*> g_session{nullptr};
bool g_installed = false, g_endsHeard = false;
int g_building = 0;   // this lane's own finish is running
std::vector<ue_wrap::CachedObjRef> g_finished;   // strings a player finished, read at the next tick
size_t g_wireBound = 0;   // [dev] SetWireBound
uint32_t g_seq = 0;
coop::blob_chunks::Assembler g_asmState, g_asmAsk;
Clock::time_point g_lastSweep{};

// The load's finish is no player's, and its strings are the save's on every peer.
void OnFinishPost(const sg::Call& c) {
    if (g_building > 0 || !c.object || (c.callerFunction && R::NameEquals(R::NameOf(c.callerFunction), L"loadData"))) return;
    N::Session* const s = g_session.load(std::memory_order_acquire);
    if (!s || !s->running()) return;
    // The host keys it now, a guest there or not, as its save would. One the finish itself ended is not keyed.
    if (s->role() == N::Role::Host && R::IsLive(c.object)) LS::EnsureKey(c.object);
    ue_wrap::CachedObjRef ref;
    ref.Set(c.object);
    g_finished.push_back(ref);
}

void TellFinished(N::Session& s) {
    const bool host = s.role() == N::Role::Host;
    // The host hears no ask of a guest's before its world is announced: the queue waits for that.
    if (!host && !coop::net_pump::HasAnnouncedWorldReady()) return;
    std::vector<ue_wrap::CachedObjRef> finished;
    finished.swap(g_finished);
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
    g_finished.clear();
    D::client::Reset();
    D::host::Reset(edge);
}

void OnWorldChange() noexcept { ResetWorld(coop::subsystems::DisconnectEdge::SessionEnd); }

void HearEnds() {
    if (!g_endsHeard) g_endsHeard = DS::Install() && DS::SubscribeClass(L"xmaslight_C", &D::host::OnEnd, &D::host::KeyNote);
}

}  // namespace

namespace detail {

N::Session* Live(N::Role role) {
    N::Session* const s = g_session.load(std::memory_order_acquire);
    return s && s->running() && s->role() == role ? s : nullptr;
}

uint32_t NextSeq() { return ++g_seq; }

void ListNow(std::vector<void*>& out) {
    // The index applies births once a frame, ahead of the frame's tasks, so a string built earlier in this task still
    // waits in its queue, and so does its class when it loaded for it: they are applied first. For a word, an ask or a
    // join; never per tick, never from an index listener.
    if (!dev::RedIs(dev::Red::Drain)) ue_wrap::object_index::DrainAll();
    LS::List(out);
}

void* Find(const std::wstring& key) {
    std::vector<void*> all;
    ListNow(all);
    for (void* o : all)
        if (LS::IsFinished(o) && LS::KeyOf(o) == key) return o;
    return nullptr;
}

bool Read(void* string, String& out) {
    if (!LS::IsFinished(string)) return false;
    out.key = LS::EnsureKey(string);
    out.noLight = LS::HasNoLight(string);
    out.points = LS::Points(string);
    return KeyOk(out.key) && out.points.size() >= 2 && out.points.size() <= (g_wireBound ? g_wireBound : kMaxWirePoints);
}

bool Same(void* string, const String& s) {
    const std::vector<FVector> have = LS::Points(string);
    if (LS::HasNoLight(string) != s.noLight || have.size() != s.points.size()) return false;
    for (size_t i = 0; i < have.size(); ++i)
        if (std::fabs(have[i].X - s.points[i].X) > 1.f || std::fabs(have[i].Y - s.points[i].Y) > 1.f ||
            std::fabs(have[i].Z - s.points[i].Z) > 1.f)
            return false;
    return true;
}

void* Build(const String& s) {
    ++g_building;
    // The game's "too many lights" hint, at the tenth point, is for the player who hangs the string.
    const coop::requester_feedback::Silence quiet;
    void* const made = LS::Build(s.key, s.noLight, s.points);
    --g_building;
    return made;
}

bool IsQueuedFinish(const void* string) {
    return std::any_of(g_finished.begin(), g_finished.end(), [string](const auto& f) { return f.Raw() == string; });
}

void SetWireBound(size_t points) { g_wireBound = points; }

}  // namespace detail

Counters ReadCounters() {
    Counters c = D::g_counters;
    c.owed = D::host::Owed();
    return c;
}

void Install(coop::net::Session* session) {
    g_session.store(session, std::memory_order_release);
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
    N::Session* const s = g_session.load(std::memory_order_acquire);
    if (!s) return;
    const bool host = s->role() == N::Role::Host;
    if (host) D::host::FlushLog();
    if (!s->connected()) {
        g_finished.clear();
        return;
    }
    if (!g_finished.empty()) TellFinished(*s);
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
        g_session.store(nullptr, std::memory_order_release);
    }
}

namespace dev {

bool RedIs(Red red) {
    static const Red armed = [] {
        constexpr const char* kArms[] = {"off", "silent",  "held",   "reach", "step", "share",
                                         "key", "pending", "budget", "keep",  "drain"};
        const std::string value = coop::config::ResolveEnum(::coop::config_registry::rows::light_string_red);
        for (size_t i = 0; i < std::size(kArms); ++i)
            if (value == kArms[i]) return static_cast<Red>(i);
        return Red::Off;
    }();
    return armed == red;
}

bool Drained() {
    const N::Session* const s = g_session.load(std::memory_order_acquire);
    if (!s || !g_finished.empty()) return false;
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
