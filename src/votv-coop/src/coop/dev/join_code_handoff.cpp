// coop/dev/join_code_handoff.cpp -- see coop/dev/join_code_handoff.h.

#include "coop/dev/join_code_handoff.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/end_reason.h"
#include "coop/net/lobby_code.h"
#include "coop/session/rig_verdict.h"
#include "coop/session/session_manager.h"
#include "coop/text/utf8_codec.h"
#include "ue_wrap/core/log.h"

#include <windows.h>

#include <cstddef>
#include <cstring>
#include <fstream>
#include <iterator>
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

// A temp file beside the target, then a rename over it: a reader sees the old file or the new one, never half of one.
bool WriteAtomically(const std::string& path, const std::string& content) {
    const std::wstring target = coop::text::FromUtf8Lossy(path.c_str());
    const std::wstring temp = target + L".tmp";
    {
        std::ofstream f(temp, std::ios::binary | std::ios::trunc);
        if (!f) return false;
        f.write(content.data(), static_cast<std::streamsize>(content.size()));
        if (!f) return false;
    }
    return ::MoveFileExW(temp.c_str(), target.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
}

std::optional<std::string> ReadSmallFile(const std::string& path) {
    std::ifstream f(coop::text::FromUtf8Lossy(path.c_str()), std::ios::binary);
    if (!f) return std::nullopt;
    std::string text((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    if (text.size() > kMaxFileBytes) return std::nullopt;
    return text;
}

bool IsClient() {
    return !coop::config::ResolveString(::coop::config_registry::rows::join_code_file).empty();
}

}  // namespace

void OnHostCode(const std::string& code) {
    const std::string path = coop::config::ResolveString(::coop::config_registry::rows::join_code_handoff);
    if (path.empty()) return;
    const bool red = coop::config::ResolveEnum(::coop::config_registry::rows::join_code_handoff_red) == "wrong";
    const std::optional<std::string> content = ContentFor(path, red, code);
    if (!content) {
        UE_LOGW("join-code handoff: the master gave no usable code, nothing written");
        return;
    }
    if (!WriteAtomically(path, *content)) {
        UE_LOGW("join-code handoff: could not write the hand-off file");
        return;
    }
    UE_LOGI("join-code handoff: wrote the %s code to the hand-off file", red ? "WRONG (red arm)" : "held");
}

bool DialFromFile() {
    const std::string path = coop::config::ResolveString(::coop::config_registry::rows::join_code_file);
    if (path.empty()) return false;
    const std::optional<std::string> text = ReadSmallFile(path);
    if (!text) {
        V::Say(kTag, V::Outcome::Invalid, "the hand-off file is missing or too large");
        return true;
    }
    const std::optional<std::string> sendable = LC::NormaliseForSend(*text);
    if (!sendable) {
        V::Say(kTag, V::Outcome::Invalid, "the hand-off file holds no code");
        return true;
    }
    coop::net::Refusal refused;
    if (!coop::session_manager::JoinByCode(*sendable, std::string(), &refused))
        V::Say(kTag, V::Outcome::Invalid, "the session door refused before it started (code %d)", static_cast<int>(refused.code));
    return true;
}

void OnMilestone(const char* milestone) {
    if (!milestone || std::strcmp(milestone, "joined") != 0 || !IsClient()) return;
    if (coop::session_manager::CurrentJoinAttempt().route != coop::session_manager::JoinRoute::CodeScreen) return;
    V::Say(kTag, V::Outcome::Pass, "joined by code");
}

void OnRefused(const char* reasonId) {
    if (!IsClient()) return;
    V::Say(kTag, V::Outcome::Fail, "%s", reasonId ? reasonId : "refused");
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
    passed = pass == total;
    if (passed) UE_LOGI("join_code_handoff selftest: ALL PASS (%d checks)", total);
    else UE_LOGE("join_code_handoff selftest: %d/%d checks passed", pass, total);
    return passed;
}

}  // namespace coop::dev::join_code_handoff
