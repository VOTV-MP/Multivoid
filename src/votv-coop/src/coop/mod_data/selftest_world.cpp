// coop/mod_data/selftest_world.cpp -- see coop/mod_data/selftest_world.h.

#include "selftest_world.h"

#include "coop/atomic_file/private_acl.h"
#include "coop/atomic_file/scratch_tree.h"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <aclapi.h>

#include <vector>

namespace coop::data_place::selftest {
namespace {

namespace fs = std::filesystem;
namespace rec = coop::place_record;

const wchar_t* const kSeeded[] = {
    L"multivoid.ini",
    L"content_servers.txt",
    L"multivoid-players.txt",
    L"multivoid-lightning.txt",
    L"multivoid_identity.key",
    L"multivoid_identity.key.foreign-20260101T000000000Z",
    L"multivoid_servers\\abc\\permissions.json",
    L"coop_players\\s1\\0123456789abcdef0123456789abcdef.json",
    L"coop_players\\s1\\0123456789abcdef0123456789abcdef.json.bak",
    L"skins\\a.mvskin",
};

std::string Body(const std::string& set, const std::wstring& rel) {
    std::string name;
    for (const wchar_t c : rel) name += static_cast<char>(c);  // the seeded names are ASCII
    return set + ":" + name;
}

std::string Bytes(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

// Every regular file under `root`, by name from it; no throw.
std::map<std::wstring, std::string> Files(const fs::path& root, bool moved) {
    std::map<std::wstring, std::string> out;
    std::error_code ec;
    for (fs::recursive_directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code at;
        if (!it->is_regular_file(at)) continue;
        const std::wstring rel = it->path().native().substr(root.native().size() + 1);
        if (!moved && (rel.rfind(L"moved-", 0) == 0 || rel.find(L"\\moved-") != std::wstring::npos)) continue;
        out[rel] = Bytes(it->path());
    }
    return out;
}

}  // namespace

void Seed(const std::wstring& folder, const std::string& set) {
    for (const wchar_t* rel : kSeeded)
        coop::atomic_file::scratch::Put(fs::path(folder) / rel, Body(set, rel).c_str());
}

void SeedOthers(const std::wstring& folder) {
    for (const wchar_t* rel : {L"skins\\built\\cache.bin", L"unknown.dat", L"multivoid.ini.tmp"})
        coop::atomic_file::scratch::Put(fs::path(folder) / rel, Body("stays", rel).c_str());
}

bool Complete(const std::wstring& folder) {
    std::string set;
    for (const wchar_t* rel : kSeeded) {
        const std::string body = Bytes(fs::path(folder) / rel);
        const size_t colon = body.find(':');
        if (colon == std::string::npos) return false;
        if (set.empty()) set = body.substr(0, colon);
        if (body != Body(set, rel)) return false;
    }
    return true;
}

std::map<std::wstring, std::string> Live(const std::wstring& folder) { return Files(folder, false); }

bool Kept(const fs::path& root, const std::string& set) {
    const std::map<std::wstring, std::string> all = Files(root, true);
    for (const wchar_t* rel : kSeeded) {
        const std::string body = Body(set, rel);
        bool found = false;
        for (const auto& [name, bytes] : all) found = found || bytes == body;
        if (!found) return false;
    }
    return true;
}

World::World(const fs::path& at)
    : root(at), mod((at / L"mod").native()), chosen((at / L"chosen").native()), third((at / L"third").native()),
      user(coop::private_acl::KeyFileAcl().userSid),
      mutex(L"Local\\multivoid-selftest-places." + std::to_wstring(::GetCurrentProcessId())) {}

void World::Clear() const {
    std::error_code ec, made;
    fs::remove_all(root, ec);
    fs::create_directories(mod, made);
    stuck = stuck || ec || made;
}

Env World::Of(const wchar_t* record) const {
    Env env;
    env.at.file = (root / L"records" / (std::wstring(record) + L".json")).native();
    env.at.mod = coop::place_rules::Canonical(mod);
    env.at.pc = "pc-selftest";
    env.modDir = mod;
    env.around.game = (root / L"game").native();
    env.around.longest = 4096;  // a scratch path is as long as the install makes it
    env.user = user;
    env.mutex = mutex;
    env.flush = false;
    return env;
}

Run Start(const Env& env) {
    Places places(env);
    Run run;
    run.state = places.Start();
    run.writes = places.writes();
    return run;
}

Answer Order(const Env& env, const std::wstring& to, rec::How how) {
    Places places(env);
    places.Start();
    return places.ChangePersonal(to, how);
}

void PutRow(const Env& env, const rec::Row& row) { rec::Write(env.at, &row, true); }

rec::Reading RecordOf(const Env& env) { return rec::Read(env.at); }

void SetMark(const std::wstring& folder, coop::place_mark::Says says, const std::wstring& named) {
    std::error_code ec;
    fs::create_directories(folder, ec);
    coop::place_mark::Lock lock;
    if (lock.Take(folder, coop::place_mark::Hold::Own, true) == coop::place_mark::Got::Held)
        lock.Write(coop::place_mark::Mark{says, named}, false);
}

bool Shut(const std::wstring& file, bool shut) {
    ACL empty{};
    if (!::InitializeAcl(&empty, sizeof(empty), ACL_REVISION)) return false;
    std::wstring name = file;
    const DWORD info = DACL_SECURITY_INFORMATION |
                       (shut ? PROTECTED_DACL_SECURITY_INFORMATION : UNPROTECTED_DACL_SECURITY_INFORMATION);
    return ::SetNamedSecurityInfoW(name.data(), SE_FILE_OBJECT, info, nullptr, nullptr, &empty, nullptr) == ERROR_SUCCESS;
}

coop::place_mark::Says MarkOf(const std::wstring& folder) {
    coop::place_mark::Mark mark;
    return coop::place_mark::Peek(folder, mark) ? mark.says : coop::place_mark::Says::Nothing;
}

}  // namespace coop::data_place::selftest
