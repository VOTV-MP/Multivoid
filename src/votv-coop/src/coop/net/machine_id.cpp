// coop/net/machine_id.cpp -- see coop/net/machine_id.h.

#include "coop/net/machine_id.h"

#include "identity_crypto.h"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

namespace coop::net::machine_id {

std::string Read() {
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

std::string Binding() {
    std::string id = Read();
    const std::string bound = identity_crypto::BindingValue(id);
    if (!id.empty()) ::SecureZeroMemory(&id[0], id.size());
    return bound;
}

}  // namespace coop::net::machine_id
