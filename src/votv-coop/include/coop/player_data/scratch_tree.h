// coop/player_data/scratch_tree.h -- what the boot selftests of the players' files share: a scratch folder
// of made-up files in the mod's data folder, read back as a listing, and a second drive stood in for by a
// seam that refuses a rename the way Windows does across drives. For selftests only.

#pragma once

#include "coop/atomic_file/atomic_file.h"
#include "coop/player_data/slot_move.h"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <system_error>
#include <vector>

namespace coop::player_data::scratch {

// Makes `<dir>\<prefix><pid>`, empty. The folders of runs that are gone (a kill inside a selftest) are
// removed whole.
inline std::filesystem::path Make(const std::wstring& dir, const std::wstring& prefix) {
    namespace fs = std::filesystem;
    std::error_code ec;
    WIN32_FIND_DATAW fd{};
    HANDLE h = ::FindFirstFileW((dir + L"\\" + prefix + L"*").c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) continue;
            const std::wstring digits = std::wstring(fd.cFileName).substr(prefix.size());
            if (digits.empty() || digits.size() > 10 || digits.find_first_not_of(L"0123456789") != std::wstring::npos)
                continue;
            if (atomic_file::ProcessRunning(static_cast<unsigned long>(std::stoull(digits)))) continue;
            fs::remove_all(fs::path(dir) / fd.cFileName, ec);
        } while (::FindNextFileW(h, &fd));
        ::FindClose(h);
    }
    const fs::path own = fs::path(dir) / (prefix + std::to_wstring(::GetCurrentProcessId()));
    fs::remove_all(own, ec);
    return own;
}

inline void Put(const std::filesystem::path& file, const char* text) {
    std::error_code ec;
    std::filesystem::create_directories(file.parent_path(), ec);
    std::ofstream out(file, std::ios::binary);
    out << text;
}

// Every file under `root` as `path=bytes`, sorted; a kept folder's time stamp is cut off its name.
inline std::vector<std::string> Tree(const std::filesystem::path& root) {
    namespace fs = std::filesystem;
    std::vector<std::string> found;
    std::error_code ec;
    for (auto it = fs::recursive_directory_iterator(root, ec);
         !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
        std::error_code fec;
        if (!it->is_regular_file(fec)) continue;
        std::string name = it->path().lexically_relative(root).generic_string();
        const std::string mark = ".kept-";
        const size_t kept = name.find(mark);
        if (kept != std::string::npos) name.erase(kept + mark.size(), name.find('/', kept) - kept - mark.size());
        std::ifstream in(it->path(), std::ios::binary);
        name += "=" + std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        found.push_back(std::move(name));
    }
    std::sort(found.begin(), found.end());
    return found;
}

// A rename from under `old` to under `there` answers as Windows does across drives.
inline MoveSeams OtherDrive(const std::filesystem::path& old, const std::filesystem::path& there) {
    MoveSeams seams;
    seams.rename = [from = old.native(), to = there.native()](const std::filesystem::path& a,
                                                             const std::filesystem::path& b) -> unsigned long {
        if (a.native().compare(0, from.size(), from) == 0 && b.native().compare(0, to.size(), to) == 0)
            return ERROR_NOT_SAME_DEVICE;
        return RenameThrough(a, b);
    };
    return seams;
}

}  // namespace coop::player_data::scratch
