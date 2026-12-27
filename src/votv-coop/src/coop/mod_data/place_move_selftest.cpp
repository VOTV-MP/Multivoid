// coop/mod_data/place_move_selftest.cpp -- what a change takes and leaves: the group, another account's key, a
// key that will not open, a junction, and the access list a copied key is born with.

#include "selftest_world.h"

#include "coop/atomic_file/atomic_file.h"
#include "coop/atomic_file/private_acl.h"
#include "coop/atomic_file/scratch_tree.h"
#include "coop/mod_data/this_pc.h"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <aclapi.h>
#include <winioctl.h>

#include <cstring>
#include <vector>

namespace coop::data_place::selftest {
namespace {

namespace fs = std::filesystem;
namespace rec = coop::place_record;
namespace scratch_tree = coop::atomic_file::scratch;

// A directory junction needs no privilege, unlike a symbolic link.
bool Junction(const std::wstring& at, const std::wstring& to) {
    if (!::CreateDirectoryW(at.c_str(), nullptr)) return false;
    const HANDLE h = ::CreateFileW(at.c_str(), GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
                                   FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    const std::wstring target = L"\\??\\" + to;
    const WORD bytes = static_cast<WORD>(target.size() * sizeof(wchar_t));
    // The mount point form of REPARSE_DATA_BUFFER: tag, length, reserved, then the two names' offsets.
    std::vector<uint8_t> data(16 + bytes + 2 * sizeof(wchar_t), 0);
    const DWORD tag = IO_REPARSE_TAG_MOUNT_POINT;
    const WORD length = static_cast<WORD>(data.size() - 8);
    const WORD printAt = static_cast<WORD>(bytes + sizeof(wchar_t));
    std::memcpy(data.data(), &tag, 4);
    std::memcpy(data.data() + 4, &length, 2);
    std::memcpy(data.data() + 10, &bytes, 2);    // substitute name length (its offset is 0)
    std::memcpy(data.data() + 12, &printAt, 2);  // print name offset (its length is 0)
    std::memcpy(data.data() + 16, target.data(), bytes);
    DWORD got = 0;
    const bool ok = ::DeviceIoControl(h, FSCTL_SET_REPARSE_POINT, data.data(), static_cast<DWORD>(data.size()), nullptr,
                                      0, &got, nullptr) != 0;
    ::CloseHandle(h);
    return ok;
}

// Whether the file's access list is protected from its folder and holds two entries.
bool Private(const std::wstring& file) {
    PACL dacl = nullptr;
    PSECURITY_DESCRIPTOR sd = nullptr;
    if (::GetNamedSecurityInfoW(file.c_str(), SE_FILE_OBJECT, DACL_SECURITY_INFORMATION, nullptr, nullptr, &dacl, nullptr,
                                &sd) != ERROR_SUCCESS)
        return false;
    SECURITY_DESCRIPTOR_CONTROL control = 0;
    DWORD revision = 0;
    const bool ok = dacl && ::GetSecurityDescriptorControl(sd, &control, &revision) && (control & SE_DACL_PROTECTED) &&
                    dacl->AceCount == 2;
    ::LocalFree(sd);
    return ok;
}

void Group(Checks& check, const World& w) {
    w.Clear();
    Seed(w.mod, "mine");
    SeedOthers(w.mod);
    Order(w.Of(), w.chosen, rec::How::Bring);
    const State state = Start(w.Of()).state;
    const auto mod = Live(w.mod), chosen = Live(w.chosen);
    bool stayed = true;
    for (const wchar_t* rel : {L"skins\\built\\cache.bin", L"unknown.dat", L"multivoid.ini.tmp"})
        stayed = stayed && mod.count(rel) == 1 && chosen.count(rel) == 0;
    check(state.personal == w.chosen && Complete(w.chosen) && stayed && mod.count(L"multivoid.ini") == 0,
          "a `bring` takes what is not the player's, or leaves a file of his in place");
    if (coop::atomic_file::VolumeKeepsAcls(w.root))
        check(Private(w.chosen + L"\\multivoid_identity.key"), "a copied key is not under the private list");
}

void Keys(Checks& check, const World& w) {
    w.Clear();
    Seed(w.mod, "mine");
    const std::wstring theirs = w.chosen + L"\\multivoid_identity.key";
    scratch_tree::Put(theirs, "another account's key");
    Env env = w.Of();
    env.anothers = [&](const std::wstring& path) { return ::_wcsicmp(path.c_str(), theirs.c_str()) == 0; };
    Order(env, w.chosen, rec::How::Bring);
    const State state = Start(env).state;
    const std::wstring account = coop::this_pc::AccountKeyFileName(w.user.data(), w.user.size());
    const auto chosen = Live(w.chosen);
    const auto holds = [&](const std::wstring& name, const char* bytes) {
        const auto it = chosen.find(name);
        return it != chosen.end() && it->second == bytes;
    };
    check(state.personal == w.chosen && !account.empty() && holds(L"multivoid_identity.key", "another account's key") &&
              holds(account, "mine:multivoid_identity.key") &&
              coop::place_move::LookAt(w.chosen, w.user, env.anothers).key,
          "another account's key at the target is replaced, or ours does not arrive under our account's name");

    if (!coop::atomic_file::VolumeKeepsAcls(w.root)) return;
    w.Clear();
    Seed(w.mod, "mine");
    Order(w.Of(), w.chosen, rec::How::Bring);
    const std::wstring own = w.mod + L"\\multivoid_identity.key";
    const bool shut = Shut(own, true);
    const State refused = Start(w.Of()).state;
    Shut(own, false);
    check(shut && refused.changeFailed && refused.failedPath == own && refused.personal == w.mod && Complete(w.mod) &&
              Live(w.chosen).empty(),
          "our own key that will not open does not stop the change");
}

// A temporary someone made before the write keeps the list it has: the key must be born in a new file.
void Planted(Checks& check, const World& w) {
    if (!coop::atomic_file::VolumeKeepsAcls(w.root)) return;
    w.Clear();
    Seed(w.mod, "mine");
    const std::wstring key = w.chosen + L"\\multivoid_identity.key";
    scratch_tree::Put(key + L"." + std::to_wstring(::GetCurrentProcessId()) + L".tmp", "planted");
    Order(w.Of(), w.chosen, rec::How::Bring);
    const State state = Start(w.Of()).state;
    check(state.personal == w.chosen && Private(key), "a key written through a planted temporary keeps its list");
}

void ReadBack(Checks& check, const World& w) {
    w.Clear();
    Seed(w.mod, "mine");
    Order(w.Of(), w.chosen, rec::How::Bring);
    Env env = w.Of();
    env.spoilCopy = 2;
    const State state = Start(env).state;
    std::error_code ec;
    check(state.changeFailed && state.personal == w.mod && Complete(w.mod) && !fs::exists(w.chosen, ec),
          "a copy that does not read back stays in the new place");
}

// A death after the old folder was marked, then one of its files does not open: it still holds the player's.
void Unreadable(Checks& check, const World& w) {
    if (!coop::atomic_file::VolumeKeepsAcls(w.root)) return;
    bool cut = false;
    for (int k = 1; k < 8 && !cut; ++k) {
        w.Clear();
        Seed(w.mod, "mine");
        Order(w.Of(), w.chosen, rec::How::Bring);
        Env dies = w.Of();
        dies.stopAfter = k;
        Start(dies);
        cut = MarkOf(w.mod) == coop::place_mark::Says::Moved;
    }
    const std::wstring shut = w.mod + L"\\content_servers.txt";
    const bool closed = Shut(shut, true);
    const State rerun = Start(w.Of()).state;
    Shut(shut, false);
    const State next = Start(w.Of()).state;
    check(cut && closed && rerun.personal == w.mod && rerun.changeFailed && next.personal == w.mod &&
              next.trouble == Trouble::None && Complete(w.mod),
          "one file that does not open in a cut `bring` costs the player his folder");
}

// The new place inside a tree of the old one, or the old inside the new: the old files' way out would take the
// new ones along.
void Nested(Checks& check, const World& w) {
    w.Clear();
    Seed(w.mod, "mine");
    const std::wstring inside = w.mod + L"\\coop_players\\mine";
    const Answer ordered = Order(w.Of(), inside, rec::How::Bring);
    check(!ordered.taken && ordered.refusal == coop::place_rules::Refusal::InsideFiles,
          "a folder inside the trees of the files it is to hold is taken by an order");
    // A record that holds such a `use` anyway: it would move the used folder's own files aside.
    w.Clear();
    Seed(w.mod, "mine");
    Seed(inside, "theirs");
    const auto theirs = Live(inside);
    coop::place_record::Row row;
    row.personalChange = coop::place_record::Change{inside, rec::How::Use, true};
    PutRow(w.Of(), row);
    const State state = Start(w.Of()).state;
    check(state.changeFailed && state.personal == w.mod && Live(inside) == theirs,
          "a `use` of a folder in the old folder's own trees runs");

    // The other way round: the folder that would take the files holds them in its trees.
    w.Clear();
    const std::wstring under = w.third + L"\\coop_players\\mine";
    Seed(under, "mine");
    coop::place_record::Row deep;
    deep.personal = under;
    PutRow(w.Of(), deep);
    SetMark(under, coop::place_mark::Says::Here);
    const Answer around = Order(w.Of(), w.third, rec::How::Bring);
    check(!around.taken && around.refusal == coop::place_rules::Refusal::InsideFiles,
          "a folder around the files it is to hold is taken by an order");
}

void Links(Checks& check, const World& w) {
    w.Clear();
    Seed(w.mod, "mine");
    Seed(w.third, "elsewhere");
    const std::wstring link = w.mod + L"\\coop_players\\link";
    const bool made = Junction(link, w.third);
    Order(w.Of(), w.chosen, rec::How::Bring);
    const State state = Start(w.Of()).state;
    const bool left = Live(w.chosen).empty() && Complete(w.third);
    ::RemoveDirectoryW(link.c_str());  // the junction alone, before anything walks the tree
    check(made && state.changeFailed && state.failedPath == link && state.personal == w.mod && left && Complete(w.mod),
          "a junction inside the group is followed or passed over");
}

}  // namespace

void RunMoveCases(Checks& check, const std::filesystem::path& scratch) {
    const World w(scratch / L"move");
    Group(check, w);
    Keys(check, w);
    Links(check, w);
    Planted(check, w);
    ReadBack(check, w);
    Unreadable(check, w);
    Nested(check, w);
    check(!w.stuck, "a case of the moves left its scratch world held");
}

}  // namespace coop::data_place::selftest
