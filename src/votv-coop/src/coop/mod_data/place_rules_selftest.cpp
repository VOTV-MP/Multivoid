// coop/mod_data/place_rules_selftest.cpp -- every refusal of a chosen folder, on a game, a manager's profile
// and a package made up inside the scratch folder; and the binding hash on a known answer.

#include "selftest_checks.h"

#include "coop/atomic_file/scratch_tree.h"
#include "coop/mod_data/place_rules.h"
#include "coop/mod_data/this_pc.h"
#include "ue_wrap/core/log.h"

#include <string>

namespace coop::data_place::selftest {
namespace {

namespace fs = std::filesystem;
namespace pr = coop::place_rules;
namespace scratch_tree = coop::atomic_file::scratch;

void Forms(Checks& check) {
    bool notAPath = true, network = true;
    for (const wchar_t* p : {L"", L"relative\\x", L"C:", L"C:x", L"\\x", L"C:\\a|b", L"C:\\a:b", L"/home/pat"})
        notAPath = notAPath && pr::CheckForm(p) == pr::Refusal::NotAPath;
    check(notAPath, "a word that is no `X:\\` path is refused as not a path");
    for (const wchar_t* p : {L"\\\\server\\share\\x", L"//server/share", L"\\\\?\\C:\\x"})
        network = network && pr::CheckForm(p) == pr::Refusal::Network;
    check(network, "a `\\\\` form is refused as a network path");
    check(pr::CheckForm(L"C:\\x") == pr::Refusal::None && pr::CheckForm(L"c:/x/y") == pr::Refusal::None &&
              pr::CheckForm(L"Q:\\gone\\for now") == pr::Refusal::None,
          "a stored value is asked its form only: a folder that is not there passes");
    check(!pr::Check(L"relative", pr::Surroundings{}).noAccessLists &&
              pr::Check(L"relative", pr::Surroundings{}).refusal == pr::Refusal::NotAPath &&
              pr::Check(L"\\\\server\\share", pr::Surroundings{}).refusal == pr::Refusal::Network,
          "a named folder is refused for its form first");
}

void Disk(Checks& check, const fs::path& scratch) {
    pr::Surroundings at;
    at.game = (scratch / L"game").native();
    at.profile = (scratch / L"profile").native();
    at.package = (scratch / L"package").native();
    at.saves = (scratch / L"saves").native();
    at.longest = 32000;  // the scratch folder itself may be long; the bound has its own case
    std::error_code ec;
    for (const wchar_t* d : {L"game", L"profile", L"package", L"saves", L"ok", L"Two Words"})
        fs::create_directories(scratch / d, ec);
    scratch_tree::Put(scratch / L"a-file", "x");

    const auto refused = [&](const fs::path& p) { return pr::Check(p.native(), at).refusal; };
    check(refused(scratch / L"ok") == pr::Refusal::None, "a folder that takes a write is allowed");
    const fs::path made = scratch / L"new" / L"deeper";
    check(refused(made) == pr::Refusal::None && !fs::exists(scratch / L"new", ec) &&
              scratch_tree::Tree(scratch / L"ok").empty(),
          "a folder that is not there yet is allowed, and the test leaves nothing behind");
    wchar_t letter = 0;
    for (wchar_t c = L'Z'; c >= L'D' && !letter; --c) {
        const std::wstring root = {c, L':', L'\\'};
        if (::GetDriveTypeW(root.c_str()) == DRIVE_NO_ROOT_DIR) letter = c;
    }
    check(letter == 0 || pr::Check(std::wstring{letter, L':', L'\\', L'x'}, at).refusal == pr::Refusal::NoDrive,
          "a letter with no drive is refused");
    check(refused(scratch / L"game") == pr::Refusal::InsideGame &&
              refused(scratch / L"GAME" / L"x") == pr::Refusal::InsideGame &&
              refused(scratch / L"gamex") == pr::Refusal::None,
          "the game's folder and what lies in it are refused, a neighbour of its name is not");
    check(refused(scratch / L"profile" / L"x") == pr::Refusal::InsideManager &&
              refused(scratch / L"package") == pr::Refusal::InsideManager,
          "a manager's profile and the package folder are refused");
    check(refused(scratch / L"saves") == pr::Refusal::SavesFolder &&
              refused(scratch / L"SAVES") == pr::Refusal::SavesFolder && refused(scratch / L"saves" / L"mine") == pr::Refusal::None,
          "the game's saves folder itself is taken, or a folder inside it is not");
    pr::Surroundings tight = at;
    const fs::path ok = scratch / L"ok";
    tight.longest = ok.native().size();
    const bool fits = pr::Check(ok.native(), tight).refusal == pr::Refusal::None;
    tight.longest -= 1;
    check(fits && pr::Check(ok.native(), tight).refusal == pr::Refusal::TooLong && pr::kLongestPath == 110 &&
              pr::Surroundings{}.longest == pr::kLongestPath,
          "a folder over the bound of 110 characters is refused, one at it is not");
    check(refused(scratch / L"a-file") == pr::Refusal::NotWritable &&
              refused(scratch / L"a-file" / L"x") == pr::Refusal::NotWritable,
          "a file, and a folder under one, take no write");

    const std::wstring plain = (scratch / L"Two Words").native();
    std::wstring other = plain + L"\\.\\";
    ::CharUpperBuffW(other.data(), static_cast<DWORD>(other.size()));
    for (wchar_t& c : other)
        if (c == L'\\') c = L'/';
    wchar_t shortName[MAX_PATH] = {};
    const DWORD n = ::GetShortPathNameW(plain.c_str(), shortName, MAX_PATH);
    check(!pr::Canonical(plain).empty() && pr::Canonical(plain) == pr::Canonical(other) &&
              (n == 0 || n >= MAX_PATH || pr::Canonical(shortName) == pr::Canonical(plain)) &&
              pr::Canonical(plain + L"\\not yet") == pr::Canonical(other + L"NOT YET"),
          "two spellings of one folder have one form");
    check(pr::Within(pr::Canonical(plain + L"\\x"), pr::Canonical(plain)) &&
              !pr::Within(pr::Canonical(plain + L"x"), pr::Canonical(plain)) && !pr::Within(L"", L""),
          "a folder lies within another only at a name's end");
}

// A text from a file may name a server or a device: it must not be asked of the disk, whoever reads it. A
// device's path stands for them here, so that a failing run asks no network either.
void NoDisk(Checks& check) {
    const uint64_t before = pr::LongNameAsks();
    const std::wstring a = pr::Canonical(L"\\\\?\\multivoid-selftest\\x"), b = pr::Canonical(L"//./multivoid-selftest/x");
    check(!a.empty() && !b.empty() && pr::LongNameAsks() == before,
          "a path that is not on a drive letter is asked of the disk");
}

// A report replaces what a line marks: a folder of the player's choosing is marked, the mod's own is not.
void Marked(Checks& check) {
    const auto marked = [](const std::wstring& path) {
        return pr::ForLog(path).rfind(ue_wrap::log::kTextOpen, 0) == 0;
    };
    check(marked(L"Q:\\someone's own") && !marked(pr::Here().package + L"\\x") && pr::ForLog(L"") == "(none)",
          "a chosen folder goes into the log unmarked, or the mod's own is marked");
}

void Hash(Checks& check) {
    // The known answer of coop/net's identity binding: sha256 of the tag, a newline and "abc".
    const std::string abc = "65007aa6fa75a9b6d93789c5c7a6c16c7bc1dc5aa0c87538083aa6435c515b0d";
    const char* const tag = "multivoid-identity-binding-v1";
    check(coop::this_pc::Binding(tag, "abc") == abc && coop::this_pc::Binding(tag, "ABC") == abc,
          "the binding of \"abc\" under the identity's tag is not the vector");
    check(coop::this_pc::Binding(tag, "") == "none" && coop::this_pc::Binding("another-tag", "abc") != abc,
          "an unreadable id does not bind `none`, or two tags bind the same");
}

}  // namespace

void RunRuleCases(Checks& check, const fs::path& scratch) {
    Hash(check);
    Forms(check);
    NoDisk(check);
    Marked(check);
    Disk(check, scratch);
}

}  // namespace coop::data_place::selftest
