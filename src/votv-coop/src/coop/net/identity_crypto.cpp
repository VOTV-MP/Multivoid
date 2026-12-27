// coop/net/identity_crypto.cpp -- see coop/net/identity_crypto.h.

#include "identity_crypto.h"

#include "coop/atomic_file/atomic_file.h"
#include "coop/atomic_file/private_acl.h"
#include "ue_wrap/core/log.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <aclapi.h>  // SetNamedSecurityInfoW, GetNamedSecurityInfoW

namespace coop::net::identity_crypto {

bool FromHex(const std::string& hex, uint8_t* out, size_t n) {
    if (hex.size() != n * 2) return false;
    auto nib = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    };
    for (size_t i = 0; i < n; ++i) {
        const int hi = nib(hex[i * 2]), lo = nib(hex[i * 2 + 1]);
        if (hi < 0 || lo < 0) return false;
        out[i] = static_cast<uint8_t>((hi << 4) | lo);
    }
    return true;
}

std::string BindingValue(const std::string& machineGuid) {
    return coop::this_pc::Binding("multivoid-identity-binding-v1", machineGuid);
}

bool ApplyKeyFileAcl(const std::wstring& path) {
    const coop::private_acl::PrivateAcl& acl = coop::private_acl::KeyFileAcl();
    if (!acl.ok) {
        UE_LOGW("peer_identity: could not build the key file's access list (this account's SID "
                "or the system's was unavailable) -- %ls keeps its folder's inherited list",
                path.c_str());
        return false;
    }
    const DWORD rc = ::SetNamedSecurityInfoW(
        const_cast<LPWSTR>(path.c_str()), SE_FILE_OBJECT,
        DACL_SECURITY_INFORMATION | PROTECTED_DACL_SECURITY_INFORMATION, nullptr, nullptr,
        acl.dacl, nullptr);
    if (rc == ERROR_SUCCESS) return true;
    if (rc == ERROR_NOT_SUPPORTED || rc == ERROR_INVALID_FUNCTION) {
        UE_LOGW("peer_identity: the volume holding %ls keeps no access lists (FAT or exFAT), so "
                "every account on this PC can read the key file; an NTFS volume protects it",
                path.c_str());
        return false;
    }
    UE_LOGW("peer_identity: could not set the key file's access list on %ls (error %lu) -- it "
            "keeps its folder's inherited list", path.c_str(), static_cast<unsigned long>(rc));
    return false;
}

bool ReadKeyDacl(const std::wstring& path, bool& isProtected, unsigned long& aceCount) {
    PACL dacl = nullptr;
    PSECURITY_DESCRIPTOR psd = nullptr;
    if (::GetNamedSecurityInfoW(path.c_str(), SE_FILE_OBJECT, DACL_SECURITY_INFORMATION, nullptr,
                                nullptr, &dacl, nullptr, &psd) != ERROR_SUCCESS)
        return false;
    SECURITY_DESCRIPTOR_CONTROL ctrl = 0;
    DWORD rev = 0;
    ACL_SIZE_INFORMATION info{};
    const bool ok = dacl != nullptr && ::GetSecurityDescriptorControl(psd, &ctrl, &rev) != 0 &&
                    ::GetAclInformation(dacl, &info, sizeof(info), AclSizeInformation) != 0;
    if (ok) {
        isProtected = (ctrl & SE_DACL_PROTECTED) != 0;
        aceCount = info.AceCount;
    }
    ::LocalFree(psd);
    return ok;
}

void SweepDeadScratchKeys(const std::wstring& exeDir) {
    const std::wstring prefix = kScratchKeyPrefix;
    const std::wstring suffix = L".key";
    WIN32_FIND_DATAW fd{};
    HANDLE h = ::FindFirstFileW((exeDir + L"\\" + prefix + L"*" + suffix).c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
            const std::wstring name = fd.cFileName;
            if (name.size() <= prefix.size() + suffix.size() || name.compare(0, prefix.size(), prefix) != 0 ||
                name.compare(name.size() - suffix.size(), suffix.size(), suffix) != 0)
                continue;
            const std::wstring digits =
                name.substr(prefix.size(), name.size() - prefix.size() - suffix.size());
            if (digits.size() > 10) continue;
            unsigned long long id = 0;
            bool numeric = true;
            for (wchar_t c : digits) {
                if (c < L'0' || c > L'9') { numeric = false; break; }
                id = id * 10 + static_cast<unsigned>(c - L'0');
            }
            if (!numeric || id > 0xFFFFFFFFull) continue;
            if (coop::atomic_file::ProcessRunning(static_cast<unsigned long>(id))) continue;
            ::DeleteFileW((exeDir + L"\\" + name).c_str());
        } while (::FindNextFileW(h, &fd));
        ::FindClose(h);
    }
    coop::atomic_file::RemoveLeftovers(exeDir, std::wstring(prefix) + L"*" + suffix);
}

}  // namespace coop::net::identity_crypto
