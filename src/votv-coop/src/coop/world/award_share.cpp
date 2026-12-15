// coop/world/award_share.cpp -- see coop/world/award_share.h.

#include "coop/world/award_share.h"

#include "coop/atomic_file/atomic_file.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/intent_queue.h"
#include "coop/net/net_clock.h"
#include "coop/net/protocol.h"
#include "coop/net/refusal_tally.h"
#include "coop/net/session.h"
#include "coop/player/player_profile_store.h"   // SlotDir, the record's folder; SubscribeWorldChanged: a new world to host
#include "coop/player/players_registry.h"
#include "coop/player/roster_ledger.h"   // PerSlotState
#include "coop/save/save_transfer.h"   // HostSlot: the save the record is kept for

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
#include <cwctype>
#include <filesystem>
#include <fstream>
#include <string>
#include <unordered_set>
#include <utility>

namespace coop::award_share {
namespace {

namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace sg = ue_wrap::script_gate;
namespace AW = ue_wrap::awards;
namespace fs = std::filesystem;

UE_FACT_FN(kRowAddPoints, "award_share", L"lib_C", L"addPoints", Declared);
constexpr int kTag = 0x41574431;   // 'AWD1'
constexpr int kMaxDepth = 6;       // lib addPoints <- mainGamemode.addPoints <- the award's own function, within this

std::atomic<N::Session*> g_session{nullptr};
bool g_registered = false, g_settled = false;
Counts g_counts;

std::unordered_set<std::wstring> g_paid;   // HOST: "a:<name>" / "v:<name>", lowercase
std::wstring g_loadedSlot;
uint32_t g_loadedSerial = 0;
bool g_loaded = false;

// A completion is rare and its pay one row, so the bound is only felt by a flooding client.
constexpr N::IntentBudget kBudget{2.0f, 4.0f};
constexpr size_t kMaxQueued = 8;
struct Slot {
    N::IntentQueue<N::AwardClaimPayload> queue;
};
coop::roster_ledger::PerSlotState<Slot> g_slots;
N::RefusalTally g_tally{"award_share"};

std::wstring Key(AW::Kind kind, const std::wstring& name) {
    std::wstring k = kind == AW::Kind::Achievement ? L"a:" : L"v:";
    for (const wchar_t ch : name) k.push_back(static_cast<wchar_t>(std::towlower(ch)));
    return k;
}

// <mod data>/coop_players/<slot>/awards.txt, beside the slot's player profiles (the profile store's slot folder, whose
// own cleanups touch only <guid>.json files; a new save's is ForgetSlot below). Empty for a slot that is not one path component, or none: a New Game not
// saved yet, whose record is kept in memory only.
fs::path RecordPath(const std::wstring& slot) {
    const fs::path dir = coop::player_profile_store::SlotDir(slot);
    return dir.empty() ? fs::path{} : dir / L"awards.txt";
}

void LoadRecord() {
    g_paid.clear();
    g_loadedSlot = coop::save_transfer::HostSlot();
    g_loadedSerial = coop::save_transfer::HostSlotSerial();
    g_loaded = true;
    const fs::path path = RecordPath(g_loadedSlot);
    if (path.empty()) return;
    std::ifstream in(path);
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.size() > 2 && (line[0] == 'a' || line[0] == 'v') && line[1] == ':') g_paid.insert(std::wstring(line.begin(), line.end()));
    }
    UE_LOGI("award_share: HOST %zu award(s) already paid in save '%ls'", g_paid.size(), g_loadedSlot.c_str());
}

// The record is the hosted save's: read again at a pay or a claim when the host's slot serial is no longer the one it
// was read for, and dropped at the profile store's announce of a new world.
void EnsureRecord() {
    if (!g_loaded || g_loadedSerial != coop::save_transfer::HostSlotSerial()) LoadRecord();
}
void OnWorldChanged(uint32_t serial) {
    if (g_loaded && serial != g_loadedSerial) g_loaded = false;
}

