// coop/moderation/moderation.h -- host-side player-admin actions: kick, ban, unban, teleport.
//
// The command handlers (coop/commands/moderation_commands) are the callers, and the dispatcher
// decides who may run them, on an offline id, and on an id no record names (the console alone):
// a verb here never asks the permission system. Each verb runs on the
// GAME THREAD, synchronously, and returns a ModResult the handler turns into the caller's reply.
//
// A verb acts only inside a running HOSTED session (HostedSessionRunning): defence in depth,
// because a destructive kick or ban must never run off a client or after a hosted session ended
// even if a future caller misuses it. Outside one it does nothing and says NoSession.
//
// Ban keys: the PROVED player id and an enforceable address (when one was stored: a direct path,
// never loopback or a relay), both checked at the identity proof through the injected
// NetHooks::banCheck. Principle 7: policy over a policy-free net layer, which never calls us.

#pragma once

#include "coop/text/utf8_codec.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace coop::net {
class Session;
enum class EndReason : uint8_t;
}

namespace coop::moderation {

// THE TOKEN. Every slot-addressed destructive action takes a PlayerToken, not a bare slot, and
// the token is in the SIGNATURE so a tokenless call does not compile -- the defence cannot be
// forgotten at a call site.
//
// The measured defect it closes: a ban's target slot was captured when its modal OPENED, then
// executed after an arbitrary typing delay, while slots recycle lowest-free. A permanent ban
// could therefore land on the SUCCESSOR -- a different person who merely inherited the seat.
// The UI now names the person by the proved player id (an id survives slot reuse), and the
// command handler builds the token from the player record of the moment the command runs.
//
// A token is (slot, playerNo, generation) read from ONE ledger row. The generation is validated
// against the LIVE net-layer authority at execution time, so a stale capture fails CLOSED.
// Validating playerNo against playerNo inside the same mirror would fail OPEN and merely narrow
// the window to a tick.

// The captured identity of a moderation target. Build it with TokenFor from the ledger row.
struct PlayerToken {
    int      slot = -1;
    uint16_t playerNo = 0;   // for the log lines and the ledger check
    uint32_t generation = 0; // what the net layer validates against
    bool valid() const { return slot >= 1 && playerNo != 0 && generation != 0; }
};

// Build a token from a ledger row's fields. PURE and thread-free.
inline PlayerToken TokenFor(int slot, uint16_t playerNo, uint32_t generation) {
    PlayerToken t;
    t.slot = slot;
    t.playerNo = playerNo;
    t.generation = generation;
    return t;
}

// What a verb did. Done: it acted. NoSession: no running hosted session. Gone: the token's player
// is no longer in that seat. NoId: the target has no (valid) player id to key a ban on. NotBanned:
// an unban of an id that was not banned. Failed: the verb was refused by the engine side (a
// teleport the host's own body could not take). Same: a teleport whose two ends are one player.
// NoPosition: a teleport whose destination has no readable position. Seated: a teleport whose subject occupies a
// seat in the host's own table (a seat is left by the player, never by a move). NotMuted: an unmute
// of an id that was not muted. HostsRecord: a guest's mute, ban or lift against a record the host made.
// CallerSeated, NoFirmGround: a teleport to a place a guest claims, whose guest holds a seat, or whose claim is no
// firm ground (coop/player/firm_ground).
enum class ModResult : uint8_t {
    Done, NoSession, Gone, NoId, NotBanned, Failed, Same, NoPosition, Seated, NotMuted, HostsRecord, CallerSeated,
    NoFirmGround
};

// The reason a kick or a ban carries when none was typed: it rides the close and a ban's record
// stores it.
inline constexpr char kKickDefaultReason[] = "kicked by host";
inline constexpr char kBanDefaultReason[] = "banned by host";

// Cache the Session pointer (used by the verbs). Called once at host boot, alongside the other
// modules' SetSession.
void SetSession(coop::net::Session* session);

// True while a hosted session runs in this process: the session pointer is set, the session is
// running and its role is Host. The one answer to "is there a running hosted session". Game
// thread; logs nothing.
bool HostedSessionRunning();

// The session while a hosted session runs, else null: what a verb module beside this one (mute) acts
// through. Game thread; logs nothing.
coop::net::Session* HostedSession();

// The slot's remote address as a ban key, or empty. An address is a ban key only when it is the
// player's own, on a direct path: GNS clears the address of an ICE-relayed path
// (p2p_ice.cpp:621-623) and an unknown path has none. The read is gated on `generation`, so it
// never names a successor. Any thread.
std::string EnforceableAddress(const coop::net::Session& s, int slot, uint32_t generation);

// Whether a ban of a player can refuse their address too, as the question before a ban shows it. Known: the host holds
// an address a ban can name. None: it holds none, so only the id is refused. HostDecides: a guest's case, which is never
// told an address; the queries below answer Known or None.
enum class AddressState : uint8_t { Known, None, HostDecides };
// The state an address stands for: Known for one a ban can name (ban_list::IsBannableAddress). PURE.
AddressState AddressStateFor(std::string_view address);
// The seated player of `slot`, by the address BanPlayer would take now; None outside a hosted session. Game thread.
AddressState AddressStateOf(int slot);
// The record of `id` in seen_players, by the address BanOffline would take; None for an id with no record. Any thread.
AddressState AddressStateOfRecord(const char* id);

// The id the identity proof established for player `playerNo` in `slot`, read by the generation that row was born from:
// the word a command line names that player with, seated or not. Empty when the seat has changed hands, nothing is proved
// yet, or no hosted session runs. Game thread.
std::string ProvedIdOf(int slot, uint16_t playerNo);

// The text a kick's or a ban's close carries. A guest's holds their name and the typed reason apart, the reason empty
// when none was typed, so the reader writes the line in their own language: the end's own sentence names nobody (MTA's
// KickPlayer names the admin, CStaticFunctionDefinitions.cpp:11903). `makerNick` is empty for the host, whose close
// keeps the typed reason, else the verb's default. Control characters leave both parts, so neither holds the
// separator between them. PURE.
inline constexpr char kMakerSeparator = '\x1f';
inline std::string CloseText(std::string_view makerNick, std::string_view typed, std::string_view fallback) {
    const std::string name = coop::text::SanitizeUtf8(makerNick.data(), makerNick.size());
    const std::string reason = coop::text::SanitizeUtf8(typed.data(), typed.size());
    if (name.empty()) return reason.empty() ? std::string(fallback) : reason;
    return name + kMakerSeparator + reason;
}

// A close's text as its reader takes it apart. `maker` is filled only when the text holds exactly one separator with a
// name before it, and `reason` is then what follows. Any other text has no maker and is all `reason`. Both are filtered
// of control characters. PURE.
struct CloseParts {
    std::string maker;
    std::string reason;
};
inline CloseParts ReadCloseText(std::string_view text) {
    const size_t at = text.find(kMakerSeparator);
    if (at != std::string_view::npos && text.find(kMakerSeparator, at + 1) == std::string_view::npos) {
        CloseParts parts{coop::text::SanitizeUtf8(text.data(), at),
                         coop::text::SanitizeUtf8(text.data() + at + 1, text.size() - at - 1)};
        if (!parts.maker.empty()) return parts;
    }
    return {std::string(), coop::text::SanitizeUtf8(text.data(), text.size())};
}

// Disconnect the captured player; CloseText of `reason` (may be null or empty) rides the close. `by`, here and on the
// two bans, is the maker's proved id, "" for the host.
// Gone when the target has since left or been replaced -- see the token note above.
ModResult KickPlayer(const PlayerToken& token, const char* reason, const char* by);

// KickPlayer with the end reason the kicked player sees: the same checks, the same Gone, `why` as the free detail (null
// or empty reads kKickDefaultReason). KickPlayer is this with EndReason::KickedByHost. MTA's KickPlayer names the
// responsible party and a reason (CStaticFunctionDefinitions.cpp:11876); ours is a typed end-reason row plus a free
// detail, which the localized client shows beside the row's own sentence.
ModResult KickPlayerWithReason(const PlayerToken& token, const char* why, coop::net::EndReason code);

// Permanently ban the captured player by the id their identity proof established and, when
// `byAddress` is set and the host saw their own address on a direct path, that address too; then
// kick them -- MTA's order in CStaticFunctionDefinitions::BanPlayer. Divergence: MTA's BanPlayer/
// AddBan also kick every seated player matching the ban's IP (CStaticFunctionDefinitions.cpp:
// 11998-12001, :12157-12170, under mtasa-blue's Server/mods/deathmatch/logic); ours kicks the
// banned id only, because bystanders at a shared address (a household router, a carrier address) keep their
// session and meet the refusal at their next proof -- the named cost, undone by Unban.
// The ban survives host restarts and is checked at the identity proof of every future join;
// `reason` is stored on the record and rides the banned player's close (null/empty reads
// kBanDefaultReason, applied before the ban is stored).
// Gone -- writing no ban and kicking nobody -- if the slot no longer holds the captured player;
// NoId if it does but their identity proof has not landed. This is the whole point of the token:
// a permanent ban is the least reversible thing the host can do, so it must never land on
// whoever happens to hold the seat now.
ModResult BanPlayer(const PlayerToken& token, const char* reason, bool byAddress, const char* by);

// Permanently ban a player id nobody seated holds (an offline player, or one never seen here:
// MTA bans a serial it has not seen). `id` is 32 hex digits, lowered here; NoId for anything
// else. The nick and last enforceable address come from coop::seen_players when it has a record
// (the address only when `byAddress`), else the ban has an empty nick. A matching player still
// seated is kicked (by id only; see the BanPlayer note on MTA's wider IP kick). Who may ban an
// id with no record is the dispatcher's rule (its GateOffline step: the console only), not this
// verb's.
ModResult BanOffline(const char* id, const char* reason, bool byAddress, const char* by);

// Remove a ban. NotBanned for an id that was not banned. `by`, here and on the two bans, is the maker's proved id,
// "" for the host; a guest's ban holds the id alone, never an address (coop/moderation/record_maker).
ModResult Unban(const char* playerId, const char* by);

// One end of a teleport: slot 0 is the host (playerNo and generation unused); a slot from 1 is a
// client, captured the way a PlayerToken is, from one ledger row.
struct TeleportEnd {
    int      slot = -1;
    uint16_t playerNo = 0;
    uint32_t generation = 0;
    // A destination only: the place is a pose a guest claims, so the subject lands only on firm ground there.
    bool     guestsClaim = false;
};

// Whether two ends are one player: the slot names the seat, and a client end that went stale is
// refused as Gone before this is asked. PURE and thread-free.
inline bool SameEnd(const TeleportEnd& a, const TeleportEnd& b) { return a.slot == b.slot; }

// Move `subject` to where `dest` stands now. Each client end is validated like a token, against the session's
// generation and the ledger's playerNo, and the generation is read again where the order is sent, so a successor
// admitted after the call is never moved. In order: NoSession, Gone for a stale end, Same for one player, Seated for a
// subject in a seat, NoPosition when the destination's pose cannot be read, then for a guest's claim CallerSeated and
// NoFirmGround (the subject is put on the floor the host's own world holds under the claim, not at the claimed
// height), Failed when the move was not made (the host's own body cannot take it, or the order was not sent), Done
// once the move is made or the order is sent.
ModResult TeleportPlayerTo(const TeleportEnd& subject, const TeleportEnd& dest);

}  // namespace coop::moderation
