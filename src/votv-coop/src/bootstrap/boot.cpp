// bootstrap/boot.cpp -- see bootstrap/boot.h.
//
// The BootThread body and the StartOnce guards. dllmain boots nothing: it disables thread
// notifications on ATTACH and keeps the last-resort teardown backstop on DETACH, and
// src/loader/cppmod_entry.cpp is the only caller of StartOnce.

#include "bootstrap/boot.h"

#include "bootstrap/refuse_dialog.h"  // the stand-down modal (never a dialog of ours)
// Per-developer local boot hook: a gitignored header on this box, found only when its include
// root is on the build; the public build has none and the seam below compiles to nothing.
#if defined(__has_include)
#  if __has_include("local/boot_hook.h")
#    include "local/boot_hook.h"
#    define VOTVCOOP_HAS_LOCAL_BOOT_HOOK 1
#  endif
#endif
#include "ui/browser_input_screens.h"  // the input windows' table check
#include "ui/game_build_dialog.h"    // the popup naming a game this Multivoid was not made for
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/build_trust/build_trust.h"  // ComputeSelf -- this DLL's hash and type
#include "coop/game_build/game_build.h"    // which game build runs, and what it means for us
#include "coop/dev/data_drill.h"  // the red arms of the drill of where the settings live
#include "coop/net/machine_id.h"  // the binding handed to data_home, for the server folders' seals
#include "coop/net/protocol.h"  // kProtocolVersion -- the b<N> build rev in the banner
#include "coop/net/sha256.h"    // the hash handed to data_home
#include "coop/player_data/data_home.h"      // Settle: where each setting, ban and right lives this run
#include "coop/player_data/folder_settle.h"  // SettleFolder: before the first setting is read
#include "coop/player_data/player_data_dir.h"  // Root: the settled folder
#include "coop/version.h"
#include "harness/compat_boot.h"  // the compat report's boot sections
#include "harness/harness.h"
#include "ue_wrap/core/call_decode.h"
#include "ue_wrap/core/caller_locals.h"
#include "ue_wrap/core/class_ready.h"
#include "ue_wrap/core/game_build.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/hook.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/paths.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/core/ufunction_hook.h"
#include "ue_wrap/core/uobject_listeners.h"
#include "ue_wrap/core/world_tick.h"
#include "ue_wrap/engine/actor_end_play.h"
#include "ue_wrap/engine/particle_collision.h"
#include "ue_wrap/engine/save_to_slot_hook.h"

#include <windows.h>

#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <string>
#include <string_view>

