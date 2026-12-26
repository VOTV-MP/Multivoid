// coop/skin_file/skin_maker.cpp -- see coop/skin_file/skin_maker.h.

#include "coop/skin_file/skin_maker.h"

#include "coop/atomic_file/atomic_file.h"
#include "coop/dev/own_skin_red.h"  // [dev] the drill's red arm of the pak, and the skin it holds as being made
#include "coop/player/local_body.h"
#include "coop/player/skin_preview.h"
#include "coop/player/skin_registry.h"
#include "coop/skin_file/skin_file.h"
#include "coop/skin_file/skin_file_build.h"
#include "coop/skin_file/skin_library.h"
#include "coop/skin_file/skin_worker.h"
#include "ue_wrap/cooked/live_skeleton.h"
#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/gc_pin.h"
#include "ue_wrap/core/hot_path_guard.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/pak_mount.h"
#include "ue_wrap/core/paths.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/world_identity.h"

#include <windows.h>  // GetCurrentProcessId

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cwchar>
#include <deque>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

namespace coop::skin_file::maker {
namespace {

namespace fs = std::filesystem;
namespace AL = ue_wrap::asset_load;
namespace E  = ue_wrap::engine;
namespace PM = ue_wrap::pak_mount;
namespace R  = ue_wrap::reflection;
namespace SK = ue_wrap::skeletal_mesh_package;
namespace FS = coop::file_skins;
using clock = std::chrono::steady_clock;

constexpr size_t kKept = 4;                // skins kept from collection
constexpr auto kServerPace = std::chrono::seconds(1);  // between the starts of two builds of a server's skin
constexpr double kStepWarnMs = 10.0;       // a game-thread step longer than this is a warning
constexpr const wchar_t* kMountPoint = L"../../../";

// One skin's build: the worker fills it and then sets `done`; the game thread reads it after it sees `done`.
struct Work {
    std::atomic<bool> done{false};
    std::string why;                       // empty when built
    fs::path pak;
    std::wstring meshPath;
    std::vector<uint8_t> picture;          // the PNG's bytes
    size_t pakBytes = 0;
    double readMs = 0, buildMs = 0, writeMs = 0;
};

struct Job {
    std::string name;
    fs::path file;
    std::shared_ptr<Work> work;            // null until the worker has it
    std::shared_ptr<const Skin> given;     // the server's skin, which has no file here
    bool orphaned = false;                 // the server's row went during the build: a failure of it is not kept
};

struct Made {
    ue_wrap::CachedObjRef mesh, texture;
    ue_wrap::GcPin meshPin, texturePin;
};

struct Failure {
    bool world = false;                    // forgotten when the world changes
};

std::map<std::string, Made> g_made;
std::array<std::string, kKept> g_recent;   // the skins kept from collection, newest first
std::map<std::string, Failure> g_failed;
std::deque<std::string> g_queue;
std::optional<Job> g_job;
std::shared_ptr<const Skin> g_want;        // the server's skin asked for and not started
std::string g_wantName;                    // and its name
std::optional<std::pair<std::string, Failure>> g_serverFailed;  // the server's skin that failed, by name
clock::time_point g_serverStarted{};
std::shared_ptr<const SK::SkeletonData> g_skeleton;
bool g_noSkeleton = false;                 // the skeleton was not read in this world
bool g_worldChanged = false;

double Ms(clock::time_point from) { return std::chrono::duration<double, std::milli>(clock::now() - from).count(); }

void OnWorldChange() noexcept { g_worldChanged = true; }  // inside the world's refresh: the flag alone

void TakeWorldChange() {
    static const bool listening = ue_wrap::world_identity::AddWorldChangeListener(&OnWorldChange);
    (void)listening;
    if (!g_worldChanged) return;
    g_worldChanged = false;
    g_noSkeleton = false;
    for (auto it = g_failed.begin(); it != g_failed.end();) it = it->second.world ? g_failed.erase(it) : ++it;
    if (g_serverFailed && g_serverFailed->second.world) g_serverFailed.reset();
}

std::wstring Hex(const std::array<uint8_t, 32>& id) {
    static const wchar_t kDigits[] = L"0123456789abcdef";
    std::wstring out;
    for (const uint8_t b : id) {
        out.push_back(kDigits[b >> 4]);
        out.push_back(kDigits[b & 0xF]);
    }
    return out;
}

// The worker: the built folders of processes that have ended are removed, and this process's own left by an earlier one.
void SweepDead(const fs::path& root) {
    std::error_code ec;
    std::vector<fs::path> dead;
    for (fs::directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec)) {
        const std::wstring leaf = it->path().filename().wstring();
        if (leaf.empty() || leaf.size() > 10 || leaf.find_first_not_of(L"0123456789") != std::wstring::npos) continue;
        const unsigned long pid = std::wcstoul(leaf.c_str(), nullptr, 10);
        if (pid == ::GetCurrentProcessId() || !coop::atomic_file::ProcessRunning(pid)) dead.push_back(it->path());
    }
    for (const fs::path& d : dead) fs::remove_all(d, ec);
}

// The worker: one skin built, its pak written to `dir`: the file read again and checked, or `given`, which is only read.
void Build(Work& w, const fs::path& file, const std::string& name, const Skin* given, const SK::SkeletonData& skeleton,
           const fs::path& dir) {
    static bool swept = false;  // the worker's thread alone
    if (!swept) {
        swept = true;
        SweepDead(dir.parent_path());
    }
    Skin read;
    if (!given) {
        const auto t0 = clock::now();
        std::vector<uint8_t> data;
        if (library::ReadBytes(file, data) != library::Read::Ok) {
            w.why = "its file cannot be read";
            return;
        }
        const Refusal refused = Check(data.data(), data.size(), read);
        w.readMs = Ms(t0);
        if (refused != Refusal::None) {
            w.why = std::string("the check refuses it: ") + RefusalName(refused);
            return;
        }
        if (coop::skins::FileSkinName(read.id) != name) {
            w.why = "its file has changed";
            return;
        }
    }
    const Skin& skin = given ? *given : read;
    const auto t1 = clock::now();
    Built built;
    if (const char* const wrong = BuildPak(skin, skeleton, built)) {
        w.why = std::string("the pak was not built: ") + wrong;
        return;
    }
    w.buildMs = Ms(t1);
    const auto t2 = clock::now();
    const std::wstring hex = Hex(skin.id);
    const fs::path pak = dir / (hex + L".pak");
    std::error_code ec;
    fs::create_directories(dir, ec);
    const coop::atomic_file::Result written = coop::atomic_file::Write(
        pak, std::string_view(reinterpret_cast<const char*>(built.pak.data()), built.pak.size()),
        coop::atomic_file::Mode::Replace, coop::atomic_file::Sync::Cached);
    if (!written.ok()) {
        w.why = "the pak was not written: " + coop::atomic_file::Describe(written);
        return;
    }
    w.writeMs = Ms(t2);
    w.pak = pak;
    w.pakBytes = built.pak.size();
    w.meshPath = L"/Game/Mods/MVSkins/" + hex + L".kerfurOmega_KelSkin";
    if (given) w.picture = skin.picture;
    else w.picture = std::move(read.picture);
}

// `name` is the newest of the skins kept from collection; the fifth lets go of its pins.
void Keep(const std::string& name, Made& made) {
    if (g_recent[0] != name) {
        auto it = std::find(g_recent.begin(), g_recent.end(), name);
        if (it == g_recent.end()) {
            --it;
            if (const auto old = g_made.find(*it); old != g_made.end()) {
                old->second.meshPin.Release();
                old->second.texturePin.Release();
            }
            *it = name;
        }
        std::rotate(g_recent.begin(), it, it + 1);
    }
    if (!made.meshPin.Held()) made.meshPin.Pin(made.mesh.Get());
    if (!made.texturePin.Held()) made.texturePin.Pin(made.texture.Get());
}

// Each name once, the player's own pick first.
void Queue(const std::string& name) {
    if (g_job && g_job->name == name) return;
    const bool pick = name == coop::local_body::LocalSkinName();
    const auto it = std::find(g_queue.begin(), g_queue.end(), name);
    if (it != g_queue.end()) {
        if (!pick || it == g_queue.begin()) return;
        g_queue.erase(it);
    }
    if (pick) g_queue.push_front(name);
    else g_queue.push_back(name);
}

// The failure is kept for the source that asked. The server's one is told, so that what waits for it hears.
void Fail(const std::string& why, bool world) {
    UE_LOGW("skin_maker: %s could not be made: %s", g_job->name.c_str(), why.c_str());
    const bool server = g_job->given != nullptr;
    if (!server) g_failed[g_job->name] = Failure{world};
    else if (!g_job->orphaned) g_serverFailed = std::make_pair(g_job->name, Failure{world});
    g_job.reset();
    if (server) FS::ServerSkinChanged(FS::ServerChange::Failed);
}

// The mount, the load, the unmount and the pak's removal in one step, then the picture's texture. Every way out unmounts
// the pak and removes its file.
void Load() {
    Work& w = *g_job->work;
    const auto t0 = clock::now();
    const std::wstring pak = w.pak.generic_wstring();
    const bool mounted = PM::MountAt(pak, kMountPoint);
    const double mountMs = Ms(t0);
    const auto t1 = clock::now();
    Made made;
    void* const mesh = mounted ? AL::LoadObjectByPath(w.meshPath.c_str()) : nullptr;
    if (mesh && made.meshPin.Pin(mesh)) made.mesh.Set(mesh);
    const double loadMs = Ms(t1);
    const auto t2 = clock::now();
    if (mounted && !PM::Unmount(pak)) UE_LOGW("skin_maker: the pak of %s did not unmount", g_job->name.c_str());
    std::error_code ec;
    if (!coop::dev::own_skin_red::Is(coop::dev::own_skin_red::Arm::Pak) && !fs::remove(w.pak, ec))
        UE_LOGW("skin_maker: the pak of %s could not be removed", g_job->name.c_str());
    const double unmountMs = Ms(t2);
    const auto t3 = clock::now();
    void* const tex = made.mesh.Get() ? ue_wrap::umg::CreateTextureFromImageBytes(w.picture.data(), w.picture.size())
                                      : nullptr;
    if (tex && made.texturePin.Pin(tex)) made.texture.Set(tex);
    const double textureMs = Ms(t3);
    const double all = Ms(t0);
    if (!made.mesh.Get() || !made.texture.Get()) {
        Fail(!mounted ? "the pak did not mount" : !made.mesh.Get() ? "the mesh did not load"
                                                                   : "the picture did not become a texture", false);
        return;
    }
    UE_LOGI("skin_maker: made %s: read+check %.1f ms, build %.1f ms, write %.2f ms (worker); mount %.2f ms, load %.2f ms, "
            "unmount %.2f ms, texture %.2f ms (game thread %.2f ms); pak %zu bytes", g_job->name.c_str(), w.readMs,
            w.buildMs, w.writeMs, mountMs, loadMs, unmountMs, textureMs, all, w.pakBytes);
    if (all > kStepWarnMs)
        UE_LOGW("skin_maker: loading %s held the game thread for %.1f ms", g_job->name.c_str(), all);
    const std::string name = g_job->name;
    g_job.reset();
    Made& kept = g_made[name];
    kept = std::move(made);
    Keep(name, kept);
    FS::ServerSkinChanged(FS::ServerChange::Made);  // the server's skin may be of the same bytes
}

void Post() {
    const std::wstring data = ue_wrap::paths::ModDataDir();
    if (data.empty()) {
        Fail("the mod's data folder is unknown", false);
        return;
    }
    const fs::path dir = fs::path(data) / L"skins" / L"built" / std::to_wstring(::GetCurrentProcessId());
    g_job->work = std::make_shared<Work>();
    worker::Post(worker::Queue::Make, [w = g_job->work, file = g_job->file, name = g_job->name, given = g_job->given,
                                       skeleton = g_skeleton, dir] {
        struct Done {  // told however the job ends
            Work& w;
            bool built = false;
            ~Done() {
                if (!built && w.why.empty()) w.why = "the worker could not finish it";
                w.done.store(true, std::memory_order_release);
            }
        } done{*w};
        Build(*w, file, name, given.get(), *skeleton, dir);
        done.built = true;
    });
}

// The skeleton read once, off an actor with no anim class given Dr. Kel's own mesh: the engine fills the reference pose
// while the mesh is set, so the actor is spawned, read and destroyed in this one call, and nothing of it is drawn.
// Waits while no such mesh is at hand: in a world the player's body gives it, in the menu the preview's mannequin.
void StepSkeleton() {
    if (g_skeleton) {
        Post();
        return;
    }
    if (g_noSkeleton) {
        Fail("the skeleton was not read", true);
        return;
    }
    void* mesh = coop::local_body::NativeBodyMesh();
    if (!mesh) mesh = coop::skin_preview::StockMesh();
    if (!mesh) {
        if (coop::skin_preview::Mannequin()) Fail("no stock body", true);
        return;
    }
    const auto t0 = clock::now();
    g_noSkeleton = true;  // until it is read, so a read that faults does not stand another actor at each tick
    static void* const cls = R::FindClass(L"SkeletalMeshActor");
    void* const actor = cls ? E::SpawnActor(cls, E::GetCameraLocation()) : nullptr;
    void* comp = nullptr;
    SK::SkeletonData skeleton;
    bool read = false;
    if (actor) {
        E::SetActorEnableCollision(actor, false);
        const int32_t off = R::FindPropertyOffset(R::ClassOf(actor), L"SkeletalMeshComponent");
        if (off >= 0) comp = *reinterpret_cast<void**>(static_cast<uint8_t*>(actor) + off);
        read = comp && E::SetSkeletalMesh(comp, mesh) && ue_wrap::live_skeleton::ReadSkeleton(comp, skeleton);
        E::DestroyActor(actor);
    }
    if (!read) {
        Fail(comp ? "the skeleton was not read" : "no component with Dr. Kel's mesh could be stood", true);
        return;
    }
    UE_LOGI("skin_maker: the skeleton of %zu bones read in %.2f ms", skeleton.size(), Ms(t0));
    g_skeleton = std::make_shared<const SK::SkeletonData>(std::move(skeleton));
    g_noSkeleton = false;
    Post();
}

// The next queued skin that the library still holds as ready; with none, the server's, at its pace.
void Start() {
    if (g_queue.empty()) {
        if (g_made.count(g_wantName)) {  // the same bytes were built for this player's own
            g_want.reset();
        } else if (clock::now() - g_serverStarted >= kServerPace) {
            g_serverStarted = clock::now();
            g_job = Job{g_wantName, {}, nullptr, std::move(g_want)};
            g_want.reset();
        }
        return;
    }
    std::string name = std::move(g_queue.front());
    g_queue.pop_front();
    library::State state{};
    fs::path file;
    if (g_failed.count(name) || !library::Find(name, state, &file) || state != library::State::Ready) return;
    g_job = Job{std::move(name), std::move(file), nullptr, nullptr};
}

// The made skin `name`, when it is still alive; a collected one is dropped, to be made again.
bool Alive(const std::string& name, FS::Answer& out) {
    const auto it = g_made.find(name);
    if (it == g_made.end()) return false;
    void* const mesh = it->second.mesh.Get();
    void* const tex = it->second.texture.Get();
    if (!mesh || !tex) {
        g_made.erase(it);
        return false;
    }
    Keep(name, it->second);
    out = {FS::Wearable::Yes, mesh, tex};
    return true;
}

}  // namespace

