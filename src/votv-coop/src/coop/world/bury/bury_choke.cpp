// coop/world/bury/bury_choke.cpp -- see coop/world/bury/bury_choke.h.

#include "coop/world/bury/bury_choke.h"

#include "coop/net/session.h"
#include "coop/session/net_pump.h"  // IsInAnnouncedWorld: a client's own world load runs natively
#include "coop/world/bury/bury_apply_latch.h"

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine_pawn.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/world/dirthole_item.h"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <vector>

namespace coop::bury_choke {
namespace {

namespace D  = ue_wrap::dirthole_item;
namespace sg = ue_wrap::script_gate;

// dirthole_item_C's BeginPlay is the parent actor_save_C's setup, the game's own list Add and its tick enable; the 3am mound
// inherits it and the goreSlither mound does too, so one Declared row holds the three. Both tick rows are the classes' own.
UE_FACT_FN(kRowBegin, "bury", L"dirthole_item_C", L"ReceiveBeginPlay", Declared);
UE_FACT_FN(kRowTick, "bury", L"dirthole_item_C", L"ReceiveTick", Declared);
UE_FACT_FN(kRowSlitherTick, "bury", L"dirthole_item_goreSlither_C", L"ReceiveTick", Declared);
UE_FACT_FN(kRowTimer, "bury", L"undergroundGarbageSpawner_C", L"timer", Declared);

constexpr int kTagBegin       = 0x42524247;  // 'BRBG'
constexpr int kTagTick        = 0x42525449;  // 'BRTI'
constexpr int kTagSlitherTick = 0x42525354;  // 'BRST'
constexpr int kTagTimer       = 0x4252544D;  // 'BRTM'

enum Row : int { kBegin, kTickRow, kSlitherRow, kTimerRow, kRowCount };
constexpr int kClasses = D::kClassCount + 1;   // the three mound classes, and the spawner (its own column)

std::atomic<coop::net::Session*> g_session{nullptr};
uint64_t g_refused[kRowCount] = {};
bool g_said[kRowCount][kClasses] = {};
std::vector<ue_wrap::CachedObjRef> g_destroyNext;   // the copies a cancelled BeginPlay left: destroyed at the next tick
std::chrono::steady_clock::time_point g_rateAt{};   // the cancelled-tick rate is said once a minute: when the minute began,
uint64_t g_rateMark = 0;                           // and how many ticks were cancelled by then

bool OnClient() {
    auto* s = g_session.load(std::memory_order_acquire);
    return s && s->running() && s->role() == coop::net::Role::Client;
}

// A refusal: counted by row, and said once per row and class in a session.
void Refused(Row row, int cls, const char* what) {
    ++g_refused[row];
    const int col = cls >= 0 ? cls : kClasses - 1;
    if (g_said[row][col]) return;
    g_said[row][col] = true;
    UE_LOGI("bury: a client's game mints no mound after its world is ready -- %s refused (class %ls; the rest are counted)", what,
            cls >= 0 ? D::ClassName(cls) : L"spawner");
}

// A mound's BeginPlay, on a client whose world is announced: the lane's own copy runs; any other is cancelled, and its actor
// destroyed at the next tick.
sg::Verdict OnBeginPre(const sg::Call& call) {
    if (!OnClient() || !call.object || !coop::net_pump::IsInAnnouncedWorld(call.object)) return sg::Verdict::Run;
    if (coop::bury_apply_latch::Applying()) return sg::Verdict::Run;
    const int cls = D::ClassIndexOf(call.object);
    Refused(kBegin, cls, "a mound's BeginPlay");
    ue_wrap::CachedObjRef ref;
    ref.Set(call.object);
    g_destroyNext.push_back(ref);
    return sg::Verdict::Cancel;
}

// A mound's tick: a copy never ages, expires or mints on a client; its end is the host's word.
sg::Verdict OnTickPre(const sg::Call& call) {
    if (!OnClient() || !call.object || !coop::net_pump::IsInAnnouncedWorld(call.object)) return sg::Verdict::Run;
    Refused(kTickRow, D::ClassIndexOf(call.object), "a mound's tick");
    return sg::Verdict::Cancel;
}

sg::Verdict OnSlitherTickPre(const sg::Call& call) {
    if (!OnClient() || !call.object || !coop::net_pump::IsInAnnouncedWorld(call.object)) return sg::Verdict::Run;
    Refused(kSlitherRow, D::ClassIndexOf(call.object), "a goreSlither mound's tick");
    return sg::Verdict::Cancel;
}

// The spawner's timer: the root of about 56 mounds a minute, none of them the host's.
sg::Verdict OnTimerPre(const sg::Call& call) {
    if (!OnClient() || !call.object || !coop::net_pump::IsInAnnouncedWorld(call.object)) return sg::Verdict::Run;
    Refused(kTimerRow, -1, "the garbage spawner's timer");
    return sg::Verdict::Cancel;
}

// What the tick gates cost a client: a held mound's tick is cancelled at the gate every frame, so the count of them in the last
// minute, as a rate, is said once a minute while it is not zero.
void SayTickRate() {
    const auto now = std::chrono::steady_clock::now();
    const uint64_t total = g_refused[kTickRow] + g_refused[kSlitherRow];
    if (g_rateAt.time_since_epoch().count() == 0) {
        g_rateAt = now;
        g_rateMark = total;
        return;
    }
    const long long secs = std::chrono::duration_cast<std::chrono::seconds>(now - g_rateAt).count();
    if (secs < 60) return;
    const uint64_t cancelled = total - g_rateMark;
    if (cancelled != 0)
        UE_LOGI("bury: the client choke cancelled %llu mound tick(s) in %lld s (%.1f a second)", static_cast<unsigned long long>(cancelled),
                secs, static_cast<double>(cancelled) / static_cast<double>(secs));
    g_rateAt = now;
    g_rateMark = total;
}

struct Watch { const ue_wrap::facts::Function* row; int tag; sg::PreFn pre; };
const Watch kWatches[kRowCount] = {
    { &kRowBegin, kTagBegin, &OnBeginPre },
    { &kRowTick, kTagTick, &OnTickPre },
    { &kRowSlitherTick, kTagSlitherTick, &OnSlitherTickPre },
    { &kRowTimer, kTagTimer, &OnTimerPre },
};

// Each watch registers once: a refusal (a full gate table) is final, and said once. The set settles once every watch is live,
// or once no name is left to resolve and the rest are dead for good.
enum class Reg : uint8_t { Pending, Registered, Refused };
Reg  g_reg[kRowCount] = {};
bool g_settled = false;

void RegisterWatches() {
    for (int i = 0; i < kRowCount; ++i) {
        if (g_reg[i] != Reg::Pending) continue;
        if (sg::WatchName(*kWatches[i].row, kWatches[i].tag, kWatches[i].pre, nullptr)) {
            g_reg[i] = Reg::Registered;
            continue;
        }
        g_reg[i] = Reg::Refused;
        UE_LOGE("bury: the script-body gate refused the watch on '%ls' of '%ls' -- for the rest of this process a client's game "
                "mints mounds there", kWatches[i].row->Name(), kWatches[i].row->Class());
    }
}

// A process that hosts after it joined: its host has no use for the client's rows, so the gate does not run them on every mound's
// tick. A watch the gate refused stays refused.
void RetireWatches() {
    for (int i = 0; i < kRowCount; ++i) {
        if (g_reg[i] != Reg::Registered) continue;
        sg::UnwatchName(*kWatches[i].row, kWatches[i].tag, kWatches[i].pre, nullptr);
        g_reg[i] = Reg::Pending;
        g_settled = false;
    }
}

}  // namespace

// Idempotent: the pump calls it every tick, so it stores the session and puts the watches in the role's state, nothing else. The
// counts and the said-latches belong to the session and end with it (OnDisconnect); the destroy queue is Tick's.
void Install(coop::net::Session* session) {
    g_session.store(session, std::memory_order_release);
    if (session && session->role() == coop::net::Role::Client) RegisterWatches();
    else RetireWatches();
}

void OnDisconnect() {
    uint64_t total = 0;
    for (const uint64_t n : g_refused) total += n;
    if (total != 0)
        UE_LOGI("bury: this session refused %llu begin(s), %llu tick(s), %llu goreSlither tick(s) and %llu spawner timer(s) on a client",
                static_cast<unsigned long long>(g_refused[kBegin]), static_cast<unsigned long long>(g_refused[kTickRow]),
                static_cast<unsigned long long>(g_refused[kSlitherRow]), static_cast<unsigned long long>(g_refused[kTimerRow]));
    for (uint64_t& n : g_refused) n = 0;
    g_rateAt = {};
    g_rateMark = 0;
    for (auto& row : g_said)
        for (bool& said : row) said = false;
    g_destroyNext.clear();
}

void Tick() {
    sg::ResolvePendingNames();
    if (!g_destroyNext.empty()) {
        std::vector<ue_wrap::CachedObjRef> now;
        now.swap(g_destroyNext);
        for (const ue_wrap::CachedObjRef& ref : now)
            if (ref.Alive()) ue_wrap::engine::DestroyActor(ref.Get());
    }
    if (!OnClient()) return;
    SayTickRate();
    if (g_settled) return;
    int live = 0, pending = 0;
    for (int i = 0; i < kRowCount; ++i) {
        if (g_reg[i] == Reg::Pending) ++pending;
        else if (g_reg[i] == Reg::Registered && sg::NameWatchLive(*kWatches[i].row, kWatches[i].tag)) ++live;
    }
    if (live == kRowCount) {
        g_settled = true;
        UE_LOGI("bury: the client choke's gates are live: a mound's BeginPlay and tick, a goreSlither mound's tick, the spawner's timer");
    } else if (pending == 0 && sg::PendingNameCount() == 0) {
        g_settled = true;
        UE_LOGE("bury: %d of %d client choke gates are dead (refused, or resolved into a full table) -- a client's game mints "
                "mounds there", kRowCount - live, kRowCount);
    }
}

}  // namespace coop::bury_choke