namespace bootstrap {
namespace {

// The CMake target and the engine profile name one game build, a row of ue_wrap/facts/game_builds.inc.
static_assert(std::string_view(coop::version::kGameTarget) == ue_wrap::profile::kTargetBuild,
              "VOTVCOOP_GAME_TARGET (CMakeLists.txt) and sdk_profile.h's kTargetBuild name different game builds");

// UNBOOTED=0 -> BOOTING=1 at StartOnce entry (one attempt per module instance,
// ever -- a failed half-boot must NOT be retried into half-installed hooks).
volatile LONG g_bootLatch = 0;
// Set only when the attempt reached kStarted: a duplicate-mutex REFUSED
// instance has attempted but never started, and its restart re-entry must
// not read as a live session.
volatile LONG g_started = 0;
// The load moment, taken as the boot begins (StartOnce, after start_mod's predecessor checks): the boot
// thread starts only after the engine patches, so its own reading would add their time.
unsigned long long g_loadMs = 0;

// Milliseconds since THIS process was created (GetProcessTimes creation time),
// for the load-moment marker: how late UE4SS's mod-scan started us relative to
// process creation. Wall-clock filetimes, 100ns.
unsigned long long MsSinceProcessStart() {
    FILETIME create{}, exit_{}, kernel{}, user{}, now{};
    if (!::GetProcessTimes(::GetCurrentProcess(), &create, &exit_, &kernel, &user)) return 0;
    ::GetSystemTimeAsFileTime(&now);
    ULARGE_INTEGER a{}, b{};
    a.LowPart = create.dwLowDateTime;
    a.HighPart = create.dwHighDateTime;
    b.LowPart = now.dwLowDateTime;
    b.HighPart = now.dwHighDateTime;
    return (b.QuadPart - a.QuadPart) / 10000ull;
}

void WriteMarker(const char* entryTag) {
    // The marker lands beside the game exe (the install-dir anchor,
    // ue_wrap/core/paths) -- same home as multivoid.log, a diagnostic and not the mod's data.
    const std::wstring dir = ue_wrap::paths::ExeDir();
    if (dir.empty()) return;
    wchar_t markerPath[MAX_PATH] = {};
    wcscpy_s(markerPath, dir.c_str());
    wcscat_s(markerPath, L"\\multivoid-loaded.txt");

    FILE* f = nullptr;
    if (_wfopen_s(&f, markerPath, L"a") == 0 && f) {
        const std::time_t now = std::time(nullptr);
        std::tm tm{};
        localtime_s(&tm, &now);
        char ts[32] = {};
        std::strftime(ts, sizeof(ts), "%Y-%m-%d %H:%M:%S", &tm);
        std::fprintf(f, "[%s] multivoid bootstrap loaded into PID %lu (entry=%s)\n",
                     ts, ::GetCurrentProcessId(), entryTag);
        std::fclose(f);
    }
}

// Support telemetry: which UE4SS host shares the process. Reads the
// version RESOURCE of whichever UE4SS module is loaded (the official builds
// ship "UE4SS.dll"; shimloader loads a lowercase "ue4ss.dll"). Boot-time
// snapshot only.
void LogUe4ssPresence() {
    // The path of whichever module is loaded, the official "UE4SS.dll" or
    // shimloader's lowercase "ue4ss.dll" (ue_wrap::paths owns the lookup).
    const std::wstring path = ue_wrap::paths::Ue4ssModulePath();
    if (path.empty()) {
        UE_LOGI("boot: UE4SS host: not loaded at boot time");
        return;
    }
    char ver[64] = "unknown";
    DWORD dummy = 0;
    if (const DWORD sz = ::GetFileVersionInfoSizeW(path.c_str(), &dummy)) {
        std::string buf(sz, '\0');
        VS_FIXEDFILEINFO* ffi = nullptr;
        UINT ffiLen = 0;
        if (::GetFileVersionInfoW(path.c_str(), 0, sz, buf.data()) &&
            ::VerQueryValueW(buf.data(), L"\\", reinterpret_cast<void**>(&ffi), &ffiLen) && ffi) {
            std::snprintf(ver, sizeof(ver), "%u.%u.%u.%u", HIWORD(ffi->dwFileVersionMS),
                          LOWORD(ffi->dwFileVersionMS), HIWORD(ffi->dwFileVersionLS),
                          LOWORD(ffi->dwFileVersionLS));
        }
    }
    UE_LOGI("boot: UE4SS host: '%ls' version %s", path.c_str(), ver);
}

// The sentence naming both builds: which one this Multivoid is made for, and which one runs.
std::wstring BuildsSentence() {
    namespace GB = coop::game_build;
    const GB::Detected& d = GB::Running();
    std::string mine = "This Multivoid (b" + std::to_string(coop::net::kProtocolVersion) + ") is made for VOTV " +
                       coop::version::kGameTarget + ". ";
    switch (d.kind) {
    case GB::Kind::Target:
        mine += "Your game is that version, yet the parts of it Multivoid needs are not where they should be.";
        break;
    case GB::Kind::Newer:  mine += std::string("Your game is VOTV ") + d.row->display + ", a newer version."; break;
    case GB::Kind::Older:  mine += std::string("Your game is VOTV ") + d.row->display + ", an older version."; break;
    case GB::Kind::Untested: mine += "Your game is a version this build does not know."; break;
    }
    return std::wstring(mine.begin(), mine.end());  // ASCII: our sentence and the rows' names
}

// The stand-down: the mod cannot run safely on this game, found before anything was hooked. Said on the
// loader's own Win32 modal, since this path installs nothing; it names both builds, the one
// the mod is made for and the one running (docs/versioning.md, "Which game is running").
void StandDownUnsupportedBuild() {
    ue_wrap::log::Flush();
    bootstrap::ShowRefuseDialog(
        L"Multivoid -- unsupported game build",
        L"Multivoid did not start.\n\n" + BuildsSentence() + L"\n\n"
        L"It could not find the parts of the game it needs, so it stood down instead of guessing. "
        L"The game itself is unaffected and will keep running normally.\n\n"
        L"Check for a Multivoid update made for your game version. Details are in multivoid.log "
        L"(look for 'STANDING DOWN') and multivoid-compat-report.txt.");
}

// The stand-down every refusal ends in: the compat report's reason, then the modal.
void StandDown(const std::string& why) {
    harness::compat_boot::WriteStandDown(why);
    StandDownUnsupportedBuild();
}

// The boot's wait for the engine object (the first non-default GameEngine instance): once it exists, every compiled-in class has
// its functions built (measured on the rig, the engine source unread). True: born, the boot goes on. False: the boot ends,
// either quietly (the process is exiting, no report, no modal) or as a stand-down with its own line.
bool WaitForEngineObject() {
    namespace UL = ue_wrap::uobject_listeners;
    void* engine = ue_wrap::reflection::FindClass(ue_wrap::profile::name::GameEngineClass);
    if (!engine) {
        UE_LOGE("boot: STANDING DOWN -- the class %ls was not found in the object array, so the engine object cannot be waited "
                "for and no function can be looked up.", ue_wrap::profile::name::GameEngineClass);
        StandDown("the engine's class GameEngine was not found.");
        return false;
    }
    switch (UL::WaitForBirthOf(engine)) {
        case UL::BirthWait::Born:
            UE_LOGI("boot: the engine object is born (%llu ms after the process started)", MsSinceProcessStart());
            return true;
        case UL::BirthWait::ShutDown:
            UE_LOGI("boot: the process is exiting before the engine object was born; the boot ends without a stand-down");
            return false;
        case UL::BirthWait::NotArmed:
            break;
    }
    UE_LOGE("boot: STANDING DOWN -- the engine's object listeners are not registered, so the engine object cannot be waited "
            "for and no function can be looked up.");
    StandDown("the engine's object listeners were not registered, so the boot could not wait for the engine object.");
    return false;
}

DWORD WINAPI BootThread(LPVOID rawTag) {
    const char* entryTag = static_cast<const char*>(rawTag);
    WriteMarker(entryTag);
    UE_LOGI("==== %s ====", coop::version::kDisplayLabel);
    // The Paper-pair identity line: game target + build number (= kProtocolVersion).
    UE_LOGI("boot: Multivoid %s b%u", coop::version::kGameTarget,
            static_cast<unsigned>(coop::net::kProtocolVersion));
    // The folder the mod's data lives in, settled before anything below reads a setting: the settings stand
    // in it. Nothing of the engine is asked.
    coop::player_data::SettleFolder();
    {
        std::wstring data;  // stays "" when the folder cannot be used
        coop::player_data::Root(data);
        const bool takesNothing = coop::player_data::OwnOnly() || coop::dev::data_drill::SkipsTakingOver();
        coop::data_home::Settle(takesNothing ? std::wstring() : ue_wrap::paths::ModDataDir(),
                                data, &coop::net::Sha256, coop::net::machine_id::Binding(),
                                !coop::dev::data_drill::SkipsSealJudging());
    }
    // Build triage lines: the compile time below, then build_trust's line with this DLL's own hash
    // and its type (release, signed by the test key, or unsigned and why). The exe identity
    // beside kGameTarget makes an install-skew report (mod built for cook X running on exe Y)
    // one-look diagnosable from the log.
    UE_LOGI("boot: compiled %s %s", __DATE__, __TIME__);
    coop::build_trust::ComputeSelf();
    // Entry + load-moment marker: which entry point brought us in (start_mod, entry=cppmod, is
    // the only one this binary can print) and how late relative to process creation. UE4SS starts
    // its C++ mods from its constructor, before any scan of its own.
    UE_LOGI("boot: entry=%s since-process-start=%llums pid=%lu", entryTag, g_loadMs,
            ::GetCurrentProcessId());
    LogUe4ssPresence();
    // Which game build this is, beside kGameTarget above, so an install-skew report (a mod made for one
    // build running on another) is one look at the log; and the compat report's first section, written
    // now, so a boot that stands down or never reaches a world still leaves the file a bug report attaches.
    coop::game_build::Running();
    harness::compat_boot::WriteBuild();
    // The build reader's pure halves (the pak footer, the key, the rows), un-gated: pure logic, microseconds.
    ue_wrap::game_build::RunSelftest();
    // A caller's local edited in place (an actor array, a hit result), on buffers of its own.
    ue_wrap::caller_locals::RunSelftest();
    // A class's listing identity (a class unloaded, or loaded again at its address, answers another), on fakes.
    ue_wrap::object_index::RunSelftest();
    // The wait for a class to load (an immediate call, a deferred one, a repeat, a reload, the bound), on fake classes.
    ue_wrap::class_ready::RunSelftest();
    // The call and jump targets of a stretch of code (the byte decoder a native resolve walks), on a byte array of its own.
    ue_wrap::call_decode::RunSelftest();
    // Our hook over a jump another mod could have laid at the world tick's entry, on functions of our own.
    ue_wrap::world_tick::RunSelftest();
    ui::game_build_dialog::RunSelftest();  // every variant of the popup's text formats
    // The input windows' table: each confirm's door, what prefills, what masks, the code window's label per list.
    ui::browser_input_screens::RunSelftest();

    // THE VERDICT IS A DECISION, NOT A LOG LINE.
    //
    // This is the one place that knows whether our offsets match the running game, so a failed
    // check STOPS the boot instead of arming the patched detours and driving VOTV's UFunctions
    // through offsets the check has just called wrong. The hazard is an AOB that matched the WRONG
    // SITE: non-null, caught only by the functional round-trips, and writing through wrong offsets
    // into a live game corrupts the save. The patches made at the loader's call stay unarmed: each
    // guard forwards to the function it covers and runs nothing of ours. So we stand down and SAY
    // SO on a surface that exists -- the Win32 modal shared with the loader, never
    // `ui::boot_warning_dialog`, which draws on the game's own viewport, where this path installs nothing.
    int healthFails = ue_wrap::reflection::RunHealthCheck();
    // The mod's frame hangs on the world's tick: a game where it was not patched would run nothing of it.
    if (!ue_wrap::world_tick::IsPatched()) ++healthFails;
    {
        // DRILL ARM. A refusal path that never executes is a claim, not a behaviour, and this one
        // can only fire on a game build we do not have. `VOTVCOOP_FORCE_HEALTH_FAIL=<n>` makes boot
        // react as if the check had failed n times WITHOUT touching the check itself, so the
        // stand-down and its modal can be shown on a healthy install. Inert unless set.
        char v[16] = {};
        if (::GetEnvironmentVariableA("VOTVCOOP_FORCE_HEALTH_FAIL", v, sizeof(v)) > 0) {
            const int forced = ::atoi(v);
            if (forced > 0) {
                UE_LOGW("boot: HEALTH-FAIL drill armed -- reacting as if %d check(s) failed "
                        "(the real verdict was %d)", forced, healthFails);
                healthFails = forced;
            }
        }
    }
    if (healthFails > 0) {
        UE_LOGE("boot: STANDING DOWN -- %d SDK health check(s) failed. The mod targets "
                "VOTV %s and the game running is %s, so ProcessEvent will NOT "
                "be hooked and no session can start. Re-derive sdk_profile.h "
                "(docs/versioning.md).", healthFails, coop::version::kGameTarget,
                coop::game_build::Describe().c_str());
        harness::compat_boot::WriteStandDown(std::to_string(healthFails) +
                                             " engine check(s) of the boot's health check failed.");
        StandDownUnsupportedBuild();
        return 0;
    }

    // The engine's create and delete notifications, registered as early as the profile is proven
    // so nothing born after this point escapes the object index; the index itself seeds on the
    // first game-thread drain. The game instance, the gamemode and the world context are found
    // through it, so a build whose notification lists do not read as the profile says stands down.
    if (!ue_wrap::object_index::Install()) {
        UE_LOGE("boot: STANDING DOWN -- the object index could not register with the engine's object "
                "notifications (the uobject_listeners lines above say why). The game instance, the "
                "gamemode and the world context are found through it, so no session can start.");
        harness::compat_boot::WriteStandDown("the object index could not register with the engine's object "
                                             "notifications.");
        StandDownUnsupportedBuild();
        return 0;
    }
    ue_wrap::object_index::AnswerFinders();  // reflection's finders by class name ask the index once it is seeded
    // Every function lookup below waits for the engine object: the boot thread races the engine's PreInit, where a class object
    // exists before its functions are built.
    if (!WaitForEngineObject()) return 0;
    if (ue_wrap::reflection::RunFunctionCheck() > 0) {
        UE_LOGE("boot: STANDING DOWN -- the SDK function check failed after the engine object was born. The mod targets "
                "VOTV %s and the game running is %s. Re-derive sdk_profile.h (docs/versioning.md).",
                coop::version::kGameTarget, coop::game_build::Describe().c_str());
        StandDown("the SDK function check failed after the engine object was born.");
        return 0;
    }
    // The engine's FName constructor, found by the code under Conv_StringToName and proven by its selftest, with the object
    // array populated and before any of our installs. Every name the mod makes from a string goes through it, in the menu's
    // own features as in a session, so a build without it stands the whole mod down and the game runs as it ships.
    if (!ue_wrap::fname_utils::ResolveNative(MsSinceProcessStart(), harness::compat_boot::RedArm("FNameCtor"))) {
        UE_LOGE("boot: STANDING DOWN -- the engine's native FName constructor was not found (the fname_utils lines above say "
                "why). A name cannot be made from a string without it, so nothing of the mod can run.");
        harness::compat_boot::WriteStandDown("the engine's native FName constructor was not found.");
        StandDownUnsupportedBuild();
        return 0;
    }
    // Past the last stand-down, which promises an unchanged game, and as early as that allows: a particle system asks its
    // modules once, at its first tick, and nothing here waits for that tick.
    if (coop::config::ResolveFlag(::coop::config_registry::rows::particle_workers_red))
        UE_LOGW("boot: RED ARM particle_workers_red -- the colliding particles stay on the engine's workers");
    else
        ue_wrap::particle_collision::KeepOnGameThread();  // logs its own failure
    // The boot passed: the world checks are owed, and the report says so until they write. The popup that names
    // a game this Multivoid was not made for is armed now, so it shows with the first native screen.
    harness::compat_boot::WritePassed();
    ui::game_build_dialog::Arm();

    // Establish a game-thread execution context: arm the ProcessEvent detour so we have a
    // guaranteed game-thread callback to drive UFunction calls from (ProcessEvent
    // must NOT be called from this boot thread). Then post a self-test task to
    // prove it: the task runs on the game thread (a different thread than this
    // one) and reads engine state safely from there.
    const unsigned long bootTid = ::GetCurrentThreadId();
    UE_LOGI("boot: BootThread tid=%lu", bootTid);
    if (ue_wrap::game_thread::Install()) {
        ue_wrap::game_thread::Post([bootTid] {
            const unsigned long tid = ::GetCurrentThreadId();
            const int32_t n = ue_wrap::reflection::NumObjects();
            UE_LOGI("game-thread self-test: task ran on tid=%lu (boot tid=%lu, %s); "
                    "NumObjects()=%d read from game thread",
                    tid, bootTid, tid != bootTid ? "DIFFERENT thread -- OK" : "SAME -- WRONG",
                    n);
            UE_LOGI("==== GAME-THREAD CONTEXT: LIVE ====");
            ue_wrap::game_thread::RunOffThreadSelftest(&ue_wrap::ufunction_hook::SelftestCall);
            // The local boot hook, when this box has one; nothing in the public build.
#ifdef VOTVCOOP_HAS_LOCAL_BOOT_HOOK
            coop::local_boot::OnGameThreadLive();
#endif
        });
        UE_LOGI("boot: game-thread dispatcher installed; self-test task posted");
        // The script-body gate beside it: the second detour, on the VM's own body loop, so a
        // Blueprint-internal call can be watched and refused per call.
        if (!ue_wrap::script_gate::Install())
            UE_LOGE("boot: the script-body gate did not arm; Blueprint-internal calls are invisible, "
                    "every watch will be refused, and no multiplayer session will start (MV-J32)");
        // Every actor's end of play, by any route, from one detour on the engine's own AActor::EndPlay.
        ue_wrap::actor_end_play::Install();  // logs its own failure
        // The entries UE4SS also patches still hold our jumps over the functions' own bytes.
        ue_wrap::hook::VerifyEntries("at the arm");

        // Autonomous test harness (ported from the UE4SS Lua coopTestHarness):
        // skip the menus into gameplay, screenshot, report -- standalone.
        harness::Start();
    } else {
        UE_LOGE("boot: failed to install game-thread dispatcher");
    }
    return 0;
}

// The engine code patches, made on the loader's own call before it returns. UE4SS makes that call while
// it constructs its program, and creates the threads that resolve and patch ProcessEvent, the script
// loop and AActor::EndPlay themselves only after, on both of its load paths: under its proxy the call
// runs on the game's main thread from an APC queued in DllMain, before the exe's entry point, and under
// a manual injection on the injecting thread. Its resolves then always find our jumps and compose on
// our relays. Made later, from the boot thread, both sides patched the same entries at once, and a
// patch that landed between our read of an entry and our write left our trampoline returning into it:
// every Blueprint call faulted. The detours stay inert until the boot thread's health check arms them.
// UE4SS leaves SaveGameToSlot alone; it is patched here because a patch stops every other thread of the process, which in a
// world has lasted long enough to cost a joining client its connection.
// Under the proxy the game's start waits for this, so the line reports how long it took.
void PatchEngine() {
    LARGE_INTEGER freq{}, t0{}, t1{}, t2{}, t3{}, t4{};
    ::QueryPerformanceFrequency(&freq);
    ::QueryPerformanceCounter(&t0);
    ue_wrap::game_thread::Patch();
    ::QueryPerformanceCounter(&t1);
    ue_wrap::script_gate::Patch();
    ::QueryPerformanceCounter(&t2);
    ue_wrap::actor_end_play::Patch();
    ::QueryPerformanceCounter(&t3);
    ue_wrap::save_to_slot_hook::Patch();  // logs its own failure
    ::QueryPerformanceCounter(&t4);
    const auto ms = [&freq](const LARGE_INTEGER& a, const LARGE_INTEGER& b) {
        return static_cast<double>(b.QuadPart - a.QuadPart) * 1000.0 / static_cast<double>(freq.QuadPart);
    };
    UE_LOGI("boot: the engine patches took %.1f ms on the loader's call (ProcessEvent and UWorld::Tick %.1f, "
            "the script loop %.1f, EndPlay %.1f, SaveGameToSlot %.1f)", ms(t0, t4), ms(t0, t1), ms(t1, t2), ms(t2, t3), ms(t3, t4));
}

}  // namespace

bool AlreadyBooted() {
    return ::InterlockedCompareExchange(&g_bootLatch, 0, 0) != 0;
}

bool Started() {
    return ::InterlockedCompareExchange(&g_started, 0, 0) != 0;
}

StartResult StartOnce(const char* entryTag) {
    // Latch FIRST: a second call on this module instance is the UE4SS restart re-entry --
    // never re-bootstrap, and never re-take the mutex (CreateMutex on our own held name
    // would report ERROR_ALREADY_EXISTS and mislabel the benign restart as a duplicate).
    if (::InterlockedCompareExchange(&g_bootLatch, 1, 0) != 0) {
        UE_LOGI("boot: entry=%s already-booted (re-entry ignored; session keeps running)",
                entryTag);
        return StartResult::kAlreadyBooted;
    }
    g_loadMs = MsSinceProcessStart();

    // Per-PROCESS duplicate guard: the first boot in this process owns the name, and a
    // SECOND module instance of the mod in the SAME process (two mod-folder copies; a mod
    // folder beside a live standalone install) collides here. PID suffix on purpose --
    // several game processes on one box must never see each other.
    wchar_t mutexName[64] = {};
    ::swprintf_s(mutexName, L"Local\\MultivoidLoaded_%lu", ::GetCurrentProcessId());
    const HANDLE mutex = ::CreateMutexW(nullptr, FALSE, mutexName);  // held for process life
    if (mutex && ::GetLastError() == ERROR_ALREADY_EXISTS) {
        UE_LOGE("boot: REFUSE reason=duplicate-mutex entry=%s -- another Multivoid instance "
                "already booted this process", entryTag);
        ue_wrap::log::Flush();
        return StartResult::kRefusedDupMutex;
    }

    PatchEngine();

    // LATCH AFTER THE SPAWN, NOT BEFORE. `Started()` means "the boot thread exists", not
    // "we intended to make one": latching first makes a failed CreateThread
    // indistinguishable from a successful boot, at every caller and in the log. `Started()`
    // is only ever read on RE-ENTRY, in the loader's restart short-circuit, long after this
    // call returns, so there is no window to race here.
    const HANDLE t = ::CreateThread(nullptr, 0, BootThread,
                                    const_cast<char*>(entryTag), 0, nullptr);
    if (!t) {
        UE_LOGE("boot: REFUSE reason=thread-spawn-failed entry=%s (CreateThread gle=%lu) -- "
                "nothing is running; this instance stays refused", entryTag, ::GetLastError());
        ue_wrap::log::Flush();
        return StartResult::kRefusedThreadSpawn;
    }
    ::CloseHandle(t);
    ::InterlockedExchange(&g_started, 1);
    return StartResult::kStarted;
}

}  // namespace bootstrap
