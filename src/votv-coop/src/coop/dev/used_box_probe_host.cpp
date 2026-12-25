// coop/dev/used_box_probe_host.cpp -- the host's steps, each started by an event: the direct use that must open a
// box, the presses at its own boxes, the guest's boxes, the box's births, the rug, the burger, the guest's
// advancement, the verdict. A bound only records what was not measured.

#include "used_box_probe_detail.h"

#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_attach.h"
#include "ue_wrap/engine/engine_pawn.h"

#include <cmath>

namespace coop::dev::used_box_probe::detail {

namespace {

namespace R = ue_wrap::reflection;
namespace E = ue_wrap::engine;

constexpr int kGuestSlot = 1;
constexpr int32_t kBoxEntry = 1958, kBurgerEntry = 152;   // the graphs' own entries: the box's births, the food

enum class St {
    WaitGuest, Control, ControlUse, HostSpawn, HostRest, HostPress, GuestSpawn, GuestRest, GuestPress,
    ContentsSpawn, ContentsEntry, ContentsIds, ContentsAnswer, Rug, RugLay, BurgerSpawn, BurgerEntry, BurgerIds,
    BurgerAnswer, Advance, AdvanceWait, End, EndWait, Done,
};

St g_st = St::WaitGuest;
uint64_t g_at = 0;       // the step's start, for its bound
int g_ticks = 0, g_case = 0;
bool g_guest = false;    // the guest stands by the host and answers
uint32_t g_got[kWords] = {}, g_arg[kWords] = {}, g_base = 0;
ue_wrap::FVector g_dir{1.f, 0.f, 0.f};   // from the guest to the host: the host's side of the two
ue_wrap::FVector g_boxAt{};
ue_wrap::CachedObjRef g_box;
std::vector<void*> g_items;
std::vector<ue_wrap::CachedObjRef> g_born;
uint32_t g_boxEid = 0;
Presser g_presser;

void Go(St st) {
    g_st = st;
    g_at = Now();
    g_ticks = 0;
}

bool Late(uint64_t bound = kBoundMs) { return g_at && Now() - g_at > bound; }

uint32_t Got(Word w) { return g_got[static_cast<size_t>(w)]; }
void Expect(Word w) { g_base = Got(w); }
bool Answered(Word w) { return Got(w) > g_base; }

void Drain() {
    Word w{};
    uint32_t a = 0;
    while (NextWord(w, a)) {
        const auto i = static_cast<size_t>(w);
        if (w == Word::Missed) {
            if (a < static_cast<uint32_t>(Miss::Count)) Missed(static_cast<Miss>(a));
        } else if (i < kWords) {
            ++g_got[i];
            g_arg[i] = a;
        }
    }
}

// A guest that stopped answering is asked nothing more.
void GuestLost() {
    Missed(Miss::GuestSilent);
    g_guest = false;
}

bool MyPlace(ue_wrap::FVector& out) { return E::TryGetActorLocation(Me(), out); }

bool GuestPlace(ue_wrap::FVector& out) {
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(kGuestSlot);
    return rp && rp->valid() && rp->TryGetLocation(out);
}

// A fresh box of this case at `from` along `dir`; what stood there before is remembered.
bool LayBox(const ue_wrap::FVector& from, const ue_wrap::FVector& dir, bool standing) {
    g_boxAt = Beside(from, dir, kAheadCm, !standing);
    Items(g_items);
    g_box.Set(SpawnOrderBox(g_boxAt, standing));
    if (g_box.Get()) return true;
    Missed(Miss::BoxSpawn);
    return false;
}

// The case's box and whatever it gave birth to go, so the next press meets one box.
size_t Clear() {
    const size_t born = ItemsSince(g_items, g_boxAt, true);
    if (void* const box = g_box.Get()) E::DestroyActor(box);
    g_box.Reset();
    WatchBox(nullptr);
    return born;
}

bool Rested(bool standing) {
    return g_ticks >= kSettle && (standing || E::IsActorRootBodyAtRest(g_box.Get()));
}

void DirectUse() {
    void* const box = g_box.Get();
    void* const me = Me();
    if (!box || !me) return Missed(Miss::DirectUse);
    WatchBox(box);
    if (!SetAlt(true)) Missed(Miss::AltField);
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(box), L"player_use"));
    if (f.valid() && f.Set<void*>(L"player", me)) ue_wrap::Call(box, f);
    SetAlt(false);
    const bool entered = UseEntries() > 0, there = Live(box);
    Fact("control: player_use called directly with alt down: entered=%d there=%d", entered ? 1 : 0, there ? 1 : 0);
    if (!entered) Missed(Miss::UseWatch);
    if (there) Missed(Miss::DirectUse);
}

