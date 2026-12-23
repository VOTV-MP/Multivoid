// coop/net/identity_seal.h -- the key file's seal: the identity's 32-byte seed encrypted under a key
// that only this Windows install can make (AES-256-GCM, its key HMAC-SHA256 of the machine id over a
// label and a fresh salt), so a key file sent or copied elsewhere gives nobody the identity. The
// machine id is handed in by the caller, the one reader of it (coop/net/identity_key_file); neither
// it nor anything derived from it is ever logged. A program running on this PC is not stopped by
// this: it can read the id as the mod does. Pure BCrypt, no state; any thread.

#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace coop::net::identity_seal {

inline constexpr size_t kSaltBytes  = 16;
inline constexpr size_t kNonceBytes = 12;
inline constexpr size_t kSeedBytes  = 32;
inline constexpr size_t kTagBytes   = 16;
// The sealed bytes, in this order: salt, nonce, cipher, tag.
inline constexpr size_t kSealedBytes = kSaltBytes + kNonceBytes + kSeedBytes + kTagBytes;

// Three answers, never two. Damaged is bytes that do not verify under this machine id; CannotJudge
// is no machine id or a refused crypto call, which says nothing about the bytes.
enum class Answer { Opened, Damaged, CannotJudge };

// The sealing key for `salt`: HMAC-SHA256 keyed by the machine id, ASCII lower-cased, over the seal's
// label and the salt. False when the id is empty or the provider refused.
bool DeriveKey(const std::string& machineGuid, const uint8_t salt[kSaltBytes], uint8_t out[32]);

// Seals `seed` with a fresh salt and nonce. False (nothing usable in `out`) when it cannot.
bool Seal(const uint8_t seed[kSeedBytes], const std::string& machineGuid, uint8_t out[kSealedBytes]);

// Opens `sealed`; `seed` is written only on Opened.
Answer Open(const uint8_t sealed[kSealedBytes], const std::string& machineGuid, uint8_t seed[kSeedBytes]);

// The seal's and the key text's boot checks, on made-up bytes and a made-up machine id, once per
// process: `identity seal selftest: ALL PASS (N checks)`, or one FAIL line per failing check.
bool RunSelftest();

}  // namespace coop::net::identity_seal
