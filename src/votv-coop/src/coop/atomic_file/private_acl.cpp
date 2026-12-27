// coop/atomic_file/private_acl.cpp -- see coop/atomic_file/private_acl.h.

#include "coop/atomic_file/private_acl.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <aclapi.h>  // SetEntriesInAclW, GetNamedSecurityInfoW

namespace coop::private_acl {

const PrivateAcl& KeyFileAcl() {
    static const PrivateAcl acl = [] {
        PrivateAcl a;
        HANDLE tok = nullptr;
        if (!::OpenProcessToken(::GetCurrentProcess(), TOKEN_QUERY, &tok)) return a;
        DWORD need = 0;
        ::GetTokenInformation(tok, TokenUser, nullptr, 0, &need);
        std::vector<uint8_t> buf(need ? need : 1);
        const bool gotUser =
            need != 0 && ::GetTokenInformation(tok, TokenUser, buf.data(), need, &need);
        ::CloseHandle(tok);
        if (!gotUser) return a;
        PSID user = reinterpret_cast<TOKEN_USER*>(buf.data())->User.Sid;
        const auto* userBytes = static_cast<const uint8_t*>(user);
        a.userSid.assign(userBytes, userBytes + ::GetLengthSid(user));
        uint8_t systemSid[SECURITY_MAX_SID_SIZE]{};
        DWORD cb = sizeof(systemSid);
        if (!::CreateWellKnownSid(WinLocalSystemSid, nullptr, systemSid, &cb)) return a;
        EXPLICIT_ACCESS_W ea[2] = {};
        for (auto& e : ea) {
            e.grfAccessPermissions = FILE_ALL_ACCESS;
            e.grfAccessMode = SET_ACCESS;
            e.grfInheritance = NO_INHERITANCE;
            e.Trustee.TrusteeForm = TRUSTEE_IS_SID;
        }
        ea[0].Trustee.TrusteeType = TRUSTEE_IS_USER;
        ea[0].Trustee.ptstrName = reinterpret_cast<LPWSTR>(a.userSid.data());
        ea[1].Trustee.TrusteeType = TRUSTEE_IS_WELL_KNOWN_GROUP;
        ea[1].Trustee.ptstrName = reinterpret_cast<LPWSTR>(systemSid);
        if (::SetEntriesInAclW(2, ea, nullptr, &a.dacl) != ERROR_SUCCESS) {
            a.dacl = nullptr;
            return a;
        }
        a.ok = true;
        return a;
    }();
    return acl;
}

const _SECURITY_ATTRIBUTES* KeySecurity() {
    static SECURITY_DESCRIPTOR sd{};
    static SECURITY_ATTRIBUTES sa{};
    static const bool built = [] {
        const PrivateAcl& acl = KeyFileAcl();
        if (!acl.ok || !::InitializeSecurityDescriptor(&sd, SECURITY_DESCRIPTOR_REVISION) ||
            !::SetSecurityDescriptorDacl(&sd, TRUE, acl.dacl, FALSE) ||
            !::SetSecurityDescriptorControl(&sd, SE_DACL_PROTECTED, SE_DACL_PROTECTED))
            return false;
        sa.nLength = sizeof(sa);
        sa.lpSecurityDescriptor = &sd;
        sa.bInheritHandle = FALSE;
        return true;
    }();
    return built ? &sa : nullptr;
}

std::vector<uint8_t> ReadOwnerSid(const std::wstring& path, unsigned long& error) {
    PSID owner = nullptr;
    PSECURITY_DESCRIPTOR psd = nullptr;
    error = ::GetNamedSecurityInfoW(path.c_str(), SE_FILE_OBJECT, OWNER_SECURITY_INFORMATION, &owner,
                                    nullptr, nullptr, nullptr, &psd);
    if (error != ERROR_SUCCESS) return {};
    std::vector<uint8_t> sid;
    if (owner != nullptr && ::IsValidSid(owner)) {
        const auto* bytes = static_cast<const uint8_t*>(owner);
        sid.assign(bytes, bytes + ::GetLengthSid(owner));
    }
    ::LocalFree(psd);
    return sid;
}

Owner JudgeRefused(const std::vector<uint8_t>& owner, unsigned long ownerError,
                   const std::vector<uint8_t>& user) {
    if (user.empty()) return Owner::Ours;
    // A file's owner may always read who its owner is, so a refusal of that too says the file is another account's.
    if (owner.empty()) return ownerError == ERROR_ACCESS_DENIED ? Owner::Another : Owner::Unread;
    const PSID ownerSid = const_cast<uint8_t*>(owner.data());
    const PSID userSid = const_cast<uint8_t*>(user.data());
    if (::EqualSid(ownerSid, userSid) || ::IsWellKnownSid(ownerSid, WinBuiltinAdministratorsSid))
        return Owner::Ours;
    return Owner::Another;
}

}  // namespace coop::private_acl
