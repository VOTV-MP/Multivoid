// coop/world/award_share.cpp -- see coop/world/award_share.h.

#include "coop/world/award_share.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/items/inventory_wait.h"          // OpenWait, how long a record may stay unreachable
#include "coop/net/intent_queue.h"
#include "coop/net/net_clock.h"
#include "coop/net/protocol.h"
#include "coop/net/refusal_tally.h"
#include "coop/net/session.h"
#include "coop/notice/hint_feed.h"              // the line of who earned one
#include "coop/player/player_profile_store.h"   // the record's blob (kPaidAwardsId); SubscribeWorldChanged
#include "coop/player/roster_ledger.h"          // PerSlotState, a claimer's name
#include "coop/text/utf8_codec.h"
#include "l10n/l10n.h"

#include "ue_wrap/core/hot_path_guard.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/world/awards.h"
#include "ue_wrap/world/economy.h"

#include <atomic>
#include <chrono>
#include <cstring>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace coop::award_share {
namespace {

namespace N    = coop::net;
namespace PS   = coop::player_profile_store;
namespace R    = ue_wrap::reflection;
namespace sg   = ue_wrap::script_gate;
namespace AW   = ue_wrap::awards;

UE_FACT_FN(kRowAddPoints, "award_share", L"lib_C", L"addPoints", Declared);
constexpr int kTag = 0x41574431;   // 'AWD1'
constexpr int kMaxDepth = 6;       // lib addPoints <- mainGamemode.addPoints <- the award's own function, within this
constexpr auto kAskEvery = std::chrono::seconds(1);   // how often a record that did not answer is asked for again

std::atomic<N::Session*> g_session{nullptr};
bool g_watchTried = false;   // the one attempt at the watch, made at Install
Counts g_counts;
dev::Said g_lastSaid;   // the last line of who earned one that was said here

// HOST: the awards this save has paid, as the record's lines ("a:<name>" / "v:<name>", lowercase).
using Record = std::set<std::string>;
Record g_paid;
bool g_have = false;   // the store has answered for this world: g_paid is what it gave and what joined since

// HOST: a pay the record has not taken yet: the host's own, already paid by the game, or a claim not paid.
struct Owed {
    AW::Kind kind = AW::Kind::Achievement;
    std::string name;
    bool claim = false;
    uint8_t slot = 0;   // a claim's sender
    uint16_t playerNo = 0;   // and who held the slot then
    std::wstring nick;
};
std::vector<Owed> g_owed;
coop::inventory_wait::OpenWait g_wait;   // since the store first answered Busy
std::chrono::steady_clock::time_point g_nextAsk{};

// A completion is rare and its pay one row, so the bound is only felt by a flooding client.
constexpr N::IntentBudget kBudget{2.0f, 4.0f};
constexpr size_t kMaxQueued = 32;
struct Slot {
    N::IntentQueue<N::AwardClaimPayload> queue;
};
coop::roster_ledger::PerSlotState<Slot> g_slots;
N::RefusalTally g_tally{"award_share"};

const char* What(AW::Kind kind) { return kind == AW::Kind::Achievement ? "achievement" : "advancement"; }

// Whether the wire and the record can hold `name`: printable ASCII. A name with any other character is left to the game.
bool Printable(const std::wstring& name) {
    for (const wchar_t ch : name)
        if (ch < 0x20 || ch > 0x7E) return false;
    return true;
}

// The name as the wire and the record hold it, of a name Printable has passed.
std::string Ascii(const std::wstring& name) {
    std::string s;
    for (const wchar_t ch : name) s.push_back(static_cast<char>(ch));
    return s;
}

std::string Line(AW::Kind kind, const std::string& name) {
    std::string k = kind == AW::Kind::Achievement ? "a:" : "v:";
    for (const char ch : name) k.push_back(ch >= 'A' && ch <= 'Z' ? static_cast<char>(ch - 'A' + 'a') : ch);
    return k;
}

void ParseRecord(const std::vector<uint8_t>& blob, Record& into) {
    const std::string text(blob.begin(), blob.end());
    for (size_t at = 0; at < text.size();) {
        size_t end = text.find('\n', at);
        if (end == std::string::npos) end = text.size();
        std::string line = text.substr(at, end - at);
        at = end + 1;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.size() > 2 && (line[0] == 'a' || line[0] == 'v') && line[1] == ':') into.insert(std::move(line));
    }
}

std::chrono::steady_clock::time_point Now() { return std::chrono::steady_clock::now(); }

