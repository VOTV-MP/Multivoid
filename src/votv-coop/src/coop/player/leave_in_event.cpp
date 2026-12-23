// coop/player/leave_in_event.cpp -- see coop/player/leave_in_event.h.
//
// Bytecode ground truth (ui_menu_C on 0.9.0n): the Main Menu button's entry in ExecuteUbergraph_ui_menu runs
// `lib_C::getEvent`, returns on true, and else runs `lib_C::loadLevel(menu)`; the Exit button's entry runs the same
// test, and else shows the exit confirmation. enterPause asks it from its own function, to grey out Save and skip
// the pause; no other frame of the menu asks it.

#include "coop/player/leave_in_event.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/host_alone.h"
#include "coop/net/session.h"

#include "ue_wrap/core/class_ready.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/world_identity.h"
#include "ue_wrap/facts/function_row.h"

#include <atomic>
#include <cstdint>

namespace coop::player::leave_in_event {
namespace {

namespace R  = ue_wrap::reflection;
namespace sg = ue_wrap::script_gate;

// A name watch: lib_C is a function library whose class and functions are new objects with each level.
UE_FACT_FN(kRowGetEvent, "leave_in_event", L"lib_C", L"getEvent", Declared);
constexpr int kTag = 0x4C455654;  // 'LEVT'

std::atomic<coop::net::Session*> g_session{nullptr};
std::atomic<void*> g_menuGraph{nullptr};      // ui_menu_C's ExecuteUbergraph_ui_menu, this world's
std::atomic<int32_t> g_offIsEventActive{-1};  // getEvent's out parameter

// The two classes this watch reads from, each a class_ready group: a class is a new object with each level, so a group's
// ready reads again from the new listing and its gone drops what the old one gave.
ue_wrap::class_ready::Group* g_menuGroup = nullptr;  // game thread: the group on ui_menu_C
ue_wrap::class_ready::Group* g_libGroup = nullptr;   // game thread: the group on lib_C
bool g_watchTried = false;
uint32_t g_let = 0;                           // game thread: presses let through, for the log
uint32_t g_kept = 0;                          // game thread: asks a host alone left to the game
uint64_t g_keptSaidStops = ~uint64_t{0};      // game thread: the session (its stop count) that line was said in

sg::Verdict OnGetEventPre(const sg::Call& c) {
    // Drill red (leave_in_event_red, off by default): the game's answer stands, as before this watch.
    static const bool kRed = coop::config::ResolveFlag(coop::config_registry::rows::leave_in_event_red);
    if (kRed) return sg::Verdict::Run;
    void* graph = g_menuGraph.load(std::memory_order_acquire);
    if (!graph || c.callerFunction != graph) return sg::Verdict::Run;
    coop::net::Session* s = g_session.load(std::memory_order_acquire);
    if (!s || !s->running()) return sg::Verdict::Run;
    if (ue_wrap::world_identity::CurrentWorldKind() != ue_wrap::world_identity::WorldKind::Gameplay)
        return sg::Verdict::Run;
    // A host with nobody seated or knocking keeps the game's answer: single player blocks these buttons in an event.
    if (coop::net::HostAlone(*s)) {
        ++g_kept;
        if (g_keptSaidStops != s->StopCount()) {
            g_keptSaidStops = s->StopCount();
            UE_LOGI("leave_in_event: the pause menu asked whether an event runs and the host is alone -- the game's "
                    "own answer stands");
        }
        return sg::Verdict::Run;
    }
    const int32_t off = g_offIsEventActive.load(std::memory_order_acquire);
    uint8_t* out = off >= 0 ? sg::OutParamPtr(c, off) : nullptr;
    if (!out) return sg::Verdict::Run;
    *out = 0;
    ++g_let;
    UE_LOGI("leave_in_event: the pause menu's Main Menu or Exit asked whether an event runs -- answered no, so the "
            "player can leave the session (%u so far)", g_let);
    return sg::Verdict::Cancel;
}

// This world's menu graph and getEvent's out parameter, each read when its class is listed. A class that lacks its function
// or parameter leaves the watch inert for that world (the group stays refused for that listing, and each miss is said once a
// process); an unlisted class's value is dropped.
bool OnMenuReady(void* /*ctx*/, void* const* classes) {
    static bool sMissSaid = false;
    void* graph = R::FindFunction(classes[0], L"ExecuteUbergraph_ui_menu");
    g_menuGraph.store(graph, std::memory_order_release);
    if (!graph && !sMissSaid) {
        sMissSaid = true;
        UE_LOGW("leave_in_event: ui_menu_C has no ExecuteUbergraph_ui_menu here -- the pause menu's buttons wait for an event");
    }
    return graph != nullptr;
}

void OnMenuGone(void* /*ctx*/) { g_menuGraph.store(nullptr, std::memory_order_release); }

bool OnLibReady(void* /*ctx*/, void* const* classes) {
    static bool sMissSaid = false;
    void* fn = R::FindFunction(classes[0], L"getEvent");
    const int32_t off = fn ? R::FindParamOffset(fn, L"isEventActive") : -1;
    g_offIsEventActive.store(off, std::memory_order_release);
    if (off < 0 && !sMissSaid) {
        sMissSaid = true;
        UE_LOGW("leave_in_event: lib_C::getEvent or its isEventActive parameter is not here -- the watch is inert");
    }
    return off >= 0;
}

void OnLibGone(void* /*ctx*/) { g_offIsEventActive.store(-1, std::memory_order_release); }

}  // namespace

unsigned GameAnswersKept() { return g_kept; }

void Install(coop::net::Session* session) {
    g_session.store(session, std::memory_order_release);
    static const wchar_t* const kMenu[] = {L"ui_menu_C"};
    static const wchar_t* const kLib[] = {L"lib_C"};
    if (!g_menuGroup) g_menuGroup = ue_wrap::class_ready::Watch(kMenu, 1, &OnMenuReady, &OnMenuGone, nullptr);
    if (!g_libGroup) g_libGroup = ue_wrap::class_ready::Watch(kLib, 1, &OnLibReady, &OnLibGone, nullptr);
    if (g_watchTried) return;
    g_watchTried = true;
    if (sg::WatchName(kRowGetEvent, kTag, &OnGetEventPre, nullptr))
        UE_LOGI("leave_in_event: the watch on lib_C::getEvent is registered -- with others in the session the pause menu's Main Menu "
                "and Exit work while an event runs");
    else
        UE_LOGE("leave_in_event: the watch on lib_C::getEvent was refused -- the pause menu's Main Menu and Exit wait out an event");
}

}  // namespace coop::player::leave_in_event
