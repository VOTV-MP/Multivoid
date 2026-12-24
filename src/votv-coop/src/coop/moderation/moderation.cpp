// coop/moderation/moderation.cpp -- see coop/moderation/moderation.h.

#include "coop/moderation/moderation.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/moderation/ban_list.h"
#include "coop/moderation/seen_players.h"
#include "coop/session/teleport_client.h"
#include "coop/net/link_kind.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/firm_ground.h"
#include "coop/player/roster_ledger.h"
#include "coop/player/players_registry.h"
#include "coop/text/utf8_codec.h"
#include "ue_wrap/core/hot_path_guard.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/types.h"

#include <windows.h>

#include <atomic>
#include <string>

namespace coop::moderation {

namespace {

std::atomic<coop::net::Session*> g_session{nullptr};

// Resolve the hosted session, or null with a log line, so every action is a no-op outside one.
coop::net::Session* HostSession(const char* action) {
    auto* s = HostedSession();
    if (!s) UE_LOGI("moderation: %s ignored -- no running hosted session", action);
    return s;
}

// The text a verb stores and sends: the typed reason, else the constant that stands in.
std::string ReasonOr(const char* reason, const char* fallback) {
    return (reason && reason[0]) ? std::string(reason) : std::string(fallback);
}

// The nick of the guest whose proved id is `by`; empty for the host, who has none here.
std::string MakerNick(const char* by) {
    coop::seen_players::Entry maker;
    if (!by || !by[0] || !coop::seen_players::FindByGuid(by, maker)) return {};
    return maker.nick;
}

// [dev] bring_floor_off, the red of coop/dev/helper_drill's bringfloor arm: a guest's claim is taken as it stands, and
// only in a process the test rig started, which carries the run's epoch.
bool FloorRuleOff() {
    static const bool off = coop::config::ResolveFlag(coop::config_registry::rows::bring_floor_off) &&
                            !coop::config::ReadEnv("VOTVCOOP_CAN_EPOCH").empty();
    return off;
}

std::string LowerAscii(const char* s) {
    std::string out(s ? s : "");
    for (char& c : out)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + ('a' - 'A'));
    return out;
}

// Whether a teleport end still names the player it was captured as: the host always; a client
// while the net layer's generation and the ledger's player number both still match its seat.
bool EndHeld(const coop::net::Session& s, const TeleportEnd& e) {
    if (e.slot == 0) return true;
    return TokenFor(e.slot, e.playerNo, e.generation).valid() &&
           s.peerGenerationForSlot(e.slot) == e.generation &&
           coop::roster_ledger::Get(e.slot).playerNo == e.playerNo;
}

}  // namespace

void SetSession(coop::net::Session* session) {
    g_session.store(session, std::memory_order_release);
}

// The one place the question is answered.
coop::net::Session* HostedSession() {
    auto* s = g_session.load(std::memory_order_acquire);
    if (s == nullptr || !s->running() || s->role() != coop::net::Role::Host) return nullptr;
    return s;
}

bool HostedSessionRunning() { return HostedSession() != nullptr; }

std::string EnforceableAddress(const coop::net::Session& s, int slot, uint32_t generation) {
    char a[64] = {};
    if (!s.GetPeerAddressWithToken(slot, generation, a, sizeof(a))) return {};
    if (!coop::ban_list::IsBannableAddress(a)) return {};
    const coop::net::LinkKind kind = s.LinkKindForSlot(slot);
    if (kind != coop::net::LinkKind::Lan && kind != coop::net::LinkKind::Direct) return {};
    // The kind read is not token-gated: the slot must still be the same occupancy after it.
    if (s.peerGenerationForSlot(slot) != generation) return {};
    return a;
}

AddressState AddressStateFor(std::string_view address) {
    return coop::ban_list::IsBannableAddress(address) ? AddressState::Known : AddressState::None;
}

