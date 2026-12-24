// coop/player/skin_shown.cpp -- see coop/player/skin_shown.h.

#include "coop/player/skin_shown.h"

#include "coop/player/client_model.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/player/roster_ledger.h"
#include "coop/player/skin_registry.h"
#include "ue_wrap/core/hot_path_guard.h"
#include "ue_wrap/core/log.h"

#include <algorithm>
#include <chrono>
#include <map>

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
};

coop::roster_ledger::PerSlotState<Slot> g_slots;

// The verdicts, by pak name, for the process.
std::map<std::string, Verdict> g_verdicts;

std::vector<ChangedFn>& Subscribers() {
    static std::vector<ChangedFn> v;
    return v;
}

// The verdict of a pak name, asked for when none is held, and again for a No when `recheck`. The resolver declining to
// ask (Unknown, inside its own retry window) leaves the last verdict standing.
Verdict VerdictOf(const std::string& name, bool recheck) {
    const auto it = g_verdicts.find(name);
    const Verdict held = it == g_verdicts.end() ? Verdict::None : it->second;
    if (held == Verdict::Yes || (held == Verdict::No && !recheck)) return held;
    const coop::client_model::Wearable answer = coop::client_model::CanWearSkin(name);
    if (answer == coop::client_model::Wearable::Unknown) return held;
    const Verdict now = answer == coop::client_model::Wearable::Yes ? Verdict::Yes : Verdict::No;
    g_verdicts[name] = now;
    return now;
}

// The shown name on a slot's puppet.
void PutOnBody(coop::RemotePlayer& puppet, const State& state) {
    if (state.shown.empty() || puppet.ApplySkin(state.shown)) return;
    // A pak found wearable is left to the next converge; a backup that does not go on (its pak is missing here) gives
    // the stock body.
    const bool pakShown = state.record.tag == 1 && state.shown == state.record.value;
    if (!pakShown) puppet.ApplySkin(coop::skins::kNativeSkinName);
}

void Decide(int slot, bool recheck) {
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
    if (record.tag == 1) {
        if (s.asked.Admit(record.value)) {
            verdict = VerdictOf(record.value, recheck);
        } else if (!s.boundSaid) {
            s.boundSaid = true;
            UE_LOGW("skin_shown: slot %d has named more than %zu pak skins -- the rest show their backup", slot,
                    kAskedNamesMax);
        }
    }
    Shown shown = ShownOf(record, verdict);
    std::string worn = coop::net::WornName(record, &coop::skins::BackupName);
    const bool changed = worn != s.state.worn || shown.name != s.state.shown || shown.notHere != s.state.notHere;
    s.state.worn = std::move(worn);
    s.state.shown = std::move(shown.name);
    s.state.notHere = shown.notHere;
    if (coop::RemotePlayer* puppet = coop::players::Registry::Get().Puppet(static_cast<uint8_t>(slot)))
        PutOnBody(*puppet, s.state);
    if (!changed) return;
    UE_LOGI("skin_shown: slot %d wears '%s', shown '%s'%s", slot, s.state.worn.c_str(), s.state.shown.c_str(),
            s.state.notHere ? " (not here)" : "");
    for (ChangedFn fn : Subscribers()) fn(slot);
}

void OnRecord(int slot, const coop::net::SkinRecord&) { Decide(slot, false); }

// The ledger cleared this slot's state before it told this: the new occupant starts from its own record.
void OnReplaced(int slot, const coop::roster_ledger::Row&, const coop::roster_ledger::Row& incoming) {
    if (incoming.occupied()) Decide(slot, false);
}

}  // namespace

Shown ShownOf(const coop::net::SkinRecord& record, Verdict verdict) {
    if (record == coop::net::SkinRecord{}) return {};
    if (record.tag == 1 && verdict == Verdict::Yes) return {record.value, false};
    return {coop::skins::BackupName(record.backup), record.tag == 1 && verdict == Verdict::No};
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

void Converge() {
    for (int slot = 0; slot < coop::roster_ledger::kMaxSlots; ++slot) Decide(slot, true);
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
}

}  // namespace coop::skin_shown
