// coop/moderation/mute.cpp -- see coop/moderation/mute.h.
//
// MTA's mute flag stops TEXT only (reference/mtasa-blue/Server/mods/deathmatch/logic/CPlayer.h:103,
// CConsoleCommands.cpp:357); its voice is stopped by an empty broadcast list (CPlayer.h:317, CGame.cpp:3934).
// Ours is one mute for both, a divergence: a host who silences somebody means both, and a player cannot be
// left half silenced. The record outlives the connection, so both gates ask the store by id.

#include "coop/moderation/mute.h"

#include "coop/comms/mute_notice.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/moderation/mute_list.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/permissions/permission_host.h"
#include "coop/player/roster_ledger.h"
#include "coop/text/utf8_codec.h"
#include "ue_wrap/core/hot_path_guard.h"
#include "ue_wrap/core/log.h"

#include <array>
#include <atomic>
#include <cstring>
#include <string>

namespace coop::moderation::mute {
namespace {

using coop::net::MuteNoticeWhat;

// What a slot's current occupant was last told; the ledger clears it when the occupant changes. `untilUnix` and
// `reason` are the mute that was said, so a new end or a new reason is said again.
struct Told {
    bool      told = false;
    long long untilUnix = 0;
    char      reason[coop::mute_list::kReasonMaxBytes + 1] = {};
};
static_assert(sizeof(Told::reason) == sizeof(coop::mute_list::Entry::reason));
coop::roster_ledger::PerSlotState<Told> g_told;

// The gates' tallies. The net thread writes the voice two, the game thread the lines.
struct Tally {
    std::atomic<uint32_t> lines{0};
    std::atomic<uint32_t> frames{0};
    std::atomic<uint32_t> stops{0};
};
std::array<Tally, coop::net::kMaxPeers> g_tally;

bool ValidSlot(int slot) { return slot >= 0 && slot < coop::net::kMaxPeers; }

// [dev] The red arm of coop/dev/mute_drill: both gates pass everything. Read once; the voice path asks it only with
// somebody muted.
bool GateRed() {
    static const bool red = coop::config::ResolveEnum(coop::config_registry::rows::mute_drill_red) == "gate";
    return red;
}

// The clock a command's duration was read against (Policy::nowSeconds).
long long Now() { return coop::permissions::host::NowSeconds(); }

// The seconds a notice says: 0 for a mute with no end, never 0 for one that has an end.
uint32_t SecondsLeft(long long untilUnix, long long nowUnix) {
    if (untilUnix == 0) return 0;
    const long long left = untilUnix - nowUnix;
    if (left < 1) return 1;
    return left > 0xFFFFFFFFLL ? 0xFFFFFFFFu : static_cast<uint32_t>(left);
}

bool Send(coop::net::Session& s, int slot, MuteNoticeWhat what, uint32_t secondsLeft, const char* reason) {
    const coop::net::MuteNoticePayload p = coop::mute_notice::Make(what, secondsLeft, reason);
    return s.SendReliableToSlot(slot, coop::net::ReliableKind::MuteNotice, &p, sizeof(p));
}

// Tells `slot`'s player what they were not told yet: muted, with the end and the reason, or lifted. The notice is not
// pre-world, so a joiner is told when their world is up.
void TellState(coop::net::Session& s, int slot, bool muted, const coop::mute_list::Entry& m, long long now) {
    if (!s.IsSlotWorldReady(slot)) return;

    // Written only for a notice that was sent, so a failed one is said at the next conform.
    Told& told = g_told[slot];
    if (muted) {
        if (told.told && told.untilUnix == m.untilUnix && std::strcmp(told.reason, m.reason) == 0) return;
        if (!Send(s, slot, MuteNoticeWhat::Muted, SecondsLeft(m.untilUnix, now), m.reason)) return;
        told.told = true;
        told.untilUnix = m.untilUnix;
        std::memcpy(told.reason, m.reason, sizeof(told.reason));
    } else if (told.told) {
        if (!Send(s, slot, MuteNoticeWhat::Lifted, 0, "")) return;
        told = Told{};
        // The gates say nothing per frame, so what they did is said once here.
        const GateCounts c = CountsFor(slot);
        UE_LOGI("mute: slot %d lifted -- its gates so far refused %u line(s) and %u voice frame(s), passed %u stop(s)",
                slot, c.linesRefused, c.framesRefused, c.stopsPassed);
    }
}

// Every seated client: one id may hold a seat the verb did not name.
void ConformSeated() {
    for (int slot = 1; slot < coop::net::kMaxPeers; ++slot) ConformSlot(slot);
}

// The store's write and what follows from it; the callers have checked the session.
ModResult Store(const std::string& id, const char* nick, long long untilUnix, const char* reason,
                const char* by) {
    switch (coop::mute_list::Add(id.c_str(), nick ? nick : "", reason ? reason : "", Now(), untilUnix, by)) {
        case RecordWrite::Done: break;
        case RecordWrite::HostsRecord: return ModResult::HostsRecord;
        case RecordWrite::Nothing: return ModResult::NoId;
    }
    UE_LOGI("mute: muted '%s' (id %.8s..., until %lld)", ue_wrap::log::Name(nick ? nick : "").c_str(), id.c_str(),
            untilUnix);
    ConformSeated();
    return ModResult::Done;
}

}  // namespace

ModResult Mute(const PlayerToken& token, long long untilUnix, const char* reason, const char* by) {
    UE_ASSERT_GAME_THREAD("moderation::mute::Mute");
    coop::net::Session* s = HostedSession();
    if (!s) return ModResult::NoSession;
    // The generation and the player number both, as a kick and a ban check: the mute lasts, so it never lands on
    // the successor of a seat.
    if (!token.valid() || s->peerGenerationForSlot(token.slot) != token.generation ||
        coop::roster_ledger::Get(token.slot).playerNo != token.playerNo) {
        UE_LOGW("mute: mute of #%u skipped -- slot %d changed hands", static_cast<unsigned>(token.playerNo),
                token.slot);
        return ModResult::Gone;
    }
    const std::string id = s->ProvedGuidForSlotWithToken(token.slot, token.generation);
    if (id.empty()) return ModResult::NoId;
    char nick[coop::text::kNickBufBytes] = {};
    coop::text::CopyUtf8ToBuffer(nick, coop::roster_ledger::Get(token.slot).nick);
    return Store(id, nick, untilUnix, reason, by);
}

ModResult MuteOffline(const char* id, const char* nick, long long untilUnix, const char* reason, const char* by) {
    UE_ASSERT_GAME_THREAD("moderation::mute::MuteOffline");
    if (!HostedSession()) return ModResult::NoSession;
    if (!id) return ModResult::NoId;
    return Store(id, nick, untilUnix, reason, by);
}

ModResult Unmute(const char* id, const char* by) {
    UE_ASSERT_GAME_THREAD("moderation::mute::Unmute");
    if (!HostedSession()) return ModResult::NoSession;
    switch (coop::mute_list::Remove(id, Now(), by)) {
        case RecordWrite::Done: break;
        case RecordWrite::HostsRecord: return ModResult::HostsRecord;
        case RecordWrite::Nothing: return ModResult::NotMuted;
    }
    ConformSeated();
    return ModResult::Done;
}

void ConformSlot(int slot) {
    UE_ASSERT_GAME_THREAD("moderation::mute::ConformSlot");
    coop::net::Session* s = HostedSession();
    if (!s || slot < 1 || slot >= coop::net::kMaxPeers) return;
    const coop::roster_ledger::Row& row = coop::roster_ledger::Get(slot);
    if (!row.occupied()) return;
    // Not proved yet, or leaving: nothing is known of them, so nothing changes.
    const std::string id = s->ProvedGuidForSlotWithToken(slot, row.bornGeneration);
    if (id.empty()) return;

    const long long now = Now();
    coop::mute_list::Entry m;
    const bool muted = coop::mute_list::Find(id, now, &m);
    TellState(*s, slot, muted, m, now);
    // After the notice: the flag's subscribers tell the player of a new name that now waits.
    coop::roster_ledger::SetMutedOnServer(slot, muted);
}

void HostTick() {
    const long long earliest = coop::mute_list::EarliestEnd();
    if (earliest == 0) return;
    const long long now = Now();
    if (now < earliest || !HostedSession()) return;
    coop::mute_list::DropEnded(now);
    ConformSeated();
}

bool RefuseLine(coop::net::Session& s, int slot) {
    UE_ASSERT_GAME_THREAD("moderation::mute::RefuseLine");
    if (!coop::mute_list::AnyMuted() || GateRed()) return false;
    const std::string id = s.ProvedGuidForSlotWithToken(slot, coop::roster_ledger::Get(slot).bornGeneration);
    const long long now = Now();
    coop::mute_list::Entry m;
    if (!id.empty() && !coop::mute_list::Find(id, now, &m)) return false;
    if (ValidSlot(slot)) g_tally[slot].lines.fetch_add(1, std::memory_order_relaxed);
    // With no id there is no mute to tell them of, only a line not taken.
    if (!id.empty()) Send(s, slot, MuteNoticeWhat::LineRefused, SecondsLeft(m.untilUnix, now), "");
    return true;
}

NameGate GateName(coop::net::Session& s, int slot) {
    UE_ASSERT_GAME_THREAD("moderation::mute::GateName");
    if (GateRed()) return NameGate::Open;
    const coop::roster_ledger::Row& row = coop::roster_ledger::Get(slot);
    if (row.mutedOnServer) return NameGate::Held;
    if (coop::mute_list::AnyMuted() && s.ProvedGuidForSlotWithToken(slot, row.bornGeneration).empty())
        return NameGate::Refused;
    return NameGate::Open;
}

void TellNameHeld(coop::net::Session& s, int slot) {
    UE_ASSERT_GAME_THREAD("moderation::mute::TellNameHeld");
    Send(s, slot, MuteNoticeWhat::NameHeld, 0, "");
}

bool VoiceMuted(coop::net::Session& s, int slot, bool stopMarker) {
    if (!coop::mute_list::AnyMuted() || GateRed()) return false;
    const std::string id = s.ProvedGuidForSlot(slot);
    if (!id.empty() && !coop::mute_list::Find(id, Now(), nullptr)) return false;
    if (ValidSlot(slot))
        (stopMarker ? g_tally[slot].stops : g_tally[slot].frames).fetch_add(1, std::memory_order_relaxed);
    return !stopMarker;
}

GateCounts CountsFor(int slot) {
    GateCounts c;
    if (!ValidSlot(slot)) return c;
    c.linesRefused = g_tally[slot].lines.load(std::memory_order_relaxed);
    c.framesRefused = g_tally[slot].frames.load(std::memory_order_relaxed);
    c.stopsPassed = g_tally[slot].stops.load(std::memory_order_relaxed);
    return c;
}

}  // namespace coop::moderation::mute