AddressState AddressStateOf(int slot) {
    UE_ASSERT_GAME_THREAD("moderation::AddressStateOf");
    const coop::net::Session* s = HostedSession();
    if (!s || slot < 1 || slot >= static_cast<int>(coop::players::kMaxPeers)) return AddressState::None;
    return AddressStateFor(EnforceableAddress(*s, slot, s->peerGenerationForSlot(slot)));
}

AddressState AddressStateOfRecord(const char* id) {
    coop::seen_players::Entry e;
    if (!coop::seen_players::FindByGuid(id, e)) return AddressState::None;
    return AddressStateFor(e.ip);
}

std::string ProvedIdOf(int slot, uint16_t playerNo) {
    UE_ASSERT_GAME_THREAD("moderation::ProvedIdOf");
    const coop::net::Session* s = HostedSession();
    if (!s || slot < 1 || slot >= static_cast<int>(coop::players::kMaxPeers)) return {};
    const coop::roster_ledger::Row& row = coop::roster_ledger::Get(slot);
    if (row.playerNo != playerNo) return {};
    return s->ProvedGuidForSlotWithToken(slot, row.bornGeneration);
}

ModResult KickPlayer(const PlayerToken& token, const char* reason, const char* by) {
    const std::string why = CloseText(MakerNick(by), reason ? reason : "", kKickDefaultReason);
    return KickPlayerWithReason(token, why.c_str(), coop::net::EndReason::KickedByHost);
}

ModResult KickPlayerWithReason(const PlayerToken& token, const char* reason, coop::net::EndReason code) {
    UE_ASSERT_GAME_THREAD("moderation::KickPlayer");
    auto* s = HostSession("kick");
    if (!s) return ModResult::NoSession;
    if (!token.valid()) return ModResult::Gone;
    // The ledger's player number, as in the ban and the teleport: a slot whose roster row moved on
    // while the net layer's generation still matches is another player's seat.
    if (coop::roster_ledger::Get(token.slot).playerNo != token.playerNo) {
        UE_LOGW("moderation: kick of #%u skipped -- slot %d changed hands",
                static_cast<unsigned>(token.playerNo), token.slot);
        return ModResult::Gone;
    }
    const std::string why = ReasonOr(reason, kKickDefaultReason);
    if (!s->KickWithToken(token.slot, token.generation, code, why.c_str())) {
        UE_LOGW("moderation: kick of #%u (slot %d) did nothing -- they are already "
                "gone, or someone else now holds that slot",
                static_cast<unsigned>(token.playerNo), token.slot);
        return ModResult::Gone;
    }
    UE_LOGI("moderation: kicked #%u (slot %d)", static_cast<unsigned>(token.playerNo), token.slot);
    return ModResult::Done;
}

