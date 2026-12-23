// coop/net/identity_key_file.h -- the durable identity's key FILE: where it lives, how it is found,
// read, written and protected, what binds it to a machine, and what happens when it is missing,
// damaged, another account's or another machine's. What the key MEANS (public key, id, signing) is
// peer_identity's; this unit hands it the 32-byte seed and says whether it was read or must be minted.
// A file that cannot be read is never written over, moved over or deleted.
//
// Boot thread only (the one load); the pieces the selftests drive are stateless.

#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

#include "coop/atomic_file/atomic_file.h"
#include "coop/net/peer_identity.h"
#include "identity_seal.h"  // co-located: the sealed form's size

namespace coop::net::identity_key_file {

// Where the key lives: in the mod's own data folder (ue_wrap::paths::ModDataDir), not beside the game
// executable -- so a game folder copied to another PC carries no identity, and a manager's reinstall
// starts a clean one. It is created under a private access list (this account and the system,
// nothing inherited), re-applied at every load, so another account on the same PC cannot read it.
// An account that cannot read that folder's file -- another account holds it -- keeps its own key
// beside it (`multivoid_identity_<account>.key`), so two accounts stay two players; while the folder
// has no file of its own, an account that has such a file reads it, and one that has none mints the
// folder's. A folder that refuses the write, or no folder at all, leaves the session on a temporary
// identity, as it leaves every file the mod writes. Never in the ini: inis get pasted into bug reports.
//
// The file holds the seed sealed to this Windows install (`sealed=`, identity_seal.h), or plain
// (`key=`) where the machine id could not be read when it was written and in every file of an older
// build; both forms are read.
using peer_identity::kPrivKeyBytes;

// What a key file's text holds. The key bytes are wiped when it goes.
struct KeyText {
    bool sealed = false;
    uint8_t priv[kPrivKeyBytes]{};                 // the plain form
    uint8_t blob[identity_seal::kSealedBytes]{};   // the sealed form
    std::string bound;                             // the `bound=` value, "" = no such line
    ~KeyText();
};

// What a file is worth. Denied is the case the account fallback exists for: the file is there and
// this account may not read it. Unreadable is any other failure to open or read a file that may well
// be there (a sharing violation from a scanner holding it, a device error). Foreign is another
// machine's key, Damaged a file that holds no key (cut short, edited) or a seal of this machine that
// does not verify, Unjudged a sealed file while the seal cannot be judged (no machine id, a refused
// crypto call). Foreign and Damaged files are set aside by name; Denied, Unreadable and Unjudged ones
// are left as they are and the session is temporary.
enum class ReadResult { Loaded, Missing, Denied, Unreadable, Foreign, Damaged, Unjudged };

// The file carries `bound=`: a fingerprint of the machine it was made on (identity_crypto
// BindingValue over MachineGuid). A key whose `bound=` is another machine's, malformed or absent is
// set aside as `<file>.foreign-<UTC stamp>` and a new key is minted; a key written while the machine id
// could not be read says `none` and is sealed to it once it reads. A cloned Windows image copies the
// id with the files, so it is not told apart; the remedy is deleting the key. The binding guards
// against copies, not against a player who deletes the key to become someone new.
//
// What the binding says about a key that was read: Match (bound to this machine), MachineUnknown (this
// machine's id could not be read: the key is used as it is), Rebind (the file says `none` and the id
// reads now: the file is sealed in place, the key kept) or Foreign (another machine's, malformed or
// absent: set aside).
enum class Binding { Match, MachineUnknown, Rebind, Foreign };

// The mod folder's key file. Empty when the mod has no data folder.
std::wstring KeyFilePath();

// This account's key for a folder whose own key file another account holds: beside it, named by
// a hash of this account's SID. Empty when nothing resolves.
std::wstring AccountKeyFilePath();

// The file name of an account's own key: a hash of the account's SID bytes and nothing else, so two
// accounts on one install stay two players. Empty when the SID is empty or the hash fails.
std::wstring AccountKeyFileName(const uint8_t* sid, size_t n);

// The file's text to what it holds: the first `key=` or `sealed=` line decides the form, the first
// `bound=` line is `out.bound`. False when neither gives a usable value. Pure.
bool ParseKeyText(const std::string& text, KeyText& out);

// The binding's verdict. `fileBound` is the file's `bound=` value ("" = no such line), `want` this
// machine's BindingValue (`none` = its id could not be read). Pure.
Binding JudgeBinding(const std::string& fileBound, const std::string& want);

// What a parsed file is worth on the machine whose id is `machineGuid` ("" = unreadable): Loaded
// (`priv` filled), Foreign, Damaged or Unjudged. Pure.
ReadResult Judge(const KeyText& text, const std::string& machineGuid, uint8_t priv[kPrivKeyBytes]);

// One read of a key file.
struct KeyRead {
    ReadResult result = ReadResult::Missing;
    bool sealed = false;       // the form on disk, when parsed
    std::string bound;         // its `bound=` value
    unsigned long error = 0;   // the OS error of a failed open or read
};

// Reads `path`, parses it and judges it; `priv` is filled on Loaded.
KeyRead ReadKeyFile(const std::wstring& path, const std::string& machineGuid, uint8_t priv[kPrivKeyBytes]);

// Writes the key under the private list, which rides the create of the temporary and stays with the
// file through the move, so the file never exists with a wider one, not even for the instant between
// a create and a set. Sealed to `machineGuid`, opened again in memory before anything is written; the
// plain form with `bound=none` when the id is empty. False when the seal cannot be made
// (`errorOut` = ERROR_ENCRYPTION_FAILED, nothing written) or the write fails, `errorOut` carrying the
// OS error so the caller can tell a folder that refuses a write from a create-only that lost. CreateOnly
// fails with ERROR_ALREADY_EXISTS when the file is there (a second copy of the game minted first).
bool WriteKeyFile(const std::wstring& path, const uint8_t priv[kPrivKeyBytes], const std::string& machineGuid,
                  unsigned long* errorOut, coop::atomic_file::Mode mode);

// Where the key came from, or where a new one goes.
struct Found {
    std::wstring loadedFrom;  // the file the key was read from
    std::wstring target;      // where a minted key is written; empty = temporary
    bool minted = false;      // no key was read: the caller fills `priv` with fresh randomness
    bool temporary = false;   // a file that may exist could not be read: nothing is written
    bool rebind = false;      // the loaded file says `none` and this machine's id reads: seal it
    std::string machineGuid;  // the id a written key is sealed to, "" = unreadable; wiped with this
    ~Found();
};

// The folder's file, then the account's fallback: reads the seed into `priv` when a file holds
// one that is this machine's, else says where a new one goes. Names a key left beside the
// executable by an older build. Logs why whenever the answer is not the plain case.
Found Find(uint8_t priv[kPrivKeyBytes]);

// The end of a load, once the caller has the key's id and dial string: writes a minted key where
// Find said, seals a loaded one that asked, and logs the outcome (minted, loaded, or temporary
// and why).
void Conclude(const Found& found, const uint8_t priv[kPrivKeyBytes], const std::string& guid,
              const std::string& dial);

}  // namespace coop::net::identity_key_file
