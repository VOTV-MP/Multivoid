// coop/world/light_string_sync.cpp -- see coop/world/light_string_sync.h.

#include "coop/world/light_string_sync.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/element/death_seam.h"
#include "coop/element/intent_authority.h"
#include "coop/items/save_record_wire.h"
#include "coop/net/blob_chunks.h"
#include "coop/net/intent_bucket.h"
#include "coop/net/net_clock.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/player/roster_ledger.h"
#include "coop/props/prop_key_index.h"
#include "coop/session/net_pump.h"

#include "ue_wrap/actors/light_string.h"
#include "ue_wrap/actors/prop.h"      // ReadActorSaveKey
#include "ue_wrap/actors/prop_use.h"  // CallActionOptionIndex
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/world_identity.h"
#include "ue_wrap/facts/function_row.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>
#include <deque>
#include <string>
#include <vector>

namespace coop::light_string_sync {
namespace {

namespace DS = coop::element::death_seam;
namespace E  = ue_wrap::engine;
namespace LS = ue_wrap::light_string;
namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace W  = coop::save_record_wire;
namespace sg = ue_wrap::script_gate;
using Clock = std::chrono::steady_clock;
using ue_wrap::FVector;

UE_FACT_FN(kRowFinish, "light_string", L"xmaslight_C", L"finish", Declared);
UE_FACT_FN(kRowAction, "light_string", L"xmaslight_C", L"actionOptionIndex", Declared);
constexpr int kTagFinish = 0x4C535446;   // 'LSTF'
constexpr int kTagAction = 0x4C535441;   // 'LSTA'

// A blob is an op, then what the op says. LightString: a string that stands; one that is gone, with the player whose copy
// gives the item; the two ends of a joiner's set; a take the host refused. LightStringAsk: a string hung, one to take.
enum Op : uint8_t { kHave = 1, kGone = 2, kSetBegin = 3, kSetEnd = 4, kRefused = 5, kLay = 6, kTake = 7 };
constexpr uint8_t kNoTaker = 0xFF;

constexpr size_t   kMaxWirePoints = 1024;    // 12 bytes each, well under a blob's bound
constexpr size_t   kMaxKey        = 128;
constexpr float    kMaxStepCm     = 520.f;   // the item's maxLength is 500 between clicks; a point stands 5 off its wall
constexpr float    kLayReachCm    = 3000.f;  // the last click may be far behind: a string is ended from anywhere
constexpr float    kTakeReachCm   = 460.f;   // the look's 200, and half a step to the nearest point
constexpr int      kSendsPerTick  = 8;
constexpr uint64_t kAskAgainMs    = 5000;
constexpr auto     kAssemblyTtl   = std::chrono::seconds(20);
constexpr N::IntentBudget kLayBudget{6.f, 1.f};
constexpr N::IntentBudget kTakeBudget{6.f, 2.f};

struct String {
    std::wstring key;
    bool noLight = false;
    std::vector<FVector> points;
};

std::atomic<N::Session*> g_session{nullptr};
bool g_installed = false, g_endsHeard = false;
int g_building = 0;               // this lane's own finish is running
void* g_replay = nullptr;         // CLIENT: the copy whose take the host granted
std::wstring g_granting;          // HOST: the string a granted take is ending, whose word names the taker
std::vector<ue_wrap::CachedObjRef> g_finished;   // strings a player finished, read at the next tick
using Outbox = std::deque<std::vector<uint8_t>>;
Outbox g_out[N::kMaxPeers];       // HOST: by slot; CLIENT: [0], the host
uint32_t g_seq = 0;
coop::blob_chunks::Assembler g_asmState, g_asmAsk;
Clock::time_point g_lastSweep{};
struct Asked {
    std::wstring key;
    uint64_t atMs = 0;
};
std::vector<Asked> g_takes;               // CLIENT: takes not answered yet
std::vector<std::wstring> g_lays;         // CLIENT: strings of this player's the host has not answered yet
std::vector<std::wstring> g_set;          // CLIENT: the keys a joiner's set has named so far
bool g_inSet = false;
struct Budgets {
    N::IntentBucket lay, take;
};
coop::roster_ledger::PerSlotState<Budgets> g_budgets;

// The drill's red arm: the lane says nothing, as before it was.
bool Red() {
    static const bool red = coop::config::ResolveEnum(::coop::config_registry::rows::light_string_drill) == "red";
    return red;
}

N::Session* Live(N::Role role) {
    N::Session* const s = g_session.load(std::memory_order_acquire);
    return s && s->running() && s->role() == role ? s : nullptr;
}

bool KeyOk(const std::wstring& k) {
    return !k.empty() && k.size() <= kMaxKey && k != L"None" &&
           std::all_of(k.begin(), k.end(), [](wchar_t c) { return c >= 32 && c <= 126; });
}

void* Find(const std::wstring& key) {
    std::vector<void*> all;
    LS::List(all);
    for (void* o : all)
        if (LS::IsFinished(o) && LS::KeyOf(o) == key) return o;
    return nullptr;
}

bool Read(void* string, String& out) {
    if (!LS::IsFinished(string)) return false;
    out.key = LS::EnsureKey(string);
    out.noLight = LS::HasNoLight(string);
    out.points = LS::Points(string);
    return KeyOk(out.key) && out.points.size() >= 2 && out.points.size() <= kMaxWirePoints;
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
    void* const made = LS::Build(s.key, s.noLight, s.points);
    --g_building;
    return made;
}

// ---- the wire ----

std::vector<uint8_t> Blob(uint8_t op, const std::wstring& key) {
    std::vector<uint8_t> b;
    W::AppU8(b, op);
    W::AppWStr(b, key);
    return b;
}

std::vector<uint8_t> Blob(uint8_t op, const String& s) {
    std::vector<uint8_t> b = Blob(op, s.key);
    W::AppU8(b, s.noLight ? 1 : 0);
    W::AppU16(b, static_cast<uint16_t>(s.points.size()));
    for (const FVector& p : s.points) {
        W::AppF32(b, p.X);
        W::AppF32(b, p.Y);
        W::AppF32(b, p.Z);
    }
    return b;
}

std::vector<uint8_t> GoneBlob(const std::wstring& key, uint8_t taker) {
    std::vector<uint8_t> b = Blob(kGone, key);
    W::AppU8(b, taker);
    return b;
}

// The rest of a string after its key. A place at zero is refused: the game would read it as "take the hit instead".
bool ReadString(const std::vector<uint8_t>& b, size_t& o, String& s) {
    uint8_t noLight = 0;
    uint16_t n = 0;
    if (!W::RdU8(b, o, noLight) || !W::RdU16(b, o, n) || noLight > 1 || n < 2 || n > kMaxWirePoints ||
        b.size() - o != size_t{n} * 12)
        return false;
    s.noLight = noLight != 0;
    s.points.resize(n);
    for (FVector& p : s.points) {
        if (!W::RdF32(b, o, p.X) || !W::RdF32(b, o, p.Y) || !W::RdF32(b, o, p.Z)) return false;
        for (const float v : {p.X, p.Y, p.Z})
            if (!std::isfinite(v) || std::fabs(v) > N::kMaxCoord) return false;
        if (p.X == 0.f && p.Y == 0.f && p.Z == 0.f) return false;
    }
    return o == b.size();
}

void Push(int slot, std::vector<uint8_t> blob) {
    if (!Red()) g_out[slot].push_back(std::move(blob));
}

// Every guest whose world is ready; a joiner before that is owed the whole set at its ready edge.
void Broadcast(N::Session& s, const std::vector<uint8_t>& blob) {
    for (int i = 1; i < static_cast<int>(N::kMaxPeers); ++i)
        if (s.IsSlotWorldReady(i)) Push(i, blob);
}

void Drain(N::Session& s) {
    const bool host = s.role() == N::Role::Host;
    for (int i = 0; i < static_cast<int>(N::kMaxPeers); ++i) {
        Outbox& out = g_out[i];
        if (host && !out.empty() && !s.IsSlotWorldReady(i)) continue;
        for (int n = 0; n < kSendsPerTick && !out.empty(); ++n) {
            const bool sent =
                host ? coop::blob_chunks::SendBlobToSlot(&s, i, N::ReliableKind::LightString, ++g_seq, out.front())
                     : coop::blob_chunks::SendBlob(&s, N::ReliableKind::LightStringAsk, ++g_seq, out.front());
            if (!sent) break;   // the same one again next tick, so the order stands
            out.pop_front();
        }
    }
}

// ---- the host ----

float DistSq(const FVector& a, const FVector& b) {
    return (a.X - b.X) * (a.X - b.X) + (a.Y - b.Y) * (a.Y - b.Y) + (a.Z - b.Z) * (a.Z - b.Z);
}

// Why slot is not within `reach` of the string's nearest point, or null when it is.
const char* OutOfReach(N::Session& s, int slot, const std::vector<FVector>& points, float reach) {
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(static_cast<uint8_t>(slot));
    FVector body{};
    if (!rp || !rp->valid() || !E::TryGetActorLocation(rp->GetActor(), body)) return "the sender has no body here";
    const FVector* near = nullptr;
    for (const FVector& p : points)
        if (!near || DistSq(p, body) < DistSq(*near, body)) near = &p;
    if (!near) return "it has no point";
    const auto at = coop::element::IntentTarget::ForClientIntent(s, static_cast<uint8_t>(slot), reach).AuthorizeSegment(*near, *near);
    return at ? nullptr : coop::element::OutcomeName(at.outcome);
}

const char* JudgeLay(N::Session& s, int slot, const String& in) {
    if (!g_budgets[slot].lay.Take(kLayBudget, N::NowMs())) return "too many at once";
    if (in.points.size() > kMaxGuestPoints) return "too many points";
    for (size_t i = 1; i < in.points.size(); ++i)
        if (DistSq(in.points[i - 1], in.points[i]) > kMaxStepCm * kMaxStepCm) return "two points are too far apart";
    if (coop::prop_key_index::AnotherHolder(in.key, nullptr) == coop::prop_key_index::Read::Hit) return "its key is another thing's";
    std::vector<void*> all;
    LS::List(all);
    if (all.size() >= kMaxStrings) return "too many strings hang";
    return OutOfReach(s, slot, in.points, kLayReachCm);
}

void OnLay(N::Session& s, int slot, const String& in) {
    if (void* const have = Find(in.key)) {   // said twice, or a key taken: the host's stands
        if (!Same(have, in)) Push(slot, GoneBlob(in.key, static_cast<uint8_t>(slot)));
        String mine;
        if (Read(have, mine)) Push(slot, Blob(kHave, mine));
        return;
    }
    const char* why = JudgeLay(s, slot, in);
    if (!why && !Build(in)) why = "the host could not make it";
    if (why) {
        UE_LOGW("light_string: slot %d's string of %zu points refused: %s -- its player has the item back", slot,
                in.points.size(), why);
        Push(slot, GoneBlob(in.key, static_cast<uint8_t>(slot)));
        return;
    }
    UE_LOGI("light_string: slot %d hung '%ls' (%zu points) -- the host has it", slot, in.key.c_str(), in.points.size());
    Broadcast(s, Blob(kHave, in));
}

void OnTake(N::Session& s, int slot, const std::wstring& key) {
    void* const string = Find(key);
    if (!string) {   // taken by another already: the copy goes, with no item
        Push(slot, GoneBlob(key, kNoTaker));
        return;
    }
    const char* why = g_budgets[slot].take.Take(kTakeBudget, N::NowMs())
                          ? OutOfReach(s, slot, LS::Points(string), kTakeReachCm)
                          : "too many at once";
    if (why) {
        UE_LOGI("light_string: slot %d may not take '%ls' down: %s", slot, key.c_str(), why);
        Push(slot, Blob(kRefused, key));
        return;
    }
    g_granting = key;
    E::DestroyActor(string);
    UE_LOGI("light_string: slot %d took '%ls' down", slot, key.c_str());
    Broadcast(s, GoneBlob(key, static_cast<uint8_t>(slot)));
}

// An ending string's key, by the sink's rule: one memory read. The end of one still being hung is heard too, with no key.
uint64_t KeyNote(void* string) {
    const R::FName key = ue_wrap::prop::ReadActorSaveKey(string);
    uint64_t note = 0;
    static_assert(sizeof(key) == sizeof(note));
    std::memcpy(&note, &key, sizeof(note));
    return note;
}

void OnEnd(const DS::ActorEnd& end) {
    N::Session* const s = Live(N::Role::Host);
    if (!s || end.streamedOut || !end.note) return;
    R::FName name{};
    std::memcpy(&name, &end.note, sizeof(name));
    const std::wstring key = R::ToString(name);
    if (key == g_granting) {
        g_granting.clear();   // told with its taker
        return;
    }
    if (!KeyOk(key) || Find(key)) return;
    UE_LOGI("light_string: '%ls' is gone on the host", key.c_str());
    Broadcast(*s, GoneBlob(key, kNoTaker));
}

// ---- the guest ----

void Forget(std::vector<std::wstring>& keys, const std::wstring& key) { std::erase(keys, key); }

void OnHave(const String& in) {
    Forget(g_lays, in.key);
    if (g_inSet) g_set.push_back(in.key);
    void* const have = Find(in.key);
    if (have && Same(have, in)) return;
    if (have) E::DestroyActor(have);
    if (Build(in))
        UE_LOGI("light_string: the host's '%ls' hangs here (%zu points)", in.key.c_str(), in.points.size());
    else
        UE_LOGW("light_string: the host's '%ls' could not be made here", in.key.c_str());
}

void OnGone(const std::wstring& key, uint8_t taker) {
    Forget(g_lays, key);
    std::erase_if(g_takes, [&](const Asked& a) { return a.key == key; });
    void* const copy = Find(key);
    if (!copy) return;
    ue_wrap::CachedObjRef ref;
    ref.Set(copy);
    void* const me = coop::players::Registry::Get().Local();
    if (me && taker == coop::players::Registry::Get().LocalPeerId()) {
        // The game's own body: the item into the inventory, or at the feet when that is full, and the string's end.
        g_replay = copy;
        const bool ran = ue_wrap::prop_use::CallActionOptionIndex(copy, me, nullptr, FVector{}, LS::kRemoveAction, nullptr);
        g_replay = nullptr;
        UE_LOGI("light_string: '%ls' is this player's item again%s", key.c_str(), ran ? "" : " -- the game's take did not run");
    } else {
        UE_LOGI("light_string: the host's '%ls' went", key.c_str());
    }
    if (ref.Alive()) E::DestroyActor(copy);
}

void OnSetEnd() {
    if (!g_inSet) return;
    g_inSet = false;
    std::vector<void*> all;
    LS::List(all);
    int dropped = 0;
    for (void* o : all) {
        const std::wstring key = LS::KeyOf(o);
        const auto named = [&](const std::vector<std::wstring>& v) { return std::find(v.begin(), v.end(), key) != v.end(); };
        if (!LS::IsFinished(o) || named(g_set) || named(g_lays)) continue;
        if (std::any_of(g_finished.begin(), g_finished.end(), [o](const auto& f) { return f.Raw() == o; })) continue;
        E::DestroyActor(o);
        ++dropped;
    }
    UE_LOGI("light_string: the host's %zu string(s) hang here, %d of the save's gone", g_set.size(), dropped);
    g_set.clear();
}

sg::Verdict OnActionPre(const sg::Call& c) {
    if (!c.object || c.object == g_replay || Red() || !Live(N::Role::Client)) return sg::Verdict::Run;
    const std::wstring key = LS::KeyOf(c.object);
    if (!KeyOk(key)) return sg::Verdict::Cancel;   // no string of the host's
    const uint64_t now = N::NowMs();
    std::erase_if(g_takes, [&](const Asked& a) { return now - a.atMs > kAskAgainMs; });
    for (const Asked& a : g_takes)
        if (a.key == key) return sg::Verdict::Cancel;
    g_takes.push_back({key, now});
    Push(0, Blob(kTake, key));
    return sg::Verdict::Cancel;
}

// ---- both ----

// The load's finish is no player's, and its strings are the save's on every peer.
void OnFinishPost(const sg::Call& c) {
    if (g_building > 0 || !c.object || (c.callerFunction && R::NameEquals(R::NameOf(c.callerFunction), L"loadData"))) return;
    N::Session* const s = g_session.load(std::memory_order_acquire);
    if (!s || !s->running()) return;
    ue_wrap::CachedObjRef ref;
    ref.Set(c.object);
    g_finished.push_back(ref);
}

void TellFinished(N::Session& s) {
    std::vector<ue_wrap::CachedObjRef> finished;
    finished.swap(g_finished);
    const bool host = s.role() == N::Role::Host;
    if (!host && !coop::net_pump::HasAnnouncedWorldReady()) return;
    for (const ue_wrap::CachedObjRef& ref : finished) {
        void* const string = ref.Get();
        String mine;
        if (!string || !LS::IsFinished(string)) continue;   // one click alone makes no string: the game ended it
        if (!Read(string, mine)) {
            UE_LOGW("light_string: a string of %zu points cannot cross", LS::Points(string).size());
            continue;
        }
        UE_LOGI("light_string: this player hung '%ls' (%zu points)", mine.key.c_str(), mine.points.size());
        if (host) {
            Broadcast(s, Blob(kHave, mine));
        } else {
            g_lays.push_back(mine.key);
            Push(0, Blob(kLay, mine));
        }
    }
}

void Reset() {
    for (Outbox& out : g_out) out.clear();
    g_finished.clear();
    g_takes.clear();
    g_lays.clear();
    g_set.clear();
    g_inSet = false;
    g_granting.clear();
}

void OnWorldChange() noexcept { Reset(); }

void HearEnds() {
    if (!g_endsHeard) g_endsHeard = DS::Install() && DS::SubscribeClass(L"xmaslight_C", &OnEnd, &KeyNote);
}

}  // namespace

void Install(coop::net::Session* session) {
    g_session.store(session, std::memory_order_release);
    HearEnds();
    if (g_installed) return;
    g_installed = true;
    if (!sg::WatchName(kRowFinish, kTagFinish, nullptr, &OnFinishPost))
        UE_LOGE("light_string: no watch on a string's finish -- one a player hangs reaches nobody");
    if (!sg::WatchName(kRowAction, kTagAction, &OnActionPre, nullptr))
        UE_LOGE("light_string: no watch on a string's take -- a guest's take stays on its own screen");
    ue_wrap::world_identity::AddWorldChangeListener(&OnWorldChange);
}

void Tick() {
    HearEnds();
    N::Session* const s = g_session.load(std::memory_order_acquire);
    if (!s || !s->connected()) {
        g_finished.clear();
        return;
    }
    if (!g_finished.empty()) TellFinished(*s);
    Drain(*s);
    const Clock::time_point now = Clock::now();
    if (now - g_lastSweep < std::chrono::seconds(1)) return;
    g_lastSweep = now;
    if (!g_asmState.Idle()) g_asmState.Sweep(now, kAssemblyTtl);
    if (!g_asmAsk.Idle()) g_asmAsk.Sweep(now, kAssemblyTtl);
}

void OnStateChunk(const coop::net::BlobChunkPayload& p, int senderSlot) {
    std::vector<uint8_t> b;
    if (!Live(N::Role::Client) || senderSlot != 0 || !g_asmState.OnChunk(p, 0, b)) return;
    size_t o = 0;
    uint8_t op = 0, taker = kNoTaker;
    String in;
    if (!W::RdU8(b, o, op) || !W::RdWStr(b, o, in.key)) return;
    if (op == kSetBegin) {
        g_set.clear();
        g_inSet = true;
    } else if (op == kSetEnd) {
        OnSetEnd();
    } else if (!KeyOk(in.key)) {
        UE_LOGW("light_string: a word of the host's without a key -- dropped");
    } else if (op == kHave && ReadString(b, o, in)) {
        OnHave(in);
    } else if (op == kGone && W::RdU8(b, o, taker)) {
        OnGone(in.key, taker);
    } else if (op == kRefused) {
        std::erase_if(g_takes, [&](const Asked& a) { return a.key == in.key; });
    }
}

void OnAskChunk(const coop::net::BlobChunkPayload& p, int senderSlot) {
    N::Session* const s = Live(N::Role::Host);
    if (!s || Red() || senderSlot <= 0 || senderSlot >= static_cast<int>(N::kMaxPeers)) return;
    std::vector<uint8_t> b;
    if (!g_asmAsk.OnChunk(p, static_cast<uint8_t>(senderSlot), b)) return;
    size_t o = 0;
    uint8_t op = 0;
    String in;
    const bool named = W::RdU8(b, o, op) && W::RdWStr(b, o, in.key) && KeyOk(in.key);
    if (named && op == kLay && ReadString(b, o, in)) OnLay(*s, senderSlot, in);
    else if (named && op == kTake && o == b.size()) OnTake(*s, senderSlot, in.key);
    else UE_LOGW("light_string: a malformed ask from slot %d -- dropped", senderSlot);
}

void QueueConnectBroadcastForSlot(int slot) {
    if (!Live(N::Role::Host) || slot <= 0 || slot >= static_cast<int>(N::kMaxPeers)) return;
    g_out[slot].clear();   // the set says it all
    Push(slot, Blob(kSetBegin, std::wstring()));
    std::vector<void*> all;
    LS::List(all);
    size_t n = 0;
    for (void* o : all) {
        String mine;
        if (!Read(o, mine)) continue;
        Push(slot, Blob(kHave, mine));
        ++n;
    }
    Push(slot, Blob(kSetEnd, std::wstring()));
    UE_LOGI("light_string: slot %d is owed the host's %zu string(s)", slot, n);
}

void OnPeerLeftSlot(int slot) {
    if (slot <= 0 || slot >= static_cast<int>(N::kMaxPeers)) return;
    g_out[slot].clear();
    g_asmAsk.ClearSlot(static_cast<uint8_t>(slot));
}

void OnDisconnect() {
    Reset();
    g_asmState.Clear();
    g_asmAsk.Clear();
    g_session.store(nullptr, std::memory_order_release);
}

}  // namespace coop::light_string_sync
