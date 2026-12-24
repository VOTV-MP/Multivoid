// coop/dev/model_import_fixtures.cpp -- see coop/dev/model_import_fixtures.h.

#include "model_import_fixtures.h"

#include "ue_wrap/core/paths.h"

#include "miniz.h"

#include <windows.h>

#include <cmath>
#include <cstdio>

namespace coop::dev::model_import_probe::fixtures {
namespace {

std::vector<std::wstring> g_files;    // game thread: written, to remove
std::vector<std::wstring> g_folders;  // game thread: made, outermost first

// The form Win32 takes past MAX_PATH: `path` is absolute with back slashes.
std::wstring Long(const std::wstring& path) { return L"\\\\?\\" + path; }

// Makes each folder of `path` that is missing: from the data folder on for a path under it, from the drive for one
// elsewhere (a drill's rig folder).
bool MakeParents(const std::wstring& path, unsigned long* error) {
    const std::wstring data = ue_wrap::paths::ModDataDir();
    const size_t from = !data.empty() && path.compare(0, data.size(), data) == 0 ? data.size() + 1 : 3;
    for (size_t at = path.find(L'\\', from); at != std::wstring::npos; at = path.find(L'\\', at + 1)) {
        const std::wstring folder = path.substr(0, at);
        if (::CreateDirectoryW(Long(folder).c_str(), nullptr)) {
            g_folders.push_back(folder);
        } else if (::GetLastError() != ERROR_ALREADY_EXISTS) {
            if (error) *error = ::GetLastError();
            return false;
        }
    }
    return true;
}

const char* const kCubeNormals =
    "vn 0 0 -1\nvn 0 0 1\nvn 0 -1 0\nvn 1 0 0\nvn 0 1 0\nvn -1 0 0\n";

}  // namespace

std::wstring Root() {
    std::wstring dir = ue_wrap::paths::ModDataDir();
    if (dir.empty()) return {};
    for (wchar_t& c : dir)
        if (c == L'/') c = L'\\';
    return dir + L"\\dev\\import_probe";
}

bool Put(const std::wstring& path, const std::string& bytes, unsigned long* error) {
    if (error) *error = 0;
    if (!MakeParents(path, error)) return false;
    const HANDLE h = ::CreateFileW(Long(path).c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS,
                                   FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        if (error) *error = ::GetLastError();
        return false;
    }
    g_files.push_back(path);  // listed once it exists: a half-written one is still removed
    DWORD put = 0;
    const bool ok = bytes.empty() || (::WriteFile(h, bytes.data(), static_cast<DWORD>(bytes.size()), &put, nullptr) &&
                                      put == bytes.size());
    if (!ok && error) *error = ::GetLastError();
    ::CloseHandle(h);
    return ok;
}

size_t RemoveAll(size_t* left) {
    size_t gone = 0, stayed = 0;
    for (const std::wstring& f : g_files) {
        // A name written twice is removed once: the second try finds nothing.
        if (::DeleteFileW(Long(f).c_str())) ++gone;
        else if (::GetLastError() != ERROR_FILE_NOT_FOUND) ++stayed;
    }
    g_files.clear();
    for (auto it = g_folders.rbegin(); it != g_folders.rend(); ++it) ::RemoveDirectoryW(Long(*it).c_str());
    g_folders.clear();
    if (left) *left = stayed;
    return gone;
}

std::string CubeObj(float half, const std::string& head, const std::string& first, const std::string& second) {
    std::string out = head;
    char line[96];
    for (int top = 0; top < 2; ++top) {
        const float z = top ? half * 2.f : 0.f;
        const float xy[4][2] = {{-half, -half}, {half, -half}, {half, half}, {-half, half}};
        for (const auto& p : xy) {
            std::snprintf(line, sizeof(line), "v %g %g %g\n", p[0], p[1], z);
            out += line;
        }
    }
    out += "vt 0 0\nvt 1 0\nvt 1 1\nvt 0 1\n";
    out += kCubeNormals;
    // Each face as two triangles, outward: the four corners and the normal.
    static const int kFaces[6][5] = {{1, 4, 3, 2, 1}, {5, 6, 7, 8, 2}, {1, 2, 6, 5, 3},
                                     {2, 3, 7, 6, 4}, {3, 4, 8, 7, 5}, {4, 1, 5, 8, 6}};
    for (int i = 0; i < 6; ++i) {
        if (i == 0) out += first;
        if (i == 3) out += second;
        const int* f = kFaces[i];
        const int n = f[4];
        std::snprintf(line, sizeof(line), "f %d/1/%d %d/2/%d %d/3/%d\nf %d/1/%d %d/3/%d %d/4/%d\n", f[0], n, f[1], n, f[2], n,
                      f[0], n, f[2], n, f[3], n);
        out += line;
    }
    return out;
}

std::string GridObj(int n, const std::string& head) {
    std::string out = head;
    out.reserve(out.size() + static_cast<size_t>(n + 1) * (n + 1) * 48 + static_cast<size_t>(n) * n * 56);
    char line[128];
    const float pi = 3.14159265f, step = 100.f / n;
    for (int y = 0; y <= n; ++y)
        for (int x = 0; x <= n; ++x) {
            const float z = 8.f * std::sin(pi * x / n) * std::sin(pi * y / n);
            std::snprintf(line, sizeof(line), "v %.3f %.3f %.3f\nvt %.4f %.4f\n", x * step - 50.f, y * step - 50.f, z,
                          static_cast<float>(x) / n, static_cast<float>(y) / n);
            out += line;
        }
    for (int y = 0; y < n; ++y)
        for (int x = 0; x < n; ++x) {
            const int a = y * (n + 1) + x + 1, b = a + 1, c = a + n + 2, d = a + n + 1;
            std::snprintf(line, sizeof(line), "f %d/%d %d/%d %d/%d\nf %d/%d %d/%d %d/%d\n", a, a, b, b, c, c, a, a, c, c, d, d);
            out += line;
        }
    return out;
}

std::string Png(int side, uint32_t seed) {
    std::vector<uint8_t> px(static_cast<size_t>(side) * side * 3);
    uint32_t noise = seed * 2654435761u + 1u;
    for (int y = 0; y < side; ++y)
        for (int x = 0; x < side; ++x) {
            noise ^= noise << 13;
            noise ^= noise >> 17;
            noise ^= noise << 5;
            uint8_t* const p = px.data() + (static_cast<size_t>(y) * side + x) * 3;
            p[0] = static_cast<uint8_t>(x * 255 / side);
            p[1] = static_cast<uint8_t>(y * 255 / side);
            p[2] = static_cast<uint8_t>(noise & 63);
        }
    size_t len = 0;
    void* const png = tdefl_write_image_to_png_file_in_memory(px.data(), side, side, 3, &len);
    if (!png) return {};
    std::string out(static_cast<const char*>(png), len);
    mz_free(png);
    return out;
}

}  // namespace coop::dev::model_import_probe::fixtures
