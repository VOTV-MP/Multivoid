// coop/printer_model/model_folder.cpp -- see coop/printer_model/model_folder.h.

#include "coop/printer_model/model_folder.h"

#include "coop/text/utf8_codec.h"

#include <algorithm>
#include <cwctype>
#include <fstream>
#include <system_error>
#include <utility>

namespace coop::printer_model {
namespace {

namespace fs = std::filesystem;

constexpr uint64_t kFnvBasis = 0xcbf29ce484222325ull, kFnvPrime = 0x100000001b3ull;
void Mix(uint64_t& h, const void* data, size_t n) {
    const auto* b = static_cast<const uint8_t*>(data);
    for (size_t i = 0; i < n; ++i) h = (h ^ b[i]) * kFnvPrime;
}

std::wstring Lower(std::wstring s) {
    std::transform(s.begin(), s.end(), s.begin(), [](wchar_t c) { return static_cast<wchar_t>(std::towlower(c)); });
    return s;
}

}  // namespace

bool ListFolder(const fs::path& dir, const std::wstring& name, std::vector<FolderFile>& out) {
    out.clear();
    std::error_code ec;
    for (fs::recursive_directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec), end;
         !ec && it != end; it.increment(ec)) {
        if (!it->is_regular_file(ec)) continue;
        FolderFile f;
        f.path = it->path();
        const std::wstring rel = fs::relative(f.path, dir, ec).generic_wstring();
        if (ec) continue;
        f.rel = Lower(rel);
        if (f.rel == L"icon.png") continue;  // the game writes it itself when it is missing: not the model's identity
        f.size = static_cast<uint64_t>(it->file_size(ec));
        f.time = static_cast<int64_t>(it->last_write_time(ec).time_since_epoch().count());
        out.push_back(std::move(f));
    }
    if (ec) return false;
    const std::wstring meshFile = Lower(name) + L".obj";
    if (std::none_of(out.begin(), out.end(), [&](const FolderFile& f) { return f.rel == meshFile; })) return false;
    std::sort(out.begin(), out.end(), [](const FolderFile& a, const FolderFile& b) { return a.rel < b.rel; });
    return true;
}

uint64_t ListSignature(const std::vector<FolderFile>& files) {
    uint64_t sig = kFnvBasis;
    for (const FolderFile& f : files) {
        Mix(sig, f.rel.data(), f.rel.size() * sizeof(wchar_t));
        Mix(sig, &f.size, sizeof(f.size));
        Mix(sig, &f.time, sizeof(f.time));
    }
    return sig;
}

bool FolderHash::Add(const FolderFile& file, std::vector<uint8_t>* keep) {
    // The path inside the folder, the size and the contents: not the change time, which a copy changes.
    const std::string rel = coop::text::ToUtf8Exact(file.rel);
    Mix(hash_, rel.data(), rel.size());
    Mix(hash_, &file.size, sizeof(file.size));
    std::ifstream in(file.path, std::ios::binary);
    if (!in) return false;
    if (keep) keep->clear();
    std::vector<char> buf(1 << 16);
    while (in) {
        in.read(buf.data(), static_cast<std::streamsize>(buf.size()));
        const size_t got = static_cast<size_t>(in.gcount());
        Mix(hash_, buf.data(), got);
        if (!keep) continue;
        if (keep->size() + got > file.size) return false;
        keep->insert(keep->end(), buf.data(), buf.data() + got);
    }
    return true;
}

}  // namespace coop::printer_model
