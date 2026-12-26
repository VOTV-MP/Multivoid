// coop/photo/photography_plus_sync.cpp -- see coop/photo/photography_plus_sync.h.

#include "coop/photo/photography_plus_sync.h"

#include "coop/net/blob_chunks.h"
#include "coop/net/intent_bucket.h"
#include "coop/net/net_clock.h"
#include "coop/net/session.h"
#include "coop/photo/photo_progress_wire.h"
#include "coop/photo/photo_story.h"
#include "coop/world/balance_sync.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/devices/photo_album.h"
#include "ue_wrap/devices/photography_plus.h"
#include "ue_wrap/world/economy.h"

#include <map>
#include <set>
#include <string>
#include <vector>

namespace coop::photography_plus_sync {
namespace {

namespace N  = coop::net;
namespace W  = coop::photo_progress_wire;
namespace PP = ue_wrap::photography_plus;
namespace sg = ue_wrap::script_gate;
using W::Value;

constexpr int kTag = 0x50504C53;  // 'PPLS'

// Every write of a value, and a load that replaces them all.
UE_FACT_FN(kRowSet, "mod.photography_plus", L"pplus_SaveData_Handler_C", L"SetModdedVariable", Declared);
UE_FACT_FN(kRowLoad, "mod.photography_plus", L"pplus_SaveData_Handler_C", L"LoadModdedData", Declared);

// The mod's own save file beside the game's: a client's holds the host's progress, and is not written, as its world save is not.
UE_FACT_FN(kRowSave, "mod.photography_plus", L"pplus_SaveData_Handler_C", L"SaveModdedData", Declared);

// The story's own steps, the host's alone. The first group is on the mod's ModActor_C, a class name every Blueprint mod
// uses, so these are watched by the function's name and the object is asked whose it is.
UE_FACT_FN(kRowNewDay, "mod.photography_plus", nullptr, L"newDayEvents", AnyClass);
UE_FACT_FN(kRowWeek, "mod.photography_plus", nullptr, L"weeklyEvents", AnyClass);
UE_FACT_FN(kRowFirstMail, "mod.photography_plus", nullptr, L"firstEmail", AnyClass);
UE_FACT_FN(kRowMail100, "mod.photography_plus", nullptr, L"updateEmailv0100", AnyClass);
UE_FACT_FN(kRowMail101, "mod.photography_plus", nullptr, L"updateEmailv0101", AnyClass);
UE_FACT_FN(kRowMail103, "mod.photography_plus", nullptr, L"updateEmailv0103", AnyClass);
UE_FACT_FN(kRowTaskDone, "mod.photography_plus", nullptr, L"photoSuccess", AnyClass);
UE_FACT_FN(kRowEntityDone, "mod.photography_plus", nullptr, L"Photo Success Entity", AnyClass);
UE_FACT_FN(kRowMundaneDone, "mod.photography_plus", nullptr, L"photoSuccess_Mundane", AnyClass);
UE_FACT_FN(kRowStart, "mod.photography_plus", nullptr, L"entityPhotoCollectionInitialize", AnyClass);
UE_FACT_FN(kRowDaily, "mod.photography_plus", nullptr, L"entityPhotoCollectionDaily", AnyClass);
UE_FACT_FN(kRowEventItems, "mod.photography_plus", nullptr, L"spawnPhotoEventItems", AnyClass);

UE_FACT_FN(kRowDrone, "mod.photography_plus", L"droneConsole_child_C", L"photoChecking", Declared);
UE_FACT_FN(kRowBooth, "mod.photography_plus", L"secBoothEventManager_C", L"eventTrigger_theImportantOne", Declared);
UE_FACT_FN(kRowStalker, "mod.photography_plus", L"camera_stalker_manager_C", L"attemptSpawnStalkerCam", Declared);
UE_FACT_FN(kRowPhase1, "mod.photography_plus", L"kerfurOmegaEventHandler_C", L"attemptPhase1", Declared);
UE_FACT_FN(kRowPhase2, "mod.photography_plus", L"kerfurOmegaEventHandler_C", L"attemptPhase2", Declared);
UE_FACT_FN(kRowPhase3, "mod.photography_plus", L"kerfurOmegaEventHandler_C", L"attemptPhase3", Declared);
UE_FACT_FN(kRowPhase4, "mod.photography_plus", L"kerfurOmegaEventHandler_C", L"attemptPhase4", Declared);
UE_FACT_FN(kRowPhase5, "mod.photography_plus", L"kerfurOmegaEventHandler_C", L"attemptPhase5", Declared);
UE_FACT_FN(kRowPhase6, "mod.photography_plus", L"kerfurOmegaEventHandler_C", L"attemptPhase6", Declared);

// The bestiary itself is bought on a page whose price is a literal in its own script; every other page's price is read off
// the page (photography_plus::UpgradePrice).
constexpr const wchar_t* kBestiary = L"purchasedBestiary";
constexpr int32_t        kBestiaryPrice = 500;
constexpr int32_t        kMaxAhead = 4096;  // a picture number this far past the host's album names no picture

// A burst covers a player who photographs a crowd; the asks of a held button are one a picture.
constexpr N::IntentBudget kAskBudget{20.f, 5.f};

N::Session* g_session = nullptr;
bool        g_watched = false;

// The values as everybody has them: on the host what it last sent, on a client what the host last said with this player's
// own changes over it, which the host has been asked for. Keyed by the mod's names.
std::map<std::wstring, Value> g_known;
bool      g_dirty = false;       // the mod wrote a value since the last look
bool      g_reload = false;      // CLIENT: the mod's own array is another one (a load, a new world): everything is written again
bool      g_whole = false;       // CLIENT: the host's whole set has come
bool      g_taking = false;      // CLIENT: between a set's first and last blob
uintptr_t g_world = 0;
std::set<int> g_owed;            // HOST: joiners still owed the whole set

coop::blob_chunks::Assembler g_assembler;
N::IntentBucket g_buckets[N::kMaxPeers];
uint32_t g_seq = 1;
Counts   g_counts;

bool Sharing() { return g_session && g_session->running() && g_session->connected(); }
bool IsHost() { return g_session && g_session->role() == N::Role::Host; }

std::map<std::wstring, Value> ReadMine() {
    std::vector<Value> all;
    std::map<std::wstring, Value> out;
    if (PP::ReadAll(all))
        for (Value& v : all) {
            std::wstring id = v.id;
            out.insert_or_assign(std::move(id), std::move(v));
        }
    return out;
}

// ---- the watches ----

void OnWrote(const sg::Call& call) {
    if (!call.fromOurCode) g_dirty = true;
}
void OnLoaded(const sg::Call&) {
    g_dirty = true;
    g_reload = true;
}

sg::Verdict HoldOnClient(const sg::Call& call) {
    if (!Sharing() || IsHost()) return sg::Verdict::Run;
    ++g_counts.held;
    (void)call;
    return sg::Verdict::Cancel;
}
sg::Verdict HoldModOnClient(const sg::Call& call) {
    if (!Sharing() || IsHost() || !PP::IsModActor(call.object)) return sg::Verdict::Run;
    return HoldOnClient(call);
}

void Watch() {
    const ue_wrap::facts::Function* const mods[] = {&kRowNewDay, &kRowWeek, &kRowFirstMail, &kRowMail100, &kRowMail101, &kRowMail103,
                                                    &kRowTaskDone, &kRowEntityDone, &kRowMundaneDone, &kRowStart, &kRowDaily, &kRowEventItems};
    const ue_wrap::facts::Function* const own[] = {&kRowSave, &kRowDrone, &kRowBooth, &kRowStalker, &kRowPhase1, &kRowPhase2,
                                                   &kRowPhase3, &kRowPhase4, &kRowPhase5, &kRowPhase6};
    bool ok = sg::WatchName(kRowSet, kTag, nullptr, &OnWrote) && sg::WatchName(kRowLoad, kTag, nullptr, &OnLoaded);
    for (const auto* r : mods) ok = sg::WatchName(*r, kTag, &HoldModOnClient, nullptr) && ok;
    for (const auto* r : own) ok = sg::WatchName(*r, kTag, &HoldOnClient, nullptr) && ok;
    if (ok) UE_LOGI("photography_plus_sync: the mod's writes and its story's steps are watched");
    else UE_LOGE("photography_plus_sync: a watch was refused -- a client's copy of the mod may run a step of its own");
}

// ---- the host ----

bool SendTo(int slot, const std::vector<Value>& values, bool whole) {
    bool ok = true;
    for (const std::vector<uint8_t>& b : W::EncodeStates(values, whole)) {
        const bool sent = slot < 0 ? coop::blob_chunks::SendBlob(g_session, N::ReliableKind::PhotoProgressState, g_seq++, b)
                                   : coop::blob_chunks::SendBlobToSlot(g_session, slot, N::ReliableKind::PhotoProgressState, g_seq++, b);
        ok = sent && ok;
        if (sent) ++g_counts.statesSent;
    }
    return ok;
}

void HostLook() {
    g_dirty = false;
    std::vector<Value> changed;
    std::map<std::wstring, Value> mine = ReadMine();
    if (!mine.empty())
        for (Value& v : coop::photo_story::HostView()) mine.insert_or_assign(v.id, std::move(v));
    for (auto& [id, v] : mine) {
        if (!W::Crosses(W::ShareOf(id))) continue;
        const auto it = g_known.find(id);
        if (it != g_known.end() && it->second == v) continue;
        changed.push_back(v);
        g_known.insert_or_assign(id, v);
    }
    if (changed.empty() || !g_session->AnyWorldReadyPeer()) return;
    SendTo(-1, changed, false);
    for (const Value& v : changed)
        UE_LOGI("photography_plus_sync: HOST '%ls' changed -- sent (flag %d, number %d, text %zu chars)", v.id.c_str(), v.flag ? 1 : 0,
                v.number, v.text.size());
}

// The task's place is in no value the mod writes, so nothing marks its change.
bool ViewMoved() {
    if (!coop::photo_story::HostViewDue()) return false;
    for (const Value& v : coop::photo_story::HostView()) {
        const auto it = g_known.find(v.id);
        if (it == g_known.end() || it->second != v) return true;
    }
    return false;
}

std::vector<Value> SharedNow() {
    std::vector<Value> out;
    for (const auto& [id, v] : g_known) out.push_back(v);
    return out;
}

void HostPayOwed() {
    for (auto it = g_owed.begin(); it != g_owed.end();) {
        if (!g_session->IsSlotWorldReady(*it) || SendTo(*it, SharedNow(), true)) {
            if (g_session->IsSlotWorldReady(*it))
                UE_LOGI("photography_plus_sync: HOST the whole progress (%zu values) went to slot %d", g_known.size(), *it);
            it = g_owed.erase(it);
        } else {
            ++it;
        }
    }
}

// Takes the price of a page off the shared balance. False when it cannot be told or paid.
bool Charge(const std::wstring& id) {
    int32_t price = 0, have = 0;
    if (id == kBestiary) price = kBestiaryPrice;
    else if (!PP::UpgradePrice(id, price) || price < 0) return false;
    if (!ue_wrap::economy::ReadPoints(&have) || have < price) return false;
    return price == 0 || ue_wrap::economy::AddPoints(-price);
}

// One change of a client's, on the host's own values. False when it is refused.
bool RunChange(std::map<std::wstring, Value>& mine, const W::Change& c, bool& numbers) {
    const auto it = mine.find(c.id);
    if (it == mine.end()) return false;  // the mod makes every value at its first start: an unknown name is no value
    const W::Share share = W::ShareOf(c.id);
    if (c.op == W::Change::Op::Add && W::PictureOf(share, c.entry) >= ue_wrap::photo_album::Count() + kMaxAhead) return false;
    Value v = it->second;
    if (!W::ApplyTo(v, c)) return false;
    if (v == it->second) return true;
    if (share == W::Share::Purchase && !Charge(c.id)) return false;
    if (!PP::Write(v)) return false;
    it->second = v;
    numbers = numbers || W::IsList(share);
    ++g_counts.changesRun;
    return true;
}

// ---- a client ----

// Puts the host's word on every value named, where this mod's copy differs.
void ClientPut(const std::vector<Value>& values) {
    const std::map<std::wstring, Value> mine = ReadMine();
    bool numbers = false;
    for (const Value& v : values) {
        if (W::IsView(v.id)) {
            coop::photo_story::TakeView(v);
            continue;
        }
        const W::Share share = W::ShareOf(v.id);
        if (!W::Crosses(share)) continue;
        const auto it = mine.find(v.id);
        if (it != mine.end() && it->second == v) continue;
        if (!PP::Write(v)) continue;
        numbers = numbers || W::IsList(share);
        ++g_counts.valuesTaken;
    }
    if (numbers) PP::ReloadPhotoNumbers();
}

// What this player's copy of the mod wrote since the last look: asked of the host where a client may, put back where not.
void ClientLook() {
    g_dirty = false;
    if (!g_whole || g_taking) return;
    std::vector<W::Change> asks;
    std::vector<Value> back;
    for (const auto& [id, v] : ReadMine()) {
        const W::Share share = W::ShareOf(id);
        const auto it = g_known.find(id);
        if (!W::Crosses(share) || it == g_known.end() || it->second == v) continue;
        const size_t before = asks.size();
        W::Diff(it->second, v, asks);
        if (asks.size() == before) back.push_back(it->second);
        else it->second = v;
    }
    if (!back.empty()) ClientPut(back);
    for (size_t at = 0; at < asks.size(); at += W::kMaxChanges) {
        const std::vector<uint8_t> b = W::EncodeAsk(asks, at, W::kMaxChanges);
        if (b.empty() || !coop::blob_chunks::SendBlob(g_session, N::ReliableKind::PhotoProgressAsk, g_seq++, b))
            UE_LOGW("photography_plus_sync: CLIENT %zu change(s) could not be sent", asks.size() - at);
        else ++g_counts.asksSent;
    }
    for (const W::Change& c : asks)
        UE_LOGI("photography_plus_sync: CLIENT asks '%ls' op %u number %d entry '%ls'", c.id.c_str(), static_cast<unsigned>(c.op), c.number,
                c.entry.c_str());
}

}  // namespace

void Install(N::Session* session) {
    g_session = session;
    if (g_watched) return;
    g_watched = true;
    W::RunSelftest();
    Watch();
}

void Tick() {
    if (!Sharing()) return;
    if (IsHost() && g_world != 0 && !g_known.empty() && g_world == PP::World() && ViewMoved()) g_dirty = true;
    if (!g_dirty && !g_reload && g_owed.empty() && g_world != 0 && g_world == PP::World()) return;
    if (!PP::Present()) return;
    const bool newWorld = g_world != PP::World();
    g_world = PP::World();
    if (IsHost()) {
        g_reload = false;
        if (newWorld) g_known.clear();   // every value is sent again to whoever is here
        if (newWorld || g_dirty) HostLook();
        // The mod makes its values some moments after it stands; an empty set would tell a joiner there is no progress.
        if (!g_known.empty()) HostPayOwed();
        return;
    }
    if (newWorld || g_reload) {
        g_reload = false;
        g_dirty = false;
        if (!g_taking) ClientPut(SharedNow());
        return;
    }
    ClientLook();
}

void QueueConnectBroadcastForSlot(int slot) {
    if (IsHost() && slot > 0 && slot < static_cast<int>(N::kMaxPeers)) g_owed.insert(slot);
}

void OnState(const N::BlobChunkPayload& p, int senderSlot) {
    std::vector<uint8_t> b;
    if (IsHost() || !g_assembler.OnChunk(p, static_cast<uint8_t>(senderSlot), b)) return;
    W::State st;
    if (!W::DecodeState(b, st)) {
        UE_LOGW("photography_plus_sync: CLIENT a malformed state (%zu bytes) -- dropped", b.size());
        return;
    }
    const bool here = PP::Present() && g_world == PP::World() && !g_reload;
    if (here && g_dirty) ClientLook();   // this player's own changes are asked for before the host's word lands on them
    if (st.first) {
        g_known.clear();
        g_taking = true;
    }
    for (const Value& v : st.values) g_known.insert_or_assign(v.id, v);
    if (st.last) {
        g_taking = false;
        g_whole = true;
        UE_LOGI("photography_plus_sync: CLIENT the host's progress is here, %zu values", g_known.size());
    }
    if (here) ClientPut(st.values);
}

void OnAsk(const N::BlobChunkPayload& p, int senderSlot) {
    std::vector<uint8_t> b;
    if (!IsHost() || senderSlot <= 0 || senderSlot >= static_cast<int>(N::kMaxPeers) ||
        !g_assembler.OnChunk(p, static_cast<uint8_t>(senderSlot), b))
        return;
    std::vector<W::Change> asks;
    if (!W::DecodeAsk(b, asks)) {
        UE_LOGW("photography_plus_sync: HOST a malformed ask from slot %d (%zu bytes) -- dropped", senderSlot, b.size());
        return;
    }
    const bool paced = g_buckets[senderSlot].Take(kAskBudget, N::NowMs());
    std::map<std::wstring, Value> mine;
    if (PP::Present()) mine = ReadMine();
    bool numbers = false;
    std::set<std::wstring> refused;
    for (const W::Change& c : asks) {
        const bool step = c.op == W::Change::Op::Step;
        if (paced && (step ? coop::photo_story::HostRun(c.id, c.entry) : RunChange(mine, c, numbers))) {
            UE_LOGI("photography_plus_sync: HOST slot %d: '%ls' op %u number %d entry '%ls'", senderSlot, c.id.c_str(),
                    static_cast<unsigned>(c.op), c.number, c.entry.c_str());
            continue;
        }
        ++g_counts.refused;
        refused.insert(c.id);
        UE_LOGW("photography_plus_sync: HOST slot %d's change of '%ls' refused%s", senderSlot, c.id.c_str(), paced ? "" : " (too many asks)");
    }
    if (numbers) PP::ReloadPhotoNumbers();
    if (!mine.empty()) HostLook();
    std::vector<Value> back;
    bool bought = false;
    for (const std::wstring& id : refused) {
        const auto it = g_known.find(id);
        if (it != g_known.end()) back.push_back(it->second);
        bought = bought || W::ShareOf(id) == W::Share::Purchase;
    }
    if (!back.empty()) SendTo(senderSlot, back, false);
    if (bought) coop::balance_sync::SendCurrentToSlot(senderSlot);   // its own page has taken the price off its copy already
}

void OnDisconnectSlot(int slot) {
    if (slot < 0 || slot >= static_cast<int>(N::kMaxPeers)) return;
    g_assembler.ClearSlot(static_cast<uint8_t>(slot));
    g_buckets[slot].Reset();
    g_owed.erase(slot);
}

void OnDisconnect() {
    if (g_counts.statesSent || g_counts.valuesTaken || g_counts.asksSent || g_counts.held)
        UE_LOGI("photography_plus_sync: session end -- states %u, values taken %u, asks %u, changes run %u, refused %u, steps held %u",
                g_counts.statesSent, g_counts.valuesTaken, g_counts.asksSent, g_counts.changesRun, g_counts.refused, g_counts.held);
    g_counts = Counts{};
    g_known.clear();
    g_dirty = g_reload = g_whole = g_taking = false;
    g_world = 0;
    g_owed.clear();
    g_assembler.Clear();
    for (N::IntentBucket& k : g_buckets) k.Reset();
}

Counts Read() {
    Counts c = g_counts;
    c.whole = g_whole;
    return c;
}

void NoteOwnWrite() { g_dirty = true; }

void AskStep(const std::wstring& id, const std::wstring& key) {
    if (!Sharing() || IsHost()) return;
    const std::vector<uint8_t> b = W::EncodeAsk({W::Change{W::Change::Op::Step, id, 0, key}}, 0, 1);
    if (b.empty() || !coop::blob_chunks::SendBlob(g_session, N::ReliableKind::PhotoProgressAsk, g_seq++, b))
        UE_LOGW("photography_plus_sync: CLIENT the step '%ls' could not be asked for", id.c_str());
    else ++g_counts.asksSent;
}

}  // namespace coop::photography_plus_sync