FS::Answer Ask(const std::string& name) {
    UE_ASSERT_GAME_THREAD("skin_maker::Ask");
    TakeWorldChange();
    if (g_failed.count(name)) return {FS::Wearable::No};
    library::State state{};
    if (!library::Find(name, state, nullptr)) {
        // May yet be found. A walk that is over by now has published its files, so one more find settles it.
        if (library::Walking()) return {FS::Wearable::Making};
        if (!library::Find(name, state, nullptr)) return {FS::Wearable::No};
    }
    if (state == library::State::Refused) return {FS::Wearable::No};  // asked each tick while it is the stored pick
    FS::Answer made;
    if (state == library::State::Ready && Alive(name, made)) return made;
    fs::path file;
    if (library::Find(name, state, &file) && coop::dev::own_skin_red::Holds(file))
        return {FS::Wearable::Making};  // [dev] the drill's held skin
    if (state == library::State::Ready) Queue(name);
    return {FS::Wearable::Making};
}

FS::Answer AskServer(const std::shared_ptr<const Skin>& skin) {
    UE_ASSERT_GAME_THREAD("skin_maker::AskServer");
    if (!skin) return {FS::Wearable::No};
    TakeWorldChange();
    const std::string name = coop::skins::FileSkinName(skin->id);
    FS::Answer made;
    if (Alive(name, made)) return made;
    if (g_serverFailed && g_serverFailed->first == name) return {FS::Wearable::No};
    if (!g_job || g_job->name != name) {
        g_want = skin;
        g_wantName = name;
    }
    return {FS::Wearable::Making};
}

void ForgetServer() {
    UE_ASSERT_GAME_THREAD("skin_maker::ForgetServer");
    g_want.reset();
    g_serverFailed.reset();
    if (g_job && g_job->given) g_job->orphaned = true;
}

void Tick() {
    UE_ASSERT_GAME_THREAD("skin_maker::Tick");
    if (!g_job) {
        if (!g_queue.empty() || g_want) Start();
        return;
    }
    TakeWorldChange();
    if (!g_job->work) {
        StepSkeleton();
        return;
    }
    if (!g_job->work->done.load(std::memory_order_acquire)) return;
    if (!g_job->work->why.empty()) {
        Fail(g_job->work->why, false);
        return;
    }
    Load();
}

bool Busy() {
    UE_ASSERT_GAME_THREAD("skin_maker::Busy");
    return g_job.has_value() || !g_queue.empty() || g_want != nullptr;
}

void ForgetFailures() {
    UE_ASSERT_GAME_THREAD("skin_maker::ForgetFailures");
    g_failed.clear();
    g_noSkeleton = false;
}

}  // namespace coop::skin_file::maker
