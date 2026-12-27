// coop/net/identity_crypto.h -- the primitives the durable identity is built from, shared by the
// key's meaning (peer_identity) and the key's file (identity_key_file): SHA-256, lower-case hex and the
// machine binding (the hash itself and the machine id are coop/mod_data/this_pc's), the private access
// list put on the key file (coop/atomic_file/private_acl builds it), and the sweep of the selftest's
// scratch keys. Pure Win32, no engine and no state; any thread.
//
// Co-located with the two units that use it: nothing else builds an identity's bytes or its file.

#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "coop/mod_data/this_pc.h"

namespace coop::net::identity_crypto {

// SHA-256, `n` bytes as lower-case hex, and the machine id as the binding and the seal (identity_seal)
// both take it: coop/mod_data/this_pc.h.
using coop::this_pc::LowerMachineId;
using coop::this_pc::Sha256;
using coop::this_pc::ToHex;

// The inverse of ToHex: false unless `hex` is exactly 2n hex digits (either case).
bool FromHex(const std::string& hex, uint8_t* out, size_t n);

// The binding of a key file to a machine: SHA-256 over the UTF-8 bytes of the tag
// "multivoid-identity-binding-v1" plus a newline, then LowerMachineId, as 64 lower-case hex; `none`
// when the machine id is empty (unreadable) or the hash fails. A pure function of its argument: the
// caller reads the machine id.
std::string BindingValue(const std::string& machineGuid);

// Sets the private list (coop/atomic_file/private_acl.h) on the file; reports a volume that keeps none. False says only that the list is
// not on the file: the caller keeps the file regardless, since an identity that does not persist is the
// worse outcome.
bool ApplyKeyFileAcl(const std::wstring& path);

// The access list of `path` as read back: protected, and its entry count. False when unreadable.
bool ReadKeyDacl(const std::wstring& path, bool& isProtected, unsigned long& aceCount);

// The selftest's scratch keys: `<kScratchKeyPrefix><pid>.key` in the mod's data folder. A run killed
// inside the selftest leaves its file (and a temporary of it); the sweep removes every one whose
// process is gone.
inline constexpr const wchar_t* kScratchKeyPrefix = L"multivoid.selftest-identity.";
void SweepDeadScratchKeys(const std::wstring& exeDir);

}  // namespace coop::net::identity_crypto
