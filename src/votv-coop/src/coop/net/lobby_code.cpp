// coop/net/lobby_code.cpp -- see coop/net/lobby_code.h.

#include "coop/net/lobby_code.h"

#include "coop/net/http_client.h"
#include "coop/net/lobby_client.h"
#include "coop/net/master_slots.h"
#include "json_util.h"  // internal, co-located in src/coop/net/: the old-master shape the selftest checks
#include "ue_wrap/core/log.h"

#include <cstddef>

namespace coop::net::lobby_code {
namespace {

// The characters a code is drawn from (server/src/lobby/join_code.rs): no 0 or 1, no I or O.
constexpr char kAlphabet[] = "23456789ABCDEFGHJKLMNPQRSTUVWXYZ";
constexpr size_t kCodeChars = 8;

bool InAlphabet(char c) {
    for (const char a : kAlphabet)
        if (a != '\0' && a == c) return true;
    return false;
}

bool IsSpace(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }

}  // namespace

std::optional<std::string> NormaliseForSend(const std::string& text) {
    size_t a = 0, b = text.size();
    while (a < b && IsSpace(text[a])) ++a;
    while (b > a && IsSpace(text[b - 1])) --b;
    std::string s;
    s.reserve(b - a);
    for (size_t i = a; i < b; ++i) {
        const unsigned char c = static_cast<unsigned char>(text[i]);
        if (c >= 0x80) return std::nullopt;   // a look-alike letter of another script is never mapped to a Latin one
        s.push_back(c >= 'a' && c <= 'z' ? static_cast<char>(c - 'a' + 'A') : static_cast<char>(c));
    }
    if (s.size() == kCodeChars + 1 && s[4] == '-') s.erase(4, 1);
    if (s.size() != kCodeChars) return std::nullopt;
    for (const char c : s)
        if (!InAlphabet(c)) return std::nullopt;
    return s;
}

EndReason RefusalFor(master_slots::OffReason why) {
    return why == master_slots::OffReason::OnlineServicesOff ? EndReason::OnlineServicesOff : EndReason::None;
}

EndReason CodeJoinRefusalReason() { return RefusalFor(master_slots::Reason(master_slots::SelectedIndex())); }

std::string MasterProblem(const std::string& masterUrl, int slotIndex) {
    if (masterUrl.empty())
        return slotIndex == master_slots::kCustomIndex ? kNoCustomList : kNoServerList;
    if (http::IsCleartextOffLoopback(masterUrl)) return kInsecureList;
    return std::string();
}

EndReason ReasonOf(int status, const std::string& error) {
    if (status == 404 && error == "no such code") return EndReason::CodeUnknown;
    // The client classifies before it sends, so a list that still calls a code's shape bad is the same answer to the player.
    if (status == 400 && error == "bad code") return EndReason::CodeUnknown;
    if (status == 400 && error == "lobbyId required") return EndReason::CodeUnsupported;
    if (status == 429 && error == "busy") return EndReason::CodeBusy;
    if (status == 429 && error == "rate") return EndReason::CodeTooMany;
    return EndReason::MasterUnreachable;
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
        UE_LOGE("lobby_code selftest: FAIL %s", what);
    };

    // The classifier: what is sent for what is typed.
    struct Case { const char* typed; const char* sent; const char* what; };
    static const Case kCases[] = {
        {"ABCD-2345", "ABCD2345", "the dashed form"},
        {"abcd2345", "ABCD2345", "lower case, no dash"},
        {"  aBcD-2345\t", "ABCD2345", "blanks around it and mixed case"},
        {"KQ7M-X2WD", "KQ7MX2WD", "a code of the alphabet's far end"},
        {"ABCD-234", nullptr, "seven characters"},
        {"ABCD-23456", nullptr, "nine characters"},
        {"ABC-D2345", nullptr, "a dash at the wrong place"},
        {"ABCD--2345", nullptr, "two dashes"},
        {"ABCD 2345", nullptr, "a blank inside"},
        {"ABCD-2O45", nullptr, "an O, which the alphabet lacks"},
        {"ABCD-2145", nullptr, "a 1, which the alphabet lacks"},
        {"ABCI-2345", nullptr, "an I, which the alphabet lacks"},
        {"ABCD-2045", nullptr, "a 0, which the alphabet lacks"},
        {"\xD0\x90\xD0\x92\xD0\xA1\xD0\x94-2345", nullptr, "Cyrillic look-alikes are refused, never mapped"},
        {"", nullptr, "nothing"},
        {"   ", nullptr, "blanks"},
    };
    for (const Case& c : kCases) {
        const std::optional<std::string> got = NormaliseForSend(c.typed);
        check(c.sent ? (got && *got == c.sent) : !got, c.what);
    }
    check(NormaliseForSend("ABCD2345").value_or("") == "ABCD2345", "a sent code is its own fixed point");

    // The answers' meaning: each pair the master speaks, and the ones nobody maps.
    struct Answer { int status; const char* error; EndReason want; const char* what; };
    static const Answer kAnswers[] = {
        {404, "no such code", EndReason::CodeUnknown, "404 no such code"},
        {400, "bad code", EndReason::CodeUnknown, "400 bad code reads as the same answer"},
        {400, "lobbyId required", EndReason::CodeUnsupported, "an old master's 400"},
        {429, "busy", EndReason::CodeBusy, "429 busy"},
        {429, "rate", EndReason::CodeTooMany, "429 rate"},
        {429, "", EndReason::MasterUnreachable, "a 429 with no word"},
        {404, "bad code", EndReason::MasterUnreachable, "a word on the wrong status"},
        {500, "no such code", EndReason::MasterUnreachable, "a 5xx"},
        {302, "", EndReason::MasterUnreachable, "a redirect, which is never followed"},
        {0, "", EndReason::MasterUnreachable, "no answer at all"},
        {0, "insecure", EndReason::MasterUnreachable, "the refusal before a send"},
    };
    for (const Answer& a : kAnswers) check(ReasonOf(a.status, a.error) == a.want, a.what);