// The whole record written again through atomic_file, as the profile store writes its files: a kill mid-write leaves the
// old record or the new one.
void Record(const std::wstring& key) {
    g_paid.insert(key);
    const fs::path path = RecordPath(g_loadedSlot);
    if (path.empty()) return;
    std::string bytes;
    for (const std::wstring& k : g_paid) bytes.append(k.begin(), k.end()).push_back('\n');
    std::error_code ec;
    fs::create_directories(path.parent_path(), ec);
    const coop::atomic_file::Result r = coop::atomic_file::Write(path, bytes, coop::atomic_file::Mode::Replace, coop::atomic_file::Sync::ToDisk);
    if (!r.ok()) {
        UE_LOGW("award_share: HOST the record '%ls' could not be written (%s) -- this award may pay again after a reload", path.c_str(),
                coop::atomic_file::Describe(r).c_str());
        return;
    }
    UE_LOGI("award_share: HOST the record '%ls' holds %zu award(s)", path.c_str(), g_paid.size());
}

bool IsHost(N::Session* s) { return s && s->running() && s->role() == N::Role::Host; }
bool IsClient(N::Session* s) { return s && s->running() && s->role() == N::Role::Client; }

// The award a lib_C::addPoints call pays, read off its caller chain: the save_main's progressAchievement or the saveSlot's
// pradvanc frame, and the entry it found there (its local `ind`).
bool AwardOfCall(const sg::Call& c, AW::Kind& kind, std::wstring& name) {
    for (int d = 1; d <= kMaxDepth; ++d) {
        sg::FrameView f;
        if (!sg::FrameAt(c, d, f)) return false;
        const std::wstring fn = R::ToString(R::NameOf(f.function));
        const bool ach = _wcsicmp(fn.c_str(), L"progressAchievement") == 0;
        const bool adv = _wcsicmp(fn.c_str(), L"pradvanc") == 0;
        if (!ach && !adv) continue;
        if (!f.object || !f.locals) return false;
        const int32_t oi = R::FindPropertyOffset(f.function, L"ind");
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
    if (!IsHost(s) && !IsClient(s)) return sg::Verdict::Run;
    AW::Kind kind{};
    std::wstring name;
    if (!AwardOfCall(c, kind, name)) return sg::Verdict::Run;
    const char* const what = kind == AW::Kind::Achievement ? "achievement" : "advancement";
    if (IsClient(s)) {
        N::AwardClaimPayload p{};
        p.kind = static_cast<uint8_t>(kind);
        const size_t n = name.size() < sizeof(p.name) ? name.size() : sizeof(p.name);
        for (size_t i = 0; i < n; ++i) p.name[i] = static_cast<char>(name[i] < 0x80 ? name[i] : '?');
        p.len = static_cast<uint8_t>(n);
        const bool sent = s->SendReliableToSlot(0, N::ReliableKind::AwardClaim, &p, sizeof(p));
        ++g_counts.claimed;
        UE_LOGI("award_share: CLIENT the %s '%ls' completed -- its points claimed of the host (sent=%d)", what, name.c_str(), sent ? 1 : 0);
        return sg::Verdict::Cancel;
    }
    EnsureRecord();
    const std::wstring key = Key(kind, name);
    if (g_paid.count(key)) {
        ++g_counts.duplicates;
        UE_LOGI("award_share: HOST the %s '%ls' was paid in this save already -- not paid again", what, name.c_str());
        return sg::Verdict::Cancel;
    }
    Record(key);
    ++g_counts.paid;
    UE_LOGI("award_share: HOST the %s '%ls' pays into the balance (first in this save)", what, name.c_str());
    return sg::Verdict::Run;
}

std::chrono::steady_clock::time_point Now() { return std::chrono::steady_clock::now(); }

// False keeps the claim at its queue head: the host has no puppet for the claimer yet. Everything else is paid or
// refused, and consumed.
bool Execute(N::Session& session, const N::AwardClaimPayload& p, uint8_t senderSlot) {
    if (!session.IsSlotWorldReady(senderSlot)) return g_tally.Note(senderSlot, "the claimer's world is not ready", Now()), true;
    const coop::players::PuppetLife life = coop::players::Registry::Get().LifeOf(senderSlot);
    if (life == coop::players::PuppetLife::None) return false;
    if (life == coop::players::PuppetLife::Dead) return g_tally.Note(senderSlot, "the claimer's player is not alive", Now()), true;
    std::wstring name;
    for (uint8_t i = 0; i < p.len; ++i) name.push_back(static_cast<wchar_t>(static_cast<unsigned char>(p.name[i])));
    const AW::Kind kind = static_cast<AW::Kind>(p.kind);
    const char* const what = kind == AW::Kind::Achievement ? "achievement" : "advancement";
    EnsureRecord();
    const std::wstring key = Key(kind, name);
    int32_t award = 0;
    bool completedHere = false;
    if (!AW::AwardOf(kind, name, award, completedHere))
        return g_tally.Note(senderSlot, "a claim of an entry this game does not have", Now()), true;
    // This save completed the advancement on the host's own copy, before any record: its award was paid then.
    if (g_paid.count(key) || (kind == AW::Kind::Advancement && completedHere)) {
        ++g_counts.duplicates;
        UE_LOGI("award_share: HOST slot %u's %s '%ls' was paid in this save already -- not paid again", static_cast<unsigned>(senderSlot),
                what, name.c_str());
        return true;
    }
    Record(key);
    if (award <= 0) return true;
    ++g_counts.paid;
    const bool ok = ue_wrap::economy::AddPoints(award);
    UE_LOGI("award_share: HOST slot %u's %s '%ls' pays %d into the balance (first in this save, ok=%d)", static_cast<unsigned>(senderSlot),
            what, name.c_str(), award, ok ? 1 : 0);
    return true;
}

}  // namespace

