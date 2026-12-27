// coop/mod_data/this_pc.h -- which Windows install this is, and the hash a file of the mod's holds to say it
// was made here, so that a copy of it on another PC is told apart. Win32 only (the registry, the CNG
// provider): no engine, no state; any thread.

#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace coop::this_pc {

// SHA-256 via the Windows CNG provider. False only when the provider refused.
bool Sha256(const void* data, size_t len, uint8_t out[32]);

// `n` bytes as 2n lower-case hex chars.
std::string ToHex(const uint8_t* p, size_t n);

// HKLM\SOFTWARE\Microsoft\Cryptography\MachineGuid through the 64-bit registry view, as ASCII. Empty when
// it cannot be read (or is not ASCII, which a GUID never is). Never logged.
std::string MachineId();

// The machine id as a binding and a seal both take it: ASCII lower-cased.
std::string LowerMachineId(const std::string& machineGuid);

// SHA-256 over `tag`, a newline and LowerMachineId(machineGuid), as 64 lower-case hex; "none" when the id is
// empty (unreadable) or the hash fails. Pure.
std::string Binding(std::string_view tag, const std::string& machineGuid);

// The file name of an account's own identity key, `multivoid_identity_<hash>.key`: a hash of the account's SID
// bytes and nothing else, so two accounts on one install stay two players. "" when the SID is empty or the
// hash fails.
std::wstring AccountKeyFileName(const uint8_t* sid, size_t n);

}  // namespace coop::this_pc
