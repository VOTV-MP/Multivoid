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
#include "coop/player/player_profile_store.h"   // ProfileDirOf, the record's folder; SubscribeWorldChanged
#include "coop/player/roster_ledger.h"          // PerSlotState
#include "coop/save/save_transfer.h"            // HostSlot, the save the record is read for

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
#include <filesystem>
#include <fstream>
#include <set>
#include <string>
#include <utility>

namespace coop::award_share {
namespace {

namespace N    = coop::net;
namespace R    = ue_wrap::reflection;
namespace sg   = ue_wrap::script_gate;
namespace AW   = ue_wrap::awards;
namespace fs   = std::filesystem;

UE_FACT_FN(kRowAddPoints, "award_share", L"lib_C", L"addPoints", Declared);
constexpr int kTag = 0x41574431;   // 'AWD1'
constexpr int kMaxDepth = 6;       // lib addPoints <- mainGamemode.addPoints <- the award's own function, within this

std::atomic<N::Session*> g_session{nullptr};
bool g_watchTried = false;   // the one attempt at the watch, made at Install
Counts g_counts;

// HOST: the awards this save has paid, as the file's lines ("a:<name>" / "v:<name>", lowercase).
using Record = std::set<std::string>;
Record g_paid;
Record g_atGather;            // as they stood when the world was last gathered: what a save writes
std::wstring g_recordSlot;    // the save they stand beside
uint32_t g_loadedSerial = 0;
bool g_loaded = false;

// A completion is rare and its pay one row, so the bound is only felt by a flooding client.
constexpr N::IntentBudget kBudget{2.0f, 4.0f};
constexpr size_t kMaxQueued = 32;
struct Slot {
    N::IntentQueue<N::AwardClaimPayload> queue;
};
coop::roster_ledger::PerSlotState<Slot> g_slots;
N::RefusalTally g_tally{"award_share"};

const char* What(AW::Kind kind) { return kind == AW::Kind::Achievement ? "achievement" : "advancement"; }

// The name as the wire and the file hold it: printable ASCII, which every name in the game's tables is.
std::string Ascii(const std::wstring& name) {
    std::string s;
    for (const wchar_t ch : name) s.push_back(ch >= 0x20 && ch <= 0x7E ? static_cast<char>(ch) : '?');
    return s;
}

std::string Line(AW::Kind kind, const std::string& name) {
    std::string k = kind == AW::Kind::Achievement ? "a:" : "v:";
    for (const char ch : name) k.push_back(ch >= 'A' && ch <= 'Z' ? static_cast<char>(ch - 'A' + 'a') : ch);
    return k;
}

// Empty for a world with no save file yet, whose record is in memory until its first save.
fs::path FileIn(const std::wstring& slot) {
    const std::wstring dir = coop::player_profile_store::ProfileDirOf(slot);
    return dir.empty() ? fs::path{} : fs::path(dir) / L"awards.txt";
}

void LoadFrom(const std::wstring& slot) {
    g_paid.clear();
    g_recordSlot = slot;
    g_loadedSerial = coop::save_transfer::HostSlotSerial();
    g_loaded = true;
    if (const fs::path path = FileIn(slot); !path.empty()) {
        std::ifstream in(path);
        std::string line;
        while (std::getline(in, line)) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (line.size() > 2 && (line[0] == 'a' || line[0] == 'v') && line[1] == ':') g_paid.insert(line);
        }
    }
    g_atGather = g_paid;
    UE_LOGI("award_share: HOST %zu award(s) paid in the save '%s'", g_paid.size(), ue_wrap::log::Text(slot).c_str());
}

// Read at the first pay or claim of a hosted world.
void EnsureRecord() {
    if (!g_loaded || g_loadedSerial != coop::save_transfer::HostSlotSerial()) LoadFrom(coop::save_transfer::HostSlot());
}
void OnWorldChanged(uint32_t serial) {
    if (g_loaded && serial != g_loadedSerial) g_loaded = false;
}

bool Paid(const std::string& line) {
    // The drill's red: the record is never asked, so an award pays each player who completes it.
    static const bool s_off = coop::config::ResolveFlag(coop::config_registry::rows::award_record_off);
    return !s_off && g_paid.count(line) != 0;
}

bool Running(N::Session* s, N::Role role) { return s && s->running() && s->role() == role; }

// The award a lib_C::addPoints call pays, read off its caller chain: the save_main's progressAchievement or the saveSlot's
// prAdvanc frame, and the entry it found there (its local `ind`).
bool AwardOfCall(const sg::Call& c, AW::Kind& kind, std::wstring& name) {
    for (int d = 1; d <= kMaxDepth; ++d) {
        sg::FrameView f;
        if (!sg::FrameAt(c, d, f)) return false;
        const std::wstring fn = R::ToString(R::NameOf(f.function));
        const bool ach = _wcsicmp(fn.c_str(), L"progressAchievement") == 0;
        const bool adv = _wcsicmp(fn.c_str(), L"prAdvanc") == 0;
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
    EnsureRecord();
    const std::string line = Line(kind, name);
    if (Paid(line)) {
        ++g_counts.duplicates;
        UE_LOGI("award_share: HOST the %s '%s' was paid in this save already -- not paid again", What(kind), name.c_str());
        return sg::Verdict::Cancel;
    }
    g_paid.insert(line);
    ++g_counts.paid;
    UE_LOGI("award_share: HOST the %s '%s' pays into the balance", What(kind), name.c_str());
    return sg::Verdict::Run;
}

std::chrono::steady_clock::time_point Now() { return std::chrono::steady_clock::now(); }

void Refuse(uint8_t slot, const char* why) {
    ++g_counts.refused;
    g_tally.Note(slot, why, Now());
}

void Execute(const N::AwardClaimPayload& p, uint8_t slot) {
    const std::string name(p.name, p.len);
    const AW::Kind kind = static_cast<AW::Kind>(p.kind);
    AW::Entry entry;
    // The drill's red: only the entries of the host's own lists are known, which an entry joins at its first progress.
    static const bool s_listsOnly = coop::config::ResolveFlag(coop::config_registry::rows::award_table_off);
    if (!AW::Find(kind, std::wstring(name.begin(), name.end()), entry) || (s_listsOnly && !entry.listed))
        return Refuse(slot, "a claim of an entry this game does not have");
    EnsureRecord();
    const std::string line = Line(kind, name);
    // An advancement the host's save holds completed was paid then, before any record: the game keeps it in the save.
    if (Paid(line) || (kind == AW::Kind::Advancement && entry.completed && !g_paid.count(line))) {
        ++g_counts.duplicates;
        UE_LOGI("award_share: HOST slot %u's %s '%s' was paid in this save already -- not paid again", static_cast<unsigned>(slot),
                What(kind), name.c_str());
        return;
    }
    g_paid.insert(line);
    if (entry.award <= 0) return;
    ++g_counts.paid;
    const bool ok = ue_wrap::economy::AddPoints(entry.award);
    UE_LOGI("award_share: HOST slot %u's %s '%s' pays %d into the balance (ok=%d)", static_cast<unsigned>(slot), What(kind), name.c_str(),
            entry.award, ok ? 1 : 0);
}

}  // namespace

void Install(N::Session* session) {
    g_session.store(session, std::memory_order_release);
    if (g_watchTried) return;
    g_watchTried = true;
    if (coop::config::ResolveFlag(coop::config_registry::rows::award_share_off)) return;
    coop::player_profile_store::SubscribeWorldChanged(&OnWorldChanged);
    if (sg::WatchName(kRowAddPoints, kTag, &OnAddPointsPre, nullptr) && sg::NameWatchLive(kRowAddPoints, kTag))
        UE_LOGI("award_share: the watch on lib_C::addPoints is live");
    else
        UE_LOGE("award_share: no watch on lib_C::addPoints -- a client's award pays its own screen only");
}

void Tick(N::Session& session) {
    if (session.role() != N::Role::Host) return;
    for (uint8_t slot = 1; slot < N::kMaxPeers; ++slot) {
        if (g_slots[slot].queue.empty() || !session.IsSlotWorldReady(slot)) continue;
        g_slots[slot].queue.Serve(kBudget, N::NowMs, [&](const N::AwardClaimPayload& p) {
            Execute(p, slot);
            return N::Served::Done;
        });
    }
    if (g_tally.Open()) g_tally.Flush(Now());
}

void OnClaim(N::Session& session, const N::AwardClaimPayload& p, uint8_t senderSlot) {
    UE_ASSERT_GAME_THREAD("award_share::OnClaim");
    if (session.role() != N::Role::Host || senderSlot < 1 || senderSlot >= N::kMaxPeers) return;
    bool printable = p.len > 0 && p.len <= sizeof(p.name);
    for (uint8_t i = 0; printable && i < p.len; ++i) printable = p.name[i] >= 0x20 && p.name[i] <= 0x7E;
    if ((p.kind != static_cast<uint8_t>(AW::Kind::Achievement) && p.kind != static_cast<uint8_t>(AW::Kind::Advancement)) || !printable)
        return Refuse(senderSlot, "a claim of no kind or an unprintable name");
    N::AwardClaimPayload copy = p;
    if (!g_slots[senderSlot].queue.Push(std::move(copy), kMaxQueued)) Refuse(senderSlot, "the claimer's queue is full");
}

void OnWorldGathered() {
    if (g_loaded) g_atGather = g_paid;
}

void OnWorldSaved(const std::wstring& slot) {
    // The drill's red: the record is never written, so a loaded save pays its awards again.
    static const bool s_off = coop::config::ResolveFlag(coop::config_registry::rows::award_save_off);
    if (!g_loaded || s_off) return;
    g_recordSlot = slot;
    if (g_atGather.empty()) return;
    const fs::path path = FileIn(slot);
    std::string bytes;
    for (const std::string& line : g_atGather) bytes.append(line).push_back('\n');
    std::error_code ec;
    if (!path.empty()) fs::create_directories(path.parent_path(), ec);
    if (path.empty() || ec) {
        UE_LOGW("award_share: HOST the save '%s' has no folder for its award record -- its awards may pay again after a load",
                ue_wrap::log::Text(slot).c_str());
        return;
    }
    const coop::atomic_file::Result r =
        coop::atomic_file::Write(path, bytes, coop::atomic_file::Mode::Replace, coop::atomic_file::Sync::ToDisk);
    if (r.ok()) UE_LOGI("award_share: HOST %zu paid award(s) written with the save '%s'", g_atGather.size(), ue_wrap::log::Text(slot).c_str());
    else UE_LOGW("award_share: HOST the award record of the save '%s' was not written (%s) -- its awards may pay again after a load",
                 ue_wrap::log::Text(slot).c_str(), coop::atomic_file::Describe(r).c_str());
}

bool AnythingPending() { return g_loaded && g_paid != g_atGather; }

void OnDisconnect() {
    if (g_counts.paid || g_counts.duplicates || g_counts.refused || g_counts.claimed)
        UE_LOGI("award_share: session end -- paid %u, paid before %u, refused %u, claimed %u", g_counts.paid, g_counts.duplicates,
                g_counts.refused, g_counts.claimed);
    g_counts = Counts{};
    g_tally.Clear();
}

Counts Read() { return g_counts; }

namespace dev {
std::wstring RecordFile() { return FileIn(g_recordSlot).wstring(); }
void Reread() { LoadFrom(g_loaded ? g_recordSlot : coop::save_transfer::HostSlot()); }
}  // namespace dev

}  // namespace coop::award_share