// Everything of one world: a new world and the session's end drop it, and the next pay or claim reads the store again.
void Forget() {
    g_paid.clear();
    g_have = false;
    g_owed.clear();
    g_wait.Clear();
    g_nextAsk = {};
    for (int slot = 0; slot < N::kMaxPeers; ++slot) g_slots[slot] = Slot{};
}
void OnWorldChanged(uint32_t) { Forget(); }

// Whether the record of this world is in g_paid. False while the store cannot answer for it (Busy), asked again by Tick.
// Past the joiner's own bound it is held back for this world: the list is this session's alone and the file is not touched.
// Nothing is put into the store before this has answered, so a held record is never replaced by an unread one.
bool EnsureRecord() {
    PS::SeeWorld();   // a new world drops what is parsed, from inside this call
    if (g_have) return true;
    std::vector<uint8_t> blob;
    PS::Found found = PS::Get(PS::kPaidAwardsId, blob);
    if (found == PS::Found::Busy) {
        if (!g_wait.Over(Now())) return false;
        PS::HoldBack(PS::kPaidAwardsId, PS::Why::CannotOpen);
        UE_LOGW("award_share: HOST the record of paid awards cannot be read -- this world goes on with what is paid from "
                "here, and the file stays as it is");
        found = PS::Found::HeldBack;
    }
    g_paid.clear();
    if (found == PS::Found::Yes) ParseRecord(blob, g_paid);
    else if (found == PS::Found::Unreadable) PS::Quarantine(PS::kPaidAwardsId);
    g_have = true;
    g_wait.Clear();
    UE_LOGI("award_share: HOST %zu award(s) paid in this save", g_paid.size());
    return true;
}

// The list as the store's blob, which keeps step with the world. A held-back record is refused by the store.
void Keep() {
    // The drill's red: the record is never put, so a loaded save pays its awards again.
    static const bool s_off = coop::config::ResolveFlag(coop::config_registry::rows::award_save_off);
    if (s_off) return;
    std::string text;
    for (const std::string& line : g_paid) text.append(line).push_back('\n');
    PS::Put(PS::kPaidAwardsId, std::vector<uint8_t>(text.begin(), text.end()), {});
}

bool Paid(const std::string& line) {
    // The drill's red: the record is never asked, so an award pays each player who completes it.
    static const bool s_off = coop::config::ResolveFlag(coop::config_registry::rows::award_record_off);
    return !s_off && g_paid.count(line) != 0;
}

bool Running(N::Session* s, N::Role role) { return s && s->running() && s->role() == role; }

// Who earned what, said in this machine's language with this game's own display name. False when this game has no such entry.
bool SayPaid(uint8_t slot, AW::Kind kind, const std::string& name, int32_t points) {
    std::wstring title;
    if (!AW::Title(kind, std::wstring(name.begin(), name.end()), title)) return false;
    const std::string nick = coop::text::ToUtf8(coop::roster_ledger::DisplayName(slot));
    const std::string what = coop::text::ToUtf8Exact(title);
    const char* const words = kind == AW::Kind::Achievement
                                  ? l10n::T("%1$s earned the achievement \"%2$s\": +%3$d points to the shared balance")
                                  : l10n::T("%1$s earned the advancement \"%2$s\": +%3$d points to the shared balance");
    char line[256];
    l10n::Fmt(line, sizeof(line), words, nick.c_str(), what.c_str(), points);
    constexpr coop::hint_feed::Kind kKind = coop::hint_feed::Kind::SharedWork;
    const coop::hint_feed::KindTally before = coop::hint_feed::Read().byKind[static_cast<size_t>(kKind)];
    const bool told = coop::hint_feed::Say(line, kKind);
    if (told) ++g_counts.shown;
    const coop::hint_feed::KindTally after = coop::hint_feed::Read().byKind[static_cast<size_t>(kKind)];
    g_lastSaid = dev::Said{slot, points, name, told && after.hidden == before.hidden && after.silenced == before.silenced};
    return true;
}

