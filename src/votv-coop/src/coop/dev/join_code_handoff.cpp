// coop/dev/join_code_handoff.cpp -- see coop/dev/join_code_handoff.h.

#include "coop/dev/join_code_handoff.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/end_reason.h"
#include "coop/net/lobby_announcer.h"
#include "coop/net/lobby_code.h"
#include "coop/session/rig_verdict.h"
#include "coop/session/session_manager.h"
#include "coop/session/shutdown.h"
#include "coop/text/utf8_codec.h"
#include "ue_wrap/core/log.h"

#include <windows.h>

#include <atomic>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <mutex>
#include <optional>
#include <string>

namespace coop::dev::join_code_handoff {
namespace {

constexpr const char* kTag = "join-code";

// The characters a code is drawn from (server/src/lobby/join_code.rs), in order: the wrong code moves each one on by one place.
constexpr char kAlphabet[] = "23456789ABCDEFGHJKLMNPQRSTUVWXYZ";
constexpr size_t kAlphabetLen = sizeof(kAlphabet) - 1;
// Far more than a code and its dash: a file larger than this is not one.
constexpr size_t kMaxFileBytes = 64;

namespace V = coop::rig_verdict;
namespace LC = coop::net::lobby_code;
namespace sm = coop::session_manager;
using coop::net::EndReason;

// A code in the right shape that differs from `code` at every place, or empty when `code` is not in the alphabet.
std::string WrongCodeOf(const std::string& code) {
    std::string out;
    for (const char c : code) {
        const void* found = std::memchr(kAlphabet, c, kAlphabetLen);
        if (!found) return std::string();
        const char* at = static_cast<const char*>(found);
        const size_t i = static_cast<size_t>(at - kAlphabet);
        out.push_back(kAlphabet[(i + 1) % kAlphabetLen]);
    }
    return out;
}

// What the host writes for its held code: nothing with no path or no code, the held code, or under the red arm its wrong twin.
std::optional<std::string> ContentFor(const std::string& path, bool redWrong, const std::string& held) {
    if (path.empty() || held.empty()) return std::nullopt;
    if (!redWrong) return held;
    std::string wrong = WrongCodeOf(held);
    if (wrong.empty()) return std::nullopt;
    return wrong;
}

// A temp file beside the target, named for this process and this write, then a rename over the target: a reader sees the old
// file or the new one, never half of one, and a failed write leaves no temp holding the code.
bool WriteAtomically(const std::string& path, const std::string& content) {
    static std::atomic<unsigned> sWrites{0};
    const std::wstring target = coop::text::FromUtf8Lossy(path.c_str());
    const std::wstring temp = target + L"." + std::to_wstring(::GetCurrentProcessId()) + L"." +
                              std::to_wstring(++sWrites) + L".tmp";
    bool written = false;
    {
        std::ofstream f(temp, std::ios::binary | std::ios::trunc);
        if (f) {
            f.write(content.data(), static_cast<std::streamsize>(content.size()));
            written = static_cast<bool>(f);
        }
    }
    if (written && ::MoveFileExW(temp.c_str(), target.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0)
        return true;
    ::DeleteFileW(temp.c_str());
    return false;
}

// What one look at the hand-off file found: its text, nothing yet, or a file too large to be a code.
struct FileLook {
    std::optional<std::string> text;
    bool tooLarge = false;
};

// At most one byte more than the cap is read, so a file that is not a code costs no more than one that is.
FileLook ReadSmallFile(const std::string& path) {
    FileLook look;
    std::ifstream f(coop::text::FromUtf8Lossy(path.c_str()), std::ios::binary);
    if (!f) return look;
    std::string text(kMaxFileBytes + 1, '\0');
    f.read(&text[0], static_cast<std::streamsize>(text.size()));
    text.resize(static_cast<size_t>(f.gcount()));
    if (text.size() > kMaxFileBytes) look.tooLarge = true;
    else look.text = std::move(text);
    return look;
}

// The file, waited for: the host announces beside its start, so its code can reach the file after this peer is ready to dial.
// This is a poll of a file another process writes: nothing announces it across processes. Bounded, and a shutdown ends it. A file
// larger than a code is not waited on: no later write of the host makes it one, so the wait ends at once.
constexpr unsigned kWaitForFileMs = 120000;
constexpr unsigned kWaitStepMs = 500;
FileLook WaitForFile(const std::string& path) {
    for (unsigned waited = 0;; waited += kWaitStepMs) {
        FileLook look = ReadSmallFile(path);
        if (look.text || look.tooLarge) return look;
        if (waited >= kWaitForFileMs || coop::shutdown::IsShuttingDown()) return look;
        ::Sleep(kWaitStepMs);
    }
}

bool IsClient() {
    return !coop::config::ResolveString(::coop::config_registry::rows::join_code_file).empty();
}

// One writer at a time, whichever thread read the master's answer; and the drill's hold, which keeps the file empty until the drill
// hands over the code it means the client to join by.
std::mutex g_writer;
bool g_hold = false;   // guarded by g_writer

// The file as the host's rows say it: nothing with no path, the held code, or under the red arm its wrong twin.
bool WriteHeld(const std::string& code) {
    const std::string path = coop::config::ResolveString(::coop::config_registry::rows::join_code_handoff);
    if (path.empty()) return false;
    const bool red = coop::config::ResolveEnum(::coop::config_registry::rows::join_code_handoff_red) == "wrong";
    const std::optional<std::string> content = ContentFor(path, red, code);
    if (!content) {
        UE_LOGW("join-code handoff: the master gave no usable code, nothing written");
        return false;
    }
    if (!WriteAtomically(path, *content)) {
        UE_LOGW("join-code handoff: could not write the hand-off file");
        return false;
    }
    UE_LOGI("join-code handoff: wrote the %s code to the hand-off file", red ? "WRONG (red arm)" : "held");
    return true;
}

// The announcer's held-code list. A cleared pair (a lost renew's answer), a change of the reach word and a failed re-create carry no
// code: they write nothing and say nothing. Of two events that arrive in the other order than they were made, the older is dropped,
// so the file ends on the newest code.
void OnHostCode(const coop::net::lobby::HeldCodeEvent& ev) {
    if (!ev.answerOk || ev.reachOnly || ev.failure != coop::net::lobby::HeldFailure::None) return;
    static uint64_t sLastSeq = 0;
    std::lock_guard<std::mutex> one(g_writer);
    if (g_hold) return;
    if (ev.seq != 0) {
        if (ev.seq < sLastSeq) return;
        sLastSeq = ev.seq;
    }
    WriteHeld(ev.code);
}

// What a code join's end means to the rig: the outcome and the reason text after the dash.
struct Judgement {
    V::Outcome  outcome = V::Outcome::Invalid;
    std::string why;
};

Judgement JudgeEnd(const sm::CodeJoinEnd& end) {
    const std::string id = coop::net::Describe(end.reason).id;
    switch (end.how) {
    case sm::CodeJoinEnding::Joined:
        return {V::Outcome::Pass, "joined by code"};
    case sm::CodeJoinEnding::OwnGame:
        return {V::Outcome::Fail, "own-game"};
    case sm::CodeJoinEnding::Cancelled:
        return {V::Outcome::Invalid, "the join was cancelled before it completed"};
    case sm::CodeJoinEnding::LinkEnded:
        return {V::Outcome::Invalid, "the link ended before the join completed (" + id + ")"};
    case sm::CodeJoinEnding::Refused:
        break;
    }
    switch (end.reason) {
    case EndReason::CodeUnknown:
    case EndReason::CodeBusy:
    case EndReason::CodeTooMany:
    case EndReason::CodeUnsupported:
        return {V::Outcome::Fail, id};
    case EndReason::WrongPassword:
    case EndReason::PasswordMissing:
    case EndReason::PasswordRequired:
        return {V::Outcome::Fail, "password-asked"};
    case EndReason::MasterUnreachable:
        return {V::Outcome::Invalid, "the server list did not answer (" + id + ")"};
    default:
        return {V::Outcome::Invalid, "the join was refused before it completed (" + id + ")"};
    }
}

// What a session door's refusal BEFORE the join started means to the rig. Master server and relay off is the feature's own refusal,
// so it is a FAIL named by its row id; any other refusal measured nothing.
Judgement JudgeRefusal(const coop::net::Refusal& refused) {
    if (refused.code == EndReason::OnlineServicesOff) return {V::Outcome::Fail, coop::net::Describe(refused.code).id};
    char text[160];
    std::snprintf(text, sizeof(text), "the session door refused before it started (code %d%s%s)", static_cast<int>(refused.code),
                  refused.detail.empty() ? "" : ": ", refused.detail.c_str());
    return {V::Outcome::Invalid, text};
}

// session_manager's observer of a code join's end: every way it ends says the verdict, on the client only.
void OnCodeJoinEnd(const sm::CodeJoinEnd& end) {
    if (!IsClient()) return;
    const Judgement j = JudgeEnd(end);
    V::Say(kTag, j.outcome, "%s", j.why.c_str());
}

}  // namespace

void HoldWrites() {
    std::lock_guard<std::mutex> one(g_writer);
    g_hold = true;
}

bool Deliver(const std::string& code) {
    std::lock_guard<std::mutex> one(g_writer);
    g_hold = false;
    return WriteHeld(code);
}

void Install() {
    coop::net::lobby::heldCodeEvents.Add(&OnHostCode);
    sm::AddCodeJoinEndObserver(&OnCodeJoinEnd);
}

bool DialFromFile() {
    const std::string path = coop::config::ResolveString(::coop::config_registry::rows::join_code_file);
    if (path.empty()) return false;
    const FileLook look = WaitForFile(path);
    if (look.tooLarge) {
        V::Say(kTag, V::Outcome::Invalid, "the hand-off file is larger than a code (more than 64 bytes)");
        return true;
    }
    if (!look.text) {
        V::Say(kTag, V::Outcome::Invalid, "the hand-off file did not appear within 120 s");
        return true;
    }
    const std::optional<std::string> sendable = LC::NormaliseForSend(*look.text);
    if (!sendable) {
        V::Say(kTag, V::Outcome::Invalid, "the hand-off file holds no code");
        return true;
    }
    coop::net::Refusal refused;
    if (!sm::JoinByCode(*sendable, std::string(), &refused)) {
        const Judgement j = JudgeRefusal(refused);
        V::Say(kTag, j.outcome, "%s", j.why.c_str());
    }
    return true;
}

bool RunSelftest() {
    static bool ran = false;
    static bool passed = false;
    if (ran) return passed;
    ran = true;
    int total = 0, pass = 0;
    auto check = [&](bool ok, const char* what) {
        ++total;
        if (ok) { ++pass; return; }
        UE_LOGE("join_code_handoff selftest: FAIL %s", what);
    };
    const std::string held = "KQ7MX2WD";
    // A host with no path or no code writes nothing: the rows are off by default.
    check(!ContentFor("", false, held), "no path, nothing written");
    check(!ContentFor("p", false, std::string()), "no code, nothing written");
    check(!ContentFor("", true, held), "no path, the red arm writes nothing either");
    // The green arm writes the held code; the red arm a code in the right shape that is not it.
    check(ContentFor("p", false, held) == held, "the held code is written as it is");
    const std::optional<std::string> wrong = ContentFor("p", true, held);
    check(wrong && wrong->size() == held.size() && LC::NormaliseForSend(*wrong).has_value(), "the wrong code is a code in shape");
    bool everyPlace = wrong.has_value();
    for (size_t i = 0; wrong && i < held.size(); ++i) everyPlace = everyPlace && (*wrong)[i] != held[i];
    check(everyPlace, "the wrong code differs at every place");
    check(WrongCodeOf("ZZ99ZZ99") == "22AA22AA", "the alphabet wraps from its last character to its first");
    check(WrongCodeOf("KQ0MX2WD").empty(), "a text off the alphabet has no wrong twin");
    // Every ending of a code join has a verdict: the feature's PASS, the red arm's FAIL, and INVALID for what measured nothing.
    // One row per ending: its outcome and the text after the dash ("" for a text that carries a reason id, checked below).
    using Out = V::Outcome;
    using E = sm::CodeJoinEnding;
    struct Row { const char* name; E how; EndReason why; Out outcome; const char* text; };
    const Row rows[] = {
        {"joined", E::Joined, EndReason::None, Out::Pass, "joined by code"},
        {"a code the list does not hold", E::Refused, EndReason::CodeUnknown, Out::Fail, "MV-J35"},
        {"a code the list holds twice", E::Refused, EndReason::CodeBusy, Out::Fail, nullptr},
        {"a code past the guess bound", E::Refused, EndReason::CodeTooMany, Out::Fail, nullptr},
        {"a code a host's list cannot take", E::Refused, EndReason::CodeUnsupported, Out::Fail, nullptr},
        {"the host's own code", E::OwnGame, EndReason::None, Out::Fail, "own-game"},
        {"a wrong password", E::Refused, EndReason::WrongPassword, Out::Fail, "password-asked"},
        {"a missing password", E::Refused, EndReason::PasswordMissing, Out::Fail, "password-asked"},
        {"a required password", E::Refused, EndReason::PasswordRequired, Out::Fail, "password-asked"},
        {"a list fault", E::Refused, EndReason::MasterUnreachable, Out::Invalid, nullptr},
        {"a refused dial", E::Refused, EndReason::Timeout, Out::Invalid, nullptr},
        {"a lost link", E::LinkEnded, EndReason::LinkLost, Out::Invalid, nullptr},
        {"a cancel", E::Cancelled, EndReason::None, Out::Invalid, "the join was cancelled before it completed"},
    };
    for (const Row& r : rows) {
        const Judgement j = JudgeEnd(sm::CodeJoinEnd{r.how, r.why});
        check(j.outcome == r.outcome, r.name);
        if (r.text) check(j.why == r.text, r.name);
        else check(r.outcome == Out::Pass || j.why.find(coop::net::Describe(r.why).id) != std::string::npos, r.name);
    }
    // A refusal before the start: Master server and relay off is the feature's FAIL by its id, a declined text or a busy door
    // measured nothing.
    const Judgement off = JudgeRefusal(coop::net::Refusal{EndReason::OnlineServicesOff, "x"});
    check(off.outcome == Out::Fail && off.why == "MV-J34",
          "a code join refused for Master server and relay is a FAIL named MV-J34");
    check(JudgeRefusal(coop::net::Refusal{EndReason::None, "not a game code"}).outcome == Out::Invalid &&
              JudgeRefusal(coop::net::Refusal{}).outcome == Out::Invalid,
          "a declined text or a busy door is INVALID");
    // The same reason says the lost link's close and the refused dial's, so an arm of the rig can tell them apart.
    check(JudgeEnd({E::LinkEnded, EndReason::LinkLost}).why != JudgeEnd({E::Refused, EndReason::LinkLost}).why,
          "a lost link and a refusal read differently");
    passed = pass == total;
    if (passed) UE_LOGI("join_code_handoff selftest: ALL PASS (%d checks)", total);
    else UE_LOGE("join_code_handoff selftest: %d/%d checks passed", pass, total);
    return passed;
}

}  // namespace coop::dev::join_code_handoff
