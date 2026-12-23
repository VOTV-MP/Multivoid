// coop/net/peer_identity.h -- the durable player identity: one Ed25519 keypair per install,
// whose public key is the peer's network identity. The transport's generic identity holds exactly
// 32 bytes, so the raw key fits it with nothing left over, and the 32-char guid every store uses
// is derived from the key, never asserted by the peer that wants to be called by it; it needs no
// authority, no minting and no master round trip, so it covers the direct and LAN lanes too. What
// this module does not do: the transport binds a cert's identity string and its key to nothing, so
// a peer can present a victim's public key as its identity while signing with its own cert key and
// pass every check the library makes; the admission challenge in coop/net/peer_admission.h, where
// a peer must sign with the key its identity names, is what makes the identity mean anything. Sign
// and Verify are pure and re-entrant, touching only the immutable key loaded at boot. The key file
// is beside the game's saves (SaveGames\multivoid), never in the ini (inis get pasted into bug
// reports), sealed to the Windows install it was made on (coop/net/identity_seal.h), under a private
// access list of its own (this account and the system, nothing inherited) re-applied at every load,
// so one Windows account is one player. A key an earlier build left in the mod's folder is moved
// there; a key from another machine is set aside and a new one made (coop/net/identity_key_file.h).

#pragma once

#include <array>
#include <cstdint>
#include <string>

class ISteamNetworkingSockets;

namespace coop::net::peer_identity {

inline constexpr int kPubKeyBytes  = 32;  // Ed25519 public key == GNS k_cbMaxGenericBytes
inline constexpr int kPrivKeyBytes = 32;  // the seed; the transport's key type takes 32
inline constexpr int kSigBytes     = 64;  // Ed25519 signature

using PubKey = std::array<uint8_t, kPubKeyBytes>;
using Sig    = std::array<uint8_t, kSigBytes>;

// Load the durable keypair, generating and persisting one on first launch. One thread, once, at boot:
// it waits, before taking any lock, for the player data folder to be published (coop/player_data),
// asking `stopping` (the process is going down; may be null) each 50 ms. A file that may hold the key
// and cannot be read, or a place that refuses the write, leaves a key for this session only. False
// only when no key could be established at all, in which case the session must not start, since an
// identity-less peer cannot be admitted anywhere.
bool Load(bool (*stopping)());

// What the player is told after Load (ui/identity_notice): the key is this session's only because a
// file that may hold the player's could not be read, or because a new one could not be saved; and what
// it was that failed: the key file beside the saves, the one in the mod's own folder, this account's own
// key file in that folder, or the turn over the key that another game held.
enum class KeyTrouble : uint8_t { None, Unread, Unsaved };
enum class KeyPlace : uint8_t { SavesFolder, ModFolder, AccountFile, Lock };
struct KeyHealth {
    KeyTrouble trouble = KeyTrouble::None;
    KeyPlace where = KeyPlace::SavesFolder;
};
KeyHealth LocalKeyHealth();

// Our own public key, and the 32-char lowercase-hex guid derived from it. Zero before a successful
// load: a zero key is nobody's, and is compared with no peer's. Any thread.
const PubKey& LocalPublicKey();

// This install's player id: the 32 lowercase hex the guid above is, as a copy; empty before a
// successful load. The guid is written by Load() on the boot thread, so a mutex takes the write and
// this read; no second derivation exists, a caller never hashes the public key itself. Any thread.
std::string LocalGuid();

// Our identity as the transport renders it: a prefix plus 64 lowercase hex, 68 chars. The
// string the P2P lane rendezvouses on: the host publishes it to the master and a joiner
// parses it back into the identity it dials, so it is the same value as the public key, not a
// second name for the same peer. Empty before a successful load. The routing name and the
// provable name are one value: as two, the master minted an ephemeral name per session and
// the P2P start installed it, silently overwriting the durable identity installed at start,
// so on the primary transport the key identity never reached the wire; keeping both would be
// two implementations of one concept. The cost, stated: the master and the signaling relay
// see a value stable across sessions where they saw a fresh one each time, and a permanent
// self-asserted name can be squatted, so the relay now proves every registration; the
// residual on a plaintext signaling leg remains.
const std::string& LocalIdentityString();

// The inverse of the above: the rendered form to the 32 key bytes it names. False for
// anything not exactly that form, so a caller cannot end up comparing against a half-parsed
// key. It lives here, beside the renderer, since a second hex codec elsewhere is the drift
// class this project keeps paying for, and its one caller compares the result byte-wise
// against the key on a socket. Never compare the strings: the transport renders an identity
// its own way, the guid is a different value entirely, and a string comparison would silently
// answer not-equal for two spellings of the same key.
bool PublicKeyFromIdentityString(const std::string& identity, PubKey& out);

// Cryptographic random bytes from the OS. Exposed because the admission exchange's nonces
// must come from the same source as the keys, not a second generator picked later. False if
// the OS refused, and a caller that cannot get randomness must fail rather than proceed with
// a weak nonce.
bool RandomBytes(void* out, size_t len);

// The rendered identity of any public key: "gen:" and its 64 lowercase hex digits, the form
// LocalIdentityString holds for our own key and PublicKeyFromIdentityString reads back. One builder
// for the local key and for a host's, so no second spelling of a key exists. Pure.
std::string FingerprintOf(const PubKey& pub);

// The canonical short form of any identity (a hash prefix of the public key, 32 lowercase hex
// chars), used by the host to name a remote peer's stored rows. Pure; empty if the key is not
// plausible.
std::string GuidForPublicKey(const PubKey& pub);

// Install our identity into the transport for this process, as a generic-bytes identity
// carrying the raw public key (the .cpp records why it is not a certificate). Must be called
// after the transport init and before any listen or connect, and nothing may reset the
// identity after it; see LocalIdentityString for the overwrite that made that sentence
// necessary. It loads nothing: before Load it refuses. False on any failure, and the caller
// must not start a session that would present a different identity than it signs with.
bool InstallInto(ISteamNetworkingSockets* sockets);

// Sign or verify a domain-separated challenge blob. Verify takes the 32 identity bytes the
// caller read off the connection, so the question it answers is exactly whether this peer
// holds the key its identity names.
Sig  SignBlob(const uint8_t* data, size_t len);
bool VerifyBlob(const PubKey& pub, const uint8_t* data, size_t len, const Sig& sig);

// The un-gated arithmetic and crypto selftest, run once per process (a later call returns the
// first run's verdict, silently); logs an all-pass line or one failure line per failing check.
// Deliberately impossible to switch off, for the same reason the movement ledger's is: a wrong
// verdict here does not crash, it either locks every honest player out or admits anyone, and
// both read as working from outside.
bool RunSelftest();

// The key file's binding checks: the machine fingerprint against a fixed vector, the verdict for every
// state of file and machine, the file text's parse, the seal, and the load over two scratch folders. Run
// once at boot, beside Load() (the harness), since the answer to "is this key file this machine's" is
// needed before a session exists; a later call returns the first run's verdict silently.
bool RunBindingSelftest();

}  // namespace coop::net::peer_identity
