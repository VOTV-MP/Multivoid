// coop/player/roster_ledger.cpp -- see coop/player/roster_ledger.h.

#include "coop/player/roster_ledger.h"

#include "coop/build_trust/build_trust.h"  // ClaimIsSigned: the host's own row
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "ue_wrap/core/hot_path_guard.h"
#include "ue_wrap/core/log.h"

#include <utility>
#include <vector>

namespace coop::roster_ledger {
namespace {

std::array<Row, kMaxSlots> g_rows{};

// Session-monotonic player-number counter. Starts ABOVE the host's role
// constant and the host never draws from it, so re-seeding row 0 cannot mint a
// second #1. Never reused within a session.
uint16_t g_nextPlayerNo = kHostPlayerNo + 1;

struct PerSlotClearReg { PerSlotClearFn fn; void* self; };

// Function-local statics: a file-scope PerSlotState<T> in ANY translation unit
// registers from its constructor before main, and these must already exist.
// (Static-init order across TUs is unspecified; construct-on-first-use is not.)
std::vector<PerSlotClearReg>& PerSlotRegistry() {
    static std::vector<PerSlotClearReg> v;
    return v;
}
std::vector<SlotReplacedFn>& Subscribers() {
    static std::vector<SlotReplacedFn> v;
    return v;
}
std::vector<NickChangedFn>& NickSubscribers() {
    static std::vector<NickChangedFn> v;
    return v;
}
std::vector<RecordChangedFn>& RecordSubscribers() {
    static std::vector<RecordChangedFn> v;
    return v;
}
std::vector<ShowNameChangedFn>& ShowNameSubscribers() {
    static std::vector<ShowNameChangedFn> v;
    return v;
}
std::vector<MutedChangedFn>& MutedSubscribers() {
    static std::vector<MutedChangedFn> v;
    return v;
}

const Row& EmptyRow() {
    static const Row kEmpty;
    return kEmpty;
}

bool ValidSlot(int slot) { return slot >= 0 && slot < kMaxSlots; }

// The ONE writer of a stayed occupant's nick: a value that moved is stored and told to the nick subscribers, one that
// did not is a no-op (the host re-asserts its own nick every tick). The slot is occupied; the callers checked.
void StoreNick(int slot, const std::wstring& nick) {
    if (g_rows[slot].nick == nick) return;
    g_rows[slot].nick = nick;
    for (NickChangedFn fn : NickSubscribers()) fn(slot, g_rows[slot].nick);
}

// The ONE writer of a stayed occupant's skin record, as StoreNick is of the nick: a value that moved is stored and told
// to the record subscribers, one that did not is a no-op (and copies nothing: the host re-asserts its own every tick).
// The slot is occupied; the callers checked.
void StoreRecord(int slot, const coop::net::SkinRecord& record) {
    if (g_rows[slot].record == record) return;
    g_rows[slot].record = record;
    for (RecordChangedFn fn : RecordSubscribers()) fn(slot, g_rows[slot].record);
}

// The ONE place a row's occupant changes. Snapshots both sides FIRST, then
// mutates, then clears the registered per-slot state, then fans out to
// subscribers. Subscribers therefore see a consistent pair and can read the
// departed person's fields without racing the clear -- which is what lets the
// "<X> left the game" line and the teardown stop depending on each other's
// ordering (they used to: the toast had to print before the nick was cleared).
void Transition(int slot, const Row& incoming) {
    const Row outgoing = g_rows[slot];  // by value on purpose: this is the snapshot
    if (outgoing.playerNo == incoming.playerNo) return;  // no occupancy change

    g_rows[slot] = incoming;

    // Per-slot person-state resets run BEFORE the subscribers so a subscriber
    // that reads such state sees it already clean for the incoming person.
    for (const auto& reg : PerSlotRegistry()) reg.fn(reg.self, slot);

    for (SlotReplacedFn fn : Subscribers()) fn(slot, outgoing, incoming);

    if (outgoing.occupied() && incoming.occupied()) {
        UE_LOGI("ledger: slot %d REPLACED -- #%u '%s' -> #%u", slot,
                static_cast<unsigned>(outgoing.playerNo), ue_wrap::log::Name(outgoing.nick).c_str(),
                static_cast<unsigned>(incoming.playerNo));
    } else if (incoming.occupied()) {
        UE_LOGI("ledger: slot %d occupied by #%u", slot,
                static_cast<unsigned>(incoming.playerNo));
    } else {
        UE_LOGI("ledger: slot %d emptied (was #%u '%s')", slot,
                static_cast<unsigned>(outgoing.playerNo), ue_wrap::log::Name(outgoing.nick).c_str());
    }
}

}  // namespace

const Row& Get(int slot) {
    UE_ASSERT_GAME_THREAD("g_rows (roster_ledger::Get)");
    if (!ValidSlot(slot)) return EmptyRow();
    return g_rows[slot];
}

const std::wstring& DisplayName(int slot) {
    UE_ASSERT_GAME_THREAD("g_rows (roster_ledger::DisplayName)");
    // The single fallback. Six sites used to carry their own and they disagreed
    // -- one of them printed the LOCAL player's name for an unnamed REMOTE peer.
    static const std::wstring kUnknown = L"Remote player";
    if (!ValidSlot(slot)) return kUnknown;
    const Row& r = g_rows[slot];
    return r.nick.empty() ? kUnknown : r.nick;
}

bool Occupied(int slot) {
    UE_ASSERT_GAME_THREAD("g_rows (roster_ledger::Occupied)");
    return ValidSlot(slot) && g_rows[slot].occupied();
}

int OccupiedCount() {
    UE_ASSERT_GAME_THREAD("g_rows (roster_ledger::OccupiedCount)");
    int n = 0;
    for (const Row& r : g_rows) if (r.occupied()) ++n;
    return n;
}

void InstallRow(int slot, uint16_t playerNo, uint32_t bornGeneration, uint8_t originContext) {
    UE_ASSERT_GAME_THREAD("g_rows (roster_ledger::InstallRow)");
    if (!ValidSlot(slot) || playerNo == 0) return;
    if (g_rows[slot].playerNo == playerNo) {
        // Same person re-asserted (the repair pulse does this constantly).
        // Refresh the generation -- it is the only field that can legitimately
        // change without the person changing -- but fire no transition.
        g_rows[slot].bornGeneration = bornGeneration;
        g_rows[slot].originContext = originContext;
        return;
    }
    Row incoming;
    incoming.playerNo = playerNo;
    incoming.bornGeneration = bornGeneration;
    incoming.originContext = originContext;
    Transition(slot, incoming);
}

void ClearRow(int slot) {
    UE_ASSERT_GAME_THREAD("g_rows (roster_ledger::ClearRow)");
    if (!ValidSlot(slot)) return;
    Transition(slot, Row{});
}

void ClearAll() {
    UE_ASSERT_GAME_THREAD("g_rows (roster_ledger::ClearAll)");
    for (int slot = 0; slot < kMaxSlots; ++slot) Transition(slot, Row{});
    g_nextPlayerNo = kHostPlayerNo + 1;
}

void Reset() {
    // DELIBERATELY NOT UE_ASSERT_GAME_THREAD, the only accessor without it. Reset is the
    // SESSION-BRINGUP entry point, called from event_feed::OnSessionStart on the bringup thread
    // BEFORE g_session.Start() spawns the net thread, so there is no concurrent reader by
    // construction and that thread creation is the happens-before edge for everything after.
    //
    // UNCONDITIONAL per-slot clears, unlike ClearAll: they run whether or not the ledger believed
    // the slot occupied, because some per-slot state is written from the wire BEFORE its row
    // exists (a peer's display prefs land with its Join), and an occupancy-gated clear would
    // leave exactly that behind for the next session.
    //
    // NO SlotReplacedFn FANOUT HERE, structurally: a subscriber exists to react to a PERSON
    // changing seats, at bringup nobody is leaving, and the subscriber bodies do engine work
    // (`chat_feed::Push`, `puppet_drive::DestroySlot`) that is not legal on this thread. Fanning
    // out would rest on every outgoing row already being empty, which nothing enforces, and on
    // every subscriber early-returning on one, which `OnSlotReplaced_ArmPulse` does not.
    for (int slot = 0; slot < kMaxSlots; ++slot) {
        g_rows[slot] = Row{};
        for (const auto& reg : PerSlotRegistry()) reg.fn(reg.self, slot);
    }
    g_nextPlayerNo = kHostPlayerNo + 1;
}

uint16_t MintPlayerNo() {
    UE_ASSERT_GAME_THREAD("g_nextPlayerNo (roster_ledger::MintPlayerNo)");
    // Skip 0 (the empty sentinel), the host's role constant, and any number a
    // LIVE row still holds. The live-row skip is what keeps "a changed playerNo
    // means a replacement" true for any session length: after the uint16 wraps,
    // a recycled number could otherwise collide with a peer still sitting in
    // another slot and that peer's row would read as unchanged.
    for (int attempt = 0; attempt < 0x10000; ++attempt) {
        const uint16_t candidate = g_nextPlayerNo++;
        if (candidate == 0 || candidate == kHostPlayerNo) continue;
        bool taken = false;
        for (const Row& r : g_rows) if (r.playerNo == candidate) { taken = true; break; }
        if (!taken) return candidate;
    }
    // Unreachable with kMaxSlots << 65534, but a silent 0 would read as "empty".
    UE_LOGE("ledger: player-number space exhausted -- reusing %u",
            static_cast<unsigned>(kHostPlayerNo + 1));
    return kHostPlayerNo + 1;
}

void EnsureRowZeroSeeded(const coop::net::Session& session, const std::wstring& localNick,
                         const coop::net::SkinRecord& localSkin) {
    UE_ASSERT_GAME_THREAD("g_rows (roster_ledger::EnsureRowZeroSeeded)");
    if (session.role() != coop::net::Role::Host) return;  // a client's row 0 is the HOST, wire-born
    if (g_rows[0].playerNo != kHostPlayerNo) {
        Row me;
        me.playerNo = kHostPlayerNo;
        me.bornGeneration = 0;  // host-self is seeded, never connection-derived
        me.buildMark = coop::build_trust::ClaimIsSigned() ? BuildMark::Signed : BuildMark::Unsigned;
        me.nick = localNick;
        me.record = localSkin;
        Transition(0, me);
        return;
    }
    // Already seeded: keep the local prefs current (the host can rename or re-skin
    // mid-session) without disturbing occupancy.
    StoreNick(0, localNick);
    StoreRecord(0, localSkin);
}

void SetNick(int slot, std::wstring nick) {
    UE_ASSERT_GAME_THREAD("g_rows (roster_ledger::SetNick)");
    if (!ValidSlot(slot) || !g_rows[slot].occupied()) return;
    StoreNick(slot, nick);
}

void SetShowName(int slot, bool show) {
    UE_ASSERT_GAME_THREAD("g_rows (roster_ledger::SetShowName)");
    if (!ValidSlot(slot) || !g_rows[slot].occupied() || g_rows[slot].showName == show) return;
    g_rows[slot].showName = show;
    if (!show) UE_LOGI("roster_ledger: slot %d keeps its name out of the server list", slot);
    for (ShowNameChangedFn fn : ShowNameSubscribers()) fn(slot, show);
}

void SetMutedOnServer(int slot, bool muted) {
    UE_ASSERT_GAME_THREAD("g_rows (roster_ledger::SetMutedOnServer)");
    if (!ValidSlot(slot) || !g_rows[slot].occupied() || g_rows[slot].mutedOnServer == muted) return;
    g_rows[slot].mutedOnServer = muted;
    UE_LOGI("roster_ledger: slot %d is %s on this server", slot, muted ? "muted" : "not muted");
    for (MutedChangedFn fn : MutedSubscribers()) fn(slot, muted);
}

void SetGuid(int slot, std::string guid) {
    UE_ASSERT_GAME_THREAD("g_rows (roster_ledger::SetGuid)");
    if (!ValidSlot(slot) || !g_rows[slot].occupied()) return;
    g_rows[slot].guid = std::move(guid);
}

// The host judges it once at the Join; unlike MTA's re-sweep of connected players (CGame.cpp:4858-4871), switching
// net.allow_other_builds off leaves an admitted player in. MTA refuses another branch (CGame.cpp:2036-2039) and shows
// no per-player mark; Source filters per server (tf_quickplay_ui.cpp:1651). Ours exists because the host may relax
// the refusal.
void SetBuildMark(int slot, BuildMark mark) {
    UE_ASSERT_GAME_THREAD("g_rows (roster_ledger::SetBuildMark)");
    if (!ValidSlot(slot) || !g_rows[slot].occupied() || g_rows[slot].buildMark == mark) return;
    g_rows[slot].buildMark = mark;
    UE_LOGI("roster_ledger: slot %d build mark %s", slot,
            mark == BuildMark::Signed ? "signed" : mark == BuildMark::Unsigned ? "unsigned" : "unknown");
}

void SetRecord(int slot, const coop::net::SkinRecord& record) {
    UE_ASSERT_GAME_THREAD("g_rows (roster_ledger::SetRecord)");
    if (!ValidSlot(slot) || !g_rows[slot].occupied()) return;
    StoreRecord(slot, record);
}

void SetJoinAnnounced(int slot, bool announced) {
    UE_ASSERT_GAME_THREAD("g_rows (roster_ledger::SetJoinAnnounced)");
    if (!ValidSlot(slot) || !g_rows[slot].occupied()) return;
    g_rows[slot].joinAnnounced = announced;
}

LinkFacts DisplayLink(int slot) {
    UE_ASSERT_GAME_THREAD("g_rows (roster_ledger::DisplayLink)");
    // LocalPeerId is 0 on the host and a client slot on a client (0xFF until assigned, which
    // is out of range and so falls through to the row's own facts).
    const int localSlot = static_cast<int>(coop::players::Registry::Get().LocalPeerId());
    if (slot == 0 && localSlot > 0 && localSlot < kMaxSlots) {
        const Row& own = Get(localSlot);
        if (own.occupied() && own.pingMs >= 0) return {own.linkKind, own.pingMs};
    }
    const Row& r = Get(slot);
    return {r.linkKind, r.pingMs};
}

void SetLinkFacts(int slot, coop::net::LinkKind kind, int16_t pingMs) {
    UE_ASSERT_GAME_THREAD("g_rows (roster_ledger::SetLinkFacts)");
    if (!ValidSlot(slot) || !g_rows[slot].occupied()) return;
    // A change of route is logged and the steady state is not: outside the player list nothing
    // else says whether a player's path went through the TURN relay or left it.
    if (g_rows[slot].linkKind != kind) {
        UE_LOGI("ledger: slot %d (#%u) link %s -> %s", slot,
                static_cast<unsigned>(g_rows[slot].playerNo),
                coop::net::LinkKindName(g_rows[slot].linkKind), coop::net::LinkKindName(kind));
    }
    g_rows[slot].linkKind = kind;
    g_rows[slot].pingMs = pingMs;
}

void RefreshLinkFacts(coop::net::Session& session) {
    UE_ASSERT_GAME_THREAD("g_rows (roster_ledger::RefreshLinkFacts)");
    // HOST ONLY: a client's rows carry what the host published, and re-deriving
    // them locally is exactly the per-viewer answer this whole lane retired.
    if (session.role() != coop::net::Role::Host) return;

    // Row 0 is the host. Their traffic never crosses a socket, so the honest
    // answers are Local and "no RTT" -- NOT 0, which the Players page would render as
    // "<1ms", a measured-looking sub-millisecond latency nobody measured.
    if (g_rows[0].occupied()) SetLinkFacts(0, coop::net::LinkKind::Local, -1);

    for (int slot = 1; slot < kMaxSlots; ++slot) {
        if (!g_rows[slot].occupied()) continue;
        const int rtt = session.rttMsForSlot(slot);
        // Clamp into the wire's int16 before it can wrap. The sampler already
        // rejects >=60000 (session.cpp), so this only guards the type edge.
        const int16_t ping = (rtt < 0) ? int16_t{-1}
                                       : static_cast<int16_t>(rtt > 30000 ? 30000 : rtt);
        SetLinkFacts(slot, session.LinkKindForSlot(slot), ping);
    }
}

void SubscribeSlotReplaced(SlotReplacedFn fn) {
    // IDEMPOTENT by function pointer. Registration sites are per-session install
    // paths that legitimately run more than once in a process (Stop/Start), and
    // a duplicate subscriber would double-fire every teardown -- a bug whose
    // symptom (state cleared twice) is invisible until the day one of the
    // subscribers stops being idempotent itself.
    if (!fn) return;
    for (SlotReplacedFn existing : Subscribers()) if (existing == fn) return;
    Subscribers().push_back(fn);
}

void SubscribeNick(NickChangedFn fn) {
    if (!fn) return;
    for (NickChangedFn existing : NickSubscribers()) if (existing == fn) return;  // idempotent, as SubscribeSlotReplaced
    NickSubscribers().push_back(fn);
}

void SubscribeRecord(RecordChangedFn fn) {
    if (!fn) return;
    for (RecordChangedFn existing : RecordSubscribers()) if (existing == fn) return;
    RecordSubscribers().push_back(fn);
}

void SubscribeShowName(ShowNameChangedFn fn) {
    if (!fn) return;
    for (ShowNameChangedFn existing : ShowNameSubscribers()) if (existing == fn) return;
    ShowNameSubscribers().push_back(fn);
}

void SubscribeMutedOnServer(MutedChangedFn fn) {
    if (!fn) return;
    for (MutedChangedFn existing : MutedSubscribers()) if (existing == fn) return;
    MutedSubscribers().push_back(fn);
}

void RegisterPerSlotClear(PerSlotClearFn fn, void* self) {
    if (!fn || !self) return;
    for (const auto& reg : PerSlotRegistry()) if (reg.self == self) return;  // idempotent
    PerSlotRegistry().push_back(PerSlotClearReg{fn, self});
}

void ReconcileFromSession(coop::net::Session& session) {
    UE_ASSERT_GAME_THREAD("g_rows (roster_ledger::ReconcileFromSession)");
    // HOST ONLY. A client's client slots carry permanently-zero generations (only
    // the host mints), so reconciling there would erase exactly the rows the
    // wire just delivered.
    if (session.role() != coop::net::Role::Host) return;
    if (!session.running()) return;

    for (int slot = 1; slot < kMaxSlots; ++slot) {  // slot 0 is seeded, not derived
        const uint32_t liveGen = session.peerGenerationForSlot(slot);

        // DEATH first, and unconditionally. A generation that no longer matches
        // the row's means the previous occupant is gone -- whether the slot is
        // now empty (gen 0) or already refilled by a successor still connecting
        // (gen changed). Deferring the death until the successor is ready would
        // leave the departed person's nick, skin and voice attributed to the
        // slot in the meantime.
        if (g_rows[slot].occupied() && g_rows[slot].bornGeneration != liveGen)
            ClearRow(slot);

        // BIRTH waits for READY, never accept: a doomed connect that never
        // reaches Connected+lane-config must create no row at all, otherwise the
        // birth pairs with a teardown and resurrects a false "left the game".
        if (liveGen != 0 && !g_rows[slot].occupied() && session.IsSlotReady(slot))
            InstallRow(slot, MintPlayerNo(), liveGen, session.originContextForSlot(slot));
    }
}

}  // namespace coop::roster_ledger