void Install(N::Session* session) {
    g_session.store(session, std::memory_order_release);
    coop::player_profile_store::SubscribeWorldChanged(&OnWorldChanged);
}

void Tick(N::Session& session) {
    static const bool s_off = coop::config::ResolveFlag(coop::config_registry::rows::award_share_off);
    N::Session* const s = g_session.load(std::memory_order_acquire);
    if (s_off || !s) return;
    if (IsHost(&session)) {
        for (uint8_t slot = 1; slot < N::kMaxPeers; ++slot)
            g_slots[slot].queue.Serve(kBudget, N::NowMs, [&](const N::AwardClaimPayload& p) {
                return Execute(session, p, slot) ? N::Served::Done : N::Served::Wait;
            });
        g_tally.Flush(Now());
    }
    if (g_settled) return;
    if (!g_registered) {
        g_registered = sg::WatchName(kRowAddPoints, kTag, &OnAddPointsPre, nullptr);
        if (!g_registered) {
            g_settled = true;
            UE_LOGE("award_share: the gate took no watch on lib_C::addPoints -- awards pay on each machine as before");
            return;
        }
    }
    if (!sg::NameWatchSettled(kRowAddPoints, kTag)) return;
    g_settled = true;
    if (sg::NameWatchLive(kRowAddPoints, kTag)) UE_LOGI("award_share: the watch on lib_C::addPoints is live");
    else UE_LOGE("award_share: the watch on lib_C::addPoints settled dead -- awards pay on each machine as before");
}

void OnClaim(N::Session& session, const N::AwardClaimPayload& p, uint8_t senderSlot) {
    UE_ASSERT_GAME_THREAD("award_share::OnClaim");
    if (session.role() != N::Role::Host || senderSlot < 1 || senderSlot >= N::kMaxPeers) return;
    bool printable = p.len > 0 && p.len <= sizeof(p.name);
    for (uint8_t i = 0; printable && i < p.len; ++i) printable = p.name[i] >= 0x20 && p.name[i] <= 0x7E;
    if ((p.kind != static_cast<uint8_t>(AW::Kind::Achievement) && p.kind != static_cast<uint8_t>(AW::Kind::Advancement)) || !printable)
        return g_tally.Note(senderSlot, "a claim of no kind or an unprintable name", Now());
    N::AwardClaimPayload copy = p;
    if (!g_slots[senderSlot].queue.Push(std::move(copy), kMaxQueued)) g_tally.Note(senderSlot, "the claimer's queue is full", Now());
}

void OnDisconnect() {
    if (g_counts.paid || g_counts.duplicates || g_counts.claimed)
        UE_LOGI("award_share: session end -- paid %u, duplicates not paid %u, claimed %u", g_counts.paid, g_counts.duplicates, g_counts.claimed);
    g_counts = Counts{};
    g_tally.Clear();
    g_loaded = false;
    g_paid.clear();
}

Counts Read() { return g_counts; }

void ForgetSlot(const std::wstring& slot) {
    const fs::path path = RecordPath(slot);
    std::error_code ec;
    if (path.empty() || !fs::remove(path, ec)) {
        if (ec) UE_LOGW("award_share: HOST the record '%ls' a deleted save left could not be removed (%s) -- its awards will not pay in the new save",
                        path.c_str(), ec.message().c_str());
        return;
    }
    UE_LOGI("award_share: HOST the save '%ls' is new -- the award record a deleted save of that name had left removed", slot.c_str());
}

}  // namespace coop::award_share
