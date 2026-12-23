// coop/dev/wisp_drill.cpp -- see coop/dev/wisp_drill.h. The watches, the quit hook and the thread; the steps are
// wisp_drill_host.cpp's, the guest's commands wisp_drill_guest.cpp's.

#include "coop/dev/wisp_drill.h"

#include "wisp_drill_internal.h"  // what the halves share (src-local)

#include "harness/autotest.h"  // IsClientRole

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_marker.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/session/net_pump.h"
#include "ue_wrap/actors/vitals.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/ufunction_hook.h"
#include "ue_wrap/engine/engine_player_verbs.h"
#include "ue_wrap/engine/save_browser.h"
#include "ue_wrap/facts/function_row.h"

#include <fstream>
#include <string>

namespace coop::dev::wisp_drill {
namespace {

namespace sg = ue_wrap::script_gate;
namespace UH = ue_wrap::ufunction_hook;

UE_FACT_FN(kRowPunch, "dev.wisp_drill", L"mainPlayer_C", L"punch", Declared);
UE_FACT_FN(kRowRewind, "dev.wisp_drill", L"daynightCycle_C", L"rewind", Declared);
UE_FACT_FN(kRowSave, "dev.wisp_drill", L"mainGamemode_C", L"save", Declared);
UE_FACT_FN(kRowQuit, "dev.wisp_drill", L"KismetSystemLibrary", L"QuitGame", Declared);

constexpr int kTagPunch = 0x57445200;  // 'WDR' and the watch
constexpr int kTagRewind = kTagPunch + 1;
constexpr int kTagSave = kTagPunch + 2;

detail::Watched g_watched;
std::atomic<coop::net::Session*> g_session{nullptr};
std::atomic<void*> g_quitWisp{nullptr};  // compared by address only, never followed
std::atomic<bool> g_quitRefused{false};
std::atomic<bool> g_quitWhileRunning{false};
std::atomic<int> g_instruments{0};  // 1 = the watches and the quit hook are in, 2 = one was refused
ue_wrap::CachedObjRef g_held;       // the host's wisp that has the guest; game thread
std::atomic<bool> g_heldAtDeparture{false};

void OnPunch(const sg::Call& call) {
    if (call.object == coop::players::Registry::Get().Local()) g_watched.punches.fetch_add(1);
}
void OnRewind(const sg::Call&) { g_watched.rewinds.fetch_add(1); }
void OnSave(const sg::Call&) { g_watched.saves.fetch_add(1); }
// The touch lane only posts its destroy for a departed guest's wisp, so one that had him is still here.
void OnDeparted(int, const std::string&) {
    g_heldAtDeparture.store(g_held.Get() != nullptr);
    g_watched.departed.fetch_add(1);
}

// The engine's quit, refused for the drill's wisp alone: the rig judges a run whose peers live.
sg::Verdict OnQuitPre(void*, void* source, const uint8_t*) {
    if (!source || source != g_quitWisp.load(std::memory_order_acquire)) return sg::Verdict::Run;
    coop::net::Session* const s = g_session.load(std::memory_order_acquire);
    g_quitWhileRunning.store(s && s->running());
    g_quitRefused.store(true);
    UE_LOGI("wisps: the engine's quit for the drill's wisp is refused (session running=%d)",
            g_quitWhileRunning.load() ? 1 : 0);
    return sg::Verdict::Cancel;
}

// Asked at every pump tick of every session, so the row is read once.
bool Armed() {
    static const bool s_armed = !coop::config::ResolveString(coop::config_registry::rows::wisp_drill).empty();
    return s_armed;
}

}  // namespace

void Install(coop::net::Session* session) {
    if (!Armed()) return;
    g_session.store(session, std::memory_order_release);
    static bool sDone = false;
    if (sDone) return;
    sDone = true;
    coop::dev::drill_marker::Enable();
    coop::net_pump::SubscribeSlotDeparted(&OnDeparted);
    const bool watched = sg::WatchName(kRowPunch, kTagPunch, nullptr, &OnPunch) &&
                         sg::WatchName(kRowRewind, kTagRewind, nullptr, &OnRewind) &&
                         sg::WatchName(kRowSave, kTagSave, nullptr, &OnSave);
    const ue_wrap::facts::Resolved quit = ue_wrap::facts::Resolve(kRowQuit);
    const bool hooked = quit && UH::InstallPreHook(quit, &OnQuitPre, /*armed=*/true);
    g_instruments.store(watched && hooked ? 1 : 2);
    if (watched && hooked)
        UE_LOGI("wisps: the drill's watches and its quit hook are in");
    else
        UE_LOGE("wisps: the drill's instruments did not go in (watches=%d quit=%d)", watched ? 1 : 0, hooked ? 1 : 0);
}

DWORD WINAPI Thread(LPVOID) {
    const std::string steps = coop::config::ResolveString(coop::config_registry::rows::wisp_drill);
    if (harness::autotest::IsClientRole())
        detail::RunGuest();
    else
        detail::RunHost(steps);
    return 0;
}

namespace detail {

Watched& Watches() { return g_watched; }

bool InstrumentsIn() {
    return Poll("the drill's watches and its quit hook", 60, [] { return g_instruments.load() != 0; }) &&
           g_instruments.load() == 1;
}

void SetHeldWisp(void* wisp) {
    g_heldAtDeparture.store(false);
    g_held.Set(wisp);
}
bool HeldAtDeparture() { return g_heldAtDeparture.load(); }

void SetQuitWisp(void* wisp) {
    g_quitRefused.store(false);
    g_quitWhileRunning.store(false);
    g_quitWisp.store(wisp, std::memory_order_release);
}
bool QuitRefused() { return g_quitRefused.load(); }
bool QuitRefusedWhileRunning() { return g_quitWhileRunning.load(); }

bool DataSavHash(uint64_t& out) {
    const std::wstring dir = ue_wrap::save_browser::SaveGamesDir();
    if (dir.empty()) return false;
    const std::wstring path = dir + L"data.sav";
    out = 0;
    if (::GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES) return true;
    std::ifstream file(path, std::ios::binary);
    if (!file) return false;
    uint64_t hash = 1469598103934665603ull;  // FNV-1a
    char block[4096];
    for (;;) {
        file.read(block, sizeof block);
        const std::streamsize n = file.gcount();
        for (std::streamsize i = 0; i < n; ++i) hash = (hash ^ static_cast<uint8_t>(block[i])) * 1099511628211ull;
        if (!file) break;
    }
    if (!file.eof()) return false;
    out = hash;
    return true;
}

void Heal() {
    namespace V = ue_wrap::vitals;
    void* const me = coop::players::Registry::Get().Local();
    if (!me) return;
    ue_wrap::engine::InvokeMainPlayerExtinguishFire(me);
    float max = 0.f;
    if (V::Read(V::Field::MaxHealth, &max) && max > 0.f) V::Write(V::Field::Health, max);
}

}  // namespace detail
}  // namespace coop::dev::wisp_drill
