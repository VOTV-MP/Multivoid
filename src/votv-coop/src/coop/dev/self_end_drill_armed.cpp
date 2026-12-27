// coop/dev/self_end_drill_armed.cpp -- see coop/dev/self_end_drill.h: `join_armed`, on the host. The guest walks onto a
// mine and stands; a third player joins; once it shows the mine the guest steps off, and the mine must blast once on
// all three, the joiner's copy gone. A third player world-ready before the guest stands there is INVALID, as is one
// that never shows the mine. The first FAIL ends the drill; a bound only says INVALID.

#include "self_end_drill_detail.h"  // co-located private header (src tree, not include/)

#include "coop/element/registry.h"
#include "coop/net/session.h"
#include "coop/props/prop_snapshot.h"
#include "coop/props/remote_prop.h"
#include "coop/props/self_end.h"
#include "coop/save/join_window_baseline.h"
#include "coop/session/host_world_settle.h"

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"

#include <windows.h>

#include <string>

namespace coop::dev::self_end_drill::detail {
namespace {

namespace EL = coop::element;
namespace RV = coop::rig_verdict;
namespace SE = coop::self_end;
namespace WD = coop::remote_prop::dev;

constexpr int      kGuest = 1, kJoiner = 2;
constexpr uint64_t kStepBoundMs = 300000;
constexpr uint32_t kGone = 0x100u;

enum class Step : uint8_t { World, Ready, Eid, OnMine, Joiner, Have, Judge, Close };

Step        g_step = Step::World;
const char* g_what = "the guest's world";
uint64_t    g_since = 0;
bool        g_guestWorld = false;
Said        g_said;
Looks       g_looks;
Counts      g_base;
ue_wrap::CachedObjRef g_mine;
uint32_t    g_eid = 0;
int         g_clientBlasts[2] = {-1, -1};  // the guest's and the joiner's word at the close
bool        g_clientGone[2] = {false, false};
bool        g_joinerHad = false;

void Go(Step step, const char* what) {
    g_step = step;
    g_what = what;
    g_since = ::GetTickCount64();
}

void End(RV::Outcome outcome, const std::string& why) {
    CancelAct();
    SE::dev::SetRed(Red::None);
    DestroyView();
    CloseView();
    GuardPut();
    HealthRestore();
    Finish(outcome, "armed mine: " + why);
}

void ReadWords() {
    Word w;
    int slot = 0;
    uint32_t v = 0;
    while (NextWord(w, slot, v)) {
        if (slot != kGuest && slot != kJoiner) continue;
        if (w == Word::kInvalid && v == static_cast<uint32_t>(Why::NoWatch))
            return End(RV::Outcome::Invalid, "slot " + std::to_string(slot) + ": " + Text(Why::NoWatch));
        if (w == Word::kBlasts) {
            g_clientBlasts[slot - 1] = static_cast<int>(v & 0xFFu);
            g_clientGone[slot - 1] = (v & kGone) != 0;
        } else if (slot == kJoiner) {
            g_joinerHad = g_joinerHad || w == Word::kHave;
        } else if (w == Word::kWorld) {
            g_guestWorld = true;
        } else {
            Hear(g_said, w, v);
        }
    }
}

void Begin() {
    coop::net::Session* const s = Sess();
    if (WatchRefused()) return Finish(RV::Outcome::Invalid, std::string("armed mine: host: ") + Text(Why::NoWatch));
    if (!s->IsSlotWorldReady(kGuest)) return;
    if (!g_since) Go(Step::World, "the guest's world word, the end of the join, the host's settle and the watch");
    if (!g_guestWorld || !coop::prop_snapshot::IsBracketClosed(kGuest) ||
        coop::join_window_baseline::IsLateWindowOpen(kGuest) || !coop::host_world_settle::Settled() || !Me() ||
        !WatchesLive())
        return;
    GuardHold();
    HealthSave();
    BeginView(Kind::Mine);
    g_base = SE::CountsNow();
    Send(Word::kLeg, static_cast<uint32_t>(Leg::Armed));
    Go(Step::Ready, "the guest's ready word");
}

void Judging() {
    LegRead read;
    read.leg = Leg::Armed;
    read.base = g_base;
    read.view = ReadView();
    read.wire = WD::WireDestroysNaming(static_cast<EL::ElementId>(g_eid));
    HostLooks(read, g_said, g_looks);
    const Ruling r = Judge(read, g_said);
    if (r.state == Ruling::Fail) return End(RV::Outcome::Fail, r.text);
    if (r.state != Ruling::Pass) return;
    UE_LOGI("[SELF-END] host: the mine blasted once (%s); the clients are asked", r.text.c_str());
    Send(Word::kClose);
    Go(Step::Close, "the two clients' answers to the close");
}

void Closing() {
    if (g_clientBlasts[0] < 0 || g_clientBlasts[1] < 0) return;
    for (int i = 0; i < 2; ++i) {
        if (g_clientBlasts[i] == 1 && g_clientGone[i]) continue;
        return End(RV::Outcome::Fail, "slot " + std::to_string(i + 1) + " applied " +
                                          std::to_string(g_clientBlasts[i]) + " blasts and " +
                                          (g_clientGone[i] ? "lost" : "kept") + " its copy");
    }
    if (TotalCaptures() != 1) return End(RV::Outcome::Fail, "a second blast");
    End(RV::Outcome::Pass, "one blast on all three, the joiner's copy gone");
}

void Advance() {
    coop::net::Session* const s = Sess();
    if (g_step < Step::Joiner && s->IsSlotWorldReady(kJoiner))
        return End(RV::Outcome::Invalid, "the third player was ready before the guest stood on the mine");
    if (g_said.invalid)
        return End(RV::Outcome::Invalid, std::string("guest: ") + Text(static_cast<Why>(g_said.why)));
    switch (g_step) {
    case Step::World:
        return Begin();
    case Step::Ready:
        if (!g_said.ready) return;
        g_mine.Set(LayAhead(PuppetOf(kGuest), Kind::Mine, 400.f, 1100.f));
        if (!g_mine.Get()) return End(RV::Outcome::Invalid, "no clear floor ahead of the guest for the mine");
        return Go(Step::Eid, "the mine's element id");
    case Step::Eid: {
        void* const mine = g_mine.Get();
        if (!mine) return End(RV::Outcome::Invalid, "the mine was gone before the guest walked");
        const EL::ElementId eid = EL::Registry::Get().EidForActor(mine);
        if (eid == EL::kInvalidId) return;
        g_eid = static_cast<uint32_t>(eid);
        WD::WatchWireDestroys(kGuest, eid, EL::kInvalidId);
        ReadView();
        Send(Word::kAct, g_eid);
        return Go(Step::OnMine, "the guest standing on the armed mine");
    }
    case Step::OnMine: {
        bool armed = false;
        ReadView();
        if (!g_said.onMine || !ReadFlag(g_mine.Get(), L"active", armed) || !armed) return;
        return Go(Step::Joiner, "rig: READY peer-world-ready slot=2");
    }
    case Step::Joiner:
        ReadView();
        if (!s->IsSlotWorldReady(kJoiner)) return;
        SendTo(kJoiner, Word::kAct, g_eid);
        return Go(Step::Have, "the third player's copy of the mine");
    case Step::Have:
        ReadView();
        if (!g_joinerHad) return;
        SendTo(kGuest, Word::kStepOff);
        return Go(Step::Judge, "the mine's end");
    case Step::Judge:
        return Judging();
    case Step::Close:
        return Closing();
    }
}

}  // namespace

void ArmedHostTick() {
    ReadWords();
    if (Ended()) return;
    Advance();
    if (Ended() || !g_since || ::GetTickCount64() - g_since <= kStepBoundMs) return;
    End(RV::Outcome::Invalid, std::string(g_what) + " did not come");
}

void ResetArmed() {
    g_step = Step::World;
    g_what = "the guest's world";
    g_since = 0;
    g_guestWorld = g_joinerHad = false;
    g_said = Said{};
    g_looks = Looks{};
    g_base = Counts{};
    g_mine.Reset();
    g_eid = 0;
    g_clientBlasts[0] = g_clientBlasts[1] = -1;
    g_clientGone[0] = g_clientGone[1] = false;
}

}  // namespace coop::dev::self_end_drill::detail