ModResult BanPlayer(const PlayerToken& token, const char* reason, bool byAddress, const char* by) {
    UE_ASSERT_GAME_THREAD("moderation::BanPlayer");
    auto* s = HostSession("ban");
    if (!s) return ModResult::NoSession;
    // The generation FIRST, before the proved id or the ledger is read: a stale token (the seat
    // changed hands) is Gone without touching anything that now describes the successor.
    if (!token.valid() || s->peerGenerationForSlot(token.slot) != token.generation) {
        UE_LOGW("moderation: ban of #%u ABORTED -- slot %d no longer holds that player, or "
                "their identity proof has not landed",
                static_cast<unsigned>(token.playerNo), token.slot);
        return ModResult::Gone;
    }
    // The proved id, token-gated: it is the ban's key, and reading a successor's id and writing it
    // to the permanent list is exactly the failure this path exists to prevent. Read before the
    // kick, which clears the slot.
    const std::string id = s->ProvedGuidForSlotWithToken(token.slot, token.generation);
    if (id.empty()) {
        UE_LOGW("moderation: ban of #%u refused -- slot %d has no proved identity yet",
                static_cast<unsigned>(token.playerNo), token.slot);
        return ModResult::NoId;
    }
    char nick[coop::text::kNickBufBytes] = {};
    coop::text::CopyUtf8ToBuffer(nick, coop::roster_ledger::Get(token.slot).nick);

    // The second abort: the ledger's player number, for a slot whose roster row moved on while
    // the net layer's generation still matches.
    if (coop::roster_ledger::Get(token.slot).playerNo != token.playerNo) {
        UE_LOGW("moderation: ban of #%u ABORTED -- slot %d now holds #%u",
                static_cast<unsigned>(token.playerNo), token.slot,
                static_cast<unsigned>(coop::roster_ledger::Get(token.slot).playerNo));
        return ModResult::Gone;
    }

    const std::string address = byAddress && KeepsAddress(by ? by : "")
                                    ? EnforceableAddress(*s, token.slot, token.generation)
                                    : std::string();
    // The typed reason rides the close as its text, so the banned player reads it under the code, a guest's
    // ban with their name. The record stores the typed reason, or the constant when none was typed.
    const std::string why = ReasonOr(reason, kBanDefaultReason);
    const std::string said = CloseText(MakerNick(by), reason ? reason : "", kBanDefaultReason);
    switch (coop::ban_list::Add(id.c_str(), nick, address.c_str(), why.c_str(), by)) {
        case RecordWrite::Done: break;
        case RecordWrite::HostsRecord: return ModResult::HostsRecord;
        case RecordWrite::Nothing: return ModResult::NoId;
    }
    // Accepted window: the banned player's re-proof over a second connection, whose ban check
    // ran on the net thread just before the Add above, is seated for this session. MTA has
    // none: its join packets are queued by the sync thread and handled on the main thread
    // that also runs its bans (CNetBuffer.cpp:1289-1294, :932-952). Ours proves on the net
    // thread and runs the verbs on the game thread.
    if (!s->KickWithToken(token.slot, token.generation, coop::net::EndReason::BannedByHost,
                          said.c_str()))
        UE_LOGW("moderation: ban #%u -- kick did nothing (already gone?)",
                static_cast<unsigned>(token.playerNo));
    else
        UE_LOGI("moderation: banned + kicked #%u (slot %d, id %.8s..., address %s)",
                static_cast<unsigned>(token.playerNo), token.slot, id.c_str(),
                address.empty() ? "not enforced" : ue_wrap::log::Addr(address).c_str());
    return ModResult::Done;
}

ModResult BanOffline(const char* id, const char* reason, bool byAddress, const char* by) {
    UE_ASSERT_GAME_THREAD("moderation::BanOffline");
    auto* s = HostSession("offline ban");
    if (!s) return ModResult::NoSession;
    const std::string guid = LowerAscii(id);
    coop::seen_players::Entry e;
    const bool known = coop::seen_players::FindByGuid(guid.c_str(), e);
    // The record's last address, only when it can name one machine: an old record's "::" or
    // loopback is dropped. An id with no record is banned by id alone.
    const std::string address = (known && byAddress && KeepsAddress(by ? by : "") &&
                                 coop::ban_list::IsBannableAddress(e.ip))
                                    ? std::string(e.ip)
                                    : std::string();
    const std::string why = ReasonOr(reason, kBanDefaultReason);
    const std::string said = CloseText(MakerNick(by), reason ? reason : "", kBanDefaultReason);
    switch (coop::ban_list::Add(guid.c_str(), known ? e.nick : "", address.c_str(), why.c_str(), by)) {
        case RecordWrite::Done: break;
        case RecordWrite::HostsRecord: return ModResult::HostsRecord;
        case RecordWrite::Nothing: return ModResult::NoId;
    }
    UE_LOGI("moderation: offline-banned '%s' (id %.8s..., address %s)",
            ue_wrap::log::Name(known ? e.nick : "").c_str(), guid.c_str(), address.empty() ? "not enforced" : ue_wrap::log::Addr(address).c_str());
    // A matching player still seated goes too. MTA's AddBan also kicks every seated player
    // matching the ban's IP (CStaticFunctionDefinitions.cpp:12157-12170); ours kicks the banned
    // id only, so bystanders at a shared address keep their session and meet the refusal at
    // their next proof (the named cost of an address key, undone by Unban).
    // Accepted window, both conditions at once: a joiner whose ban check ran on the net
    // thread just before the Add above AND whose id is published just after this scan is
    // seated for this session. MTA has none: its join packets are queued by the sync thread
    // and handled on the main thread that also runs its bans (CNetBuffer.cpp:1289-1294,
    // :932-952). Ours proves on the net thread and runs the verbs on the game thread.
    for (int k = 1; k < static_cast<int>(coop::players::kMaxPeers); ++k) {
        const uint32_t gen = s->peerGenerationForSlot(k);
        if (gen != 0 && s->ProvedGuidForSlotWithToken(k, gen) == guid)
            s->KickWithToken(k, gen, coop::net::EndReason::BannedByHost, said.c_str());
    }
    return ModResult::Done;
}

