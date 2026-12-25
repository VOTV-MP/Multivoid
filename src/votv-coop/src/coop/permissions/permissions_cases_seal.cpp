// coop/permissions/permissions_cases_seal.cpp -- a server folder's claim (home_seal.h) through the reads of its
// store: a host start's (LoadAtStart), and an edit's and a reload's (ReadForChange).

#include "coop/permissions/home_seal.h"
#include "coop/permissions/permission_files.h"
#include "coop/permissions/permissions_selftest.h"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <fstream>
#include <iterator>
#include <string>
#include <system_error>

namespace coop::permissions {
namespace {

namespace fs = std::filesystem;

constexpr const char* kStaff = R"({"permissions":["staff.use"]})";

std::string Text(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

// A server folder `name` holding the group `staff`, its `home` file holding `home` (null: none).
fs::path Server(const fs::path& scratch, const char* name, const char* home) {
    const fs::path server = scratch / "seal" / name;
    std::error_code ec;
    fs::create_directories(server, ec);
    const std::string staff = kStaff;
    if (!WriteHolderFile(server / "permissions", true, "staff", &staff).ok()) return {};
    if (home) std::ofstream(server / kHomeFile, std::ios::binary) << home;
    return server;
}

struct Outcome {
    bool start;    // the host start read the group
    bool change;   // the read before an edit gave it too
    fs::path aside;
};

Outcome Read(const fs::path& server, const std::string& mine) {
    Model m;
    const LoadReport at = LoadAtStart(server, mine, m);
    std::vector<HolderText> texts;
    LoadReport read;
    const std::vector<std::string> refusal = ReadForChange(server / "permissions", mine, &texts, &read);
    return {ShouldLoad(at) && m.FindGroup("staff") != nullptr, refusal.empty() && texts.size() == 1,
            at.aside};
}

// The store and the seal are what Server put there.
bool Untouched(const fs::path& server, const char* home) {
    return Text(server / "permissions" / "groups" / "staff.json") == kStaff && Text(server / kHomeFile) == home;
}

void OwnCases(CheckSink& sink, const fs::path& scratch) {
    const fs::path mine = Server(scratch, "mine", "bound=pc\n");
    const Outcome own = Read(mine, "pc");
    sink.Check(own.start && own.change && own.aside.empty() && Untouched(mine, "bound=pc\n"),
               "seal: this PC's rights are read");

    const fs::path unmarked = Server(scratch, "unmarked", nullptr);
    const Outcome first = Read(unmarked, "pc");
    sink.Check(first.start && first.change && first.aside.empty() && Untouched(unmarked, "bound=pc\n"),
               "seal: rights in a folder with no seal are read and the folder is marked");

    const fs::path none = Server(scratch, "no-id", "bound=none\n");
    sink.Check(Read(none, "none").start && Untouched(none, "bound=none\n"),
               "seal: a PC with no id reads what was marked with none");
}

void ForeignCases(CheckSink& sink, const fs::path& scratch) {
    const fs::path server = Server(scratch, "foreign", "bound=another\n");
    const Outcome outcome = Read(server, "pc");
    std::error_code ec;
    sink.Check(!outcome.start && !outcome.change && Text(outcome.aside / "groups" / "staff.json") == kStaff &&
                   !fs::exists(server / "permissions", ec) && Text(server / kHomeFile) == "bound=pc\n",
               "seal: another PC's rights are set aside and an empty store starts");
    const std::string staff = kStaff;
    const bool granted = WriteHolderFile(server / "permissions", true, "staff", &staff).ok();
    const Outcome next = Read(server, "pc");
    sink.Check(granted && next.start && next.change && next.aside.empty(),
               "seal: rights made after are this PC's");

    const fs::path edited = Server(scratch, "foreign-edit", "bound=another\n");
    std::vector<HolderText> texts;
    LoadReport read;
    sink.Check(ReadForChange(edited / "permissions", "pc", &texts, &read).empty() && texts.empty() &&
                   !read.aside.empty() && Text(edited / kHomeFile) == "bound=pc\n",
               "seal: another PC's rights are set aside before an edit too");

    const fs::path bare = scratch / "seal" / "bare";
    fs::create_directories(bare, ec);
    std::ofstream(bare / kHomeFile, std::ios::binary) << "bound=another\n";
    Model m;
    const LoadReport at = LoadAtStart(bare, "pc", m);
    sink.Check(ShouldLoad(at) && at.aside.empty() && Text(bare / kHomeFile) == "bound=pc\n",
               "seal: a folder of another PC with no rights is marked and nothing moves");
}

void RefusedCases(CheckSink& sink, const fs::path& scratch) {
    // A file held open in the store: its folder cannot be renamed.
    const fs::path held = Server(scratch, "rename-refused", "bound=another\n");
    const HANDLE file = ::CreateFileW((held / "permissions" / "groups" / "staff.json").c_str(), GENERIC_READ, 0,
                                      nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    const Outcome refused = Read(held, "pc");
    std::vector<HolderText> texts;
    LoadReport read;
    const std::vector<std::string> refusal = ReadForChange(held / "permissions", "pc", &texts, &read);
    if (file != INVALID_HANDLE_VALUE) ::CloseHandle(file);
    sink.Check(file != INVALID_HANDLE_VALUE && !refused.start && !refused.change && refusal.size() == 1 &&
                   refusal[0] == kSealFailedRefusal && texts.empty() && Untouched(held, "bound=another\n"),
               "seal: rights that cannot be set aside are not read and take no change");

    // A seal that cannot be replaced: another PC's rights are gone from the store, the empty store gives the
    // defaults, and no change is written into a folder that does not carry this PC's mark.
    const fs::path stuck = Server(scratch, "write-refused", "bound=another\n");
    const fs::perms writing = fs::perms::owner_write | fs::perms::group_write | fs::perms::others_write;
    std::error_code ec;
    fs::permissions(stuck / kHomeFile, writing, fs::perm_options::remove, ec);
    Model m;
    const LoadReport at = LoadAtStart(stuck, "pc", m);
    LoadReport change;
    const std::vector<std::string> unmarked = ReadForChange(stuck / "permissions", "pc", &texts, &change);
    fs::permissions(stuck / kHomeFile, writing, fs::perm_options::add, ec);
    sink.Check(ShouldLoad(at) && !at.unmarked.empty() && !m.FindGroup("staff") && unmarked.size() == 1 &&
                   unmarked[0] == kSealFailedRefusal && Text(stuck / kHomeFile) == "bound=another\n",
               "seal: an empty store that cannot be marked gives the defaults and takes no change");

    // Seals that cannot be compared: nothing moves and nothing is read, and the answers say which file.
    const fs::path noId = Server(scratch, "no-id-other", "bound=pc\n");
    const Outcome noIdRead = Read(noId, "none");
    const fs::path garbled = Server(scratch, "garbled", "x\n");
    const Outcome garbledRead = Read(garbled, "pc");
    Model unread;
    const LoadReport start = LoadAtStart(garbled, "pc", unread);
    LoadReport edit;
    const std::vector<std::string> named = ReadForChange(garbled / "permissions", "pc", &texts, &edit);
    sink.Check(!noIdRead.start && !noIdRead.change && Untouched(noId, "bound=pc\n") && !garbledRead.start &&
                   !garbledRead.change && Untouched(garbled, "x\n") && start.unjudged && named.size() == 1 &&
                   named[0] == kSealUnjudgedRefusal,
               "seal: a seal that cannot be compared leaves the rights and reads none");
}

}  // namespace

void RunSealCases(CheckSink& sink, const std::filesystem::path& scratch) {
    if (scratch.empty()) return;
    OwnCases(sink, scratch);
    ForeignCases(sink, scratch);
    RefusedCases(sink, scratch);
}

}  // namespace coop::permissions
