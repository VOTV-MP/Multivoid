// coop/net/identity_seal_selftest.cpp -- the boot checks of the key file's seal, of what its text is
// worth on a machine and of what a refused open of it is worth (identity_seal.h, identity_key_file.h).
// Made-up bytes, accounts and machine id: no file is read or written, and no real key or id is
// touched.

#include "identity_seal.h"

#include "identity_crypto.h"
#include "identity_key_file.h"
#include "ue_wrap/core/log.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <cstring>
#include <mutex>
#include <vector>

namespace coop::net::identity_seal {

namespace {

namespace KF = identity_key_file;

bool RunSelftestBody() {
    int pass = 0, total = 0;
    auto check = [&](bool ok, const char* what) {
        ++total;
        if (ok) { ++pass; return; }
        UE_LOGE("identity seal selftest FAIL: %s", what);
    };

    const std::string id = "ABCDEF01-2345-6789-ABCD-EF0123456789";
    const std::string otherId = "abcdef01-2345-6789-abcd-ef0123456780";
    uint8_t seed[kSeedBytes];
    for (size_t i = 0; i < kSeedBytes; ++i) seed[i] = static_cast<uint8_t>(0x40 + i);

    // The derivation against a vector made outside this code (HMAC-SHA256 of the lower-cased id over
    // the label and the salt 00..0f): a changed derivation would leave every sealed file unreadable.
    uint8_t salt[kSaltBytes];
    for (size_t i = 0; i < kSaltBytes; ++i) salt[i] = static_cast<uint8_t>(i);
    uint8_t key[32]{};
    check(DeriveKey(id, salt, key) && identity_crypto::ToHex(key, 32) ==
              "0d12aba602822edfc71443b1bb6245581376d76e8e0e1413f5426da6b81f5be5",
          "the sealing key is not the vector");

    uint8_t a[kSealedBytes]{}, b[kSealedBytes]{};
    uint8_t got[kSeedBytes]{};
    check(Seal(seed, id, a) && Open(a, id, got) == Answer::Opened && std::memcmp(got, seed, kSeedBytes) == 0,
          "a sealed seed does not open to itself");
    check(Seal(seed, id, b) && std::memcmp(a, b, kSealedBytes) != 0, "two seals of one seed are the same bytes");
    check(Open(a, otherId, got) == Answer::Damaged, "another machine id opens the seal");
    const struct { size_t at; const char* what; } kFields[] = {
        {0, "a flipped salt byte opens"},
        {kSaltBytes, "a flipped nonce byte opens"},
        {kSaltBytes + kNonceBytes, "a flipped cipher byte opens"},
        {kSaltBytes + kNonceBytes + kSeedBytes, "a flipped tag byte opens"},
    };
    for (const auto& field : kFields) {
        uint8_t bent[kSealedBytes];
        std::memcpy(bent, a, kSealedBytes);
        bent[field.at] ^= 0x01;
        check(Open(bent, id, got) == Answer::Damaged, field.what);
    }
    check(Open(a, std::string(), got) == Answer::CannotJudge, "a seal with no machine id is not left unjudged");

    // The text of a key file, and what it is worth on a machine.
    const std::string bound = identity_crypto::BindingValue(id);
    const std::string elsewhere = identity_crypto::BindingValue(otherId);
    {
        KF::KeyText plain;
        uint8_t priv[kSeedBytes]{};
        check(KF::ParseKeyText("key=" + identity_crypto::ToHex(seed, kSeedBytes) + "\nbound=" + bound + "\n",
                               plain) && !plain.sealed &&
                  KF::Judge(plain, id, priv) == KF::ReadResult::Loaded &&
                  std::memcmp(priv, seed, kSeedBytes) == 0,
              "a plain key of this machine does not load");
        check(KF::Judge(plain, std::string(), priv) == KF::ReadResult::Loaded,
              "a plain key is not used while the machine id cannot be read");
        check(KF::Judge(plain, otherId, priv) == KF::ReadResult::Foreign,
              "another machine's plain key is not foreign");
    }
    {
        const std::string hex = identity_crypto::ToHex(a, kSealedBytes);
        KF::KeyText sealed;
        uint8_t priv[kSeedBytes]{};
        check(KF::ParseKeyText("sealed=" + hex + "\nbound=" + bound + "\n", sealed) && sealed.sealed &&
                  KF::Judge(sealed, id, priv) == KF::ReadResult::Loaded &&
                  std::memcmp(priv, seed, kSeedBytes) == 0,
              "a sealed key of this machine does not load");
        check(KF::Judge(sealed, std::string(), priv) == KF::ReadResult::Unjudged,
              "a sealed key with no machine id is judged");
        check(KF::Judge(sealed, otherId, priv) == KF::ReadResult::Foreign, "another machine's sealed key is not foreign");
        KF::KeyText marked;
        check(!sealed.provisional && KF::ParseKeyText("sealed=" + hex + "\nprovisional=1\nbound=" + bound + "\n", marked) &&
                  marked.sealed && marked.provisional && KF::Judge(marked, id, priv) == KF::ReadResult::Loaded,
              "a sealed key's provisional line is not read");
        KF::KeyText bentText;
        std::string bentHex = hex;
        bentHex.back() = bentHex.back() == '0' ? '1' : '0';
        check(KF::ParseKeyText("sealed=" + bentHex + "\nbound=" + bound + "\n", bentText) &&
                  KF::Judge(bentText, id, priv) == KF::ReadResult::Damaged,
              "an edited sealed key of this machine is not damaged");
        KF::KeyText swapped;
        check(KF::ParseKeyText("sealed=" + hex + "\nbound=" + elsewhere + "\n", swapped) &&
                  KF::Judge(swapped, id, priv) == KF::ReadResult::Foreign,
              "a sealed key bound elsewhere is not foreign");
    }
    {
        KF::KeyText none;
        check(!KF::ParseKeyText("", none), "an empty file holds a key");
        check(!KF::ParseKeyText("sealed=00ff\nbound=" + bound + "\n", none), "a cut sealed line holds a key");
    }
    // At the player data folder a plain key counts only when it is bound to this machine.
    {
        const std::string line = "key=" + identity_crypto::ToHex(seed, kSeedBytes) + "\n";
        uint8_t priv[kSeedBytes]{};
        auto strict = [&](const std::string& boundLine, const std::string& machine) {
            KF::KeyText text;
            return KF::ParseKeyText(line + boundLine, text) ? KF::Judge(text, machine, priv, true)
                                                            : KF::ReadResult::Missing;
        };
        check(strict("bound=" + bound + "\n", id) == KF::ReadResult::Loaded,
              "a plain key bound to this machine does not load at the new place");
        check(strict("bound=none\n", id) == KF::ReadResult::Foreign, "a bound of none is used at the new place");
        check(strict("", id) == KF::ReadResult::Foreign, "a plain key with no bound line is used at the new place");
        check(strict("bound=" + elsewhere + "\n", id) == KF::ReadResult::Foreign,
              "another machine's plain key is used at the new place");
        check(strict("bound=none\n", std::string()) == KF::ReadResult::Foreign &&
                  strict("bound=" + bound + "\n", std::string()) == KF::ReadResult::Unjudged,
              "with no machine id a plain key is used at the new place");
    }
    // What a refused open is worth, on made-up accounts: well-known service SIDs stand in.
    {
        auto wellKnown = [](WELL_KNOWN_SID_TYPE type) {
            std::vector<uint8_t> sid(SECURITY_MAX_SID_SIZE);
            DWORD size = static_cast<DWORD>(sid.size());
            if (!::CreateWellKnownSid(type, nullptr, sid.data(), &size)) size = 0;
            sid.resize(size);
            return sid;
        };
        const std::vector<uint8_t> us = wellKnown(WinLocalServiceSid);
        const std::vector<uint8_t> them = wellKnown(WinNetworkServiceSid);
        check(!us.empty() && !them.empty() && KF::DeniedResult(us, us) == KF::ReadResult::Denied,
              "a refused file of our own is another account's");
        check(KF::DeniedResult({}, us) == KF::ReadResult::OwnerUnread &&
                  KF::DeniedResult(them, {}) == KF::ReadResult::Denied,
              "a refused file whose owner cannot be read is taken for somebody's");
        check(KF::DeniedResult(wellKnown(WinBuiltinAdministratorsSid), us) == KF::ReadResult::Denied,
              "a refused file an elevated process made is another account's");
        check(KF::DeniedResult(them, us) == KF::ReadResult::Others,
              "a refused file of another account is counted as ours");
    }
    check(!KF::LockName(L"C:\\a\\B").empty() && KF::LockName(L"C:\\a\\B") == KF::LockName(L"c:/A/b\\") &&
              KF::LockName(L"C:\\a\\B") != KF::LockName(L"C:\\a\\C"),
          "one folder does not give one lock name");

    if (pass == total) {
        UE_LOGI("identity seal selftest: ALL PASS (%d checks)", total);
        return true;
    }
    UE_LOGE("identity seal selftest: %d/%d checks passed", pass, total);
    return false;
}

}  // namespace

bool RunSelftest() {
    static std::once_flag ran;
    static bool verdict = false;
    std::call_once(ran, [] { verdict = RunSelftestBody(); });
    return verdict;
}

}  // namespace coop::net::identity_seal
