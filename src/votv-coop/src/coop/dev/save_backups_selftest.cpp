// coop/dev/save_backups_selftest.cpp -- [dev] the save browser's grouping of backups, scanned against slots the game made.
// See the header. Phases on the game thread, once per process: BACKUPS (the game's quick save called twice, each backup's
// name taken from the engine's write notice), SCANNING (the browser's own RefreshAsync, awaited on its revision), then the
// judgement and the deletion of every slot made. Nothing here runs per frame but a counter compare.
#include "coop/dev/save_backups_selftest.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/save/save_notice.h"
#include "coop/session/rig_verdict.h"
#include "ue_wrap/actors/inventory.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/field_io.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_save.h"
#include "ue_wrap/engine/save_browser.h"
#include "ue_wrap/engine/save_to_slot_hook.h"
#include "ue_wrap/world/game_mode.h"
#include "ue_wrap/world/world_singleton.h"

#include <windows.h>

#include <algorithm>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <string>
#include <system_error>
#include <vector>

namespace coop::dev::save_backups_selftest {
namespace {

namespace R  = ue_wrap::reflection;
namespace SB = ue_wrap::save_browser;
namespace RV = coop::rig_verdict;

constexpr const char* kTag = "save-backups";
// The game's quick save runs across a latent delay and may refuse: the bounds only say INVALID, and are never a verdict.
constexpr uint64_t kBoundMs = 60000;
constexpr uint64_t kAllowBoundMs = 120000;
constexpr uint64_t kAllowPollMs = 250;
constexpr uint64_t kReadyBoundMs = 180000;
constexpr uint64_t kScanBoundMs = 30000;
constexpr size_t kBackupsMade = 2;

enum class Phase { Idle, Backups, Scanning, Done };
Phase g_phase = Phase::Idle;
uint64_t g_startedAt = 0, g_readySince = 0, g_nextPollAt = 0, g_since = 0;
std::string g_lastWhy;

std::wstring g_ownMain;                // the host's slot, the main save the backups belong to
std::vector<std::wstring> g_backups;   // the backups of it, in the order they were made
size_t g_calls = 0;                    // quick saves called
std::vector<std::wstring> g_made;      // every slot this run made and has not deleted yet
std::wstring g_orphanMain, g_orphanSub;
bool g_scanStarted = false;            // this run's own RefreshAsync began (a call into a scan in flight does not count)
uint64_t g_revBefore = 0;              // the browser's revision when that scan began
bool g_groupOff = false;
// The written-seam table has four places. This run's is given back at its ending, except while a quick save it called has
// not yet written its backup: that write may land after the verdict, and the backup it names must still be deleted.
bool g_subscribed = false;
bool g_late = false;                   // an unanswered quick save was left behind by the ending
bool g_lateLanded = false;             // ... and its backup has been written
uint64_t g_lateSince = 0;              // when the ending left it; a quick save the game refused never writes, so the wait is bounded
constexpr uint64_t kLateBoundMs = 60000;

void OnWritten(void* saveObject, const wchar_t* slotName);

void Release() {
    if (!g_subscribed) return;
    g_subscribed = false;
    ue_wrap::save_to_slot_hook::RemoveWritten(&OnWritten);
}

// The engine's report of a world save written (ue_wrap/engine/save_to_slot_hook). The game's quick save writes the LIVE save
// object to "<slot>_SUB_<n>": that write is the backup's name. Any other world save is not this run's. After the ending it
// only records the late backup; the next tick deletes it (a delete is no call to make inside the engine's write notice).
void OnWritten(void* saveObject, const wchar_t* slotName) {
    const bool late = g_phase == Phase::Done && g_late && !g_lateLanded;
    if ((g_phase != Phase::Backups && !late) || !saveObject || saveObject != ue_wrap::inventory::ResolveSaveSlot()) return;
    const std::wstring slot = slotName ? slotName : L"";
    const std::wstring head = g_ownMain + L"_SUB_";
    if (slot.size() <= head.size() || slot.compare(0, head.size(), head) != 0) return;
    if (std::find(g_backups.begin(), g_backups.end(), slot) != g_backups.end()) return;
    g_backups.push_back(slot);
    g_made.push_back(slot);
    if (late) g_lateLanded = true;
}

// UGameplayStatics::DeleteGameInSlot, the engine's delete: this fixture's. The game's slot menu does not use it: its delete
// MOVES the main save's file to "<SaveGames>_bin\" (uicomp_saveSlot::deleteSlot, uicomp_saveSlot.cpp:216-246) and touches no
// backup, so a player's delete leaves the backups orphaned exactly as this one does.
bool DeleteSlot(const std::wstring& slot) {
    void* const gs = R::FindClassDefaultObject(L"GameplayStatics");
    void* const fn = gs ? R::FindFunction(R::ClassOf(gs), L"DeleteGameInSlot") : nullptr;
    if (!fn) return false;
    std::wstring buf = slot;
    R::FString fs{};
    fs.Data = buf.data();
    fs.Num = static_cast<int32_t>(buf.size()) + 1;
    fs.Max = fs.Num;
    ue_wrap::ParamFrame f(fn);
    f.SetRaw(L"SlotName", &fs, sizeof(fs));
    f.Set<int32_t>(L"UserIndex", 0);
    const bool ok = ue_wrap::Call(gs, f) && f.Get<bool>(L"ReturnValue");
    UE_LOGI("save-backups: DeleteGameInSlot('%ls') -> %s", slot.c_str(), ok ? "ok" : "refused");
    return ok;
}

// Deletes every slot made; returns how many are still there.
size_t Cleanup() {
    size_t left = 0;
    for (auto it = g_made.rbegin(); it != g_made.rend(); ++it) {
        DeleteSlot(*it);
        if (SB::SlotExists(*it)) {
            ++left;
            UE_LOGW("save-backups: the slot '%ls' made here is still on disk", it->c_str());
        }
    }
    g_made.clear();
    return left;
}

// Slots a crashed run of this selftest left behind (named with "zcoopbk"), deleted before the new run makes its own.
void SweepStale() {
    const std::wstring dir = SB::SaveGamesDir();
    if (dir.empty()) return;
    std::vector<std::wstring> stale;
    std::error_code ec;
    for (std::filesystem::directory_iterator it{std::filesystem::path(dir), ec}, end; !ec && it != end; it.increment(ec)) {
        if (!it->is_regular_file(ec) || it->path().extension() != L".sav") continue;
        const std::wstring stem = it->path().stem().wstring();
        if (stem.find(L"zcoopbk") != std::wstring::npos) stale.push_back(stem);
    }
    for (const std::wstring& s : stale) {
        const bool gone = DeleteSlot(s) && !SB::SlotExists(s);
        UE_LOGI("save-backups: a slot '%ls' of an earlier run was %s", s.c_str(), gone ? "deleted" : "NOT deleted");
    }
}

// The one ending: the slots made are deleted first, and a slot that stays makes a PASS a FAIL.
void Finish(RV::Outcome outcome, const char* fmt, ...) {
    char msg[380];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(msg, sizeof(msg), fmt, ap);
    va_end(ap);
    g_phase = Phase::Done;
    g_late = g_subscribed && g_backups.size() < g_calls;
    if (g_late) g_lateSince = ::GetTickCount64();
    else Release();
    const size_t left = Cleanup();
    if (left != 0 && outcome == RV::Outcome::Pass) {
        RV::Say(kTag, RV::Outcome::Fail, "%s; but %zu slot(s) made here could not be deleted", msg, left);
        return;
    }
    RV::Say(kTag, outcome, "%s", msg);
}

// A slot's row name as BuildScanList forms it: past the mode prefix when the slot's mode resolves and its prefix leads the
// slot, else the whole slot.
std::wstring ScanName(const std::wstring& slot) {
    namespace E = ue_wrap::engine;
    std::wstring prefix;
    const int mode = E::DeriveModeFromSlot(slot.c_str());
    if (mode >= 0 && E::GetSavePrefix(static_cast<uint8_t>(mode), prefix) && !prefix.empty() && slot.rfind(prefix, 0) == 0)
        return slot.substr(prefix.size());
    return slot;
}

// JUDGE: the scan's list against what was made.
void Judge(const std::vector<SB::SaveInfo>& list) {
    const SB::SaveInfo* mainSave = nullptr;
    const SB::SaveInfo* orphan = nullptr;
    for (const SB::SaveInfo& s : list) {
        if (s.slot == g_ownMain) mainSave = &s;
        if (s.slot == g_orphanSub) orphan = &s;
        if (s.slot == g_orphanMain) {
            Finish(RV::Outcome::Fail, "the deleted main save %ls is still listed", g_orphanMain.c_str());
            return;
        }
    }
    if (!mainSave) {
        Finish(RV::Outcome::Fail, "the host's own save %ls is not in the scan's %zu entries", g_ownMain.c_str(), list.size());
        return;
    }
    // No backup is listed beside its main.
    for (const SB::SaveInfo& s : list)
        for (const std::wstring& b : g_backups)
            if (s.slot == b) {
                Finish(RV::Outcome::Fail, "the backup %ls is listed beside its main save (isBackup=%d), not under it", b.c_str(),
                       s.isBackup ? 1 : 0);
                return;
            }
    // Both backups under their main, each named as the scan names it: the slot past its mode prefix when the mode resolves
    // (BuildScanList), else the whole slot (the rig's fresh-boot slot, coop_client_fresh, has no prefix).
    for (size_t i = 0; i < kBackupsMade; ++i) {
        size_t k = 0;
        for (; k < mainSave->backups.size(); ++k)
            if (mainSave->backups[k].slot == g_backups[i]) break;
        if (k == mainSave->backups.size()) {
            Finish(RV::Outcome::Fail, "%ls lists %zu backup(s) and %ls is not one of them", g_ownMain.c_str(),
                   mainSave->backups.size(), g_backups[i].c_str());
            return;
        }
        const SB::SaveInfo& b = mainSave->backups[k];
        if (!b.isBackup || b.parentSlot != g_ownMain || b.displayName != ScanName(g_backups[i])) {
            Finish(RV::Outcome::Fail, "the backup %ls under %ls is isBackup=%d, parent '%ls', name '%ls'", b.slot.c_str(),
                   g_ownMain.c_str(), b.isBackup ? 1 : 0, b.parentSlot.c_str(), b.displayName.c_str());
            return;
        }
    }
    // The folder's rows, the main among its backups, in the game's slot-menu order (ui_saveSlots::createSubsaves: sorted by
    // saved date, newest on top, rows with no date first; ties by file time). Each neighbouring pair is judged by that rule
    // as written here, not by the browser's own comparator: the main is one row of the folder, and the backup made second sits
    // above the one made first.
    const std::vector<const SB::SaveInfo*> rows = SB::FolderRows(*mainSave);
    if (rows.size() != mainSave->backups.size() + 1) {
        Finish(RV::Outcome::Fail, "the folder of %ls has %zu row(s) for a main and %zu backup(s)", g_ownMain.c_str(), rows.size(),
               mainSave->backups.size());
        return;
    }
    for (size_t i = 0; i + 1 < rows.size(); ++i) {
        const SB::SaveInfo& x = *rows[i];
        const SB::SaveInfo& y = *rows[i + 1];
        const bool xEmpty = x.lastPlayedTicks == 0, yEmpty = y.lastPlayedTicks == 0;
        bool ordered = true;
        if (xEmpty != yEmpty) ordered = xEmpty;
        else if (x.lastPlayedTicks != y.lastPlayedTicks) ordered = x.lastPlayedTicks > y.lastPlayedTicks;
        else ordered = x.mtime >= y.mtime;
        if (!ordered) {
            Finish(RV::Outcome::Fail, "the folder row %zu (%ls, saved %lld, file %lld) sits above row %zu (%ls, saved %lld, file "
                   "%lld) against the game's order", i, x.slot.c_str(), static_cast<long long>(x.lastPlayedTicks),
                   static_cast<long long>(x.mtime), i + 1, y.slot.c_str(), static_cast<long long>(y.lastPlayedTicks),
                   static_cast<long long>(y.mtime));
            return;
        }
    }
    size_t rowOf[kBackupsMade] = {};
    for (size_t i = 0; i < kBackupsMade; ++i)
        for (size_t r = 0; r < rows.size(); ++r)
            if (rows[r]->slot == g_backups[i]) rowOf[i] = r;
    if (rowOf[1] >= rowOf[0]) {
        Finish(RV::Outcome::Fail, "the backup made second (%ls) sits at folder row %zu, below the one made first (%ls) at %zu",
               g_backups[1].c_str(), rowOf[1], g_backups[0].c_str(), rowOf[0]);
        return;
    }
    // The orphan: on its own, a backup of the main that is gone, with no backups of its own.
    if (!orphan) {
        Finish(RV::Outcome::Fail, "the orphan backup %ls is not listed", g_orphanSub.c_str());
        return;
    }
    if (!orphan->isBackup || orphan->parentSlot != g_orphanMain || !orphan->backups.empty()) {
        Finish(RV::Outcome::Fail, "the orphan %ls is isBackup=%d, parent '%ls', %zu backup(s)", orphan->slot.c_str(),
               orphan->isBackup ? 1 : 0, orphan->parentSlot.c_str(), orphan->backups.size());
        return;
    }
    Finish(RV::Outcome::Pass, "%ls lists %zu backup(s), among them the %zu the game's quick save made (%ls, %ls), in the game's folder order, "
           "none beside it, and the orphan %ls stands alone", g_ownMain.c_str(), mainSave->backups.size(), kBackupsMade,
           g_backups[0].c_str(), g_backups[1].c_str(), g_orphanSub.c_str());
}

// The orphan (a blank "<name>_SUB_1" of a main made and deleted again), then the browser's own scan.
void MakeOrphanAndScan() {
    const std::wstring name = L"zcoopbk" + std::to_wstring(::GetTickCount64() % 100000000ull);
    std::wstring mainSlot, subSlot;
    if (!SB::CreateNamedSave(name, ue_wrap::game_mode::kStory, mainSlot)) {
        Finish(RV::Outcome::Invalid, "the scratch main save '%ls' could not be made", name.c_str());
        return;
    }
    g_made.push_back(mainSlot);
    if (!SB::CreateNamedSave(name + L"_SUB_1", ue_wrap::game_mode::kStory, subSlot)) {
        Finish(RV::Outcome::Invalid, "the scratch backup '%ls_SUB_1' could not be made", name.c_str());
        return;
    }
    g_made.push_back(subSlot);
    // The engine's delete of the main (DeleteSlot says how it differs from the game's own): its backup is an orphan from here on.
    if (!DeleteSlot(mainSlot) || SB::SlotExists(mainSlot)) {
        Finish(RV::Outcome::Invalid, "DeleteGameInSlot did not delete the scratch main save %ls", mainSlot.c_str());
        return;
    }
    g_made.erase(std::find(g_made.begin(), g_made.end(), mainSlot));
    g_orphanMain = mainSlot;
    g_orphanSub = subSlot;
    g_scanStarted = false;
    g_phase = Phase::Scanning;
    g_since = ::GetTickCount64();
}

bool QuickSave() {
    void* const gm = ue_wrap::world_singleton::Gamemode();
    void* const fn = gm ? R::FindFunction(R::ClassOf(gm), L"save") : nullptr;
    if (!fn) return false;
    ue_wrap::ParamFrame f(fn);
    f.Set<bool>(L"quicksave", true);
    f.Set<bool>(L"bypassEvent", false);
    f.Set<bool>(L"overwriteSubsave", false);
    return f.valid() && ue_wrap::Call(gm, f);
}

// The red arm's fixture: a scratch main save of its own (the host's slot may carry no mode prefix for a copy to be named
// from) and two copies of it named so the game's classifier does not take them for backups, so the scan is fed a list with
// no backup in it. All made by the create the orphan uses; g_ownMain becomes the scratch main, which Judge then judges.
bool MakeUnclassified() {
    const std::wstring name = L"zcoopbk" + std::to_wstring(::GetTickCount64() % 100000000ull) + L"r";
    if (!SB::CreateNamedSave(name, ue_wrap::game_mode::kStory, g_ownMain)) return false;
    g_made.push_back(g_ownMain);
    for (size_t i = 1; i <= kBackupsMade; ++i) {
        std::wstring slot;
        if (!SB::CreateNamedSave(name + L"_BAK_zcoopbk" + std::to_wstring(i), ue_wrap::game_mode::kStory, slot)) return false;
        g_made.push_back(slot);
        g_backups.push_back(slot);
    }
    return true;
}

void Arm() {
    void* const gm = ue_wrap::world_singleton::Gamemode();
    if (!gm || !R::FindFunction(R::ClassOf(gm), L"save")) {
        Finish(RV::Outcome::Invalid, "mainGamemode_C::save did not resolve (gamemode %p)", gm);
        return;
    }
    void* const gi = ue_wrap::world_singleton::GameInstance();
    const int32_t offSlot = gi ? R::FindPropertyOffset(R::ClassOf(gi), L"slotName") : -1;
    g_ownMain = offSlot >= 0 ? ue_wrap::field_io::ReadFStringAt(gi, offSlot) : std::wstring();
    if (g_ownMain.empty() || g_ownMain.find(L"_SUB_") != std::wstring::npos) {
        Finish(RV::Outcome::Invalid, "the host's slot '%ls' is empty or is itself a backup", g_ownMain.c_str());
        return;
    }
    SweepStale();
    g_groupOff = coop::config::ResolveFlag(coop::config_registry::rows::save_backups_selftest_group_off);
    if (g_groupOff) {
        if (!MakeUnclassified()) {
            Finish(RV::Outcome::Invalid, "the red arm's unclassified copies of %ls could not be made", g_ownMain.c_str());
            return;
        }
        MakeOrphanAndScan();
        return;
    }
    if (!ue_wrap::save_to_slot_hook::Install()) {
        Finish(RV::Outcome::Invalid, "the world-save written seam is not installed");
        return;
    }
    if (!ue_wrap::save_to_slot_hook::AddWritten(&OnWritten)) {
        Finish(RV::Outcome::Invalid, "the world-save written seam's table is full");
        return;
    }
    g_subscribed = true;
    g_phase = Phase::Backups;
    g_since = ::GetTickCount64();
    if (!QuickSave()) {
        Finish(RV::Outcome::Invalid, "mainGamemode_C::save did not run");
        return;
    }
    g_calls = 1;
    UE_LOGI("save-backups: the game's quick save was called for '%ls'; waiting for the engine to write its backup",
            g_ownMain.c_str());
}

// What the arm still waits for: null when the host's world and live save are up, else the first missing one.
const char* NotReady(coop::net::Session* session) {
    if (session->role() != coop::net::Role::Host) return "a host session";
    if (!coop::players::Registry::Get().Local()) return "the local player";
    if (!ue_wrap::engine::GetWorldContext()) return "the world";
    if (!ue_wrap::inventory::ResolveSaveSlot()) return "the live save slot";
    if (!ue_wrap::world_singleton::Gamemode()) return "the gamemode";
    return nullptr;
}

}  // namespace

void Tick(coop::net::Session* session) {
    static const bool on = coop::config::ResolveFlag(coop::config_registry::rows::save_backups_selftest);
    if (!on) return;
    if (g_phase == Phase::Done) {
        // A quick save the ending left unanswered has written its backup since: delete it and give the seam's place back.
        if (g_lateLanded) {
            g_lateLanded = false;
            g_late = false;
            const size_t left = Cleanup();
            Release();
            UE_LOGI("save-backups: the late backup of the quick save was deleted (%zu slot(s) left on disk)", left);
        } else if (g_late) {
            // A quick save the game refused writes nothing, so the wait ends at a bound or with the session, and the seam's
            // place is given back then.
            const bool sessionEnded = !session || !session->running();
            if (sessionEnded || ::GetTickCount64() - g_lateSince > kLateBoundMs) {
                g_late = false;
                Release();
                UE_LOGI("save-backups: no late backup came (%s); the seam's place is given back",
                        sessionEnded ? "the session ended" : "bound of 60 s after the verdict");
            }
        }
        return;
    }
    const uint64_t now = ::GetTickCount64();
    if (!g_startedAt) g_startedAt = now;
    if (!session || !session->running()) {
        if (g_phase != Phase::Idle) Finish(RV::Outcome::Invalid, "the session ended while the backups were made or scanned");
        else if (now - g_startedAt > kReadyBoundMs) Finish(RV::Outcome::Invalid, "no running host session in %llu ms",
                                                          static_cast<unsigned long long>(kReadyBoundMs));
        return;
    }
    if (g_phase == Phase::Idle) {
        if (const char* missing = NotReady(session)) {
            if (now - g_startedAt > kReadyBoundMs)
                Finish(RV::Outcome::Invalid, "%s was not up in %llu ms", missing, static_cast<unsigned long long>(kReadyBoundMs));
            return;
        }
        // The game's save refuses while any of its tests fails (coop::save_notice::RefusalNow). They are polled because
        // nothing announces them: a movement mode, a dream flag and the event flag are written by the game's own code with
        // no seam to hear a change on.
        if (!g_readySince) g_readySince = now;
        if (now < g_nextPollAt) return;
        g_nextPollAt = now + kAllowPollMs;
        if (const char* why = coop::save_notice::RefusalNow()) {
            if (g_lastWhy != why) {
                g_lastWhy = why;
                UE_LOGI("save-backups: waiting for the game to allow a save: %s", why);
            }
            if (now - g_readySince > kAllowBoundMs)
                Finish(RV::Outcome::Invalid, "the game's own save tests never passed in %llu ms: %s",
                       static_cast<unsigned long long>(kAllowBoundMs), why);
            return;
        }
        Arm();
        return;
    }
    if (g_phase == Phase::Backups) {
        if (g_backups.size() >= kBackupsMade) {
            MakeOrphanAndScan();
            return;
        }
        if (g_backups.size() == g_calls) {  // the last call's backup landed: the next one
            if (!QuickSave()) {
                Finish(RV::Outcome::Invalid, "mainGamemode_C::save did not run for backup %zu", g_calls + 1);
                return;
            }
            ++g_calls;
            g_since = now;
            return;
        }
        if (now - g_since > kBoundMs) {
            const char* why = coop::save_notice::RefusalNow();
            Finish(RV::Outcome::Invalid, "the game's quick save %zu of %zu wrote no backup of '%ls' in %llu ms (its readable "
                   "tests now: %s)", g_calls, kBackupsMade, g_ownMain.c_str(), static_cast<unsigned long long>(kBoundMs),
                   why ? why : "none refuses");
        }
        return;
    }
    // Scanning. Only a scan this run started is judged: RefreshAsync says whether its call began one (a call during another
    // scan does nothing, and that scan may have read the folder before the slots here existed), so it is called until it does.
    // The revision is read after the true answer, on the game thread that the scan's first stage is posted to: the stage has not
    // run yet, so the revision read is the one before ours and the next bump is ours.
    if (!g_scanStarted) {
        if (SB::RefreshAsync()) {
            g_revBefore = SB::Revision();
            g_scanStarted = true;
        }
    } else if (SB::Revision() != g_revBefore) {
        // The revision bumping is the scan's end. A scan that could not start leaves the cache as it was and says so in its
        // status: a list that predates the slots made here is no verdict on them.
        if (SB::Status() == SB::kStatusNotReady) {
            Finish(RV::Outcome::Invalid, "the save browser's scan ended '%s' (the game's save system was not resolvable)",
                   SB::kStatusNotReady);
            return;
        }
        std::vector<SB::SaveInfo> list;
        SB::CopySaves(list);
        Judge(list);
        return;
    }
    if (now - g_since > kScanBoundMs)
        Finish(RV::Outcome::Invalid, "the save browser's scan %s in %llu ms (status: %s)",
               g_scanStarted ? "did not finish" : "could not be started", static_cast<unsigned long long>(kScanBoundMs),
               SB::Status().c_str());
}

}  // namespace coop::dev::save_backups_selftest