void SayBorn(const char* when) {
    Fact("contents at=%s born=%zu box-there=%d", when, g_born.size(), g_box.Get() ? 1 : 0);
    for (size_t i = 0; i < g_born.size(); ++i) {
        void* const a = g_born[i].Get();
        LogActor("contents actor", i, a, a ? EidOf(a) : 0u);
    }
}

// Enter `graph` of the box or burger at `entry` and keep what was born in the call.
bool EnterAndCollect(const wchar_t* graph, int32_t entry) {
    std::vector<void*> before, born;
    Actors(before);
    const bool ran = ue_wrap::CallGraphEntry(g_box.Get(), graph, entry);
    BornSince(before, born);
    g_born.assign(born.size(), ue_wrap::CachedObjRef());
    for (size_t i = 0; i < born.size(); ++i) g_born[i].Set(born[i]);
    if (!ran) Missed(Miss::GraphEntry);
    return ran;
}

bool BornNamed() {
    for (const ue_wrap::CachedObjRef& r : g_born)
        if (void* const a = r.Get(); a && !EidOf(a)) return false;
    return true;
}

void NameBorn(Word word) {
    SendId(0, g_boxEid);
    for (size_t i = 0; i < g_born.size(); ++i) {
        void* const a = g_born[i].Get();
        SendId(static_cast<uint32_t>(i) + 1, a ? EidOf(a) : 0u);
    }
    Expect(word == Word::Contents ? Word::ContentsSeen : Word::FoodSeen);
    Send(word, static_cast<uint32_t>(g_born.size()));
}

void SayRugs(const char* when) { Fact("rug peer=host when=%s count=%d", when, CountRugs()); }

}  // namespace

