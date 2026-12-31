// coop/session/player_handshake.h -- the Player-Element mirror exchange (Join and AssignPeerSlot)
// and the per-slot identity announcements. The host stamps its local Player Element id into
// the AssignPeerSlot it issues, each peer's Join carries its own element id, and the receiver
// binds a mirror for the sender's slot, so every peer's element registry agrees on the id of
// each Player Element. Per-slot identity state (nickname, guid, skin, the join-announced latch)
// lives in the roster ledger; this module owns the local nickname, the host's per-slot Join-sent
// latch and the client's own connect-edge Join latch -- properties of the link rather than of the
// person. Teardown is a ledger row transition, which fires on a replacement as well as a departure.
// Game thread only.

#pragma once

#include "coop/net/session.h"
#include "coop/net/skin_record.h"

#include <cstdint>
#include <string>
#include <vector>

namespace coop::player_handshake {

// The display-name cap, with one owner: SanitizeNickname enforces it and the nickname arbiter
// sizes its suffix variants against it, so a variant is never longer than a name the sanitizer
// would accept.
inline constexpr size_t kNickMaxChars = 20;

// SanitizeNickname's composing and trims, asserted at boot: a non-idempotent sanitizer shows one
// name on the host and another on every client.
bool RunNicknameSanitizerSelftest();

// Each real builder's bytes of the player-choice packets, the roster row and the Join run through their own receive
// check at boot: a check stricter than its builder would refuse an honest packet.
bool RunBuilderRoundTripSelftest();

// Set the local player's requested display name, what the person typed in the browser or the
// ini, sanitized on the way in by the sanitizer that also runs on inbound peer names. Also sets
// the displayed name: until a host says otherwise, what you asked for is what you are.
void SetLocalNickname(const std::wstring& nick);

// Adopt the display name the host assigned us; the host sees every name at once, so uniqueness
// is its call. It arrives on our own roster row. The assigned name is kept, not borrowed:
// adopting writes the displayed name, the requested name and the ini, so the next session asks
// for the assigned name and a later duplicate is the one renamed. That makes the ledger's
// freedom from ghost rows load-bearing, since a rename earned by colliding with your own
// un-reaped row would persist; the ledger's reconcile runs its death pass first.
void AdoptCanonicalNickname(const std::wstring& canonical);

// The local player's displayed name: the host-assigned one once joined, the requested one
// before. Game thread only (a reference to a game-thread string). Every surface that prints
// our name derives from it.
const std::wstring& LocalNickname();

// The requested name, what we ask a host to call us; only the Join payload uses it.
const std::wstring& RequestedNickname();

// Host-side read of a peer's storage GUID by slot: hex(SHA-256(pubkey)[0..16]) of the key the
// peer proved at admission, copied into the roster row when its Join lands. Empty on a client,
// and on a host until the Join arrives. Game thread only.
const std::string& GuidForSlot(int slot);

// True iff `guid` is exactly 32 hex characters. The GUID becomes a host filesystem path
// component (<mod data dir>/coop_players/<guid>.json), so a remote-supplied one is validated to
// this charset before use, which is what keeps a hostile Join from steering a file write outside that
// directory. Used at the wire boundary and in the path builder. Pure; any thread.
bool IsValidGuid(const std::string& guid);

// Announce the local player's skin record mid-session: client to host, host to every ready
// client. The at-join announce needs no call; the Join builder reads local_body::LocalSkinRecord.
// Game thread only.
void AnnounceLocalSkin(coop::net::Session& session, const coop::net::SkinRecord& record);

// Handle a delivered SkinChange ([u8 slot][skin record]). Host: the sender must match the
// slot; an unchanged record costs a compare, and a changed one is stored (coop/player/skin_shown puts
// what it shows on the puppet) and re-sent to the other clients at the kind's pace, the newest kept
// past it (TickPrefs). Client: host-only sender, stored. True when recognised.
bool HandleSkinChange(coop::net::Session& session,
                      const coop::net::Session::ReliableMessage& msg);

// Announce the local plate visibility mid-session, with the same trust and relay shape as the
// skin. The at-join state rides the prefs flags byte of the Join. Game thread only.
void AnnounceLocalNameplate(coop::net::Session& session, bool visible);

// Handle a delivered NameplateChange ([u8 slot][u8 visible]). Host: sender-checked, then as the
// skin: a changed ask stored and conformed at the kind's pace; client: host-only sender, stored.
// True when recognised.
bool HandleNameplateChange(coop::net::Session& session,
                           const coop::net::Session::ReliableMessage& msg);

// Host: `slot`'s plate is drawn hidden only while its player asked for that and holds multivoid.plate.hide
// (no proved id yet: shown). A drawn value that changes is stored and sent to the others; else nothing
// happens. Called where the ask arrives and where the player's rights are computed again. Game thread.
void ConformPlate(coop::net::Session& session, int slot);

// Announce the local nick colour mid-session, the same shape; packed 0 resets to the default.
// The at-join state rides the [has][r][g][b] field of the Join. Game thread only.
void AnnounceLocalNickColor(coop::net::Session& session, uint32_t packed);

// Handle a delivered NickColorChange ([u8 slot][u8 has][r][g][b]), the same trust shape. True
// when recognised.
bool HandleNickColorChange(coop::net::Session& session,
                           const coop::net::Session::ReliableMessage& msg);

// The `net.nick` row changed while a session runs: the name is changed for everyone now. The host gives its own name out
// itself; a client asks with a NickChange and shows its new name when its roster row brings it, so a row that was already on
// the way cannot put the old one back. Install keeps the session and subscribes the row once. Game thread.
void InstallNickRow(coop::net::Session* session);

// Handle a delivered NickChange ([u8 slot][u8 len][name]). Host: checked, the sender must match the slot and have joined,
// then the name is sanitized, given out by the arbiter, stored on the ledger row and sent at the skin's pace, the newest
// kept past it (TickPrefs); a muted sender's newest waits for the mute's end. A refused one is answered with the sender's
// row. A client takes none. True when recognised.
bool HandleNickChange(coop::net::Session& session,
                      const coop::net::Session::ReliableMessage& msg);

// Host: what `slot`'s newest name waits for: the end of its mute, or a token of its pace. Game thread.
enum class NameWait : uint8_t { Nothing, Mute, Pace };
NameWait NameWaitsFor(int slot);

// Reset the per-slot caches; called from event_feed's session start, so a stop and start in one
// process sees clean state.
void Reset();

// The per-tick connect-edge Join sender for one slot; event_feed detects the edge and calls
// this. The payload and its built flag are lazy state shared across the slot loop, so the
// conversion and allocation are not paid every pump tick once every slot has our Join. Holds
// off, without latching, while the local Player Element id is not yet allocated (the window
// after AssignPeerSlot, about one pump tick); a no-op for a slot that already has it.
void MaybeSendJoinToSlot(coop::net::Session& session, int slot,
                          std::vector<uint8_t>& joinPayload,
                          bool& joinPayloadBuilt);

// The Join this peer sends about itself, for its element `selfEid`: [u32 eid][nick][skin][flags][colour][game]
// [build claim][game build]. MaybeSendJoinToSlot's payload, and the hostile drill's repeated Join. Game thread.
void BuildJoinPayload(uint32_t selfEid, std::vector<uint8_t>& out);

// Host: the Joins from `slot`'s occupant that passed the version gate and were answered; cleared with the
// occupant. The hostile drill's repeat_join arm reads it. Game thread.
uint32_t JoinsAnswered(int slot);

// Host: the SkinChange, NameplateChange, NickColorChange or NickChange values applied for `slot`'s occupant (stored and
// re-sent); cleared with the occupant. The hostile drill's keep_latest arm reads it. Game thread.
uint32_t PrefApplies(int slot, net::ReliableKind kind);

// Host: the SkinChange, NameplateChange, NickColorChange or NickChange packets of `slot`'s occupant refused (a size, a slot, a flag,
// a name length, a name, a slot not its own), and the answers sent it with the host's value; cleared with the occupant.
// The hostile drill's prefs_malformed arm reads them. Game thread.
uint32_t PrefRefusals(int slot, net::ReliableKind kind);
uint32_t PrefAnswers(int slot, net::ReliableKind kind);

// Each tick after the roster reconcile and before the drain (event_feed::Update): the display prefs' refusal log
// is flushed, and on the host a client's newest skin, nameplate, nick colour or name change that arrived past its budget
// is applied once the budget allows it. Game thread.
void TickPrefs(net::Session& session);

// Person-state teardown is driven by the roster ledger's row transition, which fires on a
// replacement as well as a departure; a disconnect callback cannot see a slot recycled between
// two ticks. Registers the module's subscribers once.
void InstallLedgerSubscribers();

// The nickname for a peer slot: a thin read of the ledger row with the placeholder fallback
// applied.
const std::wstring& NicknameForSlot(int slot);

// Host: assert the current roster to every ready client, at about 1 s for the first 10 s after
// a roster change and 5 s after, so a row lost in the join-time burst heals within the seconds
// a joiner is looking at the player list. Game thread, once per pump tick.
void PulseRosterRows(coop::net::Session& session);

// Host: arm the pulse's fast window after a roster change.
void MarkRosterChanged();

// Client: called the instant AssignPeerSlot stamps our slot, to apply roster rows that arrived
// before we knew which slot was ours.
void OnLocalPeerIdStamped(coop::net::Session& session);

// The second phase of the join announcement: the Join announces that a peer is connecting, and
// this, called from the puppet spawn path, announces that it joined, the moment the body is
// visible. Role-aware: on a client, slot 0 is the host whose game we joined. The caller
// announces the client role unconditionally and the host role once the slot is world-ready (a
// pre-world pose can spawn the puppet early; OnClientWorldReady covers that order). Latched
// once per join, so the two seams never repeat. Game thread.
void AnnouncePeerSpawned(net::Role role, int slot);

// Host-side cover for the reverse order, fired when a client's ClientWorldReady lands: if the
// slot's puppet already spawned (a pre-world menu pose), world-ready is the moment it becomes
// the real joiner, so the line is announced now under the same latch. In the normal order this
// is a no-op. Game thread.
void OnClientWorldReady(int slot);

// Handle a delivered Join: parses the sender's element id, then the length-prefixed UTF-8
// nickname, sanitises it, sets the puppet's nameplate and posts the feed entry. True when the
// message was a recognised Join, whatever the validation outcome; false when the payload is too
// short for the header.
bool HandleJoinMessage(coop::net::Session& session,
                       const coop::net::Session::ReliableMessage& msg);

// Handle a delivered AssignPeerSlot: stamps the client's slot and binds the host's mirror
// Player Element when the host element id is present and valid. The host self-assigns and refuses a
// client's copy at its receive edge (client_authorship.h). True when recognised; false on a short
// payload.
bool HandleAssignPeerSlot(coop::net::Session& session,
                          const coop::net::Session::ReliableMessage& msg);

// Host-side cross-peer identity broadcast, called from HandleJoinMessage once the joiner's
// mirror and nick are stored; MTA's initial-data-stream exchange: a PlayerJoined for the
// joiner to every other client, and one for every already-known client to the joiner. No-op on
// a client.
void BroadcastRosterFromHost(coop::net::Session& session,
                                   int joinerSlot,
                                   uint32_t joinerEid,
                                   const std::wstring& joinerNick);

// Client-side handling of a PlayerJoined describing a third peer: range-validates the eid,
// binds the peer's mirror Player Element and caches its nickname, so the puppet spawned later
// on the first relayed pose is born identified. The host originates these and refuses a client's copy at
// its receive edge (client_authorship.h).
// True when recognised; false on a short payload.
bool HandleRosterRow(coop::net::Session& session,
                        const coop::net::Session::ReliableMessage& msg);

// Re-decide what each slot shows (coop/player/skin_shown) on a 2 s throttle. ApplySkin early-outs when
// already applied, so a converged slot costs a few string compares, and a puppet whose apply
// deferred (the pak still mounting during the join window) heals instead of wearing the wrong
// body all session. Game thread.
void TickSkinConverge();

}  // namespace coop::player_handshake
