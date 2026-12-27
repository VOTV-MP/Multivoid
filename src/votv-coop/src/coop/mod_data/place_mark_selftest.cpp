// coop/mod_data/place_mark_selftest.cpp -- the mark's text and the three locks against each other, on scratch
// folders. Windows holds share modes between two handles of one process as between two processes.

#include "selftest_checks.h"

#include "coop/atomic_file/scratch_tree.h"
#include "coop/mod_data/place_mark.h"

namespace coop::data_place::selftest {
namespace {

namespace fs = std::filesystem;
namespace pm = coop::place_mark;

std::string Bytes(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

void Words(Checks& check) {
    bool round = true;
    for (const pm::Says says : {pm::Says::Here, pm::Says::Moved, pm::Says::Taking}) {
        const pm::Mark mark{says, says == pm::Says::Here ? L"" : L"D:\\Мои файлы\\a b"};
        const pm::Mark back = pm::Parse(pm::Text(mark));
        round = round && back.says == mark.says && back.folder == mark.folder;
    }
    check(round, "a mark does not read back as it was written");
    bool nothing = true;
    for (const char* text : {"", "junk\n", "place=\n", "place=moved to=\n", "place=elsewhere\n", "place=moved to=\xff\n"})
        nothing = nothing && pm::Parse(text).says == pm::Says::Nothing;
    check(nothing && pm::Parse("x\r\nplace=here\r\nplace=moved to=C:\\x\r\n").says == pm::Says::Here,
          "a text that does not parse reads as a mark, or the first line of ours does not decide");
}

void Locks(Checks& check, const fs::path& scratch) {
    const std::wstring folder = (scratch / L"locked").native();
    std::error_code ec;
    fs::create_directories(folder, ec);
    pm::Lock a, b, c;
    check(a.Take(folder, pm::Hold::Own, false) == pm::Got::Absent &&
              a.Take((scratch / L"nowhere").native(), pm::Hold::Own, true) == pm::Got::Absent &&
              !fs::exists(scratch / L"nowhere", ec),
          "an absent mark, or a mark in an absent folder, is not said to be absent");
    check(a.Take(folder, pm::Hold::Own, true) == pm::Got::Held && b.Take(folder, pm::Hold::Own, true) == pm::Got::Sharing &&
              b.Take(folder, pm::Hold::Beside, false) == pm::Got::Held &&
              c.Take(folder, pm::Hold::Beside, false) == pm::Got::Held,
          "Own is not one at a time with others beside it");
    a.Release();
    check(a.Take(folder, pm::Hold::Own, false) == pm::Got::Held, "Own is not to be had beside those who read");
    check(c.Take(folder, pm::Hold::Alone, false) == pm::Got::Sharing, "Alone is had while others stand on the folder");
    a.Release();
    check(c.Take(folder, pm::Hold::Alone, false) == pm::Got::Sharing, "Alone is had while one game stands beside");
    b.Release();
    check(c.Take(folder, pm::Hold::Alone, false) == pm::Got::Held &&
              a.Take(folder, pm::Hold::Own, true) == pm::Got::Sharing &&
              b.Take(folder, pm::Hold::Beside, false) == pm::Got::Sharing &&
              pm::StandOn(a, folder, true) == pm::Stand::Busy,
          "a folder held alone is not busy to every other game");
    pm::Mark seen;
    const bool hidden = !pm::Peek(folder, seen);
    c.Release();
    check(hidden && pm::Peek(folder, seen) && seen.says == pm::Says::Nothing, "a released mark does not read");

    check(pm::StandOn(a, folder, false) == pm::Stand::Held && a.How() == pm::Hold::Own &&
              pm::StandOn(b, folder, false) == pm::Stand::Held && b.How() == pm::Hold::Beside,
          "the first game does not own the mark, or the second does not stand beside");
    const pm::Mark moved{pm::Says::Moved, L"D:\\a long folder name to be cut away"};
    const pm::Mark here{pm::Says::Here, L""};
    pm::Mark got;
    const bool longer = a.Write(moved) && b.Read(got) && got.folder == moved.folder;
    check(longer && a.Write(here) && pm::Peek(folder, got) && got.says == pm::Says::Here &&
              Bytes(fs::path(pm::PathIn(folder))) == pm::Text(here) && !b.Write(moved),
          "a held mark is not rewritten whole through its handle, or one beside writes it");
    a.Release();
    b.Release();

    const std::wstring mark = pm::PathIn(folder);
    ::SetFileAttributesW(mark.c_str(), FILE_ATTRIBUTE_READONLY);
    const bool readOnly = pm::StandOn(a, folder, false) == pm::Stand::Held && a.How() == pm::Hold::Beside;
    a.Release();
    ::SetFileAttributesW(mark.c_str(), FILE_ATTRIBUTE_NORMAL);
    check(readOnly && pm::StandOn(a, (scratch / L"nowhere").native(), false) == pm::Stand::Without,
          "a mark that cannot be written or opened does not go on without a change's claim");
}

// A mark that is a second name of another file leads there: a write would overwrite that file.
void Linked(Checks& check, const fs::path& scratch) {
    const fs::path folder = scratch / L"linked", victim = scratch / L"victim";
    std::error_code ec;
    fs::create_directories(folder, ec);
    coop::atomic_file::scratch::Put(victim, "another file of this account");
    const std::wstring mark = pm::PathIn(folder.native());
    const bool made = ::CreateHardLinkW(mark.c_str(), victim.c_str(), nullptr) != 0;
    pm::Lock own, alone;
    const bool refused = own.Take(folder.native(), pm::Hold::Own, true) == pm::Got::Refused &&
                         alone.Take(folder.native(), pm::Hold::Alone, true) == pm::Got::Refused;
    own.Write(pm::Mark{pm::Says::Here, {}}, false);
    check(!made || (refused && Bytes(victim) == "another file of this account"),
          "a mark that is a hard link is held, and written through");
}

}  // namespace

void RunMarkCases(Checks& check, const fs::path& scratch) {
    Words(check);
    Locks(check, scratch);
    Linked(check, scratch);
}

}  // namespace coop::data_place::selftest
