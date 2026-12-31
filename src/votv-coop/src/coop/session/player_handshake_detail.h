// coop/session/player_handshake_detail.h -- INTERNAL, src-tree only: the shared header for the
// player_handshake module's translation units. Nothing outside them may include it; the
// public module API is include/coop/session/player_handshake.h.
//
//   player_handshake.cpp          the Join, RosterRow and AssignPeerSlot identity handshake; the
//                                 per-slot identity fields live in the roster ledger's Row.
//   player_handshake_prefs.cpp    the live display-pref change family -- skin, nameplate and nick
//                                 colour: announce, forgery-guarded handle, a paced re-send.
//   player_handshake_version.cpp  the wire version gate: byte-equality on the version pair at the
//                                 top of the Join handler, plus the refuse close, popup and feed line.
//   player_handshake_signature.cpp  the signature that goes ahead of a client's Join, what the
//                                 host holds of it and its check.
//
// They are separate files because one was over the size rule, not because the boundary is
// deep; the module is one concept split for readability.

#pragma once

#include "coop/net/link_kind.h"
#include "coop/net/skin_record.h"
#include "coop/session/player_prefs_wire.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace coop::net { class Session; }

namespace coop::player_handshake {

// Store a peer's skin record: writes the roster ledger's Row::record (change-gated), which
// coop/player/skin_shown hears. A backup number this build does not know is said once an
// occupancy. Game thread only.
void StoreSkinForSlot(int slot, coop::net::SkinRecord record);

// A received record whose content the judge found false counts as nothing said; said once an
// occupancy of the slot. Game thread only.
void NoteFalseSkin(int slot);

// The display prefs' refusal log closed at a session's reset, its open window's sum said (defined in
// player_handshake_prefs.cpp).
void ClearPrefRefusals();

// How the receive checks of the player-choice bytes run: Exact, but for the drill's red arm (dev.prefs_check_legacy). One
// answer for the family's packets and the Join's prefs byte and colour flag (defined in player_handshake_prefs.cpp).
// The roster row has no Legacy: its reader reads the checked tail as a fixed layout.
coop::player_prefs_wire::Mode PrefsCheckMode();

// A roster row refused whole at the receive check, said through the family's refusal log (the sender is the host).
void RefuseRosterRow(const char* why);

// The wire builders of the player-choice packets and the roster row (defined in player_handshake_prefs.cpp and
// player_handshake_roster.cpp), shared so the boot selftest runs each one's bytes through its receive check.
std::vector<uint8_t> BuildSkinChangePayload(uint8_t slot, const coop::net::SkinRecord& record);
std::vector<uint8_t> BuildNameplateChangePayload(uint8_t slot, bool visible);
std::vector<uint8_t> BuildNickColorChangePayload(uint8_t slot, uint32_t packed);
std::vector<uint8_t> BuildNickChangePayload(uint8_t slot, const std::wstring& nick);
std::vector<uint8_t> BuildRosterRowPayload(uint8_t slot, uint16_t playerNo, uint32_t eid,
                                           coop::net::LinkKind linkKind, int16_t pingMs,
                                           uint8_t originContext, uint8_t buildMark, const std::wstring& nick,
                                           const coop::net::SkinRecord& skin, uint8_t prefsFlags, uint32_t packedColor);

// A roster row's fixed prefix: slot, playerNo, eid, link kind, ping, the occupancy's context and the build mark. The
// facts the host states widened the prefix rather than the tail: the tail (where the nick field starts) is checked whole
// (player_prefs_wire::CheckRosterTail) before the apply reads it, and the declared block that reads it is skipped for
// exactly the host row and the receiver's own row, the two rows this lane exists to populate.
inline constexpr size_t kRosterRowPrefixLen = 1 + 2 + 4 + 1 + 2 + 1 + 1;

// Host: the row of `describedSlot` as the ledger has it now, to every ready client at once or to one of them; the repair
// pulse re-asserts it (defined in player_handshake_roster.cpp). True when the one send was taken.
void AssertRosterRow(coop::net::Session& session, int describedSlot);
bool AssertRosterRowTo(coop::net::Session& session, int toSlot, int describedSlot);

// "<old> is now known as <new>", said where a known name of a player changed: on the host as it gives the name out, on a
// client as the roster row brings it (defined in player_handshake_prefs.cpp). Game thread.
void SayRenamed(const std::wstring& was, const std::wstring& now);

// Client: ask the host for a new name of our own (defined in player_handshake_prefs.cpp).
void AskNickOfHost(coop::net::Session& session, const std::wstring& nick);

// Keeps the session and subscribes once to the mutes, so a muted player's new name is given out when the mute ends
// (defined in player_handshake_prefs.cpp).
void InstallNameHold(coop::net::Session* session);

// A slot's Join carries its newest prefs: any change owed from before it is withdrawn, not applied after it
// (defined in player_handshake_prefs.cpp).
void WithdrawOwedPrefs(int slot);

// UTF-8 -> wide (defined in player_handshake.cpp; shared with the version
// gate's nick extraction).
std::wstring FromUtf8(const uint8_t* p, int len);

// The VT-inspired nickname sanitizer (defined in player_handshake.cpp; the
// version gate sanitizes the refused peer's nick for the host feed line).
std::wstring SanitizeNickname(const std::wstring& raw);

// wide -> UTF-8 (defined in player_handshake.cpp; the roster TU builds the same
// length-prefixed nick field the Join payload uses).
std::vector<uint8_t> ToUtf8(const std::wstring& w);

// Display prefs: the per-slot flags byte carried by Join and RosterRow, where bit 0 is "nameplate
// visible". Defined in player_handshake.cpp, which owns the bit layout.
uint8_t PrefsFlagsForSlot(int slot);
void StorePrefsFlagsForSlot(int slot, uint8_t flags);

// Nick colour: the self-describing [u8 has][r][g][b] field appended after the prefs byte. Defined
// in player_handshake.cpp.
void AppendNickColorField(std::vector<uint8_t>& out, uint32_t packed);
size_t ParseNickColorField(const uint8_t* p, size_t remaining, int slot);

// The signature ahead of the Join (player_handshake_signature.cpp). The client's send: true when the
// claim holds no signature or the send was taken, false to retry. The host's check, once per Join: the
// signature this connection sent verifies over the Join's hash (`joinSha`, 32 bytes) and this build's own
// game target and number. CloseSignatureOf: the connection's Join is here, so a signature after it is refused as
// late. ResetSignatureState clears what is held at a session's start.
bool SendBuildSignature(coop::net::Session& session, int slot);
bool PeerSignatureVerifies(coop::net::Session& session, int slot, const uint8_t* joinSha);
void CloseSignatureOf(coop::net::Session& session, int slot);
void ResetSignatureState();

// The WIRE VERSION GATE (player_handshake_version.cpp). Runs at the TOP of HandleJoinMessage,
// before any identity side effect: a pure pre-pass over the Join payload chain (eid, nick, skin,
// flags, colour, game target, build claim), byte-equality validation of the peer's game target --
// the build half is the packet header's protocol version, equal by construction -- on a host the
// verdict on the peer's build claim (its hash, and whether the signature it sent ahead verifies),
// and fail-closed on a malformed chain.
//
// Returns true when the Join was REFUSED, and the caller drops the message. On the host that means
// a Kick with the reason plus the deduped "<nick> was turned away" feed line; on a client it fails
// the join with a popup and lets the host's symmetric gate close the wire. A client judges no
// host's build claim. Game thread only.
bool ValidateJoinVersionOrRefuse(coop::net::Session& session, int senderSlot,
                                 const uint8_t* payload, size_t payloadLen);

// Register the roster TU's own ledger subscriber (arms the repair pulse on any
// occupancy change). Called from InstallLedgerSubscribers so there is ONE
// registration door for the whole module.
void InstallRosterPulseSubscriber();

}  // namespace coop::player_handshake
