// coop/dev/drill_turns.cpp -- see drill_turns.h.

#include "drill_turns.h"

#include "coop/net/session.h"
#include "coop/dev/drill_fails.h"
#include "coop/player/players_registry.h"
#include "coop/session/rig_verdict.h"
#include "harness/session_runtime.h"
#include "ue_wrap/actors/vitals.h"
#include "ue_wrap/engine/engine_player_verbs.h"

#include <cstdarg>
#include <cstdio>

namespace coop::dev::drill_turns {
namespace {

namespace DM = coop::dev::drill_marker;
namespace PS = harness::autotest::peer_signal;
namespace RV = coop::rig_verdict;

constexpr int kMarkS = 60;  // the bound of a marker on its way; past it, INVALID

uint32_t g_marks = 0;  // HOST: the tokens sent

const char* g_tag = "";
const char* g_stem = "";
int g_seq = 0;        // the last command sent
bool g_over = false;  // the verdict is said
bool g_goOn = false;  // a Fail is recorded, not said
coop::dev::DrillFails g_fails;
std::string g_step = "stage";
std::string g_passed;
std::string g_said;   // the verdict as said

std::string Format(const char* fmt, va_list args) {
    char text[384];
    std::vsnprintf(text, sizeof text, fmt, args);
    return text;
}
void Verdict(RV::Outcome outcome, const std::string& why) {
    if (g_over) return;
    g_over = true;
    if (g_fails.Any()) {  // steps failed already: the run is a FAIL, whatever ended it
        g_said = "FAIL: steps: " + g_fails.steps;
        UE_LOGW("%hs: step %hs: %hs", g_tag, g_step.c_str(), why.c_str());
        g_fails.Say(g_tag);
        return;
    }
    g_said = (outcome == RV::Outcome::Fail ? "FAIL: " : "INVALID: ") + why;
    RV::Say(g_tag, outcome, "step %hs: %hs (passed: %hs)", g_step.c_str(), why.c_str(),
            g_passed.empty() ? "none" : g_passed.c_str());
}
std::string Numbered(const char* what, int n) { return std::string(g_stem) + what + std::to_string(n); }

}  // namespace

void Open(const char* tag, const char* stem) {
    DM::Enable();
    g_tag = tag;
    g_stem = stem;
}
const char* Tag() { return g_tag; }

std::string CmdName(int n) { return Numbered("_cmd", n); }
std::string AckName(int n) { return Numbered("_ack", n); }
std::string AbortName(int n) { return Numbered("_abort", n); }
std::string HelloName() { return std::string(g_stem) + "_hello"; }

std::string Text(const char* fmt, ...) {
    va_list args;
    va_start(args, fmt);
    std::string out = Format(fmt, args);
    va_end(args);
    return out;
}

std::vector<std::string> Split(const std::string& list) {
    std::vector<std::string> out;
    std::string word;
    for (const char c : list + ",") {
        if (c == ',' || c == '+') {
            if (!word.empty()) out.push_back(word);
            word.clear();
        } else if (c != ' ') {
            word += c;
        }
    }
    return out;
}

uint32_t Mark(DM::Tag tag) {
    const uint32_t token = ++g_marks;
    bool sent = false;
    OnGT([&] { sent = DM::Send(harness::session_runtime::Session(), tag, token); });
    if (sent) return token;
    Invalid("the host's marker was not sent");
    return 0;
}

bool AwaitMark(DM::Tag tag, uint32_t token) {
    bool came = false;
    return token != 0 && Poll("the host's marker", kMarkS, [&] {
        if (came) return true;
        came = DM::Last(tag) >= token;
        return false;
    });
}

void Heal() {
    namespace V = ue_wrap::vitals;
    void* const me = coop::players::Registry::Get().Local();
    if (!me) return;
    ue_wrap::engine::InvokeMainPlayerExtinguishFire(me);
    float max = 0.f;
    if (V::Read(V::Field::MaxHealth, &max) && max > 0.f) V::Write(V::Field::Health, max);
}

void StepIs(const std::string& name) { g_step = name; }
void StepPassed() {
    UE_LOGI("%hs: step %hs passed", g_tag, g_step.c_str());
    g_passed += (g_passed.empty() ? "" : " ") + g_step;
}
void GoOn() { g_goOn = true; }
void PassAll() {
    if (g_over) return;
    if (g_fails.Any()) {
        g_over = true;
        g_said = "FAIL: steps: " + g_fails.steps;
        g_fails.Say(g_tag);
        return;
    }
    g_said = "PASS: " + g_passed;
    RV::Say(g_tag, RV::Outcome::Pass, "steps passed: %hs", g_passed.c_str());
}
void Fail(const char* fmt, ...) {
    va_list args;
    va_start(args, fmt);
    if (g_goOn && !g_over) g_fails.Add(g_tag, g_step, Format(fmt, args));
    else Verdict(RV::Outcome::Fail, Format(fmt, args));
    va_end(args);
}
void Invalid(const char* fmt, ...) {
    va_list args;
    va_start(args, fmt);
    Verdict(RV::Outcome::Invalid, Format(fmt, args));
    va_end(args);
}
bool Over() { return g_over; }
const std::string& Said() { return g_said; }

int Send(const std::string& command) {
    PS::Mark(CmdName(++g_seq).c_str(), command);
    return g_seq;
}
int Sent() { return g_seq; }

bool ReadAnswer(int n, std::string& text, Answer& out) {
    std::string raw;
    if (!PS::Peek(AckName(n).c_str(), raw)) return false;
    out = Answer::Over;
    if (raw.compare(0, 2, "ok") == 0) {
        text = raw.size() > 3 ? raw.substr(3) : std::string();
        out = Answer::Ok;
    } else if (raw == "GONE") {
        out = Answer::Gone;
    } else if (raw.compare(0, 5, "FAIL ") == 0) {
        Fail("%s", raw.c_str() + 5);
    } else {
        Invalid("the guest: %s", raw.compare(0, 8, "INVALID ") == 0 ? raw.c_str() + 8 : raw.c_str());
    }
    return true;
}
void Abort(int n) { PS::Mark(AbortName(n).c_str()); }

Answer Ask(const std::string& command, int seconds, std::string& text) {
    return Await(Send(command), seconds, text, [] { return false; }, [] {});
}
bool Asked(const std::string& command, int seconds) {
    std::string text;
    const Answer a = Ask(command, seconds, text);
    if (a == Answer::Gone) Invalid("'%s' was answered GONE", command.c_str());
    return a == Answer::Ok;
}

void RunGuest(bool (*ready)(), const char* rejoinCommand, void (*sayReady)(),
              std::string (*run)(int n, const std::string& command)) {
    if (!PS::Begin(g_tag)) return;
    if (!PS::WaitFor("this guest's join complete", 600, [&] {
            bool done = false;
            OnGT([&] { done = ready(); });
            return done;
        }))
        return;
    std::string done;
    int n = 1;
    while (PS::Peek(AckName(n).c_str(), done)) ++n;  // a relaunched guest takes up where its first life stopped
    PS::Mark(HelloName().c_str());
    UE_LOGI("%hs: the guest takes commands from %d", g_tag, n);
    for (;; ++n) {
        std::string command;
        if (!PS::WaitFor("the host's next command", 1800, [&] { return PS::Peek(CmdName(n).c_str(), command); },
                         /*abortOnTimeout=*/false))
            return;
        const std::string answer = run(n, command);
        UE_LOGI("%hs: guest %d '%hs' -> %hs", g_tag, n, command.c_str(), answer.c_str());
        PS::Mark(AckName(n).c_str(), answer);
        if (command == rejoinCommand && answer.compare(0, 2, "ok") == 0) sayReady();
    }
}

}  // namespace coop::dev::drill_turns