// HOST: a pay that has just joined the record, told while a guest is connected: the facts to the clients, the line in its own
// feed. The points are the host's own table's, as they are paid.
void Tell(uint8_t slot, AW::Kind kind, const std::string& name) {
    N::Session* const s = g_session.load(std::memory_order_acquire);
    N::AwardPaidPayload p{};
    AW::Entry entry;
    if (!s || !s->connected() || name.size() > sizeof(p.name) ||
        !AW::Find(kind, std::wstring(name.begin(), name.end()), entry) || entry.award <= 0)
        return;
    p.slot = slot;
    p.kind = static_cast<uint8_t>(kind);
    p.points = entry.award;
    std::memcpy(p.name, name.data(), name.size());
    for (int to = 1; to < N::kMaxPeers; ++to)
        if (s->IsSlotWorldReady(to)) s->SendReliableToSlot(to, N::ReliableKind::AwardPaid, &p, sizeof(p));
    if (!SayPaid(slot, kind, name, entry.award))
        UE_LOGW("award_share: HOST no display name for the %s '%s' -- no line of its own", What(kind), name.c_str());
}

// The award a lib_C::addPoints call pays, read off its caller chain: the save_main's progressAchievement or the saveSlot's
// prAdvanc frame, and the entry it found there (its local `ind`).
bool AwardOfCall(const sg::Call& c, AW::Kind& kind, std::wstring& name) {
    for (int d = 1; d <= kMaxDepth; ++d) {
        sg::FrameView f;
        if (!sg::FrameAt(c, d, f)) return false;
        const R::FName& fn = R::NameOf(f.function);
        const bool ach = R::NameEquals(fn, L"progressAchievement");
        const bool adv = R::NameEquals(fn, L"prAdvanc");
        if (!ach && !adv) continue;
        const int32_t oi = f.object && f.locals ? R::FindPropertyOffset(f.function, L"ind") : -1;
        if (oi < 0) return false;
        int32_t ind = -1;
        std::memcpy(&ind, f.locals + oi, sizeof(ind));
        kind = ach ? AW::Kind::Achievement : AW::Kind::Advancement;
        return AW::NameAt(kind, f.object, ind, name);
    }
    return false;
}

sg::Verdict OnAddPointsPre(const sg::Call& c) {
    N::Session* const s = g_session.load(std::memory_order_acquire);
    const bool host = Running(s, N::Role::Host);
    if (!host && !Running(s, N::Role::Client)) return sg::Verdict::Run;
    AW::Kind kind{};
    std::wstring wide;
    if (!AwardOfCall(c, kind, wide)) return sg::Verdict::Run;
    if (!Printable(wide)) {
        UE_LOGW("award_share: the %s '%ls' has a name the wire cannot hold -- the game pays this machine's own balance, not shared",
                What(kind), wide.c_str());
        return sg::Verdict::Run;
    }
    const std::string name = Ascii(wide);
    if (!host) {
        N::AwardClaimPayload p{};
        if (name.size() > sizeof(p.name)) return sg::Verdict::Run;
        p.kind = static_cast<uint8_t>(kind);
        p.len = static_cast<uint8_t>(name.size());
        std::memcpy(p.name, name.data(), name.size());
        const bool sent = s->SendReliableToSlot(0, N::ReliableKind::AwardClaim, &p, sizeof(p));
        ++g_counts.claimed;
        UE_LOGI("award_share: CLIENT the %s '%s' completed -- its points claimed of the host (sent=%d)", What(kind), name.c_str(),
                sent ? 1 : 0);
        return sg::Verdict::Cancel;
    }
    if (!EnsureRecord()) {
        g_owed.push_back(Owed{kind, name, false, 0, {}});
        UE_LOGI("award_share: HOST the %s '%s' pays while the record is not reachable -- it joins the list when it answers",
                What(kind), name.c_str());
        return sg::Verdict::Run;
    }
    const std::string line = Line(kind, name);
    if (Paid(line)) {
        ++g_counts.duplicates;
        UE_LOGI("award_share: HOST the %s '%s' was paid in this save already -- not paid again", What(kind), name.c_str());
        return sg::Verdict::Cancel;
    }
    g_paid.insert(line);
    ++g_counts.paid;
    Keep();
    UE_LOGI("award_share: HOST the %s '%s' pays into the balance", What(kind), name.c_str());
    Tell(0, kind, name);
    return sg::Verdict::Run;
}

void Refuse(uint8_t slot, const char* why) {
    ++g_counts.refused;
    g_tally.Note(slot, why, Now());
}

