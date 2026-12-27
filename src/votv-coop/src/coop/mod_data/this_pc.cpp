// coop/mod_data/this_pc.cpp -- see coop/mod_data/this_pc.h.

#include "coop/mod_data/this_pc.h"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <bcrypt.h>

namespace coop::this_pc {

// bcrypt is already linked (GNS's USE_CRYPTO=BCrypt backend), so this costs no new dependency and
// -- unlike GNS's own CCrypto -- needs no header from the vendored tree's internal `src/`.
bool Sha256(const void* data, size_t len, uint8_t out[32]) {
    BCRYPT_ALG_HANDLE alg = nullptr;
    if (::BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) != 0)
        return false;
    BCRYPT_HASH_HANDLE hash = nullptr;
    bool ok = ::BCryptCreateHash(alg, &hash, nullptr, 0, nullptr, 0, 0) == 0;
    if (ok) ok = ::BCryptHashData(hash, static_cast<PUCHAR>(const_cast<void*>(data)),
                                  static_cast<ULONG>(len), 0) == 0;
    if (ok) ok = ::BCryptFinishHash(hash, out, 32, 0) == 0;
    if (hash) ::BCryptDestroyHash(hash);
    ::BCryptCloseAlgorithmProvider(alg, 0);
    return ok;
}

std::string ToHex(const uint8_t* p, size_t n) {
    static const char kHex[] = "0123456789abcdef";
    std::string s;
    s.reserve(n * 2);
    for (size_t i = 0; i < n; ++i) {
        s.push_back(kHex[p[i] >> 4]);
        s.push_back(kHex[p[i] & 0xF]);
    }
    return s;
}

std::string MachineId() {
    HKEY k = nullptr;
    if (::RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Cryptography", 0,
                        KEY_READ | KEY_WOW64_64KEY, &k) != ERROR_SUCCESS)
        return {};
    wchar_t buf[128] = {};
    DWORD size = sizeof(buf) - sizeof(wchar_t);  // the last wchar stays 0
    DWORD type = 0;
    const LONG rc = ::RegQueryValueExW(k, L"MachineGuid", nullptr, &type,
                                       reinterpret_cast<LPBYTE>(buf), &size);
    ::RegCloseKey(k);
    std::string out;
    if (rc == ERROR_SUCCESS && type == REG_SZ) {
        out.reserve(size / sizeof(wchar_t));
        for (size_t i = 0; i < size / sizeof(wchar_t) && buf[i] != L'\0'; ++i) {
            if (buf[i] > 0x7F) {
                if (!out.empty()) ::SecureZeroMemory(&out[0], out.size());
                out.clear();
                break;
            }
            out.push_back(static_cast<char>(buf[i]));
        }
    }
    ::SecureZeroMemory(buf, sizeof(buf));
    return out;
}

std::string LowerMachineId(const std::string& machineGuid) {
    std::string out;
    out.reserve(machineGuid.size());
    for (const char c : machineGuid)
        out.push_back(c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c);
    return out;
}

std::string Binding(std::string_view tag, const std::string& machineGuid) {
    if (machineGuid.empty()) return "none";
    std::string lowered = LowerMachineId(machineGuid);
    std::string bytes;
    bytes.reserve(tag.size() + 1 + lowered.size());  // no reallocation leaves a copy of the id behind
    bytes = tag;
    bytes += '\n';
    bytes += lowered;
    uint8_t digest[32];
    const bool hashed = Sha256(bytes.data(), bytes.size(), digest);
    ::SecureZeroMemory(&bytes[0], bytes.size());
    ::SecureZeroMemory(&lowered[0], lowered.size());
    return hashed ? ToHex(digest, sizeof(digest)) : std::string("none");
}

std::wstring AccountKeyFileName(const uint8_t* sid, size_t n) {
    uint8_t digest[32];
    if (sid == nullptr || n == 0 || !Sha256(sid, n, digest)) return {};
    std::wstring name = L"multivoid_identity_";
    for (const char c : ToHex(digest, 8)) name.push_back(static_cast<wchar_t>(c));
    return name + L".key";
}

}  // namespace coop::this_pc