    // Where a code may be sent: TLS, or a loopback IP literal. A name is never loopback, not even localhost.
    check(http::IsLoopbackLiteral("127.0.0.1") && http::IsLoopbackLiteral("::1") && http::IsLoopbackLiteral("[::1]"),
          "the loopback literals");
    check(!http::IsLoopbackLiteral("localhost") && !http::IsLoopbackLiteral("127.0.0.2") &&
              !http::IsLoopbackLiteral("0.0.0.0") && !http::IsLoopbackLiteral(""),
          "a name or another address is not loopback");
    check(!http::IsCleartextOffLoopback("master.example:10443"), "a schemeless address is TLS");
    check(!http::IsCleartextOffLoopback("https://master.example:10443"), "https is TLS");
    check(!http::IsCleartextOffLoopback("http://127.0.0.1:5555"), "http to 127.0.0.1 stays on this machine");
    check(!http::IsCleartextOffLoopback("http://[::1]:5555"), "http to [::1] stays on this machine");
    check(http::IsCleartextOffLoopback("http://master.example:10443"), "http to a name crosses the network");
    check(http::IsCleartextOffLoopback("http://localhost:5555"), "localhost is a name");
    check(http::IsCleartextOffLoopback("http://10.0.0.5:5555"), "http to a private address crosses the network");
    check(MasterProblem("", master_slots::kCustomIndex) == kNoCustomList, "no Custom address");
    check(MasterProblem("", master_slots::kOfficialIndex) == kNoServerList, "no Public address");
    check(MasterProblem("http://master.example:10443", master_slots::kCustomIndex) == kInsecureList,
          "a cleartext Custom address");
    check(MasterProblem("master.example:10443", master_slots::kCustomIndex).empty() &&
              MasterProblem("http://127.0.0.1:5555", master_slots::kCustomIndex).empty(),
          "a TLS or loopback address is fine");
    // What holds a join by code back: the Public list with Master server and relay off, and nothing else.
    using OR = master_slots::OffReason;
    check(RefusalFor(OR::OnlineServicesOff) == EndReason::OnlineServicesOff,
          "an off Public list ends a join by code as OnlineServicesOff");
    check(RefusalFor(OR::None) == EndReason::None, "an on list holds nothing back");
    check(RefusalFor(OR::Empty) == EndReason::None && RefusalFor(OR::Rejected) == EndReason::None,
          "a custom list with no or a bad address is the address check's, not the switch's");

    // The old master's body, told by its exact shape (a proxy's 400 or a longer body is not it).
    auto answer = [](int status, const char* body) {
        http::Response r;
        r.ok = true;
        r.status = status;
        r.body = body;
        return r;
    };
    namespace J = coop::net::jsonu;
    check(J::IsOldMasterLobbyIdRequired(answer(400, "{\"error\":\"lobbyId required\"}")), "the old master's 400");
    check(!J::IsOldMasterLobbyIdRequired(answer(404, "{\"error\":\"lobbyId required\"}")), "the same body on a 404");
    check(!J::IsOldMasterLobbyIdRequired(answer(400, "{\"error\":\"bad code\"}")), "a current master's 400");
    check(!J::IsOldMasterLobbyIdRequired(answer(400, "{\"error\":\"lobbyId required\",\"x\":1}")), "a longer body");
    check(!J::IsOldMasterLobbyIdRequired(answer(400, "lobbyId required")), "a body that is no object");
    check(!J::IsOldMasterLobbyIdRequired(answer(400, "")), "no body");

    // No line a code reaches carries a piece of it. One thread drives and captures: the classifier, then the real
    // LobbyClient::JoinByCode down its refusal path (a cleartext address off this machine, so nothing is sent).
    {
        const std::string forms[] = {"kq7m-x2wd", "KQ7MX2WD", "KQ7M-X2WD"};
        bool classified = false, refusedBeforeSend = false, said = false, leaked = false;
        {
            // The capture holds this thread's lines, so the checks below are made after it ends.
            ue_wrap::log::Capture held;
            const std::optional<std::string> sent = NormaliseForSend(forms[0]);
            classified = sent && *sent == forms[1];
            const lobby::JoinInfo refused =
                lobby::LobbyClient::JoinByCode("http://master.invalid:10443", sent.value_or(std::string()), 1000);
            refusedBeforeSend = !refused.ok && refused.status == 0 && refused.error == "insecure";
            said = held.Holds("refused");
            for (const std::string& form : forms)
                for (size_t i = 0; i + 4 <= form.size(); ++i)
                    if (held.Holds(form.substr(i, 4).c_str())) leaked = true;
        }
        check(classified, "the known code classifies");
        check(refusedBeforeSend, "a cleartext list is refused before a send");
        check(said, "the refusal said so in the log");
        check(!leaked, "no 4-character piece of the code is in a log line");
    }

    passed = pass == total;
    if (passed) UE_LOGI("lobby_code selftest: ALL PASS (%d checks)", total);
    else UE_LOGE("lobby_code selftest: %d/%d checks passed", pass, total);
    return passed;
}

}  // namespace coop::net::lobby_code