// A claim judged against the record, which has answered, and paid. True when it joined the list.
bool Judge(const Owed& o) {
    AW::Entry entry;
    if (!AW::Find(o.kind, std::wstring(o.name.begin(), o.name.end()), entry)) {
        Refuse(o.slot, "a claim of an entry this game does not have");
        return false;
    }
    const std::string line = Line(o.kind, o.name);
    // An advancement the host's save holds completed was paid then, before any record: the game keeps it in the save.
    if (Paid(line) || (o.kind == AW::Kind::Advancement && entry.completed && !g_paid.count(line))) {
        ++g_counts.duplicates;
        UE_LOGI("award_share: HOST slot %u's %s '%s' (%s) was paid in this save already -- not paid again",
                static_cast<unsigned>(o.slot), What(o.kind), o.name.c_str(), ue_wrap::log::Name(o.nick).c_str());
        return false;
    }
    // Paid first: the line joins the record only once its points are in the balance.
    if (entry.award > 0 && !ue_wrap::economy::AddPoints(entry.award)) {
        UE_LOGW("award_share: HOST slot %u's %s '%s' (%s) could not be paid its %d -- nothing recorded",
                static_cast<unsigned>(o.slot), What(o.kind), o.name.c_str(), ue_wrap::log::Name(o.nick).c_str(), entry.award);
        return false;
    }
    g_paid.insert(line);
    if (entry.award <= 0) return true;
    ++g_counts.paid;
    UE_LOGI("award_share: HOST slot %u's %s '%s' (%s) pays %d into the balance", static_cast<unsigned>(o.slot),
            What(o.kind), o.name.c_str(), ue_wrap::log::Name(o.nick).c_str(), entry.award);
    // A claimer who has left is paid to the balance and not told of: the slot holds nobody, or the next player.
    if (coop::roster_ledger::Get(o.slot).playerNo == o.playerNo) Tell(o.slot, o.kind, o.name);
    return true;
}

// The record has answered: what waited joins the list, the host's own first, then the claims judged and paid, and one Put.
void Settle() {
    std::vector<Owed> owed;
    owed.swap(g_owed);
    // The drill's red: what waited is dropped as the record answers, never judged.
    static const bool s_off = coop::config::ResolveFlag(coop::config_registry::rows::award_owed_off);
    if (s_off) return;
    bool changed = false;
    for (const Owed& o : owed) {
        if (o.claim) continue;
        if (g_paid.insert(Line(o.kind, o.name)).second) {
            ++g_counts.paid;
            changed = true;
            Tell(0, o.kind, o.name);
        } else {
            UE_LOGW("award_share: HOST the %s '%s' paid while the record was not reachable was on it already -- it was paid "
                    "twice", What(o.kind), o.name.c_str());
        }
    }
    for (const Owed& o : owed)
        if (o.claim && Judge(o)) changed = true;
    if (changed) Keep();
}

void Execute(const N::AwardClaimPayload& p, uint8_t slot) {
    Owed o;
    o.kind = static_cast<AW::Kind>(p.kind);
    o.name.assign(p.name, p.len);
    o.claim = true;
    o.slot = slot;
    o.playerNo = coop::roster_ledger::Get(slot).playerNo;
    o.nick = coop::roster_ledger::DisplayName(slot);
    AW::Entry entry;
    // The drill's red: only the entries of the host's own lists are known, which an entry joins at its first progress.
    static const bool s_listsOnly = coop::config::ResolveFlag(coop::config_registry::rows::award_table_off);
    if (!AW::Find(o.kind, std::wstring(o.name.begin(), o.name.end()), entry) || (s_listsOnly && !entry.listed))
        return Refuse(slot, "a claim of an entry this game does not have");
    if (EnsureRecord() && g_owed.empty()) {
        if (Judge(o)) Keep();
        return;
    }
    g_owed.push_back(std::move(o));   // it leaves the slot's queue, so a claimer who leaves is still paid to the balance
}

}  // namespace

void Install(N::Session* session) {
    g_session.store(session, std::memory_order_release);
    if (g_watchTried) return;
    g_watchTried = true;
    if (coop::config::ResolveFlag(coop::config_registry::rows::award_share_off)) return;
    PS::SubscribeWorldChanged(&OnWorldChanged);
    if (sg::WatchName(kRowAddPoints, kTag, &OnAddPointsPre, nullptr) && sg::NameWatchLive(kRowAddPoints, kTag))
        UE_LOGI("award_share: the watch on lib_C::addPoints is live");
    else
        UE_LOGE("award_share: no watch on lib_C::addPoints -- a client's award pays its own screen only");
}

