// coop/dev/small_things_drill.cpp -- see coop/dev/small_things_drill.h.

#include "coop/dev/small_things_drill.h"

#include "small_things_kit.h"  // co-located private header

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_chat.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/session/host_world_settle.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"

#include "ue_wrap/core/log.h"

#include <cstdint>
#include <cstdio>
#include <sstream>
#include <string>
#include <vector>

namespace coop::dev::small_things_drill {
namespace {

using namespace coop::dev::small_things;
namespace DC = coop::dev::drill_chat;
namespace RV = coop::rig_verdict;

constexpr const char* kHead = "[SMALL-DRILL] ";
constexpr uint64_t kReadyMs = 300000;   // slot 1 to get ready
constexpr uint64_t kWaitMs  = 45000;    // any other wait for the other peer or an id
constexpr uint64_t kArmMs   = 3000;     // the guest's item in the hand, and its hands known to the host
constexpr uint64_t kActMs   = 900;      // the guest's "set" to its act
constexpr uint64_t kReadMs  = 1500;
constexpr uint64_t kBetweenMs = 2500;   // a part's end to the next one's things

const std::string& Mode() {
    static const std::string m = coop::config::ResolveEnum(::coop::config_registry::rows::small_things_drill);
    return m;
}
bool On() { return Mode() != "off"; }

// The run's parts in order, the same list on both peers: the host names a part by its place in it.
const std::vector<const Part*>& Run() {
    static const std::vector<const Part*> run = [] {
        std::vector<const Part*> out;
        for (const char* stage : {"bait", "davy", "dart", "erieball", "cook", "flicker", "debris", "rope", "mynet", "hand", "sounds"}) {
            if (Mode() != "all" && Mode() != stage) continue;
            for (const auto* parts : {&PropParts(), &WorldParts()})
                for (const Part& p : *parts)
                    if (std::string(p.stage) == stage) out.push_back(&p);
        }
        return out;
    }();
    return run;
}

enum class Step : uint8_t { Arm, Rest, Stand, Enrol, Await, Reads, Go, Things, Armed, Set, Report, Done };
Step g_step = Step::Arm;
uint64_t g_stepMs = 0;
int g_part = -1;          // the part under way
int g_read = 0;
int g_afterLast = 0;      // HOST: reads since slot 1 said its last
int g_tells = 0;          // GUEST: reads told in this part
std::string g_told;       // GUEST: the newest of them
int g_streak = 0;         // HOST: reads in a row that held
bool g_over = false;      // this part's clear ran
std::string g_lastWhy;    // HOST: what the newest read lacked; GUEST: the newest read
std::string g_failed, g_void, g_held;   // HOST: the stages by their outcome

void Next(Step s) { g_step = s; g_stepMs = Now(); }
uint64_t Since() { return Now() - g_stepMs; }
const Part& Cur() { return *Run()[static_cast<size_t>(g_part)]; }
std::string Head(const char* what, int part) { return std::string(kHead) + what + " " + std::to_string(part); }
void Say(const std::string& line) {
    UE_LOGI("%s", line.c_str());
    DC::Say(line);
}
std::string Hash(const std::string& line) {
    uint32_t h = 2166136261u;
    for (const char c : line) h = (h ^ static_cast<uint8_t>(c)) * 16777619u;
    char out[12];
    std::snprintf(out, sizeof out, "%08x", h);
    return out;
}
void EndPart() {
    if (g_part >= 0 && !g_over && Cur().clear) Cur().clear();
    g_over = true;
}

// ---- the host ----

void AllDone() {
    KeepAlive(false);
    DropThings(true);
    if (Mode() == "all") {
        const RV::Outcome o = !g_failed.empty() ? RV::Outcome::Fail : !g_void.empty() ? RV::Outcome::Invalid : RV::Outcome::Pass;
        RV::Say("small-all", o, "held:%s; failed:%s; not measured:%s", g_held.empty() ? " none" : g_held.c_str(),
                g_failed.empty() ? " none" : g_failed.c_str(), g_void.empty() ? " none" : g_void.c_str());
    }
    Next(Step::Done);
}

// The part's word. A stage ends with its last part, or its first that does not hold.
void PartEnds(RV::Outcome o, const std::string& why) {
    EndPart();
    Say(Head("over", g_part));
    const std::string stage = Cur().stage;
    const size_t next = static_cast<size_t>(g_part) + 1;
    const bool more = next < Run().size() && std::string(Run()[next]->stage) == Cur().stage;
    UE_LOGI("%shost: part %d (%s): %s: %s", kHead, g_part, Cur().stage,
            o == RV::Outcome::Pass ? "held" : o == RV::Outcome::Fail ? "FAILED" : "not measured", why.c_str());
    if (o == RV::Outcome::Pass && more) return Next(Step::Rest);
    RV::Say(("small-" + stage).c_str(), o, "%s", why.c_str());
    (o == RV::Outcome::Pass ? g_held : o == RV::Outcome::Fail ? g_failed : g_void) += " " + stage;
    while (static_cast<size_t>(g_part) + 1 < Run().size() && std::string(Run()[static_cast<size_t>(g_part) + 1]->stage) == Cur().stage) ++g_part;
    if (static_cast<size_t>(g_part) + 1 >= Run().size()) return AllDone();
    Next(Step::Rest);
}

bool GuestStands() {
    const coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(1);
    return rp && rp->valid() && rp->HasPose();
}

void HostTick(coop::net::Session* s) {
    std::string why, rest;
    if (g_part >= 0 && (g_step == Step::Await || g_step == Step::Reads)) {
        if (Cur().tick) Cur().tick();
        if (DC::SeenRestOf(Head("stuck", g_part) + " ", &rest)) return PartEnds(RV::Outcome::Invalid, "slot 1: " + rest);
    }
    switch (g_step) {
    case Step::Arm:
        if (!coop::host_world_settle::Settled() || !s->IsSlotWorldReady(1) || !DC::SeenHas(std::string(kHead) + "c1 ready") ||
            !GuestStands()) {
            if (Since() > kReadyMs) {
                RV::Say(("small-" + Mode()).c_str(), RV::Outcome::Invalid, "slot 1 never got ready");
                Next(Step::Done);
            }
            return;
        }
        KeepAlive(true);
        return Next(Step::Rest);
    case Step::Rest:
        if (Since() < kBetweenMs) return;
        ++g_part;
        g_over = false;
        g_read = g_streak = g_afterLast = 0;
        g_lastWhy.clear();
        if (!Cur().keepMark) DropThings(true);
        if (Cur().stand && !Cur().stand(why)) return PartEnds(RV::Outcome::Invalid, why);
        return Next(Step::Enrol);
    case Step::Enrol: {
        std::string ids;
        if (!ThingIds(ids)) {
            if (Since() > kWaitMs) PartEnds(RV::Outcome::Invalid, "a thing the host stood got no element id");
            return;
        }
        if (!Cur().keepMark) Mark();
        Say(Head("go", g_part) + ids);
        return Next(Step::Await);
    }
    case Step::Await:
        if (!DC::SeenHas(Head("set", g_part))) {
            if (Since() > kWaitMs * 2) PartEnds(RV::Outcome::Invalid, "slot 1 never got set");
            return;
        }
        if (!Cur().guestActs && Cur().act && !Cur().act(why)) return PartEnds(RV::Outcome::Invalid, "the host: " + why);
        return Next(Step::Reads);
    case Step::Reads: {
        if (Since() < kReadMs) return;
        g_stepMs = Now();
        ++g_read;
        const std::string mine = Cur().read(), lacks = Cur().missing();
        const bool last = DC::SeenRestOf(Head("f", g_part) + " ", &rest);
        if (last || DC::SeenRestOf(Head("r", g_part) + " ", &rest)) {
            const size_t cut = rest.find(' ');
            const std::string theirs = rest.substr(0, cut), theirLacks = cut == std::string::npos ? "" : rest.substr(cut);
            const bool same = theirs == Hash(mine);
            g_streak = same && lacks.empty() && theirLacks.empty() ? g_streak + 1 : 0;
            g_lastWhy = (same ? "the worlds agree" : "the worlds differ") + std::string("; the host lacks:") + (lacks.empty() ? " nothing" : lacks) +
                        "; the guest lacks:" + (theirLacks.empty() ? " nothing" : theirLacks);
        } else g_lastWhy = "the host lacks:" + (lacks.empty() ? std::string(" nothing") : lacks);
        g_afterLast = last ? g_afterLast + 1 : 0;
        UE_LOGI("%shost: part %d read %d: %s '%s': %s", kHead, g_part, g_read, Hash(mine).c_str(), mine.c_str(), g_lastWhy.c_str());
        if (g_streak >= 2) return PartEnds(RV::Outcome::Pass, "both: " + mine.substr(0, 200));
        if (g_afterLast >= 3 && g_streak == 0) return PartEnds(RV::Outcome::Fail, "part " + std::to_string(g_part) + ", " + g_lastWhy);
        if (!last && g_read > Cur().reads + static_cast<int>(kWaitMs / kReadMs)) PartEnds(RV::Outcome::Invalid, "slot 1 stopped reporting; " + g_lastWhy);
        return;
    }
    default: return;
    }
}

// ---- the guest ----

void Stuck(const std::string& why) {
    Say(Head("stuck", g_part) + " " + why);
    Next(Step::Go);
}

void ClientTick() {
    std::string why, rest;
    if (g_part >= 0 && !g_over && (g_step == Step::Set || g_step == Step::Report) && Cur().tick) Cur().tick();
    if (g_part >= 0 && !g_over && DC::SeenHas(Head("over", g_part))) {
        EndPart();
        Next(Step::Go);
    }
    switch (g_step) {
    case Step::Arm:
        if (!coop::net_pump::HasAnnouncedWorldReady() || !Me()) return;
        KeepAlive(true);
        Say(std::string(kHead) + "c1 ready");
        return Next(Step::Go);
    case Step::Go:
        for (int n = g_part + 1; n < static_cast<int>(Run().size()); ++n) {
            if (!DC::SeenHas(Head("go", n))) continue;
            std::vector<uint32_t> ids;
            if (DC::SeenRestOf(Head("go", n) + " ", &rest)) {
                std::istringstream in(rest);
                for (uint32_t id; in >> id;) ids.push_back(id);
            }
            g_part = n;
            g_over = false;
            g_read = g_tells = 0;
            g_told.clear();
            g_lastWhy.clear();
            SetThings(ids);
            return Next(Step::Things);
        }
        return;
    case Step::Things:
        for (int i = 0; i < Things(); ++i)
            if (!Thing(i)) {
                if (Since() > kWaitMs) Stuck("the host's thing " + std::to_string(i) + " never reached the guest");
                return;
            }
        if (Cur().arm && !Cur().arm(why)) return Stuck(why);
        return Next(Step::Armed);
    case Step::Armed:
        if (Cur().arm && Since() < kArmMs) return;
        if (!Cur().keepMark) Mark();
        Say(Head("set", g_part));
        return Next(Step::Set);
    case Step::Set:
        if (Since() < kActMs) return;
        if (Cur().guestActs && Cur().act && !Cur().act(why)) return Stuck(why);
        return Next(Step::Report);
    case Step::Report: {
        if (Since() < kReadMs || g_read >= Cur().reads) return;
        const std::string mine = Cur().read(), lacks = Cur().missing(), word = Hash(mine) + lacks;
        ++g_read;
        UE_LOGI("%sclient: part %d read %d: %s '%s' lacks:%s", kHead, g_part, g_read, Hash(mine).c_str(), mine.c_str(),
                lacks.empty() ? " nothing" : lacks.c_str());
        // The host lets a client say about a line in ten seconds: a world that holds is told, and the last read whatever it is.
        const bool held = lacks.empty() && word == g_lastWhy;
        g_lastWhy = word;
        if (g_read >= Cur().reads) DC::Say(Head("f", g_part) + " " + word);
        else if (held && g_told != word && g_tells < 2) {
            g_told = word;
            ++g_tells;
            DC::Say(Head("r", g_part) + " " + word);
        }
        return Next(Step::Report);
    }
    default: return;
    }
}

}  // namespace

void Tick(coop::net::Session* s) {
    if (!On() || !s || !s->running() || g_step == Step::Done) return;
    const bool host = s->role() == coop::net::Role::Host;
    SetGuest(!host);
    if (Mode() == "all" || Mode() == "sounds") {
        WatchClock(s);
        if (host && !s->connected() && g_step == Step::Arm && coop::host_world_settle::Settled()) StandClock();
    }
    if (!s->connected()) return;
    if (!g_stepMs) g_stepMs = Now();   // the first step's bound starts at the first connected tick
    if (host) HostTick(s);
    else if (coop::players::Registry::Get().LocalPeerId() == 1) ClientTick();
}

void OnDisconnect() {
    if (!On() || g_step == Step::Done) return;
    EndPart();
    KeepAlive(false);
    DropThings(true);
    g_part = -1;
    ForgetClock();
    g_step = Step::Arm;
    g_stepMs = 0;
}

}  // namespace coop::dev::small_things_drill
