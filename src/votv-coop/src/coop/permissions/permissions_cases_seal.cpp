// coop/permissions/permissions_cases_seal.cpp -- a server folder's seal through the three reads of its
// store: a host start's (LoadAtStart), and an edit's and a reload's (ReadForChange).

#include "coop/permissions/permission_files.h"
#include "coop/permissions/permissions_selftest.h"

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

struct Outcome {
    bool sealedOut;  // the three reads each refused it and left its files and its seal as they were
    bool loaded;     // the three reads each gave the group
};

// A server folder `name` holding one group, its seal as `made` says (null: none), read by `rule`.
Outcome ReadThrice(const fs::path& scratch, const char* name, const char* made, const home_seal::Rule& rule) {
    const fs::path server = scratch / "seal" / name;
    const fs::path store = server / "permissions";
    std::error_code ec;
    fs::create_directories(server, ec);
    if (!WriteHolderFile(store, true, "staff", nullptr).ok()) return {};
    const std::string staff = kStaff;
    if (!WriteHolderFile(store, true, "staff", &staff).ok()) return {};
    if (made && !home_seal::Write(server, made)) return {};
    const std::string before = Text(server / home_seal::kFile);

    Model start;
    bool sealFailed = true;
    const LoadReport at = LoadAtStart(server, rule, start, &sealFailed);
    std::vector<HolderText> texts;
    LoadReport read;
    const std::vector<std::string> change = ReadForChange(store, rule, &texts, &read);
    const bool untouched =
        Text(store / "groups" / "staff.json") == staff && Text(server / home_seal::kFile) == before && !sealFailed;

    const bool refused = at.sealedOut && !ShouldLoad(at) && !start.FindGroup("staff") && texts.empty() &&
                         change.size() == 1 && change[0] == (rule.oldCopy ? kOldCopyRefusal : kSealedRefusal);
    const bool given = !at.sealedOut && ShouldLoad(at) && start.FindGroup("staff") && texts.size() == 1 &&
                       change.empty();
    return {refused && untouched, given && untouched};
}

// A store sealed out, then emptied while the session runs: the read before the next edit seals the folder, and
// what is written after it is read by that session and by the next start.
void EmptiedCase(CheckSink& sink, const fs::path& scratch, const home_seal::Rule& judged) {
    const fs::path server = scratch / "seal" / "emptied";
    const fs::path store = server / "permissions";
    std::error_code ec;
    fs::create_directories(server, ec);
    const std::string staff = kStaff;
    Model before;
    bool sealFailed = true;
    const bool shut = WriteHolderFile(store, true, "staff", &staff).ok() && home_seal::Write(server, "another") &&
                      LoadAtStart(server, judged, before, &sealFailed).sealedOut &&
                      WriteHolderFile(store, true, "staff", nullptr).ok();
    std::vector<HolderText> texts;
    LoadReport read;
    // A seal that cannot be replaced: nothing may be written under it.
    const fs::path seal = server / home_seal::kFile;
    const fs::perms writing = fs::perms::owner_write | fs::perms::group_write | fs::perms::others_write;
    fs::permissions(seal, writing, fs::perm_options::remove, ec);
    const std::vector<std::string> held = ReadForChange(store, judged, &texts, &read);
    fs::permissions(seal, writing, fs::perm_options::add, ec);
    sink.Check(shut && held.size() == 1 && held[0] == kSealFailedRefusal &&
                   home_seal::Read(server, "pc") == home_seal::Seal::Foreign,
               "seal: an emptied store whose seal cannot be written takes no change");

    const std::vector<std::string> reload = ReadForChange(store, judged, &texts, &read);
    const bool sealed = reload.empty() && texts.empty() && home_seal::Read(server, "pc") == home_seal::Seal::Own;
    const bool granted = WriteHolderFile(store, true, "staff", &staff).ok();
    const std::vector<std::string> second = ReadForChange(store, judged, &texts, &read);
    Model next;
    const LoadReport at = LoadAtStart(server, judged, next, &sealFailed);
    sink.Check(sealed && granted && second.empty() && texts.size() == 1 && !at.sealedOut && next.FindGroup("staff"),
               "seal: rights made after a sealed out store was emptied are this PC's, then and at the next start");
}

