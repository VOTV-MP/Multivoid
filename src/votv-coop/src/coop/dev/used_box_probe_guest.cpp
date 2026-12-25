// coop/dev/used_box_probe_guest.cpp -- the guest's side: it walks to the host, then answers the host's words in
// their order, one at a time: the presses at a named box's copy, what it holds of the births, its rug count and
// its own burger advancement.

#include "used_box_probe_detail.h"

#include "coop/dev/director/director.h"
#include "coop/element/registry.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"

#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_attach.h"
#include "ue_wrap/world/votv_lib.h"

#include <array>

namespace coop::dev::used_box_probe::detail {

namespace {

namespace R = ue_wrap::reflection;
namespace E = ue_wrap::engine;

constexpr float kReachCm = 150.f;
constexpr int kWalkDeadlineS = 180;
constexpr size_t kIds = 64;

enum class St { Join, Walk, Idle, CopyWait, Press, Contents, Food, Done };

St g_st = St::Join;
uint64_t g_at = 0;
int g_ticks = 0, g_case = 0;
std::shared_ptr<coop::director::BackgroundWalk> g_walk;
std::array<uint32_t, kIds> g_ids{};          // as the host names them: 0 the box or burger, 1.. the births
std::vector<uint32_t> g_contents, g_food;    // the births' ids, kept for the last reading
uint32_t g_boxId = 0;
ue_wrap::CachedObjRef g_copy;
ue_wrap::FVector g_copyAt{};
std::vector<void*> g_items;
Presser g_presser;

void Go(St st) {
    g_st = st;
    g_at = Now();
    g_ticks = 0;
}

bool Late(uint64_t bound = kBoundMs) { return g_at && Now() - g_at > bound; }

void Arrive(bool arrived) {
    if (!arrived) Missed(Miss::GuestWalk);
    g_walk.reset();
    Send(Word::Arrived, arrived ? 1u : 0u);
    Go(St::Idle);
}

// How many of the named births this peer holds, each said.
uint32_t SayHeld(const char* what, const char* when, const std::vector<uint32_t>& ids, uint32_t sourceId) {
    uint32_t held = 0;
    for (size_t i = 0; i < ids.size(); ++i) {
        void* const a = ids[i] ? coop::element::LivePropActor(ids[i]) : nullptr;
        if (a) ++held;
        LogActor(what, i, a, ids[i]);
    }
    Fact("%s peer=guest at=%s holds=%u of %zu source-copy=%d", what, when, held, ids.size(),
         sourceId && coop::element::LivePropActor(sourceId) ? 1 : 0);
    return held;
}

void Keep(std::vector<uint32_t>& out, uint32_t n) {
    out.assign(g_ids.begin() + 1, g_ids.begin() + 1 + (n < kIds - 1 ? n : static_cast<uint32_t>(kIds - 1)));
    g_boxId = g_ids[0];
}

// One progressAdvancement("burger") on this machine's own save.
void Progress(int call) {
    bool finished = false;
    R::FName name{};
    if (!ue_wrap::votv_lib::ProgressAdvancement(ue_wrap::fname_utils::StringToFName(L"burger"), false, Me(), finished, name))
        return Missed(Miss::AdvanceCall);
    Fact("advancement peer=guest call=%d finished=%d name=%ls", call, finished ? 1 : 0, R::ToString(name).c_str());
}

uint32_t g_foodSource = 0, g_contentsSource = 0;

void Answer(Word word, uint32_t arg) {
    switch (word) {
    case Word::IdLow:
    case Word::IdHigh: {
        const size_t i = (arg >> 16) & 0xFFu;
        if (i >= kIds) return;
        const uint32_t half = arg & 0xFFFFu;
        g_ids[i] = word == Word::IdLow ? half : (g_ids[i] & 0xFFFFu) | (half << 16);
        return;
    }
    case Word::Press:
        g_case = static_cast<int>(arg);
        g_copy.Reset();
        return Go(St::CopyWait);
    case Word::RugBefore:
        Fact("rug peer=guest when=before count=%d", CountRugs());
        return Send(Word::RugCounted);
    case Word::RugLaid: return Fact("rug peer=guest when=laid count=%d", CountRugs());
    case Word::Contents:
        Keep(g_contents, arg);
        g_contentsSource = g_boxId;
        return Go(St::Contents);
    case Word::Food:
        Keep(g_food, arg);
        g_foodSource = g_boxId;
        return Go(St::Food);
    case Word::Advance:
        LogAdvancement("guest", "before");
        Progress(1);
        LogAdvancement("guest", "after-first");
        Progress(2);
        LogAdvancement("guest", "after-second");
        return Send(Word::AdvanceDone);
    case Word::End:
        Fact("rug peer=guest when=end count=%d", CountRugs());
        SayHeld("contents", "end", g_contents, g_contentsSource);
        SayHeld("burger food", "end", g_food, g_foodSource);
        Send(Word::Done);
        return Go(St::Done);
    default: return;
    }
}

void EndCase() {
    Send(Word::CaseDone, static_cast<uint32_t>(g_case));
    g_copy.Reset();
    WatchBox(nullptr);
    Go(St::Idle);
}

}  // namespace

void GuestTick(coop::net::Session&) {
    ++g_ticks;
    switch (g_st) {
    case St::Join: {
        if (!coop::net_pump::HasAnnouncedWorldReady() || coop::join_progress::Active() || !Me()) return;
        if (!g_at) g_at = Now();
        coop::RemotePlayer* const host = coop::players::Registry::Get().Puppet(0);
        ue_wrap::FVector at{};
        if (!host || !host->valid() || !host->TryGetLocation(at)) {
            if (Late()) Arrive(false);
            return;
        }
        g_walk = coop::director::StartBackgroundWalk(at, kReachCm, kWalkDeadlineS);
        if (!g_walk) return Arrive(false);
        return Go(St::Walk);
    }
    case St::Walk: {
        const int state = g_walk->state.load();
        if (state == 1) return Arrive(true);
        if (state == 2) return Arrive(false);
        if (!Late(kWalkBoundMs)) return;
        coop::director::CancelBackgroundWalk(*g_walk);
        return Arrive(false);
    }
    case St::Idle: {
        Word word{};
        uint32_t arg = 0;
        while (g_st == St::Idle && NextWord(word, arg)) Answer(word, arg);
        return;
    }
    case St::CopyWait: {
        if (!g_copy.Get()) {
            if (void* const a = coop::element::LivePropActor(g_ids[0])) {
                g_copy.Set(a);
                g_ticks = 0;
            }
        }
        void* const copy = g_copy.Get();
        if (!copy || g_ticks < kSettle || (!CaseStanding(g_case) && !E::IsActorRootBodyAtRest(copy))) {
            if (!Late()) return;
            if (!copy) {
                Missed(Miss::BoxNeverCopied);
                return EndCase();
            }
            Missed(Miss::BoxNeverRested);
        }
        E::TryGetActorLocation(copy, g_copyAt);
        Items(g_items);
        g_presser.Start(copy, "guest", g_case);
        return Go(St::Press);
    }
    case St::Press:
        if (!g_presser.Tick()) return;
        Fact("case end peer=guest place=%s alt=%s copy-there=%d items-born=%zu", CaseStanding(g_case) ? "standing" : "floor",
             CaseAlt(g_case) ? "down" : "up", g_copy.Get() ? 1 : 0, ItemsSince(g_items, g_copyAt, false));
        return EndCase();
    case St::Contents:
        if (g_ticks < kSettle) return;
        Send(Word::ContentsSeen, SayHeld("contents", "receipt", g_contents, g_contentsSource));
        return Go(St::Idle);
    case St::Food:
        if (g_ticks < kSettle) return;
        Send(Word::FoodSeen, SayHeld("burger food", "receipt", g_food, g_foodSource));
        return Go(St::Idle);
    case St::Done: return;
    }
}

void GuestReset() {
    if (g_walk) coop::director::CancelBackgroundWalk(*g_walk);
    g_walk.reset();
    g_st = St::Join;
    g_at = 0;
    g_ticks = g_case = 0;
    g_ids.fill(0);
    g_contents.clear();
    g_food.clear();
    g_boxId = g_foodSource = g_contentsSource = 0;
    g_copy.Reset();
    g_items.clear();
    g_presser.Reset();
}

}  // namespace coop::dev::used_box_probe::detail
