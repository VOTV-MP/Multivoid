// coop/net/identity_key_file.h -- the durable identity's key FILE: where it lives, how it is found,
// read, written and protected, what binds it to a machine, and what happens when it is missing,
// damaged, another account's or another machine's. What the key MEANS (public key, id, signing) is
// peer_identity's; this unit hands it the 32-byte seed. A file that cannot be read is never written
// over, moved over or deleted, and a new key is made only when none is at either place, or when the
// one there was set aside by name (or, at the old place, left there as not this machine's).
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

// Two places. The NEW one is `multivoid_identity.key` in the player data folder (coop/player_data:
// `multivoid` in the game's SaveGames), which a mod manager's update and a reinstall leave alone. The
// OLD one is the mod's own folder (ue_wrap::paths::ModDataDir), where builds before wrote it: that
// file, or, when it is missing or another account's, the account's own key beside it
// (`multivoid_identity_<account>.key`). A key at the old place is moved to the new one, and a copy
// of the same key left at the old place is removed at every later load. Both places keep the file
// under a private access list (this account and the system, nothing inherited), re-applied at every
// load. Never in the ini: inis get pasted into bug reports.
//
// The file holds the seed sealed to this Windows install (`sealed=`, identity_seal.h), or plain
// (`key=`) where the machine id could not be read when it was written and in every file of an older
// build. The old place reads both. The new place, when it is not the mod's folder, reads a plain key
// only when it is bound to this PC: no build writes another one there, so it came with somebody's
// saves.
using peer_identity::kPrivKeyBytes;

// A PROVISIONAL key. The old folder's key file may be refused without Windows saying whose it is: this
// account's and blocked for now, or another account's. A throwaway key each start would lose the second
// account its place, a final new key would lose the first one its own. So this account's own key file
// there, or a new key, is written to the new place sealed with one more line, `provisional=1`, and
// nothing at the old place is touched. Every start with such a file looks at the old folder's key again:
// gone or another account's, the line is dropped; opened, and not known to be another account's (this
// account's own file there holds the key in use, or the folder key's owner reads as somebody else), it is
// the player's and takes the new place, the provisional one set aside by name; else nothing changes.

// What a key file's text holds. The key bytes are wiped when it goes.
struct KeyText {
    bool sealed = false;
    uint8_t priv[kPrivKeyBytes]{};                 // the plain form
    uint8_t blob[identity_seal::kSealedBytes]{};   // the sealed form
    std::string bound;                             // the `bound=` value, "" = no such line
    bool provisional = false;                      // a `provisional=1` line
    ~KeyText();
};

// What a file is worth. Denied is a file that is there, that the open refused, and whose owner is this
// account: blocked. OwnerUnread is a refused file whose owner cannot be read, so it may be ours or
// another account's. Others is a refused file whose owner reads and is another account, which the
// account fallback exists for. Unreadable is any other failure to open or read a file that may well be
// there (a sharing violation from a scanner holding it, a device error). Foreign is a key that is not
// this machine's, Damaged a file that holds no key (empty, cut short, edited) or a seal of this machine
// that does not verify, Unjudged a file that cannot be judged (a sealed one with no machine id or a
// refused crypto call).
enum class ReadResult { Loaded, Missing, Denied, OwnerUnread, Others, Unreadable, Foreign, Damaged, Unjudged };

// What a refused open is worth, from the owner's SID as read ("" = it could not be read) and this
// account's. Others only for an owner that reads and is another account: Windows' Administrators,
// the owner of a file an elevated process made, counts as ours. An account that cannot be named ("")
// compares with nothing: Denied. Pure.
ReadResult DeniedResult(const std::vector<uint8_t>& owner, const std::vector<uint8_t>& user);

// The name of the mutex one load at a time holds over a player data folder; one folder, one name,
// however it is spelled. Empty when it cannot be made. Pure.
std::wstring LockName(const std::wstring& dataDir);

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
// a hash of this account's SID. Read only. Empty when nothing resolves.
std::wstring AccountKeyFilePath();

// The file name of an account's own key: a hash of the account's SID bytes and nothing else, so two
// accounts on one install stay two players. Empty when the SID is empty or the hash fails.
std::wstring AccountKeyFileName(const uint8_t* sid, size_t n);

// The file's text to what it holds: the first `key=` or `sealed=` line decides the form, the first
// `bound=` line is `out.bound`, a `provisional=1` line sets `out.provisional`. False when neither key
// line gives a usable value. Pure.
bool ParseKeyText(const std::string& text, KeyText& out);

// The binding's verdict. `fileBound` is the file's `bound=` value ("" = no such line), `want` this
// machine's BindingValue (`none` = its id could not be read). Pure.
Binding JudgeBinding(const std::string& fileBound, const std::string& want);