void Tick(N::Session& session) {
    if (session.role() != N::Role::Host) return;
    for (uint8_t slot = 1; slot < N::kMaxPeers; ++slot) {
        if (g_slots[slot].queue.empty() || !session.IsSlotWorldReady(slot)) continue;
        // Run after Serve returns: a claim can meet a new world, which drops the queues.
        N::AwardClaimPayload head{};
        bool served = false;
        g_slots[slot].queue.Serve(kBudget, N::NowMs, [&](const N::AwardClaimPayload& p) {
            head = p;
            served = true;
            return N::Served::Done;
        });
        if (served) Execute(head, slot);
    }
    // What waits is asked for again once a second, whoever claims or saves, and joins at once when the record has answered.
    if (!g_owed.empty() && (g_have || Now() >= g_nextAsk)) {
        g_nextAsk = Now() + kAskEvery;
        if (EnsureRecord()) Settle();
    }
    if (g_tally.Open()) g_tally.Flush(Now());
}

void OnClaim(N::Session& session, const N::AwardClaimPayload& p, uint8_t senderSlot) {
    UE_ASSERT_GAME_THREAD("award_share::OnClaim");
    if (session.role() != N::Role::Host || senderSlot < 1 || senderSlot >= N::kMaxPeers) return;
    bool printable = p.len > 0 && p.len <= sizeof(p.name);
    for (uint8_t i = 0; printable && i < p.len; ++i) printable = p.name[i] >= 0x20 && p.name[i] <= 0x7E;
    const bool kindOk =
        p.kind == static_cast<uint8_t>(AW::Kind::Achievement) || p.kind == static_cast<uint8_t>(AW::Kind::Advancement);
    if (!kindOk || !printable) return Refuse(senderSlot, "a claim of no kind or an unprintable name");
    N::AwardClaimPayload copy = p;
    if (!g_slots[senderSlot].queue.Push(std::move(copy), kMaxQueued)) Refuse(senderSlot, "the claimer's queue is full");
}

void OnPaid(const N::AwardPaidPayload& p) {
    UE_ASSERT_GAME_THREAD("award_share::OnPaid");
    const size_t len = ::strnlen(p.name, sizeof(p.name));
    bool valid = (p.kind == static_cast<uint8_t>(AW::Kind::Achievement) || p.kind == static_cast<uint8_t>(AW::Kind::Advancement)) &&
                 p.slot < N::kMaxPeers && p.points > 0 && len > 0;
    for (size_t i = 0; valid && i < len; ++i) valid = p.name[i] >= 0x20 && p.name[i] <= 0x7E;
    if (!valid || !coop::roster_ledger::Occupied(p.slot)) {
        UE_LOGW("award_share: an AwardPaid dropped (kind %u, slot %u, points %d)", static_cast<unsigned>(p.kind),
                static_cast<unsigned>(p.slot), p.points);
        return;
    }
    const std::string name(p.name, len);
    if (!SayPaid(p.slot, static_cast<AW::Kind>(p.kind), name, p.points))
        UE_LOGW("award_share: an AwardPaid of an entry this game does not have ('%s') dropped", name.c_str());
}

void OnDisconnect(coop::subsystems::DisconnectEdge edge) {
    if (g_counts.paid || g_counts.duplicates || g_counts.refused || g_counts.claimed)
        UE_LOGI("award_share: session end -- paid %u, paid before %u, refused %u, claimed %u", g_counts.paid, g_counts.duplicates,
                g_counts.refused, g_counts.claimed);
    g_counts = Counts{};
    g_lastSaid = dev::Said{};
    g_tally.Clear();
    if (edge == coop::subsystems::DisconnectEdge::SessionEnd) Forget();
}

Counts Read() { return g_counts; }

namespace dev {

bool InFile(AW::Kind kind, const std::wstring& name, bool* setBeside) {
    std::vector<uint8_t> blob;
    if (!Printable(name) || !PS::dev::ReadFile(PS::kPaidAwardsId, blob, setBeside)) return false;
    Record lines;
    ParseRecord(blob, lines);
    return lines.count(Line(kind, Ascii(name))) != 0;
}

bool Drop() {
    if (!g_owed.empty() || !PS::dev::DropHeld(PS::kPaidAwardsId)) return false;
    g_paid.clear();
    g_have = false;
    return true;
}

void Waiting(int* own, int* claims) {
    *own = 0;
    *claims = 0;
    for (const Owed& o : g_owed) ++*(o.claim ? claims : own);
}

bool Answered() { return g_have; }

bool Listed(AW::Kind kind, const std::wstring& name) {
    return Printable(name) && g_paid.count(Line(kind, Ascii(name))) != 0;
}

Said LastSaid() { return g_lastSaid; }

}  // namespace dev

}  // namespace coop::award_share
