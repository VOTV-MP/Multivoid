// coop/dev/guest_sets_drill.cpp -- see coop/dev/guest_sets_drill.h. The arms' steps, the game's save and the verdicts; the
// work on profile folders is guest_sets_drill_files.cpp.

#include "coop/dev/guest_sets_drill.h"

#include "guest_sets_drill_detail.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/save/save_notice.h"  // RefusalNow, why the game's save would not write now
#include "coop/session/host_world_settle.h"
#include "coop/session/rig_verdict.h"
#include "coop/text/utf8_codec.h"

#include "ue_wrap/actors/inventory.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/field_io.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/save_browser.h"
#include "ue_wrap/engine/world_identity.h"
#include "ue_wrap/world/world_singleton.h"

#include <windows.h>

#include <atomic>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <filesystem>
#include <set>
#include <string>
#include <system_error>

namespace coop::dev::guest_sets_drill {
namespace {

using namespace detail;
namespace fs = std::filesystem;
namespace R  = ue_wrap::reflection;
namespace RV = coop::rig_verdict;
namespace SB = ue_wrap::save_browser;
namespace WI = ue_wrap::world_identity;

constexpr const char* kTag = "guest-sets";
// A bound only says INVALID; no verdict rests on it.
constexpr uint64_t kWorldBoundMs = 420000;
constexpr uint64_t kAllowBoundMs = 120000;
constexpr uint64_t kSaveBoundMs = 60000;
constexpr uint64_t kPollMs = 250;

enum class Arm : uint8_t { Off, Solo, Hosted };
// Allow waits for the game to permit a save and calls it; the two Await steps wait for the file that save writes.
enum class Step : uint8_t { Prepare, World, Allow, AwaitBackup, AwaitMain, Done };

Arm ArmNow() {
    static const Arm arm = [] {
        const std::string v = coop::config::ResolveEnum(coop::config_registry::rows::guest_sets_drill);
        if (v == "solo") return Arm::Solo;
        if (v == "hosted") return Arm::Hosted;
        return Arm::Off;
    }();
    return arm;
}

std::atomic<bool> g_soloWorld{false};
Step g_step = Step::Prepare;
bool g_quick = false;                 // the save Allow is to call: the game's quick save, else its plain one
bool g_hostSeen = false;
bool g_madeMainDir = false;           // the main slot's folder was made here
uint64_t g_since = 0, g_nextPollAt = 0;
std::wstring g_main;                  // the main slot
std::wstring g_sub;                   // the backup: the configured slot (hosted), or the one the quick save wrote (solo)
std::set<std::wstring> g_subsBefore;  // the main slot's backups that stood before the quick save
fs::file_time_type g_mainBefore{};    // the main slot's write time before the plain save
std::string g_planted, g_later;       // the planted file's bytes, and those of the later state

void Say(RV::Outcome outcome, const char* fmt, ...) {
    char why[384];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(why, sizeof(why), fmt, ap);
    va_end(ap);
    g_step = Step::Done;
    Sweep(g_main, g_madeMainDir);  // before the verdict: the rig stops the game on it
    RV::Say(kTag, outcome, "%s", why);
}

void Go(Step s) {
    g_step = s;
    g_since = ::GetTickCount64();
    g_nextPollAt = 0;
}

// The main slot's .sav write time; the earliest time when it cannot be read.
fs::file_time_type MainSavTime() {
    std::error_code ec;
    const auto t = fs::last_write_time(fs::path(SB::SaveGamesDir() + g_main + L".sav"), ec);
    return ec ? (fs::file_time_type::min)() : t;
}

std::set<std::wstring> Backups() {
    std::set<std::wstring> out;
    std::error_code ec;
    for (fs::directory_iterator it(fs::path(SB::SaveGamesDir()), ec), end; !ec && it != end; it.increment(ec)) {
        const fs::path& file = it->path();
        const std::wstring stem = file.stem().wstring();
        if (file.extension() == L".sav" && StartsWith(stem, g_main + L"_SUB_")) out.insert(stem);
    }
    return out;
}

// The slot the game says it loaded (mainGameInstance.slotName).
std::wstring LoadedSlot() {
    void* const gi = ue_wrap::world_singleton::GameInstance();
    const int32_t off = gi ? R::FindPropertyOffset(R::ClassOf(gi), L"slotName") : -1;
    return off >= 0 ? ue_wrap::field_io::ReadFStringAt(gi, off) : std::wstring();
}

// The game's own save, as its own callers ask for it: the pause menu's plain one, the quick save key's quick one.
bool CallSave(bool quick) {
    void* const gm = ue_wrap::world_singleton::Gamemode();
    void* const fn = gm ? R::FindFunction(R::ClassOf(gm), L"save") : nullptr;
    if (!fn) return false;
    ue_wrap::ParamFrame f(fn);
    f.Set<bool>(L"quicksave", quick);
    f.Set<bool>(L"bypassEvent", false);
    f.Set<bool>(L"overwriteSubsave", false);
    return f.valid() && ue_wrap::Call(gm, f);
}

// `hosted`, before the rig loads the backup: it stands as a save an older build left without profiles, the guest's file under main.
void PrepareHosted() {
    const std::string configured = coop::config::ResolveString(coop::config_registry::rows::save);
    g_sub = coop::text::FromUtf8Lossy(configured.data(), configured.size());
    const size_t at = g_sub.find(L"_SUB_");
    if (at == std::wstring::npos || at == 0)
        return Say(RV::Outcome::Invalid, "the configured slot '%s' is not a backup", ue_wrap::log::Text(g_sub).c_str());
    g_main = g_sub.substr(0, at);
    Sweep(g_main, false);  // what a run that died left
    if (const char* why = ClearBackupFolder(g_sub)) return Say(RV::Outcome::Invalid, "%s", why);
    // A backup with no set takes the one of the save nearest to it in time: another backup's would be that one.
    const std::optional<std::wstring> other = OtherBackupWithProfiles(g_main, g_sub);
    if (!other) return Say(RV::Outcome::Invalid, "the profile folders of the save's other backups could not be read");
    if (!other->empty())
        return Say(RV::Outcome::Invalid, "the backup '%s' holds inventories too, and the hosted one may take those",
                   ue_wrap::log::Text(*other).c_str());
    g_planted = ProfileText(false);
    if (!Plant(g_main, g_planted, &g_madeMainDir))
        return Say(RV::Outcome::Invalid, "the guest's file could not be planted under the main slot");
    UE_LOGI("guest-sets: hosted: planted under '%s'; '%s' has no profile folder", ue_wrap::log::Text(g_main).c_str(),
            ue_wrap::log::Text(g_sub).c_str());
    Go(Step::World);
}

// What the arm's world still lacks; null when it stands.
const char* Lacks(Arm arm, coop::net::Session* session) {
    if (arm == Arm::Hosted) {
        if (!session || !session->running()) return "a running host session";
        if (!coop::host_world_settle::Settled()) return "the world's settle";
    } else if (!g_soloWorld.load(std::memory_order_acquire)) {
        return "the milestone solo-world";
    }
    if (WI::CurrentWorldKind() != WI::WorldKind::Gameplay) return "a gameplay world";
    if (!coop::players::Registry::Get().Local()) return "the local player";
    if (!ue_wrap::inventory::ResolveSaveSlot()) return "the live save slot";
    if (!ue_wrap::world_singleton::Gamemode()) return "the gamemode";
    return nullptr;
}

void WorldUp(Arm arm) {
    const std::wstring loaded = LoadedSlot();
    if (arm == Arm::Hosted) {
        if (::_wcsicmp(loaded.c_str(), g_sub.c_str()) != 0)
            return Say(RV::Outcome::Invalid, "the loaded slot '%s' is not the configured backup",
                       ue_wrap::log::Text(loaded).c_str());
    } else {
        if (loaded.empty() || loaded.find(L"_SUB_") != std::wstring::npos)
            return Say(RV::Outcome::Invalid, "the loaded slot '%s' is empty or is itself a backup",
                       ue_wrap::log::Text(loaded).c_str());
        g_main = loaded;
        Sweep(g_main, false);  // what a run that died left, a backup's folder among it
        g_planted = ProfileText(false);
        if (!Plant(g_main, g_planted, &g_madeMainDir))
            return Say(RV::Outcome::Invalid, "the guest's file could not be planted under the loaded slot");
        UE_LOGI("guest-sets: solo: planted under the loaded slot '%s'", ue_wrap::log::Text(g_main).c_str());
    }
    g_quick = arm == Arm::Solo;
    Go(Step::Allow);
}

// The game's save tests are polled: nothing announces what they read.
void AskSave(uint64_t now) {
    if (const char* why = coop::save_notice::RefusalNow()) {
        if (now - g_since > kAllowBoundMs) Say(RV::Outcome::Invalid, "the game's own save tests never passed: %s", why);
        return;
    }
    if (g_quick) g_subsBefore = Backups();
    else g_mainBefore = MainSavTime();
    if (!CallSave(g_quick)) return Say(RV::Outcome::Invalid, "mainGamemode_C::save did not run");
    UE_LOGI("guest-sets: the game's %s save was called; waiting for the file it writes", g_quick ? "quick" : "plain");
    Go(g_quick ? Step::AwaitBackup : Step::AwaitMain);
}

// Nothing announces the write to the drill (it takes no part in the save hook), so the folder of saves is read. The game
// writes a save on the game thread: by a later tick everything that follows the write has run.
void SeeBackup(uint64_t now) {
    for (const std::wstring& slot : Backups()) {
        if (g_subsBefore.count(slot)) continue;
        g_sub = slot;
        UE_LOGI("guest-sets: the quick save wrote the backup '%s'", ue_wrap::log::Text(g_sub).c_str());
        if (!Holds(SlotDir(g_sub), g_planted)) {
            LogFolders(g_main, g_sub);
            return Say(RV::Outcome::Fail, "a quicksave made alone left the guests' inventories behind");
        }
        g_later = ProfileText(true);
        if (!Plant(g_sub, g_later)) return Say(RV::Outcome::Invalid, "the later state could not be written beside the backup");
        g_quick = false;
        Go(Step::Allow);
        return;
    }
    if (now - g_since > kSaveBoundMs) Say(RV::Outcome::Invalid, "the game's quick save wrote no backup");
}

void SeeMain(Arm arm, uint64_t now) {
    const fs::file_time_type t = MainSavTime();
    if (t == (fs::file_time_type::min)() || t == g_mainBefore) {
        if (now - g_since > kSaveBoundMs) Say(RV::Outcome::Invalid, "the game's plain save did not write the main slot");
        return;
    }
    UE_LOGI("guest-sets: the plain save wrote the main slot '%s'", ue_wrap::log::Text(g_main).c_str());
    if (arm == Arm::Solo) {
        if (!Holds(SlotDir(g_main), g_later)) {
            LogFolders(g_main, g_sub);
            return Say(RV::Outcome::Fail, "a plain save after a quicksave did not bring the later inventories to the main slot");
        }
        return Say(RV::Outcome::Pass, "made alone, a quicksave took the guest's inventory to its backup and the plain save "
                                      "after it brought the later state back");
    }
    if (!StillStands(g_main, g_planted)) {
        LogFolders(g_main, g_sub);
        return Say(RV::Outcome::Fail, "the first plain save after hosting a subsave deleted a guest's stored inventory");
    }
    if (!Holds(SlotDir(g_sub), g_planted)) {
        LogFolders(g_main, g_sub);
        return Say(RV::Outcome::Fail, "the hosted subsave was not given its world's inventories");
    }
    Say(RV::Outcome::Pass, "the guest's inventory stands after the hosted subsave's plain save, and the subsave holds it");
}

}  // namespace

void OnBoot() {
    if (ArmNow() == Arm::Hosted) PrepareHosted();
    else if (ArmNow() == Arm::Solo) Go(Step::World);
}

void Tick(coop::net::Session* session) {
    const Arm arm = ArmNow();
    if (arm == Arm::Off || g_step == Step::Done) return;
    const uint64_t now = ::GetTickCount64();
    const bool running = session && session->running();
    if (arm == Arm::Solo) {
        if (running) return Say(RV::Outcome::Invalid, "a session is running: the solo arm runs without one");
    } else {
        if (running && (session->role() != coop::net::Role::Host || session->connectedPeerCount() != 0 ||
                        session->pendingPeerCount() != 0))
            return Say(RV::Outcome::Invalid, "the arm runs on a host with no guest");
        if (g_hostSeen && !running) return Say(RV::Outcome::Invalid, "the host session ended");
        g_hostSeen = g_hostSeen || running;
    }
    if (g_step == Step::Prepare) return Say(RV::Outcome::Invalid, "the boot call never prepared the arm");
    if (g_step == Step::World) {
        const char* const missing = Lacks(arm, session);
        if (!missing) return WorldUp(arm);
        if (now - g_since > kWorldBoundMs) Say(RV::Outcome::Invalid, "%s was not up", missing);
        return;
    }
    if (now < g_nextPollAt) return;
    g_nextPollAt = now + kPollMs;
    if (g_step == Step::Allow) AskSave(now);
    else if (g_step == Step::AwaitBackup) SeeBackup(now);
    else if (g_step == Step::AwaitMain) SeeMain(arm, now);
}

void OnMilestone(const char* milestone) {
    if (ArmNow() == Arm::Off || !milestone || std::strcmp(milestone, "solo-world") != 0) return;
    g_soloWorld.store(true, std::memory_order_release);
}

}  // namespace coop::dev::guest_sets_drill
