// coop/permissions/home_seal.cpp -- see coop/permissions/home_seal.h.

#include "coop/permissions/home_seal.h"

#include "coop/atomic_file/atomic_file.h"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <cstdint>
#include <cwchar>
#include <fstream>
#include <string_view>
#include <system_error>

namespace coop::permissions {
namespace {

namespace fs = std::filesystem;

enum class Seal : uint8_t { Own, Foreign, Missing, Unknown };

Seal ReadSeal(const fs::path& serverDir, const std::string& mine) {
    const fs::path file = serverDir / kHomeFile;
    std::error_code ec;
    if (fs::status(file, ec).type() == fs::file_type::not_found) return Seal::Missing;
    std::ifstream in(file, std::ios::binary);
    std::string line;
    if (mine.empty() || !in || !std::getline(in, line)) return Seal::Unknown;
    if (!line.empty() && line.back() == '\r') line.pop_back();
    constexpr std::string_view kBound = "bound=";
    if (!line.starts_with(kBound)) return Seal::Unknown;
    const std::string_view value = std::string_view(line).substr(kBound.size());
    if (value == mine) return Seal::Own;
    // "none" is what a PC whose id cannot be read seals with: it names no PC to tell apart from this one.
    return value.empty() || value == "none" || mine == "none" ? Seal::Unknown : Seal::Foreign;
}

bool WriteSeal(const fs::path& serverDir, const std::string& mine) {
    if (mine.empty()) return false;
    return atomic_file::Write(serverDir / kHomeFile, "bound=" + mine + "\n", atomic_file::Mode::Replace,
                              atomic_file::Sync::ToDisk)
        .ok();
}

// Whether a file stands anywhere under `store`. A folder that cannot be asked about counts as holding one.
bool Holds(const fs::path& store) {
    std::error_code ec;
    if (!fs::exists(store, ec)) return static_cast<bool>(ec);
    for (fs::recursive_directory_iterator it(store, ec), end; !ec && it != end; it.increment(ec))
        if (!it->is_directory(ec)) return true;
    return static_cast<bool>(ec);
}

// Renames `store` to `<store>.foreign-<UTC yyyymmddThhmmssmmmZ>`, `-<n>` appended while that name is taken.
// The new name, empty when it stays.
fs::path SetAside(const fs::path& store) {
    SYSTEMTIME t{};
    ::GetSystemTime(&t);
    wchar_t stamp[32]{};
    std::swprintf(stamp, 32, L"%04u%02u%02uT%02u%02u%02u%03uZ", static_cast<unsigned>(t.wYear),
                  static_cast<unsigned>(t.wMonth), static_cast<unsigned>(t.wDay), static_cast<unsigned>(t.wHour),
                  static_cast<unsigned>(t.wMinute), static_cast<unsigned>(t.wSecond),
                  static_cast<unsigned>(t.wMilliseconds));
    const std::wstring base = store.native() + L".foreign-" + stamp;
    for (unsigned n = 0; n < 100; ++n) {
        const std::wstring to = n == 0 ? base : base + L"-" + std::to_wstring(n);
        if (::MoveFileExW(store.c_str(), to.c_str(), 0)) return to;
        const DWORD error = ::GetLastError();
        if (error != ERROR_ALREADY_EXISTS && error != ERROR_FILE_EXISTS) break;
    }
    return {};
}

}  // namespace

HomeClaim ClaimHome(const fs::path& serverDir, const std::string& mine) {
    HomeClaim claim;
    const Seal seal = ReadSeal(serverDir, mine);
    if (seal == Seal::Own) {
        claim.ok = claim.marked = true;
        return claim;
    }
    const fs::path store = serverDir / L"permissions";
    if (seal != Seal::Missing && Holds(store)) {
        if (seal == Seal::Unknown) {
            claim.unjudged = true;
            claim.why = "the server folder's `home` file cannot be compared with this PC, so the rights are not read; "
                        "delete that file to use them";
            return claim;
        }
        claim.aside = SetAside(store);
        if (claim.aside.empty()) {
            claim.why = "the rights made on another PC could not be set aside, so none are read";
            return claim;
        }
    }
    std::error_code ec;
    fs::create_directories(serverDir, ec);
    claim.marked = WriteSeal(serverDir, mine);
    // With no rights file there is nothing an unmarked folder could bring in, so the defaults apply.
    claim.ok = claim.marked || !Holds(store);
    if (!claim.marked)
        claim.why = claim.ok ? "the server folder could not be marked as this PC's; it holds no rights, so the defaults "
                               "apply and no change to them is taken"
                             : "the server folder could not be marked as this PC's, so no rights are read";
    return claim;
}

}  // namespace coop::permissions
