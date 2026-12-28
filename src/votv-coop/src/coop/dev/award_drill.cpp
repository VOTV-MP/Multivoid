// coop/dev/award_drill.cpp -- see coop/dev/award_drill.h.

#include "coop/dev/award_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_chat.h"
#include "coop/net/net_clock.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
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
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace coop::dev::award_drill {
namespace {

namespace AS = coop::award_share;
namespace AW = ue_wrap::awards;
namespace DC = coop::dev::drill_chat;
namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace RV = coop::rig_verdict;

constexpr const char* kVerdict = "award";
constexpr const char* kHead = "[AWARD-DRILL] ";
constexpr const char* kC = "[AWARD-DRILL] C ";
constexpr const char* kH = "[AWARD-DRILL] H ";
constexpr uint64_t kStepBoundMs = 120000;
constexpr uint64_t kSettleMs = 5000;     // a claim the host has not paid by then was refused or never made
constexpr int kMaxTarget = 200;          // an entry of more steps is not picked

enum class Mode : uint8_t { Off, Achievement, Advancement, Save };
Mode TheMode() {
    static const Mode m = [] {
        const std::string v = coop::config::ResolveEnum(::coop::config_registry::rows::award_drill);
        return v == "achievement" ? Mode::Achievement : v == "advancement" ? Mode::Advancement : v == "save" ? Mode::Save : Mode::Off;
    }();
    return m;
}
AW::Kind TheKind() { return TheMode() == Mode::Advancement ? AW::Kind::Advancement : AW::Kind::Achievement; }

std::atomic<N::Session*> g_session{nullptr};
int g_step = 0;
uint64_t g_stepAt = 0;
AW::Entry g_pick;
AS::Counts g_base{};
int32_t g_points = 0;

void Next(int step) {
    g_step = step;
    g_stepAt = N::NowMs();
}
uint64_t InStep() { return N::NowMs() - g_stepAt; }
bool Expired() { return InStep() > kStepBoundMs; }
void Ends(RV::Outcome o, const char* why) {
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
        if (!cdo || !f.valid() || !f.Set<R::FName>(adv ? L"advancement" : L"achievement", ue_wrap::fname_utils::StringToFName(name)) ||
            !f.Set<void*>(L"__WorldContext", me) || !ue_wrap::Call(cdo, f))
            return false;
    }
    return false;
}

// ---- the client: completes what the host names, once per line the host says ----

void ClientTick(void* me) {
    std::string rest;
    if (!DC::SeenRestOf(std::string(kH) + "complete " + std::to_string(g_step + 1) + " ", &rest)) return;
    const std::wstring name(rest.begin(), rest.end());
    const bool ok = AW::dev::Reopen(TheKind(), name) && Complete(me, name);
    UE_LOGI("%sclient: '%s' completed (%d), claims so far %u", kHead, rest.c_str(), ok ? 1 : 0, AS::Read().claimed);
    ++g_step;
    Say(kC, "done " + std::to_string(g_step) + (ok ? " ok" : " no"));
}

// ---- the host ----

// Whether the record's file holds `name`.
bool FileHolds(const std::wstring& name) {
    std::ifstream in{std::filesystem::path(AS::dev::RecordFile())};
    std::string want = TheKind() == AW::Kind::Achievement ? "a:" : "v:";
    for (const wchar_t ch : name) want.push_back(static_cast<char>(ch >= L'A' && ch <= L'Z' ? ch - L'A' + L'a' : ch));
    for (std::string line; std::getline(in, line);)
        if (line == want) return true;
    return false;
}

// The entry of the fewest steps that pays, that this host has made no progress on and that its record does not hold (an
// earlier run's record can stand beside the save).
bool Pick() {
    AS::dev::Reread();
    std::vector<AW::Entry> all;
    if (!AW::Entries(TheKind(), all)) return false;
    bool found = false;
    for (const AW::Entry& e : all) {
        if (e.award <= 0 || e.target <= 0 || e.target > kMaxTarget || e.listed || (found && e.target >= g_pick.target) || FileHolds(e.name)) continue;
        g_pick = e;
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

// Slot 1's completion number `n`: 1 done, 0 not yet, -1 the arm is over.
int ClientDone(int n) {
    std::string rest;
    if (!DC::SeenRestOf(std::string(kC) + "done " + std::to_string(n) + " ", &rest)) {
        if (Expired()) return Ends(RV::Outcome::Invalid, "slot 1 never answered"), -1;
        return 0;
    }
    if (rest != "ok") return Ends(RV::Outcome::Invalid, "slot 1 could not complete the entry"), -1;
    return 1;
}

std::string PickName() {
    std::string s;
    for (const wchar_t ch : g_pick.name) s.push_back(static_cast<char>(ch));
    return s;
}

// The verdict: one pay of the award in all, and `duplicates` more completions that paid nothing.
void Judge() {
    int32_t now = 0;
    ue_wrap::economy::ReadPoints(&now);
    const AS::Counts c = AS::Read();
    char why[240];
    std::snprintf(why, sizeof(why), "'%s' paid %u, not paid again %u, refused %u, balance %d from %d (the award %d)", PickName().c_str(),
                  c.paid - g_base.paid, c.duplicates - g_base.duplicates, c.refused - g_base.refused, now, g_points, g_pick.award);
    const bool pass = c.paid - g_base.paid == 1 && c.duplicates - g_base.duplicates == 1 && now == g_points + g_pick.award;
    Ends(pass ? RV::Outcome::Pass : RV::Outcome::Fail, why);
}

void HostTick(N::Session& s, void* me) {
    switch (g_step) {
    case 0:
        if (!s.IsSlotWorldReady(1)) {
            if (Expired()) Ends(RV::Outcome::Invalid, "slot 1's world was never ready");
            return;
        }
        if (!Pick()) return Ends(RV::Outcome::Invalid, "no entry pays that this host has made no progress on");
        ue_wrap::economy::ReadPoints(&g_points);
        g_base = AS::Read();
        UE_LOGI("%shost: '%s' named (%d points, %d step(s)), balance %d", kHead, PickName().c_str(), g_pick.award, g_pick.target, g_points);
        Say(kH, "complete 1 " + PickName());
        return Next(1);
    case 1:
        if (ClientDone(1) == 1) Next(2);
        return;
    case 2:   // the claim is on its way or paid
        if (AS::Read().paid == g_base.paid && AS::Read().refused == g_base.refused && InStep() < kSettleMs) return;
        if (AS::Read().paid == g_base.paid) return Judge();
        if (TheMode() != Mode::Save) {
            if (!Complete(me, g_pick.name)) return Ends(RV::Outcome::Invalid, "the host could not complete the entry");
            return Next(5);
        }
        if (FileHolds(g_pick.name)) return Ends(RV::Outcome::Fail, "the record's file holds the award before the world was saved");
        if (!CallSave()) return Ends(RV::Outcome::Invalid, "the game's save could not be called");
        return Next(3);
    case 3:   // the save written: the record read again, and the entry completed a second time
        if (InStep() < kSettleMs) return;
        UE_LOGI("%shost: the world saved, the record's file holds the award: %d", kHead, FileHolds(g_pick.name) ? 1 : 0);
        AS::dev::Reread();
        Say(kH, "complete 2 " + PickName());
        return Next(4);
    case 4:
        if (ClientDone(2) == 1) Next(5);
        return;
    case 5:
        if (InStep() >= kSettleMs) Judge();
        return;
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
    g_session.store(nullptr, std::memory_order_release);
    g_step = 0;
    g_stepAt = 0;
    g_pick = AW::Entry{};
    g_base = AS::Counts{};
    g_points = 0;
}

}  // namespace coop::dev::award_drill