ModResult Unban(const char* playerId, const char* by) {
    UE_ASSERT_GAME_THREAD("moderation::Unban");
    if (!HostSession("unban")) return ModResult::NoSession;
    switch (coop::ban_list::Remove(playerId, by)) {
        case RecordWrite::Done: return ModResult::Done;
        case RecordWrite::HostsRecord: return ModResult::HostsRecord;
        case RecordWrite::Nothing: break;
    }
    return ModResult::NotBanned;
}

ModResult TeleportPlayerTo(const TeleportEnd& subject, const TeleportEnd& dest) {
    UE_ASSERT_GAME_THREAD("moderation::TeleportPlayerTo");
    auto* s = HostSession("teleport");
    if (!s) return ModResult::NoSession;
    for (const TeleportEnd* end : {&subject, &dest}) {
        if (!EndHeld(*s, *end)) {
            UE_LOGW("moderation: teleport skipped -- slot %d changed hands", end->slot);
            return ModResult::Gone;
        }
    }
    if (SameEnd(subject, dest)) return ModResult::Same;
    // The host's own seat table, never a client's claim. Checked here for its place in the order of refusals (before the
    // pose read); MoveSlotTo reads it again as the guard of the send itself.
    if (coop::teleport_client::SubjectSeated(subject.slot)) return ModResult::Seated;
    coop::net::TeleportClientPayload pose{};
    if (!coop::teleport_client::PoseOfSlot(dest.slot, pose)) {
        UE_LOGW("moderation: teleport to slot %d failed -- its pose could not be read", dest.slot);
        return ModResult::NoPosition;
    }
    if (dest.guestsClaim && !FloorRuleOff()) {
        namespace FG = coop::firm_ground;
        const ue_wrap::FVector claim{pose.locX, pose.locY, pose.locZ};
        ue_wrap::FVector stand{};
        const FG::Refusal r =
            FG::FirmGround(dest.slot, coop::teleport_client::SubjectSeated(dest.slot), claim, &stand);
        if (r != FG::Refusal::None) {
            const bool blind = r == FG::Refusal::Untraced;  // this host's fault, not the guest's place
            ue_wrap::log::Write(blind ? ue_wrap::log::Level::Warn : ue_wrap::log::Level::Info,
                                "moderation: teleport refused -- slot %d claims (%.0f,%.0f,%.0f): %s", dest.slot,
                                claim.X, claim.Y, claim.Z, FG::Why(r));
            return r == FG::Refusal::Seated ? ModResult::CallerSeated : ModResult::NoFirmGround;
        }
        pose.locX = stand.X;
        pose.locY = stand.Y;
        pose.locZ = stand.Z;
    }
    using MR = coop::teleport_client::MoveResult;
    switch (coop::teleport_client::MoveSlotTo(subject.slot, subject.generation, pose)) {
    case MR::Moved: return ModResult::Done;
    case MR::Gone: return ModResult::Gone;
    case MR::Seated: return ModResult::Seated;
    case MR::Refused:
    case MR::SendFailed: break;
    }
    UE_LOGW("moderation: teleport of slot %d failed -- the move was not made", subject.slot);
    return ModResult::Failed;
}

}  // namespace coop::moderation