void HostTick(coop::net::Session& s) {
    Drain();
    ++g_ticks;
    ue_wrap::FVector me{};
    if (g_st == St::Done || !MyPlace(me)) return;
    switch (g_st) {
    case St::WaitGuest: {
        if (!s.IsSlotWorldReady(kGuestSlot)) return;   // the rig's own limits cover a guest that never joins
        if (!g_at) g_at = Now();
        const bool arrived = Got(Word::Arrived) > 0;
        if (!arrived && !Late(kWalkBoundMs)) return;
        // A guest whose walk failed still answers: its own steps are read where it stands.
        ue_wrap::FVector guest{};
        const bool walked = arrived && g_arg[static_cast<size_t>(Word::Arrived)] == 1;
        g_guest = arrived && GuestPlace(guest);
        // A guest who joins beside the host arrives before this machine has made its body.
        if (arrived && !g_guest && !Late(kWalkBoundMs)) return;
        if (!arrived) Missed(Miss::GuestNeverReady);
        else if (!walked) Missed(Miss::GuestWalk);
        else if (!g_guest) Missed(Miss::GuestBody);
        g_dir = g_guest ? FlatDir(guest, me) : E::GetActorForwardVector(Me());
        Fact("host starts: guest=%d walked=%d", g_guest ? 1 : 0, walked ? 1 : 0);
        return Go(St::Control);
    }
    case St::Control:
        return Go(LayBox(me, g_dir, true) ? St::ControlUse : St::HostSpawn);
    case St::ControlUse:
        if (g_ticks < kSettle) return;
        DirectUse();
        Clear();
        return Go(St::HostSpawn);
    case St::HostSpawn:
        if (g_case >= kCases) {
            g_case = 0;
            return Go(g_guest ? St::GuestSpawn : St::ContentsSpawn);
        }
        if (!LayBox(me, g_dir, CaseStanding(g_case))) return void(++g_case);
        return Go(St::HostRest);
    case St::HostRest:
        if (!Rested(CaseStanding(g_case))) {
            if (!Late()) return;
            Missed(Miss::BoxNeverRested);
        }
        g_presser.Start(g_box.Get(), "host", g_case);
        return Go(St::HostPress);
    case St::HostPress: {
        if (!g_presser.Tick()) return;
        const bool there = g_box.Get() != nullptr;
        const size_t born = Clear();
        Fact("case end peer=host place=%s alt=%s box-there=%d items-born=%zu", CaseStanding(g_case) ? "standing" : "floor",
             CaseAlt(g_case) ? "down" : "up", there ? 1 : 0, born);
        ++g_case;
        return Go(St::HostSpawn);
    }
    case St::GuestSpawn: {
        ue_wrap::FVector guest{};
        if (g_case >= kCases || !g_guest) return Go(St::ContentsSpawn);
        if (!GuestPlace(guest)) {
            GuestLost();
            return;
        }
        if (!LayBox(guest, FlatDir(me, guest), CaseStanding(g_case))) return void(++g_case);
        return Go(St::GuestRest);
    }
    case St::GuestRest: {
        const uint32_t eid = g_box.Get() ? EidOf(g_box.Get()) : 0u;
        if (!eid || !Rested(CaseStanding(g_case))) {
            if (!Late()) return;
            if (!eid) {
                Missed(Miss::BoxNoEid);
                Clear();
                ++g_case;
                return Go(St::GuestSpawn);
            }
            Missed(Miss::BoxNeverRested);
        }
        WatchBox(g_box.Get());   // the host's own box: whether the guest's presses enter it here
        SendId(0, eid);
        Expect(Word::CaseDone);
        Send(Word::Press, static_cast<uint32_t>(g_case));
        return Go(St::GuestPress);
    }
    case St::GuestPress: {
        if (!Answered(Word::CaseDone)) {
            if (!Late(3 * kBoundMs)) return;
            GuestLost();
        }
        const bool there = g_box.Get() != nullptr;
        const uint32_t entered = UseEntries();
        const size_t born = Clear();
        Fact("case end peer=host-view-of-guest place=%s alt=%s host-box-there=%d host-entries=%u host-items-born=%zu",
             CaseStanding(g_case) ? "standing" : "floor", CaseAlt(g_case) ? "down" : "up", there ? 1 : 0, entered, born);
        ++g_case;
        return Go(St::GuestSpawn);
    }
    case St::ContentsSpawn:
        return Go(LayBox(me, g_dir, true) ? St::ContentsEntry : St::Rug);
    case St::ContentsEntry: {
        g_boxEid = g_box.Get() ? EidOf(g_box.Get()) : 0u;
        if (g_ticks < kSettle || !g_boxEid) {
            if (!Late()) return;
            Missed(Miss::BoxNoEid);
        }
        if (!EnterAndCollect(L"ExecuteUbergraph_prop_orderBox", kBoxEntry)) return Go(St::Rug);
        SayBorn("return");
        if (g_born.empty()) Missed(Miss::Contents);
        return Go(St::ContentsIds);
    }
    case St::ContentsIds:
        if (!BornNamed()) {
            if (!Late()) return;
            Missed(Miss::BornNoEid);
        }
        if (!g_guest) {
            SayBorn("ids");
            return Go(St::Rug);
        }
        NameBorn(Word::Contents);
        return Go(St::ContentsAnswer);
    case St::ContentsAnswer:
        if (!Answered(Word::ContentsSeen)) {
            if (!Late()) return;
            GuestLost();
        }
        SayBorn("guest-answer");
        return Go(St::Rug);
    case St::Rug:
        SayRugs("before");
        if (!g_guest) return Go(St::RugLay);
        Expect(Word::RugCounted);
        Send(Word::RugBefore);
        return Go(St::RugLay);
    case St::RugLay: {
        if (g_guest && !Answered(Word::RugCounted)) {
            if (!Late()) return;
            GuestLost();
        }
        const ue_wrap::FVector side{-g_dir.Y, g_dir.X, 0.f};
        ue_wrap::FVector at = Beside(me, side, 120.f, true);
        at.Z -= 15.f;
        if (!SpawnRug(at, std::atan2(g_dir.Y, g_dir.X) * 57.2957795f)) Missed(Miss::Rug);
        SayRugs("laid");
        if (g_guest) Send(Word::RugLaid);
        return Go(St::BurgerSpawn);
    }
    case St::BurgerSpawn:
        g_born.clear();
        g_box.Set(Spawn(L"prop_burger_C", Beside(me, g_dir, kAheadCm, false), 0.f, nullptr));
        if (g_box.Get()) return Go(St::BurgerEntry);
        Missed(Miss::Burger);
        return Go(St::Advance);
    case St::BurgerEntry: {
        g_boxEid = g_box.Get() ? EidOf(g_box.Get()) : 0u;
        if (g_ticks < kSettle || !g_boxEid) {
            if (!Late()) return;
            Missed(Miss::BoxNoEid);
        }
        LogAdvancement("host", "before-entry");
        if (!EnterAndCollect(L"ExecuteUbergraph_prop_burger", kBurgerEntry)) return Go(St::Advance);
        Fact("burger entry born=%zu burger-there=%d grabbed-entries=%u", g_born.size(), g_box.Get() ? 1 : 0,
             GrabbedEntries());
        for (size_t i = 0; i < g_born.size(); ++i) LogActor("burger food", i, g_born[i].Get(), 0u);
        LogAdvancement("host", "after-entry");
        return Go(St::BurgerIds);
    }
    case St::BurgerIds:
        if (!BornNamed()) {
            if (!Late()) return;
            Missed(Miss::BornNoEid);
        }
        for (size_t i = 0; i < g_born.size(); ++i)
            LogActor("burger food named", i, g_born[i].Get(), g_born[i].Get() ? EidOf(g_born[i].Get()) : 0u);
        if (!g_guest) return Go(St::Advance);
        NameBorn(Word::Food);
        return Go(St::BurgerAnswer);
    case St::BurgerAnswer:
        if (!Answered(Word::FoodSeen)) {
            if (!Late()) return;
            GuestLost();
        }
        return Go(St::Advance);
    case St::Advance:
        if (!g_guest) return Go(St::End);
        Expect(Word::AdvanceDone);
        Send(Word::Advance);
        return Go(St::AdvanceWait);
    case St::AdvanceWait:
        if (!Answered(Word::AdvanceDone)) {
            if (!Late()) return;
            GuestLost();
        }
        return Go(St::End);
    case St::End:
        SayRugs("end");
        if (g_guest) {
            Expect(Word::Done);
            Send(Word::End);
        }
        return Go(St::EndWait);
    case St::EndWait:
        if (g_guest && !Answered(Word::Done)) {
            if (!Late()) return;
            GuestLost();
        }
        Verdict();   // the guest's misses came ahead of its last word, on the one ordered stream
        return Go(St::Done);
    case St::Done: return;
    }
}

void HostReset() {
    g_st = St::WaitGuest;
    g_at = 0;
    g_ticks = g_case = 0;
    g_guest = false;
    for (size_t i = 0; i < kWords; ++i) g_got[i] = g_arg[i] = 0;
    g_base = 0;
    g_box.Reset();
    g_items.clear();
    g_born.clear();
    g_presser.Reset();
}

}  // namespace coop::dev::used_box_probe::detail
