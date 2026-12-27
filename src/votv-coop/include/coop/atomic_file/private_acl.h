// coop/atomic_file/private_acl.h -- the access list of a file that holds a player's key, and whose file a
// refused open is. Win32 only: no engine, and no state beyond the list built once per process; any thread.
//
// A key file under a restrictive access list is on the list of edge protections Relay, Moddy's VOTV mod,
// publishes in its README (docs/credits.md).

#pragma once

#include <cstdint>
#include <string>
#include <vector>

struct _ACL;
struct _SECURITY_ATTRIBUTES;

namespace coop::private_acl {

// This account and the system, full control, nothing inherited. Built once per process from the process
// token; `ok` is false when the OS refused, and a file then keeps its folder's inherited list. `userSid` is
// this account's SID bytes, empty when the token could not be read.
struct PrivateAcl {
    std::vector<uint8_t> userSid;
    _ACL*                dacl = nullptr;  // allocated once, kept for the process
    bool                 ok = false;
};
const PrivateAcl& KeyFileAcl();

// For the create of a file under KeyFileAcl, so that it never exists with a wider list, not even between a
// create and a set. nullptr when the list could not be built.
const _SECURITY_ATTRIBUTES* KeySecurity();

// The SID bytes of the file's owner; empty when they cannot be read, `error` then the Win32 answer. Windows
// gives them to the owner and to whoever the file's list grants READ_CONTROL.
std::vector<uint8_t> ReadOwnerSid(const std::wstring& path, unsigned long& error);

// Whose a file is whose open was refused, from its owner's SID as read ("" = it could not be read,
// `ownerError` then why) and this account's. Another for an owner that reads and is another account, or
// whose reading was itself refused. Windows' Administrators, the owner of a file an elevated process made,
// counts as ours, and so does everything when this account cannot be named. Unread: it may be either. Pure.
enum class Owner : uint8_t { Ours, Unread, Another };
Owner JudgeRefused(const std::vector<uint8_t>& owner, unsigned long ownerError,
                   const std::vector<uint8_t>& user);

}  // namespace coop::private_acl