// What a parsed file is worth on the machine whose id is `machineGuid` ("" = unreadable): Loaded
// (`priv` filled), Foreign, Damaged or Unjudged. With `boundPlainOnly` a plain key loads only when it
// is bound to this machine: `none` or no bound line is Foreign, and another bound value with no
// machine id to compare it with is Unjudged. Pure.
ReadResult Judge(const KeyText& text, const std::string& machineGuid, uint8_t priv[kPrivKeyBytes],
                 bool boundPlainOnly = false);

// One read of a key file.
struct KeyRead {
    ReadResult result = ReadResult::Missing;
    bool sealed = false;       // the form on disk, when parsed
    std::string bound;         // its `bound=` value
    unsigned long error = 0;   // the OS error of a failed open or read
    bool provisional = false;  // a sealed file that loaded carries the line; a plain one never counts
};

// Reads `path`, parses it and judges it (`boundPlainOnly` as Judge's); `priv` is filled on Loaded.
KeyRead ReadKeyFile(const std::wstring& path, const std::string& machineGuid, uint8_t priv[kPrivKeyBytes],
                    bool boundPlainOnly = false);

// Writes the key under the private list, which rides the create of the temporary and stays with the
// file through the move, so the file never exists with a wider one, not even for the instant between
// a create and a set. Sealed to `machineGuid`, opened again in memory before anything is written; the
// plain form with `bound=none` when the id is empty. False when the seal cannot be made
// (`errorOut` = ERROR_ENCRYPTION_FAILED, nothing written) or the write fails, `errorOut` carrying the
// OS error so the caller can tell a folder that refuses a write from a create-only that lost. CreateOnly
// fails with ERROR_ALREADY_EXISTS when the file is there (a second copy of the game wrote first).
// `provisional` adds the line, to the sealed form only.
bool WriteKeyFile(const std::wstring& path, const uint8_t priv[kPrivKeyBytes], const std::string& machineGuid,
                  unsigned long* errorOut, coop::atomic_file::Mode mode, bool provisional = false);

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
    peer_identity::KeyPlace where = peer_identity::KeyPlace::SavesFolder;  // Temporary, Unsaved: what failed
    bool provisional = false; // the key stands in for one that may be this account's: nothing old is removed
};

// The files of one load.
struct Places {
    std::wstring newFile;  // "" = no player data folder: nothing is written or deleted
    std::wstring oldFile;  // "" = the mod has no folder
    std::wstring account;  // "" = cannot be named
    bool same = false;     // the player data folder is the mod's own
    bool ownOnly = false;  // a second player's (coop/player_data/player_data_dir.h): no old place is read, written
                           // or cleared
    // A selftest's: an answer here stands for a refused open of that file.
    std::function<std::optional<ReadResult>(const std::wstring&)> refused;
    // A selftest's: the owner of the old folder's key ("" = unreadable). Unset, the file is asked.
    std::function<std::vector<uint8_t>()> folderKeyOwner;
    bool quiet = false;    // a selftest's: nothing is logged
};

// The load over named files, on the machine whose id is `machine`: Resolve's order without its lock,
// its private list re-applied and its old copies removed. For Resolve and the boot selftest.
Resolved ResolveAt(const Places& places, const std::string& machine, uint8_t priv[kPrivKeyBytes]);

// The boot checks of a load over two scratch folders of made-up keys, accounts and machine id, once per
// process: `identity places selftest: ALL PASS (N checks)`, or one FAIL line per failing check.
bool RunPlacesSelftest();

// Finds or makes this session's seed and does what the answer asks on disk, in this order. The new
// place opens: it is used (a plain file there is sealed in place). It cannot be read or judged:
// temporary. It is not this machine's or damaged: set aside by name, then as if absent. Absent: the old
// place's key is written to the new one, read back and compared; an old place that cannot be read ends
// temporary; an old folder key that is refused with its owner unread makes the new place's key
// provisional; an old file that is not this machine's is left where it is; otherwise a key is made at the
// new place. Any create-only write that lost to another writer reads again from the top. A provisional key
// asks the old folder's key at every load (above).
// Once the new place gave a key that is not provisional, every old file holding the same one is removed,
// with the temporaries of dead games at both places. `dataDir` is the player data folder, "" when there
// is none to use: then the old place is read and nothing is written or deleted. One load at a time over
// one `dataDir` (LockName); a lock not got in 10 s ends temporary. When `dataDir` is the mod's own
// folder, the two places are one file. Logs why whenever the answer is not the plain case; names a key
// left beside the executable.
Resolved Resolve(uint8_t priv[kPrivKeyBytes], const std::wstring& dataDir);

// The line that ends a load, once the caller has the key's id and dial string.
void Report(const Resolved& found, const std::string& guid, const std::string& dial);

}  // namespace coop::net::identity_key_file
