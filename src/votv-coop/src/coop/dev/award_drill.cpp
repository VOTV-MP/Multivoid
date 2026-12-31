// coop/dev/award_drill.cpp -- see coop/dev/award_drill.h.

#include "coop/dev/award_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_chat.h"
#include "coop/net/net_clock.h"
#include "coop/net/session.h"
#include "coop/player/player_profile_store.h"
#include "coop/player/players_registry.h"
#include "coop/player/profile_world_saves.h"
#include "coop/session/rig_verdict.h"
#include "coop/world/award_share.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/world/awards.h"
#include "ue_wrap/world/economy.h"
#include "ue_wrap/world/world_singleton.h"

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace coop::dev::award_drill {
namespace {

namespace AS  = coop::award_share;
namespace AW  = ue_wrap::awards;
namespace DC  = coop::dev::drill_chat;
namespace N   = coop::net;
namespace PS  = coop::player_profile_store;
namespace PWS = coop::profile_world_saves;
namespace R   = ue_wrap::reflection;
namespace RV  = coop::rig_verdict;

constexpr const char* kVerdict = "award";
constexpr const char* kHead = "[AWARD-DRILL] ";
constexpr const char* kC = "[AWARD-DRILL] C ";
constexpr const char* kH = "[AWARD-DRILL] H ";
constexpr uint64_t kStepBoundMs = 120000;   // an event that never comes: INVALID, never a verdict of the lane
constexpr int kMaxTarget = 200;             // an entry of more steps is not picked

enum class Mode : uint8_t { Off, Achievement, Advancement, Save, Busy };
Mode TheMode() {
    static const Mode m = [] {
        const std::string v = coop::config::ResolveEnum(::coop::config_registry::rows::award_drill);
        return v == "achievement" ? Mode::Achievement : v == "advancement" ? Mode::Advancement : v == "save" ? Mode::Save
               : v == "busy" ? Mode::Busy : Mode::Off;
    }();
    return m;
}
AW::Kind TheKind() { return TheMode() == Mode::Achievement ? AW::Kind::Achievement : AW::Kind::Advancement; }

std::atomic<N::Session*> g_session{nullptr};
int g_step = 0;
uint64_t g_stepAt = 0;
bool g_linesSaid = false;   // client: answered the host's question about its lines
AW::Entry g_pick;           // the entry slot 1 completes; in the busy arm, the host's
AW::Entry g_pickClaim;      // busy: the entry slot 1 completes
AS::Counts g_base{};
uint32_t g_moved = 0;       // the claims' ends counted when the last completion was asked
uint32_t g_written = 0;     // the world's saves before ours
int32_t g_points = 0;

void Next(int step) {
    g_step = step;
    g_stepAt = N::NowMs();
}
bool Expired() { return N::NowMs() - g_stepAt > kStepBoundMs; }
void Ends(RV::Outcome o, const char* why) {
    PS::dev::HoldRecordBusy(false);
    if (o == RV::Outcome::Pass) UE_LOGI("%sPASS: %s", kHead, why);
    else UE_LOGW("%s%s: %s", kHead, o == RV::Outcome::Fail ? "FAIL" : "INVALID", why);
    RV::Say(kVerdict, o, "%s", why);
    g_step = 99;
}
void Say(const char* who, const std::string& what) { DC::Say(std::string(who) + what); }

// The game's own progress call on `name` until this machine's copy completes it. False when it did not.
bool Complete(void* me, const std::wstring& name) {
    const bool adv = TheKind() == AW::Kind::Advancement;
    void* const lib = R::FindClass(L"lib_C");
    void* const cdo = R::FindClassDefaultObject(L"lib_C");
    void* const fn = lib ? R::FindFunction(lib, adv ? L"progressAdvancement" : L"progressAchievement") : nullptr;
    AW::Entry e;
    for (int step = 0; step <= kMaxTarget; ++step) {
        if (!AW::Find(TheKind(), name, e)) return false;
        if (e.completed) return true;
        ue_wrap::ParamFrame f(fn);
        const R::FName entry = ue_wrap::fname_utils::StringToFName(name);
        if (!cdo || !f.valid() || !f.Set<R::FName>(adv ? L"advancement" : L"achievement", entry) ||
            !f.Set<void*>(L"__WorldContext", me) || !ue_wrap::Call(cdo, f))
            return false;
    }
    return false;
}

// `name` completed once more on this machine, leaving no achievement earned. An advancement is the test save's: it is opened
// and completed as a player completes it. An achievement is this PC's own profile's: only one already completed is taken,
// opened and completed again in the same tick, and put back as it stood. False when it could not be completed.
bool CompleteAs(void* me, const std::wstring& name) {
    if (TheKind() == AW::Kind::Advancement) return AW::dev::Reopen(TheKind(), name) && Complete(me, name);
    AW::dev::Standing was;
    if (!AW::dev::Stands(TheKind(), name, was) || !was.completed) return false;
    const bool ran = AW::dev::Reopen(TheKind(), name) && Complete(me, name);
    const bool back = AW::dev::PutBack(TheKind(), name, was);
    return ran && back;
}

std::string Narrow(const std::wstring& name) {
    std::string s;
    for (const wchar_t ch : name) s.push_back(static_cast<char>(ch));
    return s;
}

// The last line of who earned one that a machine said, as the drill judges it: slot 1's, the entry and its points, shown.
std::string SaidText(unsigned slot, int points, bool shown, const std::string& name) {
    char why[160];
    std::snprintf(why, sizeof(why), "slot %u, %d points, shown %d, '%s'", slot, points, shown ? 1 : 0, name.c_str());
    return why;
}
bool SaidRight(unsigned slot, int points, bool shown, const std::string& name, const AW::Entry& paid) {
    return slot == 1 && points == paid.award && shown && _stricmp(name.c_str(), Narrow(paid.name).c_str()) == 0;
}

// ---- the client: completes what the host names, once per line the host says, then says what it showed ----

void ClientTick(void* me) {
    if (!g_linesSaid && DC::SeenHas(std::string(kH) + "ask lines")) {
        g_linesSaid = true;
        const uint32_t shown = AS::Read().shown;
        const AS::dev::Said last = AS::dev::LastSaid();
        UE_LOGI("%sclient: %u line(s) of who earned an award, the last: %s", kHead, shown,
                SaidText(last.slot, last.points, last.shown, last.name).c_str());
        Say(kC, "lines " + std::to_string(shown) + " last " + std::to_string(static_cast<unsigned>(last.slot)) + " " +
                    std::to_string(last.points) + " " + std::to_string(last.shown ? 1 : 0) + " " + last.name);
        return;
    }
    std::string rest;
    if (!DC::SeenRestOf(std::string(kH) + "complete " + std::to_string(g_step + 1) + " ", &rest)) return;
    const std::wstring name(rest.begin(), rest.end());
    const uint32_t before = AS::Read().claimed;
    const bool ok = CompleteAs(me, name);
    const bool claimed = AS::Read().claimed != before;
    UE_LOGI("%sclient: '%s' completed (%d), claimed (%d)", kHead, rest.c_str(), ok ? 1 : 0, claimed ? 1 : 0);
    ++g_step;
    Say(kC, "done " + std::to_string(g_step) + (!ok ? " no" : claimed ? " claimed" : " unclaimed"));
}

// ---- the host ----

// The entry of the fewest steps that pays and that the record's file does not hold (an earlier run's record can stand beside
// the save), not `other`: an achievement this profile has completed (CompleteAs), an advancement this host has made no
// progress on.
bool Pick(AW::Entry& pick, const std::wstring& other) {
    std::vector<AW::Entry> all;
    if (!AW::Entries(TheKind(), all)) return false;
    const bool completedOnly = TheKind() == AW::Kind::Achievement;
    bool found = false;
    for (const AW::Entry& e : all) {
        const bool open = completedOnly ? e.completed : !e.listed;
        if (e.award <= 0 || e.target <= 0 || e.target > kMaxTarget || !open || e.name == other ||
            (found && e.target >= pick.target) || AS::dev::InFile(TheKind(), e.name, nullptr))
            continue;
        pick = e;
        found = true;
    }
    return found;
}

// The game's own save, as its save button makes it.
bool CallSave() {
    void* const gm = ue_wrap::world_singleton::Gamemode();
    void* const fn = gm ? R::FindFunction(R::ClassOf(gm), L"save") : nullptr;
    ue_wrap::ParamFrame f(fn);
    return f.valid() && f.Set<bool>(L"quicksave", false) && f.Set<bool>(L"bypassEvent", false) &&
           f.Set<bool>(L"overwriteSubsave", false) && ue_wrap::Call(gm, f);
}

// How many claims and pays have ended one way or the other since the run began.
uint32_t Moved() {
    const AS::Counts c = AS::Read();
    return (c.paid - g_base.paid) + (c.duplicates - g_base.duplicates) + (c.refused - g_base.refused);
}

// The counts as they stand, in words.
std::string Told() {
    int32_t now = 0;
    ue_wrap::economy::ReadPoints(&now);
    const AS::Counts c = AS::Read();
    char why[240];
    std::snprintf(why, sizeof(why), "'%s' paid %u, not paid again %u, refused %u, balance %d from %d (the award %d)",
                  Narrow(g_pick.name).c_str(), c.paid - g_base.paid, c.duplicates - g_base.duplicates,
                  c.refused - g_base.refused, now, g_points, g_pick.award);
    return why;
}

// `paid` pays, `duplicates` completions that paid nothing, none refused, and the balance up by `points`. Else FAIL at once.
bool CountsHold(uint32_t paid, uint32_t duplicates, int32_t points) {
    int32_t now = 0;
    ue_wrap::economy::ReadPoints(&now);
    const AS::Counts c = AS::Read();
    if (c.paid - g_base.paid == paid && c.duplicates - g_base.duplicates == duplicates && c.refused == g_base.refused &&
        now == g_points + points)
        return true;
    Ends(RV::Outcome::Fail, Told().c_str());
    return false;
}

// Slot 1 is asked how many lines it showed once the pays are in: each pay's word left ahead of this question, in order.
void AskLines() {
    Say(kH, "ask lines");
    Next(8);
}

// Slot 1's completion number `n`: true once it has completed and claimed. Ends the run when it did not.
bool ClientDone(int n) {
    std::string rest;
    if (!DC::SeenRestOf(std::string(kC) + "done " + std::to_string(n) + " ", &rest)) {
        if (Expired()) Ends(RV::Outcome::Invalid, "slot 1 never answered");
        return false;
    }
    if (rest == "claimed") return true;
    if (rest == "unclaimed") Ends(RV::Outcome::Fail, "slot 1 completed the entry and claimed nothing of the host");
    else Ends(RV::Outcome::Invalid, "slot 1 could not complete the entry");
    return false;
}

void Begin(N::Session& s, void* me) {
    if (!s.IsSlotWorldReady(1)) {
        if (Expired()) Ends(RV::Outcome::Invalid, "slot 1's world was never ready");
        return;
    }
    if (!Pick(g_pick, L""))
        return Ends(RV::Outcome::Invalid, TheKind() == AW::Kind::Achievement
                                              ? "no achievement this profile has completed pays and is off the record"
                                              : "no advancement pays that this host has made no progress on");
    ue_wrap::economy::ReadPoints(&g_points);
    g_base = AS::Read();
    g_moved = 0;
    UE_LOGI("%shost: '%s' named (%d points, %d step(s)), balance %d", kHead, Narrow(g_pick.name).c_str(), g_pick.award,
            g_pick.target, g_points);
    if (TheMode() != Mode::Busy) {
        Say(kH, "complete 1 " + Narrow(g_pick.name));
        return Next(1);
    }
    if (!Pick(g_pickClaim, g_pick.name)) return Ends(RV::Outcome::Invalid, "no second entry pays for slot 1");
    if (!AS::dev::Drop()) return Ends(RV::Outcome::Invalid, "the record was owed something as the run began");
    PS::dev::HoldRecordBusy(true);
    if (!Complete(me, g_pick.name)) return Ends(RV::Outcome::Invalid, "the host could not complete the entry");
    int own = 0, claims = 0;
    AS::dev::Waiting(&own, &claims);
    if (own != 1 || claims != 0) return Ends(RV::Outcome::Fail, "the host's own pay did not wait for the record");
    Say(kH, "complete 1 " + Narrow(g_pickClaim.name));
    Next(1);
}

void HostTick(N::Session& s, void* me) {
    switch (g_step) {
    case 0: return Begin(s, me);
    case 1:   // slot 1 has completed and claimed
        if (ClientDone(1)) Next(TheMode() == Mode::Busy ? 6 : 2);
        return;
    case 2: {   // the first claim has ended: its counter moved
        if (Moved() == g_moved) {
            if (Expired()) Ends(RV::Outcome::Invalid, "the claim never reached an end");
            return;
        }
        if (!CountsHold(1, 0, g_pick.award)) return;
        if (TheMode() != Mode::Save) {
            if (!CompleteAs(me, g_pick.name)) return Ends(RV::Outcome::Invalid, "the host could not complete the entry");
            if (CountsHold(1, 1, g_pick.award)) AskLines();
            return;
        }
        if (AS::dev::InFile(TheKind(), g_pick.name, nullptr))
            return Ends(RV::Outcome::Fail, "the record's file holds the award before the world was saved");
        g_written = PWS::Written();
        if (!CallSave()) return Ends(RV::Outcome::Invalid, "the game's save could not be called");
        return Next(3);
    }
    case 3: {   // the save written: the record's file read, what is held of it dropped, the entry completed again
        if (PWS::Written() == g_written) {
            if (Expired()) Ends(RV::Outcome::Invalid, "the world was never saved");
            return;
        }
        bool setBeside = false;
        const bool inFile = AS::dev::InFile(TheKind(), g_pick.name, &setBeside);
        UE_LOGI("%shost: the world saved, the record's file holds the award: %d, the set's record beside it: %d", kHead,
                inFile ? 1 : 0, setBeside ? 1 : 0);
        // The red writes no file and goes on: it has to fail at the second pay.
        static const bool s_saveOff = coop::config::ResolveFlag(::coop::config_registry::rows::award_save_off);
        if (!s_saveOff && (!inFile || !setBeside))
            return Ends(RV::Outcome::Fail, "the saved world's set does not hold the award's line");
        if (!AS::dev::Drop()) return Ends(RV::Outcome::Invalid, "the record was not yet written");
        g_moved = Moved();
        Say(kH, "complete 2 " + Narrow(g_pick.name));
        return Next(4);
    }
    case 4:
        if (ClientDone(2)) Next(5);
        return;
    case 5:   // the second claim has ended
        if (Moved() == g_moved) {
            if (Expired()) Ends(RV::Outcome::Invalid, "the second claim never reached an end");
            return;
        }
        if (CountsHold(1, 1, g_pick.award)) AskLines();
        return;
    case 6: {   // busy: both stand waiting for the record; the hold ends then
        if (AS::dev::Answered()) return Ends(RV::Outcome::Invalid, "the record was held back before both stood waiting");
        if (Moved() != 0) return Ends(RV::Outcome::Fail, "a claim was judged while the record did not answer");
        int own = 0, claims = 0;
        AS::dev::Waiting(&own, &claims);
        if (own != 1 || claims != 1) {
            if (Expired()) Ends(RV::Outcome::Invalid, "slot 1's claim never stood waiting");
            return;
        }
        PS::dev::HoldRecordBusy(false);
        return Next(7);
    }
    case 7: {   // busy: the record has answered
        int own = 0, claims = 0;
        AS::dev::Waiting(&own, &claims);
        if (!AS::dev::Answered() || own || claims) {
            if (Expired()) Ends(RV::Outcome::Invalid, "the record never answered");
            return;
        }
        if (!AS::dev::Listed(TheKind(), g_pick.name) || !AS::dev::Listed(TheKind(), g_pickClaim.name))
            return Ends(RV::Outcome::Fail, "what waited for the record is not on its list");
        if (CountsHold(2, 0, g_pick.award + g_pickClaim.award)) AskLines();
        return;
    }
    case 8: {   // the lines: one on slot 1 for each pay told, and the last one right there and on the host
        std::string rest;
        if (!DC::SeenRestOf(std::string(kC) + "lines ", &rest)) {
            if (Expired()) Ends(RV::Outcome::Invalid, "slot 1 never said what it showed");
            return;
        }
        unsigned long shown = 0;
        unsigned slot = 0;
        int points = 0, seen = 0, at = 0;
        if (std::sscanf(rest.c_str(), "%lu last %u %d %d %n", &shown, &slot, &points, &seen, &at) != 4)
            return Ends(RV::Outcome::Invalid, "slot 1's word of its lines does not read");
        const std::string name = rest.substr(static_cast<size_t>(at));
        // Claims are told after the host's own pay, so the last line is of slot 1's claim.
        const AW::Entry& paid = TheMode() == Mode::Busy ? g_pickClaim : g_pick;
        const AS::dev::Said own = AS::dev::LastSaid();
        const bool theirs = SaidRight(slot, points, seen != 0, name, paid);
        const bool ours = SaidRight(own.slot, own.points, own.shown, own.name, paid);
        UE_LOGI("%shost: the last line wanted: %s", kHead, SaidText(1, paid.award, true, Narrow(paid.name)).c_str());
        UE_LOGI("%shost: slot 1's: %s", kHead, SaidText(slot, points, seen != 0, name).c_str());
        UE_LOGI("%shost: its own: %s", kHead, SaidText(own.slot, own.points, own.shown, own.name).c_str());
        const std::string why = Told() + ", lines on slot 1: " + std::to_string(shown) + ", the last right there: " +
                                std::to_string(theirs ? 1 : 0) + ", here: " + std::to_string(ours ? 1 : 0);
        const bool pass = shown == (TheMode() == Mode::Busy ? 2u : 1u) && theirs && ours;
        return Ends(pass ? RV::Outcome::Pass : RV::Outcome::Fail, why.c_str());
    }
    default: return;
    }
}

}  // namespace

void Install(N::Session* session) { g_session.store(session, std::memory_order_release); }

void Tick() {
    if (TheMode() == Mode::Off || g_step == 99) return;
    N::Session* const s = g_session.load(std::memory_order_acquire);
    if (!s || !s->running()) return;
    if (g_stepAt == 0) g_stepAt = N::NowMs();
    auto& reg = coop::players::Registry::Get();
    void* const me = reg.Local();
    if (!me) return;
    if (s->role() == N::Role::Host) HostTick(*s, me);
    else if (reg.LocalPeerId() == 1) ClientTick(me);
}

void OnDisconnect() {
    PS::dev::HoldRecordBusy(false);
    g_session.store(nullptr, std::memory_order_release);
    g_step = 0;
    g_stepAt = 0;
    g_linesSaid = false;
    g_pick = AW::Entry{};
    g_pickClaim = AW::Entry{};
    g_base = AS::Counts{};
    g_moved = 0;
    g_written = 0;
    g_points = 0;
}

}  // namespace coop::dev::award_drill