// An old copy whose store holds nothing: it is in no one's way, and it still takes no change.
void OldEmptyCase(CheckSink& sink, const fs::path& scratch) {
    const home_seal::Rule old{false, true, "pc"};
    const fs::path server = scratch / "seal" / "old-empty";
    const fs::path store = server / "permissions";
    std::error_code ec;
    fs::create_directories(server, ec);
    Model m;
    bool sealFailed = true;
    const LoadReport at = LoadAtStart(server, old, m, &sealFailed);
    std::vector<HolderText> texts;
    LoadReport read;
    const std::vector<std::string> change = ReadForChange(store, old, &texts, &read);
    sink.Check(!at.sealedOut && ShouldLoad(at) && !sealFailed && change.size() == 1 && change[0] == kOldCopyRefusal &&
                   fs::is_empty(server, ec) && !ec,
               "seal: an old copy with an empty store takes no change and nothing is written into it");
}

}  // namespace

void RunSealCases(CheckSink& sink, const std::filesystem::path& scratch) {
    if (scratch.empty()) return;
    const home_seal::Rule judged{true, false, "pc"};
    sink.Check(ReadThrice(scratch, "mine", "pc", judged).loaded, "seal: this PC's rights are read");
    sink.Check(ReadThrice(scratch, "foreign", "another", judged).sealedOut,
               "seal: another PC's rights are sealed out of the start, an edit and a reload");
    sink.Check(ReadThrice(scratch, "missing", nullptr, judged).sealedOut,
               "seal: rights in a folder with no seal are sealed out");
    const home_seal::Rule noId{true, false, "none"};
    sink.Check(ReadThrice(scratch, "none", "none", noId).loaded && ReadThrice(scratch, "none-pc", "pc", noId).sealedOut,
               "seal: a PC with no id trusts only a seal made with none");
    sink.Check(ReadThrice(scratch, "old-copy", "pc", {false, true, "pc"}).sealedOut,
               "seal: an old copy is sealed out whatever its seal says");
    sink.Check(ReadThrice(scratch, "unjudged", "another", {false, false, "pc"}).loaded,
               "seal: rights in the mod's own folder are not judged");
    EmptiedCase(sink, scratch, judged);
    OldEmptyCase(sink, scratch);
    sink.Check(home_seal::Read(scratch / "seal" / "foreign", "pc") == home_seal::Seal::Foreign &&
                   home_seal::Read(scratch / "seal" / "missing", "pc") == home_seal::Seal::Missing &&
                   home_seal::Read(scratch / "seal" / "foreign", "none") == home_seal::Seal::Unknown &&
                   home_seal::Read(scratch / "seal" / "none", "pc") == home_seal::Seal::Unknown,
               "seal: another PC is named only where both ids were read");

    sink.Check(AsksForSeal(scratch / "seal" / "foreign", judged) && !AsksForSeal(scratch / "seal" / "mine", judged) &&
                   !AsksForSeal(scratch / "seal" / "old-copy", {false, true, "pc"}),
               "seal: the question is owed for sealed out rights, and not for an old copy");

    const std::filesystem::path empty = scratch / "seal" / "empty";
    std::error_code ec;
    std::filesystem::create_directories(empty, ec);
    Model m;
    bool sealFailed = true;
    const LoadReport first = LoadAtStart(empty, judged, m, &sealFailed);
    sink.Check(!first.sealedOut && first.empty && ShouldLoad(first) && !sealFailed &&
                   home_seal::Read(empty, "pc") == home_seal::Seal::Own,
               "seal: a host start seals an empty store's folder and asks nothing");
}

}  // namespace coop::permissions
