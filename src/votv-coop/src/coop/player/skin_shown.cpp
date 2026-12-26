// coop/player/skin_shown.cpp -- see coop/player/skin_shown.h.

#include "coop/player/skin_shown.h"

#include "coop/content_policy/policy.h"
#include "coop/dev/backup_skin_red.h"  // [dev] the drill's red arms
#include "coop/dev/server_skin_red.h"  // [dev] and the server skin drill's
#include "coop/net/refusal_tally.h"
#include "coop/player/client_model.h"
#include "coop/player/file_skin_source.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/player/roster_ledger.h"
#include "coop/player/skin_registry.h"
#include "ue_wrap/core/hot_path_guard.h"
#include "ue_wrap/core/log.h"

#include <algorithm>
#include <chrono>

namespace coop::skin_shown {
namespace {

using Clock = std::chrono::steady_clock;

// A slot's records are decided at most once in this; a sooner one waits for the converge, the newest wins.
constexpr auto kPace = std::chrono::seconds(1);

struct Slot {
    State state;
    AskedNames asked;
    Clock::time_point decidedAt{};
    bool decided = false;    // a record of this occupant was decided, so the pace holds
    bool boundSaid = false;  // the line about the bound on asked names was said
    int sameRecordLines = 0;  // lines said since the record last changed
};

constexpr int kSameRecordLines = 4;  // then only counted: a host's rows can move what is shown of one record without end

coop::roster_ledger::PerSlotState<Slot> g_slots;
coop::net::RefusalTally g_tally{"skin_shown"};
uint32_t g_converges = 0;

std::vector<ChangedFn>& Subscribers() {
    static std::vector<ChangedFn> v;
    return v;
}

// The shown name on a slot's puppet. What is decided here can be worn; an apply that fails is left to the next
// converge.
void PutOnBody(coop::RemotePlayer& puppet, const State& state) {
    if (!state.shown.empty()) puppet.ApplySkin(state.shown);
}

void Decide(int slot) {
    UE_ASSERT_GAME_THREAD("skin_shown::Decide");
    if (slot < 0 || slot >= coop::roster_ledger::kMaxSlots) return;
    const coop::roster_ledger::Row& row = coop::roster_ledger::Get(slot);
    if (!row.occupied()) return;
    Slot& s = g_slots[slot];
    if (row.record != s.state.record) {
        const Clock::time_point now = Clock::now();
        if (s.decided && now - s.decidedAt < kPace) return;
        s.state.record = row.record;
        s.decidedAt = now;
        s.decided = true;
    }
    const coop::net::SkinRecord& record = s.state.record;
    Verdict verdict = Verdict::None;
    const bool server = record.tag == coop::net::kSkinTagServer && record.value.size() == coop::net::kSkinIdBytes;
    const std::span<const uint8_t> id(reinterpret_cast<const uint8_t*>(record.value.data()),
                                      server ? record.value.size() : 0);
    namespace Red = coop::dev::backup_skin_red;
    if (record.tag == 1 && !Red::Is(Red::Arm::NoConverge)) {
        if (s.asked.Admit(record.value)) {
            verdict = coop::client_model::CanWearSkin(record.value) ? Verdict::Yes : Verdict::No;
        } else if (!s.boundSaid) {
            s.boundSaid = true;
            UE_LOGW("skin_shown: slot %d has named more than %zu pak skins -- the rest show their backup", slot,
                    kAskedNamesMax);
        }
    }
    // The server's skin is asked for only while its row stands and the player lets skins show; while it is downloaded or
    // built there is no verdict and the backup stands.
    if (server && !Red::Is(Red::Arm::NoConverge) && coop::file_skins::RowStands(id) &&
        coop::content_policy::MayShow(coop::content_policy::Kind::Skins)) {
        const auto can = coop::client_model::CanWear(coop::skins::HostSkinName(id));
        if (can != coop::client_model::Wearable::Making)
            verdict = can == coop::client_model::Wearable::Yes ? Verdict::Yes : Verdict::No;
    }
    // A backup nobody will see is not asked of the disk.
    const bool backupHere =
        verdict == Verdict::Yes || coop::client_model::CanWearSkin(coop::skins::BackupName(record.backup));
    Shown shown = ShownOf(record, verdict, backupHere);
    // [dev] the drill's red: the backup is ignored, so a pak that is not here leaves the stock body.
    if (Red::Is(Red::Arm::NoBackup) && verdict != Verdict::Yes && !shown.name.empty())
        shown.name = coop::skins::kNativeSkinName;
    // [dev] the server skin drill's red: the viewer's own folder is asked for another player's skin.
    if (server && coop::dev::server_skin_red::Is(coop::dev::server_skin_red::Arm::AskOwnFolder) &&
        coop::client_model::CanWearSkin(coop::skins::FileSkinName(id)))
        shown.name = coop::skins::FileSkinName(id);
    std::string worn = coop::net::WornName(record, &coop::skins::BackupName, &coop::skins::HostSkinName);
    std::string title = server ? coop::file_skins::RowTitle(worn) : std::string();
    const bool named = worn != s.state.worn;  // a new record, which the pace bounds
    const bool changed = named || shown.name != s.state.shown || shown.notHere != s.state.notHere || title != s.state.title;
    s.state.title = std::move(title);
    s.state.worn = std::move(worn);
    s.state.shown = std::move(shown.name);
    s.state.notHere = shown.notHere;
    if (coop::RemotePlayer* puppet = coop::players::Registry::Get().Puppet(static_cast<uint8_t>(slot)))
        PutOnBody(*puppet, s.state);
    if (!changed) return;
    if (named) s.sameRecordLines = 0;
    if (named || s.sameRecordLines < kSameRecordLines) {
        if (!named) ++s.sameRecordLines;
        UE_LOGI("skin_shown: slot %d wears '%s', shown '%s'%s", slot, s.state.worn.c_str(), s.state.shown.c_str(),
                s.state.notHere ? " (not here)" : "");
    } else {
        g_tally.Note(coop::net::RefusalTally::kNoSender, "what is shown of one record moved again -- only counted now",
                     Clock::now());
    }
    for (ChangedFn fn : Subscribers()) fn(slot);
}

void OnRecord(int slot, const coop::net::SkinRecord&) { Decide(slot); }

// The server's skin is the host's, slot 0's, alone.
void OnServerSkin(coop::file_skins::ServerChange) { Decide(0); }

// The ledger cleared this slot's state before it told this: the new occupant starts from its own record.
void OnReplaced(int slot, const coop::roster_ledger::Row&, const coop::roster_ledger::Row& incoming) {
    if (incoming.occupied()) Decide(slot);
}

}  // namespace

Shown ShownOf(const coop::net::SkinRecord& record, Verdict verdict, bool backupHere) {
    if (record == coop::net::SkinRecord{}) return {};
    const bool pak = record.tag == coop::net::kSkinTagPak, server = record.tag == coop::net::kSkinTagServer;
    if (pak && verdict == Verdict::Yes) return {record.value, false};
    if (server && verdict == Verdict::Yes)
        return {coop::skins::HostSkinName(std::span<const uint8_t>(
                    reinterpret_cast<const uint8_t*>(record.value.data()), record.value.size())),
                false};
    const char* backup = backupHere ? coop::skins::BackupName(record.backup) : coop::skins::kNativeSkinName;
    return {backup, (pak || server) && verdict == Verdict::No};
}

bool AskedNames::Admit(const std::string& name) {
    if (std::find(names.begin(), names.end(), name) != names.end()) return true;
    if (names.size() >= kAskedNamesMax) return false;
    names.push_back(name);
    return true;
}

const State& Of(int slot) {
    static const State kNone;
    if (slot < 0 || slot >= coop::roster_ledger::kMaxSlots) return kNone;
    return g_slots[slot].state;
}

uint32_t Converges() { return g_converges; }

void Converge() {
    ++g_converges;
    g_tally.Flush(Clock::now());
    for (int slot = 0; slot < coop::roster_ledger::kMaxSlots; ++slot) Decide(slot);
}

void Subscribe(ChangedFn fn) {
    if (!fn) return;
    for (ChangedFn existing : Subscribers())
        if (existing == fn) return;
    Subscribers().push_back(fn);
}

void Install() {
    coop::roster_ledger::SubscribeRecord(&OnRecord);
    coop::roster_ledger::SubscribeSlotReplaced(&OnReplaced);
    coop::file_skins::SubscribeServer(&OnServerSkin);
}

}  // namespace coop::skin_shown
