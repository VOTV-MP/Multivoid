// coop/dev/drill_turns.h -- [dev] a two-peer drill's turns: the host sends numbered commands, the guest runs each and
// answers, and the host alone says the drill's verdict. The signals are `<stem>_cmd<n>`, `<stem>_ack<n>`, `<stem>_abort<n>`
// and `<stem>_hello` (harness/autotest/peer_signal), numbered, so a guest relaunched for a rejoin takes up where its first
// life stopped. An answer begins with `ok`, `FAIL <why>`, `INVALID <why>` or `GONE` (the host said the thing watched is
// gone). One drill runs per process, so the state is per process. Every wait ends on an event; a bound only says INVALID.
// What the host's messages were to bring is judged behind a drill marker sent after them (Mark, AwaitMark).

#pragma once

#include "coop/dev/drill_marker.h"
#include "harness/autotest/peer_signal.h"

#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"

#include <windows.h>

#include <atomic>
#include <string>
#include <vector>

namespace coop::dev::drill_turns {

// The drill of this process: `tag` its verdict tag and log prefix, `stem` its signals' names. Called before all else.
void Open(const char* tag, const char* stem);
const char* Tag();

std::string CmdName(int n);
std::string AckName(int n);
std::string AbortName(int n);
std::string HelloName();

// `fn` on the game thread, waited for. False, and said, when the task faulted: what it was to read stays unread.
template <class Fn>
bool OnGT(Fn&& fn) {
    if (ue_wrap::game_thread::RunAndWait([&fn](std::atomic<int>& d) { fn(); d.store(1); }) == 1) return true;
    UE_LOGE("%hs: a game-thread task faulted -- what it was to read stays unread", Tag());
    return false;
}

// `pred` on the game thread every 100 ms until it holds, at most `seconds`, saying what it waits for every 20 s. The
// bound only ends a wait whose event never came.
template <class Pred>
bool Poll(const char* what, int seconds, Pred pred) {
    for (int i = 0; i < seconds * 10; ++i) {
        bool held = false;
        OnGT([&] { held = pred(); });
        if (held) return true;
        if (i % 200 == 199) UE_LOGI("%hs: waiting for %hs", Tag(), what);
        ::Sleep(100);
    }
    return false;
}

std::string Text(const char* fmt, ...);                  // printf into a string
std::vector<std::string> Split(const std::string& list);  // parted by `,` or `+`, spaces dropped

// This machine's own player: health full, any fire out. Game thread.
void Heal();

// ---- the marker ----

// HOST: sends the drill's marker behind all the host has sent so far, on the same ordered lane, and gives its token, which a
// command hands to the guest. 0, with INVALID said, when it was not sent.
uint32_t Mark(coop::dev::drill_marker::Tag tag);

// GUEST: waits for the host's marker `token`, then for one more look of the poll, so what came ahead of it has been applied.
// False when it never came: the answer is INVALID.
bool AwaitMark(coop::dev::drill_marker::Tag tag, uint32_t token);

// ---- the host ----

void StepIs(const std::string& name);  // the step a verdict names
void StepPassed();                     // the step joins the passed ones
void PassAll();                        // PASS -- steps passed: ..., or the FAIL of the recorded steps
void Fail(const char* fmt, ...);       // the verdict, once
// [red] From here a Fail records its step and the run goes on; PassAll, or an Invalid after a record, says FAIL with
// every failed step.
void GoOn();
void Invalid(const char* fmt, ...);
bool Over();  // the verdict is said
const std::string& Said();  // the verdict as said, `PASS|FAIL|INVALID: why`; empty while none is

enum class Answer { Ok, Gone, Over };

int Send(const std::string& command);  // the command's number
int Sent();                            // the number of the last command sent

// The guest's answer to command `n`, read without a verdict when it is none of those that end the wait. A FAIL or an
// INVALID answer is the verdict at once. `stop` true once leaves the command's abort mark, which the guest's run may
// end its watch on (answering GONE when the watched thing is gone); `hold` runs each 100 ms while the answer is
// awaited.
bool ReadAnswer(int n, std::string& text, Answer& out);
void Abort(int n);

template <class Stop, class Hold>
Answer Await(int n, int seconds, std::string& text, Stop stop, Hold hold) {
    bool aborted = false;
    for (int i = 0; i < seconds * 10; ++i) {
        if (Over()) return Answer::Over;
        Answer answer;
        if (ReadAnswer(n, text, answer)) return answer;
        if (!aborted && stop()) {
            aborted = true;
            Abort(n);
        }
        hold();
        if (Over()) return Answer::Over;
        if (i % 200 == 199) UE_LOGI("%hs: waiting for the guest's answer %d", Tag(), n);
        ::Sleep(100);
    }
    Invalid("the guest never answered command %d", n);
    return Answer::Over;
}

Answer Ask(const std::string& command, int seconds, std::string& text);
bool Asked(const std::string& command, int seconds);  // ok, or a verdict is said

// ---- the guest ----

// The command loop: once `ready` holds on the game thread it says hello, then runs the host's commands in order and
// answers each with what `run` returns. After an ok answer to `rejoinCommand` it calls `sayReady`, which logs the rig's
// --rejoin-marker line.
void RunGuest(bool (*ready)(), const char* rejoinCommand, void (*sayReady)(),
              std::string (*run)(int n, const std::string& command));

}  // namespace coop::dev::drill_turns
