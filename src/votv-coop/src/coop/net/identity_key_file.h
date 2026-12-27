// coop/net/identity_key_file.h -- the durable identity's key FILE: where it lives, how it is found,
// read, written and protected, what binds it to a machine, and what happens when it is missing,
// damaged, another account's or another machine's. What the key MEANS (public key, id, signing) is
// peer_identity's; this unit hands it the 32-byte seed. A file that cannot be read is never written
// over or deleted, and a new key is made only when none is there, or when the one there was set
// aside by name.
//
// Boot thread only (the one load); the pieces the selftests drive are stateless.

#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "coop/atomic_file/atomic_file.h"
#include "coop/net/peer_identity.h"
#include "identity_seal.h"  // co-located: the sealed form's size

namespace coop::net::identity_key_file {

// The file is `multivoid_identity.key` in the personal folder (coop/mod_data/data_place). A second
// Windows account that cannot read it keeps its own beside it (`multivoid_identity_<account>.key`).
// The file is under a private access list (this account and the system, nothing inherited),
// re-applied at every load. Never in the ini: inis get pasted into bug reports.
//
// The file holds the seed sealed to this Windows install (`sealed=`, identity_seal.h), or plain
// (`key=`) where the machine id could not be read when it was written and in every file of an older
// build. Both forms are read.
using peer_identity::kPrivKeyBytes;

// What a key file's text holds. The key bytes are wiped when it goes.
struct KeyText {
    bool sealed = false;
    uint8_t priv[kPrivKeyBytes]{};                 // the plain form
    uint8_t blob[identity_seal::kSealedBytes]{};   // the sealed form
    std::string bound;                             // the `bound=` value, "" = no such line
    ~KeyText();
};

// What a file is worth. Denied is a file that is there, that the open refused, and whose owner is this
// account: blocked. OwnerUnread is a refused file whose owner could not be read, and not by a refusal, so
// it may be ours or another account's. Others is a refused file of another account, which the account
// fallback exists for. Unreadable is any other failure to open or read a file that may well be there (a
// sharing violation from a scanner holding it, a device error). Foreign is a key that is not this
// machine's, Damaged a file that holds no key (empty, cut short, edited) or a seal of this machine that
// does not verify, Unjudged a file that cannot be judged (a sealed one with no machine id or a refused
// crypto call).
enum class ReadResult { Loaded, Missing, Denied, OwnerUnread, Others, Unreadable, Foreign, Damaged, Unjudged };

// What a refused open is worth, from the owner's SID as read ("" = it could not be read, `ownerError` then
// why) and this account's. Others for an owner that reads and is another account, or whose reading was
// itself refused: Windows' Administrators, the owner of a file an elevated process made, counts as ours.
// An account that cannot be named ("") compares with nothing: Denied. Pure.
ReadResult DeniedResult(const std::vector<uint8_t>& owner, unsigned long ownerError,
                        const std::vector<uint8_t>& user);

// The name of the mutex one load at a time holds over a folder; one folder, one name, however it is
// spelled. Empty when it cannot be made. Pure.
std::wstring LockName(const std::wstring& folder);

// The file carries `bound=`: a fingerprint of the machine it was made on (identity_crypto
// BindingValue over MachineGuid). A key whose `bound=` is another machine's, malformed or absent is
// not used; a key written while the machine id could not be read says `none` and is sealed to it once
// it reads. A cloned Windows image copies the id with the files, so it is not told apart; the remedy is
// deleting the key. The binding guards against copies, not against a player who deletes the key to
// become someone new.
//
// What the binding says about a key that was read: Match (bound to this machine), MachineUnknown (this
// machine's id could not be read: the key is used as it is), Rebind (the file says `none` and the id
// reads now) or Foreign (another machine's, malformed or absent).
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
// `bound=` line is `out.bound`. False when neither key line gives a usable value. Pure.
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
// fails with ERROR_ALREADY_EXISTS when the file is there (a second copy of the game wrote first).
bool WriteKeyFile(const std::wstring& path, const uint8_t priv[kPrivKeyBytes], const std::string& machineGuid,
                  unsigned long* errorOut, coop::atomic_file::Mode mode);

// How the load ended.
enum class Outcome {
    Loaded,     // read from `at`
    Minted,     // a new key, written to `at`
    Unsaved,    // a new key that could not be written to `at`: it does not outlast the session
    Temporary,  // a file that may hold the key could not be read: a new key for this session only
};

struct Resolved {
    bool keyed = true;        // false: no randomness for a new key, so there is nothing to run on
    Outcome outcome = Outcome::Temporary;
    std::wstring at;          // the file read, written, or that failed
    unsigned long error = 0;  // the OS error of a refused write
    peer_identity::KeyPlace where = peer_identity::KeyPlace::ModFolder;  // Temporary, Unsaved: what failed
};

// The files of one load.
struct KeyFiles {
    std::wstring key;      // the folder's; "" = the mod has no folder: nothing is written
    std::wstring account;  // "" = cannot be named
    // A selftest's: an answer here stands for a refused open of that file.
    std::function<std::optional<ReadResult>(const std::wstring&)> refused;
    bool quiet = false;    // a selftest's: nothing is logged
};

// The load over named files, on the machine whose id is `machine`: Resolve's order without its lock,
// the private list re-applied and the temporaries swept. For Resolve and the boot selftest.
Resolved ResolveAt(const KeyFiles& files, const std::string& machine, uint8_t priv[kPrivKeyBytes]);

// The boot checks of a load over scratch folders of made-up keys, accounts and machine id, once per
// process: `identity load selftest: ALL PASS (N checks)`, or one FAIL line per failing check.
bool RunLoadSelftest();

// Finds or makes this session's seed and does what the answer asks on disk, in this order. The folder's
// key is used when it opens (a plain one is sealed in place). This account's own key beside it stands in
// when the folder's is missing or another account's. A file that cannot be read or judged ends
// temporary. One that is not this machine's or is damaged is set aside by name, then a new key is made.
// Otherwise a new key is made: at the account's own file when the folder's is another account's, else at
// the folder's. A create-only write that lost to another writer reads again from the top. One load at a
// time over one folder (LockName); a lock not got in 10 s ends temporary, and so does a mod with no
// folder, where nothing is written. Logs why whenever the answer is not the plain case; names a key
// left beside the executable.
Resolved Resolve(uint8_t priv[kPrivKeyBytes]);

// The line that ends a load, once the caller has the key's id and dial string.
void Report(const Resolved& found, const std::string& guid, const std::string& dial);

}  // namespace coop::net::identity_key_file
