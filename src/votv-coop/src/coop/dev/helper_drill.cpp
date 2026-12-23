// coop/dev/helper_drill.cpp -- see coop/dev/helper_drill.h.
//
// Each step waits for an event: a reply, a chat line of the other peer, a seat's change or the cremator's run. A step's
// bound only says INVALID. The red ends at the second step: the helper's kick takes the seat, which the host sees.

#include "coop/dev/helper_drill.h"

#include "coop/commands/command_sync.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/command_drill.h"
#include "coop/dev/drill_chat.h"
#include "coop/interactables/cremator_state.h"  // the host's run edge: the lever was pulled
#include "coop/moderation/mute_list.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/roster_ledger.h"
#include "coop/session/rig_verdict.h"
#include "coop/text/utf8_codec.h"
#include "ue_wrap/core/log.h"

#include <windows.h>

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace coop::dev::helper_drill {
namespace {

namespace CS = coop::command_sync;
namespace DC = coop::dev::drill_chat;
namespace RV = coop::rig_verdict;

constexpr const char* kTag = "helper-drill";
constexpr int kHelper = 1;
constexpr int kTarget = 2;
constexpr uint64_t kStepMs = 120000;    // a step waiting on another peer or the trip: INVALID only
constexpr uint64_t kBootMs = 420000;    // a step waiting for a game to start
constexpr const char* kHost = "helper-host: ";
constexpr const char* kG1 = "helper-g1: ";

bool Armed() {
    static const bool armed = coop::config::ResolveEnum(coop::config_registry::rows::helper_drill) == "run";
    return armed;
}

// What this process's own commands were answered since the last one sent.
std::vector<std::string> g_replies;

void OnReply(std::string_view line) { g_replies.emplace_back(line); }

void Submit(const std::string& line) {
    UE_LOGI("%s: /%s", kTag, line.c_str());
    CS::Submit(line);
}

bool Replied(const char* needle) {
    for (const std::string& r : g_replies)
        if (r.find(needle) != std::string::npos) return true;
    return false;
}

struct State {
    int step = 0;
    uint64_t stepAt = 0;
    bool done = false;
    std::string g1, g2;        // the two clients' ids (host)
    uint32_t g2Generation = 0;
    bool ran = false;          // the cremator's run came on since it was last cleared
    bool ranAtGrant = false;   // it had come on before the host gave the right back
    // The helper.
    std::string job;           // which of its commands the replies belong to
    int stage = 0;             // the last of the host's words obeyed
    size_t read = 0;           // replies judged
    int answers = 0;           // of them, how many were this command's
};
State g;

void OnHostRun(void* /*cremator*/, bool active) {
    if (active) g.ran = true;
}

void Next() {
    ++g.step;
    g.stepAt = ::GetTickCount64();
    UE_LOGI("%s: HOST step %d", kTag, g.step);
}

uint32_t Generation(int slot) {
    const coop::roster_ledger::Row& row = coop::roster_ledger::Get(slot);
    return row.occupied() ? row.bornGeneration : 0;
}

std::string Number(int slot) { return "#" + std::to_string(coop::roster_ledger::Get(slot).playerNo); }

// Every right the drill gave and its mute go back, by id, so a seat that is empty changes nothing.
void Restore() {
    for (const std::string& id : {g.g1, g.g2})
        if (!id.empty()) Submit("mv user " + id + " rights clear");
    if (!g.g2.empty()) Submit("unmute " + g.g2);
}

void End(RV::Outcome how, const std::string& why) {
    if (g.done) return;
    g.done = true;
    RV::Say(kTag, how, "%s", why.c_str());
    Restore();
}

void Fail(const std::string& why) { End(RV::Outcome::Fail, why); }
void Invalid(const std::string& why) { End(RV::Outcome::Invalid, why); }

bool Muted(const std::string& id) {
    for (const coop::mute_list::Entry& e : coop::mute_list::List())
        if (id == e.id) return true;
    return false;
}

// What the helper reported after `what`, or false.
bool Said(const char* what, std::string* rest = nullptr) {
    const std::string prefix = std::string(kG1) + what;
    if (rest != nullptr) return DC::SeenRestOf(prefix, rest);
    return DC::SeenHas(prefix);
}

void Order(const char* word) { DC::Say(std::string(kHost) + word); }

void HostTick(coop::net::Session& s) {
    static const bool listening = coop::cremator_state::AddHostRunListener(&OnHostRun);
    if (!listening) { Invalid("the cremator's run cannot be watched"); return; }
    if (g.stepAt == 0) g.stepAt = ::GetTickCount64();
    const uint64_t bound = g.step == 0 || g.step == 7 ? kBootMs : kStepMs;
    if (::GetTickCount64() - g.stepAt > bound) {
        Invalid("step " + std::to_string(g.step) + " did not happen");
        return;
    }
    std::string rest;
    // Asked before the helper's word: a kick that ran takes the seat before the helper's chat line arrives.
    if (g.step == 2 && Generation(kTarget) != g.g2Generation) { Fail("guest 2 was kicked by a helper"); return; }
    if (g.step >= 2 && Said("odd ", &rest)) { Fail("the helper was answered: " + rest); return; }

    switch (g.step) {
    case 0: {  // both clients in, the helper ready
        if (!s.IsSlotWorldReady(kHelper) || !s.IsSlotWorldReady(kTarget) || !Said("ready")) return;
        g.g1 = s.ProvedGuidForSlotWithToken(kHelper, Generation(kHelper));
        g.g2 = s.ProvedGuidForSlotWithToken(kTarget, Generation(kTarget));
        if (g.g1.empty() || g.g2.empty()) return;
        g.g2Generation = Generation(kTarget);
        Restore();  // what an earlier run left
        g_replies.clear();
        Submit("mv user " + Number(kHelper) + " rights run");
        Submit("mv user " + Number(kTarget) + " rights run");
        Next();
        return;
    }
    case 1: {  // both helpers, then the kick
        int runs = 0;
        for (const std::string& r : g_replies) runs += r.find(": run.") != std::string::npos ? 1 : 0;
        if (runs < 2) return;
        Order("go kick");
        Next();
        return;
    }
    case 2:  // the helper may not kick a helper
        if (!Said("kick-refused")) return;
        g_replies.clear();
        Submit("mute " + Number(kTarget) + " 5m");
        Next();
        return;
    case 3:
        if (!Replied("Muted ")) return;
        Order("go unmute");
        Next();
        return;
    case 4:  // nor lift the host's mute
        if (!Muted(g.g2)) { Fail("the helper lifted the host's mute"); return; }
        if (!Said("unmute-refused")) return;
        Submit("unmute " + Number(kTarget));
        g_replies.clear();
        Submit("mv user " + Number(kTarget) + " rights clear");
        Next();
        return;
    case 5:
        if (!Replied(": clear.")) return;
        g.ran = false;
        Order("go burn");
        Next();
        return;
    case 6:  // a player who is no helper goes, the whole way to the kick
        if (!Said("burn-end ", &rest)) return;
        if (rest.find("was cremated.") == std::string::npos) { Fail("the helper's trip ended: " + rest); return; }
        if (Generation(kTarget) == g.g2Generation) return;  // the kick is on its way
        if (!g.ran) { Fail("the trip ended with the cremator never run"); return; }
        UE_LOGI("%s: REJOIN G2", kTag);
        Next();
        return;
    case 7:  // back, and tried again
        if (Generation(kTarget) == 0 || Generation(kTarget) == g.g2Generation || !s.IsSlotWorldReady(kTarget)) return;
        if (s.ProvedGuidForSlotWithToken(kTarget, Generation(kTarget)) != g.g2) return;
        g.g2Generation = Generation(kTarget);
        g.ran = false;
        Order("go burn-second");
        Next();
        return;
    case 8:  // the trip is under way: the right comes back
        if (!Said("burn2-sent")) return;
        g.ranAtGrant = g.ran;
        Submit("mv user " + Number(kTarget) + " rights kick yes");
        Next();
        return;
    case 9:
        if (!Said("burn2-end ", &rest)) return;
        if (g.ranAtGrant) { Invalid("the fire had started before the right was given"); return; }
        if (g.ran) { Fail("the fire started after the right was given"); return; }
        if (rest.find("now helps the host run this game, and stays.") == std::string::npos) {
            Fail("the helper's second trip ended: " + rest);
            return;
        }
        if (Generation(kTarget) != g.g2Generation) { Fail("guest 2 was removed by a helper"); return; }
        g_replies.clear();
        Submit("tphere " + Number(kTarget));  // out of the firebox, so the host's own trip can land him again
        Next();
        return;
    case 10:
        if (!Replied("Teleported ")) return;
        g_replies.clear();
        Submit("cremate " + Number(kTarget));
        Next();
        return;
    case 11:  // the host's own trip of a helper goes to the end
        if (Replied("now helps the host run this game")) { Fail("the host's own trip stopped for a helper"); return; }
        if (Generation(kTarget) != 0) return;
        End(RV::Outcome::Pass, "a helper could not kick, unmute or cremate a helper, could act on a player who is none, "
                               "and the host's own trip took the helper");
        return;
    default:
        return;
    }
}

// The helper's command for the host's word, once each and in the host's order; the replies that follow answer it.
void Obey(int stage, const char* word, const char* job, const std::string& line) {
    // The trailing space keeps a word from matching a longer one that begins with it.
    if (g.stage >= stage || !DC::SeenHas(std::string(kHost) + word + " ")) return;
    g.stage = stage;
    g.job = job;
    g_replies.clear();
    g.read = 0;
    g.answers = 0;
    Submit(line + " " + Number(kTarget));
}

void Report(const std::string& words) { DC::Say(std::string(kG1) + words); }

// A reply cut to what a chat line holds comfortably.
std::string Short(const std::string& reply) { return reply.substr(0, 80); }

void Judge(const std::string& reply) {
    if (g.job == "kick") {
        Report(reply.find(" helps the host run this game: only the host can do that.") != std::string::npos
                   ? "kick-refused"
                   : "odd " + Short(reply));
    } else if (g.job == "unmute") {
        Report(reply == "The host did this: only the host can change it." ? "unmute-refused" : "odd " + Short(reply));
    } else if (g.job == "burn" || g.job == "burn-second") {
        const bool second = g.job == "burn-second";
        if (g.answers++ == 0) {
            if (reply.rfind("Sending ", 0) != 0) Report("odd " + Short(reply));
            else if (second) Report("burn2-sent");
        } else {
            Report((second ? "burn2-end " : "burn-end ") + Short(reply));
        }
    }
}

void HelperTick(coop::net::Session& s) {
    static bool ready = false;
    if (!ready) {
        if (!coop::dev::command_drill::ClientReady(&s)) return;
        ready = true;
        DC::SeenHas(kHost);  // the history starts here
        Report("ready");
    }
    Obey(1, "go kick", "kick", "kick");
    Obey(2, "go unmute", "unmute", "unmute");
    Obey(3, "go burn", "burn", "cremate");
    Obey(4, "go burn-second", "burn-second", "cremate");
    while (g.read < g_replies.size()) Judge(g_replies[g.read++]);
}

}  // namespace

void Tick(coop::net::Session* session) {
    if (!Armed() || session == nullptr || !session->running() || g.done) return;
    const uint8_t slot = coop::players::Registry::Get().LocalPeerId();
    const bool host = session->role() == coop::net::Role::Host;
    if (!host && slot != kHelper) return;  // the one tried on only stands
    CS::AddReplyObserver(&OnReply);
    if (host) {
        DC::SeenHas(kG1);
        HostTick(*session);
    } else {
        HelperTick(*session);
    }
}

void OnDisconnect() {
    CS::RemoveReplyObserver(&OnReply);
    g = State{};
    g_replies.clear();
}

}  // namespace coop::dev::helper_drill
