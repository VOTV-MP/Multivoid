// coop/net/identity_seal.cpp -- see coop/net/identity_seal.h.

#include "identity_seal.h"

#include "identity_crypto.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <bcrypt.h>

#include <cstring>
#include <vector>

namespace coop::net::identity_seal {

namespace {

// The label of the sealing key. It differs from the binding's, and the derivation differs with it, so
// the file's visible `bound=` value says nothing about the key.
constexpr char kLabel[] = "multivoid-identity-seal-v1";
constexpr NTSTATUS kTagMismatch = static_cast<NTSTATUS>(0xC000A002L);  // STATUS_AUTH_TAG_MISMATCH

// AES-256-GCM over the seed, no extra authenticated data. The status of the step that failed is
// returned, 0 on success; a decrypt whose tag does not verify returns kTagMismatch.
NTSTATUS Gcm(bool encrypt, const uint8_t key[32], uint8_t nonce[kNonceBytes], uint8_t tag[kTagBytes],
             const uint8_t in[kSeedBytes], uint8_t out[kSeedBytes]) {
    BCRYPT_ALG_HANDLE alg = nullptr;
    BCRYPT_KEY_HANDLE handle = nullptr;
    NTSTATUS st = ::BCryptOpenAlgorithmProvider(&alg, BCRYPT_AES_ALGORITHM, nullptr, 0);
    if (st == 0)
        st = ::BCryptSetProperty(alg, BCRYPT_CHAINING_MODE,
                                 reinterpret_cast<PUCHAR>(const_cast<wchar_t*>(BCRYPT_CHAIN_MODE_GCM)),
                                 sizeof(BCRYPT_CHAIN_MODE_GCM), 0);
    if (st == 0)
        st = ::BCryptGenerateSymmetricKey(alg, &handle, nullptr, 0, const_cast<PUCHAR>(key), 32, 0);
    if (st == 0) {
        BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO info;
        BCRYPT_INIT_AUTH_MODE_INFO(info);
        info.pbNonce = nonce;
        info.cbNonce = static_cast<ULONG>(kNonceBytes);
        info.pbTag = tag;
        info.cbTag = static_cast<ULONG>(kTagBytes);
        ULONG done = 0;
        PUCHAR from = const_cast<PUCHAR>(in);
        const ULONG n = static_cast<ULONG>(kSeedBytes);
        st = encrypt ? ::BCryptEncrypt(handle, from, n, &info, nullptr, 0, out, n, &done, 0)
                     : ::BCryptDecrypt(handle, from, n, &info, nullptr, 0, out, n, &done, 0);
        if (st == 0 && done != n) st = static_cast<NTSTATUS>(-1);
    }
    if (handle) ::BCryptDestroyKey(handle);
    if (alg) ::BCryptCloseAlgorithmProvider(alg, 0);
    return st;
}

}  // namespace

bool DeriveKey(const std::string& machineGuid, const uint8_t salt[kSaltBytes], uint8_t out[32]) {
    if (machineGuid.empty()) return false;
    std::string secret = identity_crypto::LowerMachineId(machineGuid);
    std::vector<uint8_t> data(kLabel, kLabel + sizeof(kLabel) - 1);
    data.insert(data.end(), salt, salt + kSaltBytes);
    BCRYPT_ALG_HANDLE alg = nullptr;
    BCRYPT_HASH_HANDLE hash = nullptr;
    bool ok = ::BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr,
                                            BCRYPT_ALG_HANDLE_HMAC_FLAG) == 0;
    if (ok) ok = ::BCryptCreateHash(alg, &hash, nullptr, 0, reinterpret_cast<PUCHAR>(&secret[0]),
                                    static_cast<ULONG>(secret.size()), 0) == 0;
    if (ok) ok = ::BCryptHashData(hash, data.data(), static_cast<ULONG>(data.size()), 0) == 0;
    if (ok) ok = ::BCryptFinishHash(hash, out, 32, 0) == 0;
    if (hash) ::BCryptDestroyHash(hash);
    if (alg) ::BCryptCloseAlgorithmProvider(alg, 0);
    ::SecureZeroMemory(&secret[0], secret.size());
    return ok;
}

bool Seal(const uint8_t seed[kSeedBytes], const std::string& machineGuid, uint8_t out[kSealedBytes]) {
    uint8_t* const salt = out;
    uint8_t* const nonce = salt + kSaltBytes;
    uint8_t* const cipher = nonce + kNonceBytes;
    uint8_t* const tag = cipher + kSeedBytes;
    if (::BCryptGenRandom(nullptr, out, static_cast<ULONG>(kSaltBytes + kNonceBytes),
                          BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0)
        return false;
    uint8_t key[32];
    const bool ok = DeriveKey(machineGuid, salt, key) && Gcm(true, key, nonce, tag, seed, cipher) == 0;
    ::SecureZeroMemory(key, sizeof(key));
    return ok;
}

Answer Open(const uint8_t sealed[kSealedBytes], const std::string& machineGuid, uint8_t seed[kSeedBytes]) {
    const uint8_t* const salt = sealed;
    uint8_t nonce[kNonceBytes];
    uint8_t tag[kTagBytes];
    std::memcpy(nonce, salt + kSaltBytes, kNonceBytes);
    const uint8_t* const cipher = salt + kSaltBytes + kNonceBytes;
    std::memcpy(tag, cipher + kSeedBytes, kTagBytes);
    uint8_t key[32];
    if (!DeriveKey(machineGuid, salt, key)) return Answer::CannotJudge;
    uint8_t plain[kSeedBytes]{};
    const NTSTATUS st = Gcm(false, key, nonce, tag, cipher, plain);
    ::SecureZeroMemory(key, sizeof(key));
    if (st == 0) std::memcpy(seed, plain, kSeedBytes);
    ::SecureZeroMemory(plain, sizeof(plain));
    if (st == 0) return Answer::Opened;
    return st == kTagMismatch ? Answer::Damaged : Answer::CannotJudge;
}

}  // namespace coop::net::identity_seal
