// coop/dev/solo_trip_drill.cpp -- see coop/dev/solo_trip_drill.h.

#include "coop/dev/solo_trip_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/session.h"
#include "coop/notice/hint_feed.h"
#include "coop/player/leave_in_event.h"
#include "coop/player/level_visit.h"
#include "coop/player/players_registry.h"
#include "coop/player/run_end_travel.h"
#include "coop/props/prop_snapshot.h"
#include "coop/save/join_window_baseline.h"
#include "coop/session/host_world_settle.h"
#include "coop/session/rig_verdict.h"
#include "mod_settings_drill_detail.h"  // pause::SendEscape

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/field_io.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/engine/save_browser.h"
#include "ue_wrap/engine/save_level.h"
#include "ue_wrap/engine/save_capture.h"
#include "ue_wrap/engine/save_to_slot_hook.h"
#include "ue_wrap/engine/ui_menu.h"
#include "ue_wrap/engine/world_identity.h"
#include "ue_wrap/world/game_mode.h"
#include "ue_wrap/world/world_singleton.h"
#include "ui/pause_menu_state.h"

#include <chrono>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cwchar>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace coop::dev::solo_trip_drill {
namespace {

namespace CR = ::coop::config_registry;
namespace E = ue_wrap::engine;
namespace HF = coop::hint_feed;
namespace LE = coop::player::leave_in_event;
namespace LV = coop::level_visit;
namespace OI = ue_wrap::object_index;
namespace P = ue_wrap::profile;
namespace PS = coop::dev::mod_settings_drill::detail::pause;
namespace R = ue_wrap::reflection;
namespace RET = coop::player::run_end_travel;
namespace RV = coop::rig_verdict;
namespace WI = ue_wrap::world_identity;
using Clock = std::chrono::steady_clock;

constexpr const char* kTag = "solo-trip";
// The engine names the main map's world "Untitled_1" where the game's travel asks for "untitled_1": In() ignores case.
constexpr const wchar_t* kMain = L"untitled_1";
constexpr const wchar_t* kCaves = L"sl_caves";
constexpr const wchar_t* kGoop = L"sl_goop";
constexpr const wchar_t* kVisitMap = L"sl_backroomsObsolete";
// A bound says INVALID and names the step; no verdict rests on it. The guest arm's first wait holds a client's boot and
// join.
constexpr auto kReadyBound = std::chrono::seconds(420);
constexpr auto kReadyAloneBound = std::chrono::seconds(120);
constexpr auto kStepBound = std::chrono::seconds(120);  // under the rig's stall limit, so the bound names what lacks
constexpr float kPuddleAside = 3000.f;  // far enough that the puddle's own reach is not on the player

enum class Arm : uint8_t { Off, Caves, Puddle, Event, Visit, Guest, Reload, ReloadGuest };
enum class Step : uint8_t { Ready, Stop, Arrive, Line, BackDoor, Back, EventOn, Menu, VisitIn, VisitHit, VisitBack,
                            Told, Done };

Arm ArmNow() {
    static const Arm arm = [] {
        const std::string v = coop::config::ResolveEnum(CR::rows::solo_trip_drill);
        if (v == "caves") return Arm::Caves;
        if (v == "puddle") return Arm::Puddle;
        if (v == "event") return Arm::Event;
        if (v == "visit") return Arm::Visit;
        if (v == "guest") return Arm::Guest;
        if (v == "reload") return Arm::Reload;
        if (v == "reloadguest") return Arm::ReloadGuest;
        return Arm::Off;
    }();
    return arm;
}

Step g_step = Step::Ready;
const char* g_lacks = "nothing";  // what the wait for the settled world or for the door back still lacks, for its bound's line
Clock::time_point g_since{};
coop::net::Session* g_session = nullptr;

// What stood when the trip was asked.
unsigned long long g_cancelledBefore = 0;
unsigned g_linesBefore = 0;
uint64_t g_rowsAfter = 0;
uint64_t g_chatBefore = 0;
unsigned g_sleepsBefore = 0;
uint32_t g_worldBefore = 0;   // the world's generation
void* g_puddle = nullptr;
int32_t g_puddleIndex = -1;

// What stood when the session stopped.
bool g_stopped = false;
std::wstring g_stopWorld;
uint32_t g_stopGeneration = 0;   // the world's, to tell a main map loaded again from the one before it
bool g_puddleAtStop = false;

// The host's slot and the engine's world-save writes while the trip runs.
std::wstring g_slot;
std::filesystem::path g_slotFile;
std::filesystem::file_time_type g_fileBefore{}, g_fileThere{}, g_fileBack{};
unsigned g_writes = 0, g_slotWrites = 0, g_ourWrites = 0;
bool g_watching = false;
long long g_logFrom = -1;

const char* StepName(Step s) {
    switch (s) {
    case Step::Ready:     return "settled world (with its door, its event state and, for guest, its client)";
    case Step::Stop:      return "session stop after the travel was asked";
    case Step::Arrive:    return "destination world with a player";
    case Step::Line:      return "line about the closed server";
    case Step::BackDoor:  return "door back in the destination";
    case Step::Back:      return "main map with a player after the way back";
    case Step::EventOn:   return "event the game counts";
    case Step::Menu:      return "pause menu";
    case Step::VisitIn:   return "player in the visited map";
    case Step::VisitHit:  return "death the hits bring in the visited map";
    case Step::VisitBack: return "player back from the visit";
    case Step::Told:      return "line about the closed way, or the world that changed";
    case Step::Done:      break;
    }
    return "?";
}

void Say(RV::Outcome o, const char* fmt, ...) {
    char why[384];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(why, sizeof(why), fmt, ap);
    va_end(ap);
    RV::Say(kTag, o, "%s", why);
    g_watching = false;
    g_step = Step::Done;
}

void Go(Step s) {
    g_step = s;
    g_since = Clock::now();
    UE_LOGI("solo-trip: waiting for the %s", StepName(s));
}

void* Me() { return coop::players::Registry::Get().Local(); }
std::wstring World() { return WI::CurrentWorldName(); }
bool WithGuest(Arm a) { return a == Arm::Guest || a == Arm::ReloadGuest; }
bool In(const wchar_t* map) { return _wcsicmp(World().c_str(), map) == 0; }

// A live actor of the current world's `subAreaTransition_C` that leads to `target`; null while none is listed.
void* FindDoor(const wchar_t* target) {
    void* const cls = OI::ClassByName(L"subAreaTransition_C");
    if (!cls) return nullptr;
    struct Ask { const wchar_t* target; int32_t off; void* world; void* found; };
    Ask ask{target, R::FindPropertyOffset(cls, L"subArea"), WI::CurrentWorld(), nullptr};
    if (ask.off < 0) return nullptr;
    OI::ForEachInstance(cls, [](void* ctx, void* o, int32_t) {
        Ask& a = *static_cast<Ask*>(ctx);
        if (a.found || !R::IsLive(o) || WI::WorldOf(o) != a.world) return;
        const R::FName sub = *reinterpret_cast<const R::FName*>(static_cast<const uint8_t*>(o) + a.off);
        if (R::NameEquals(sub, a.target)) a.found = o;
    }, &ask);
    return ask.found;
}

// The door's own verb, as the use key ends in it: it judges the event and the items, saves, and travels.
bool PressDoor(void* door) {
    void* const fn = R::FindFunction(R::ClassOf(door), L"actionName");
    ue_wrap::ParamFrame f(fn);
    static const wchar_t kEnter[] = L"Enter";
    const struct { const wchar_t* data; int32_t num; int32_t max; } word{kEnter, 6, 6};
    return fn && f.valid() && f.Set<void*>(L"player", Me()) && f.SetRaw(L"name", &word, sizeof(word)) &&
           ue_wrap::Call(door, f);
}

// The game's one travel function, with `author` as the site that asks and the option every caller of the game passes:
// without it a side level's gamemode takes the world for a tampered one and spawns a hundred thousand props.
bool CallLoadLevel(const wchar_t* level, void* author) {
    return ue_wrap::save_level::OpenLevelAsTheGameDoes(level, author);
}

// The Sandbox menu's own "Go to main map": the handler its button ends in, on the widget the player's interface holds.
bool PressGoToMainMap() {
    const auto member = [](void* o, const wchar_t* name) -> void* {
        const int32_t off = o ? R::FindPropertyOffset(R::ClassOf(o), name) : -1;
        return off >= 0 ? *reinterpret_cast<void**>(static_cast<uint8_t*>(o) + off) : nullptr;
    };
    void* const menu = member(member(ue_wrap::world_singleton::Gamemode(), L"playerInterface"), L"umg_cheatMenu");
    void* const fn = menu ? R::FindFunction(R::ClassOf(menu), L"cheat") : nullptr;
    ue_wrap::ParamFrame f(fn);
    return fn && f.valid() && f.Set<int32_t>(L"type", 0) &&
           f.Set<R::FName>(L"name", ue_wrap::fname_utils::StringToFName(L"Go to main map")) && ue_wrap::Call(menu, f);
}

bool StartEvent() {
    void* const gm = ue_wrap::world_singleton::Gamemode();
    void* const lib = R::FindClassDefaultObject(L"lib_C");
    void* const fn = lib ? R::FindFunction(R::ClassOf(lib), L"setEvent") : nullptr;
    ue_wrap::ParamFrame f(fn);
    return gm && fn && f.valid() && f.Set<bool>(L"isEventActive", true) &&
           f.Set<bool>(L"deactivateAmbientTrack", false) && f.Set<void*>(L"__WorldContext", gm) &&
           ue_wrap::Call(lib, f);
}

bool EventState(ue_wrap::save_capture::EventState want) { return ue_wrap::save_capture::GameEventState() == want; }

// ---- the save -------------------------------------------------------------------------------------------------------
void OnWorldSaveWritten(void* /*saveObject*/, const wchar_t* slot) {
    if (!g_watching || !slot) return;
    ++g_writes;
    const bool ours = std::wcsncmp(slot, L"zcoop_", 6) == 0;   // the mod's own slots, a join's capture among them
    const bool hosted = g_slot == slot;
    g_ourWrites += ours ? 1 : 0;
    g_slotWrites += hosted ? 1 : 0;
    UE_LOGI("solo-trip: the engine wrote a world save (%s)", ours ? "a slot of the mod's" : hosted ? "the host's slot"
                                                                                                    : "another slot");
}

// The slot file's write time, said with its age so a run's log shows the three readings; the epoch when unreadable.
std::filesystem::file_time_type SlotTime(const char* when) {
    std::error_code ec;
    const auto t = std::filesystem::last_write_time(g_slotFile, ec);
    if (ec) return std::filesystem::file_time_type{};
    const auto age = std::filesystem::file_time_type::clock::now() - t;
    UE_LOGI("solo-trip: the host's slot file, %s: written %lld ms ago", when,
            static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(age).count()));
    return t;
}

bool ReadSlot() {
    void* const gi = ue_wrap::world_singleton::GameInstance();
    const int32_t off = gi ? R::FindPropertyOffset(R::ClassOf(gi), L"slotName") : -1;
    if (off < 0) return false;
    g_slot = ue_wrap::field_io::ReadFStringAt(gi, off);
    const std::wstring dir = ue_wrap::save_browser::SaveGamesDir();
    if (g_slot.empty() || dir.empty()) return false;
    g_slotFile = std::filesystem::path(dir + g_slot + L".sav");
    g_fileBefore = SlotTime("before the trip");
    return g_fileBefore != std::filesystem::file_time_type{};
}

// ---- our ERROR lines ------------------------------------------------------------------------------------------------
long long LogSize() {
    ue_wrap::log::Flush();
    std::error_code ec;
    const auto n = std::filesystem::file_size(std::filesystem::path(ue_wrap::log::CurrentPath()), ec);
    return ec ? -1 : static_cast<long long>(n);
}

// The lines at ERROR written since `from`; -1 when the log could not be read.
int ErrorLinesSince(long long from) {
    if (from < 0) return -1;
    ue_wrap::log::Flush();
    std::ifstream in(std::filesystem::path(ue_wrap::log::CurrentPath()), std::ios::binary);
    if (!in || !in.seekg(from)) return -1;
    int n = 0;
    for (std::string line; std::getline(in, line);)
        if (line.find("] [ERROR] ") != std::string::npos) ++n;
    return n;
}

// ---- readiness ------------------------------------------------------------------------------------------------------
// A seated client whose join is delivered, so the guest arm judges a session that holds a peer.
bool GuestSeated(coop::net::Session& s) {
    for (int slot = 1; slot < coop::players::kMaxPeers; ++slot)
        if (s.IsSlotWorldReady(slot) && coop::prop_snapshot::IsBracketClosed(slot) &&
            !coop::join_window_baseline::IsLateWindowOpen(slot) && s.SlotReliableIdle(slot))
            return true;
    return false;
}

// A client still in the session with its world up. No message in flight counts against it, so a verdict may ask this.
bool GuestStands(coop::net::Session& s) {
    for (int slot = 1; slot < coop::players::kMaxPeers; ++slot)
        if (s.IsSlotWorldReady(slot)) return true;
    return false;
}

// The first thing a settled host's world still lacks; null when it stands.
const char* HostWorldLacks(coop::net::Session& s) {
    if (!s.running()) return "a running session";
    if (!coop::host_world_settle::Settled()) return "the world's settle";
    if (!Me()) return "a local player";
    if (!RET::WatchInstalled()) return "the watch on loadLevel";
    if (WI::CurrentWorldKind() != WI::WorldKind::Gameplay || !In(kMain)) return "the main map";
    return nullptr;
}

// What the trip is judged against, read in the step that asks for it.
void MarkTripAsked() {
    g_cancelledBefore = RET::TravelsCancelled();
    g_linesBefore = RET::ClosedServerLinesSaid();
    g_rowsAfter = HF::NewestSeq();
    g_chatBefore = HF::Read().toChat;
    g_sleepsBefore = ue_wrap::game_thread::TransparentBypassesArmed();
    g_worldBefore = WI::Generation();
}

// Every trigger of the world that loads a level by a name it was placed with, said for the log.
void LogPlacedLevels() {
    for (const wchar_t* const name : {L"trigger_openLevel_C", L"trigger_box_openMapTransition_C", L"subAreaTransition_C"}) {
        void* const cls = OI::ClassByName(name);
        int32_t off = cls ? R::FindPropertyOffset(cls, L"level") : -1;
        if (cls && off < 0) off = R::FindPropertyOffset(cls, L"subArea");
        if (off < 0) {
            UE_LOGI("solo-trip: no %ls stands in the world", name);
            continue;
        }
        OI::ForEachInstance(cls, [](void* ctx, void* o, int32_t) {
            if (!R::IsLive(o) || WI::WorldOf(o) != WI::CurrentWorld()) return;
            const auto at = static_cast<const uint8_t*>(o) + *static_cast<int32_t*>(ctx);
            UE_LOGI("solo-trip: a %ls leads to '%ls'", R::ClassNameOf(o).c_str(),
                    R::ToString(*reinterpret_cast<const R::FName*>(at)).c_str());
        }, &off);
    }
}

// The press asks for a level inside the call, so the seam has seen it when the call returns.
void AskReload(Step next) {
    bool cheats = false;
    if (!ue_wrap::game_mode::CheatsAllowed(cheats)) return;  // not read yet: the next tick asks again
    if (!cheats)
        return Say(RV::Outcome::Invalid, "the game keeps the Sandbox menu's buttons for Sandbox (hasWeapon is off): start "
                                         "a fresh world with new_game_mode=sandbox");
    LogPlacedLevels();
    const unsigned long long seen = RET::TravelsSeen();
    MarkTripAsked();
    if (!PressGoToMainMap()) return Say(RV::Outcome::Invalid, "the Sandbox menu's cheat handler could not be called");
    if (RET::TravelsSeen() == seen) return Say(RV::Outcome::Invalid, "the press asked for no level");
    Go(next);
}

void StartGuestEvent() {
    void* const door = FindDoor(kCaves);
    if (!door) return;  // the next tick asks again
    MarkTripAsked();
    if (!CallLoadLevel(kCaves, door)) return Say(RV::Outcome::Invalid, "lib_C::loadLevel could not be called");
    if (RET::TravelsCancelled() == g_cancelledBefore)
        return Say(RV::Outcome::Fail, "the trip to sl_caves was not refused with a guest seated");
    UE_LOGI("solo-trip: the trip was refused with a guest seated; an event is started");
    if (!StartEvent()) return Say(RV::Outcome::Invalid, "lib_C::setEvent did not resolve or run");
    Go(Step::EventOn);
}

void Ready(coop::net::Session& s, Arm arm) {
    g_lacks = HostWorldLacks(s);
    if (g_lacks) return;
    g_lacks = WithGuest(arm) ? "a seated client or the door" : "the arm's door, class or event state";
    if (arm == Arm::ReloadGuest) {
        if (GuestSeated(s)) AskReload(Step::Told);
        return;
    }
    if (arm == Arm::Guest) {
        if (GuestSeated(s)) StartGuestEvent();
        return;
    }
    if (s.connectedPeerCount() != 0 || s.pendingPeerCount() != 0)
        return Say(RV::Outcome::Invalid, "the host is not alone: the arm runs with no client");
    switch (arm) {
    case Arm::Caves: {
        void* const door = FindDoor(kCaves);
        if (!door || !EventState(ue_wrap::save_capture::EventState::Off)) return;
        if (!ReadSlot()) return Say(RV::Outcome::Invalid, "the hosted slot or its file could not be read");
        if (!ue_wrap::save_to_slot_hook::AddWritten(&OnWorldSaveWritten))
            return Say(RV::Outcome::Invalid, "no room to watch the engine's save writes");
        g_logFrom = LogSize();
        g_watching = true;
        MarkTripAsked();
        UE_LOGI("solo-trip: alone, pressing the sl_caves door's Enter");
        if (!PressDoor(door)) return Say(RV::Outcome::Invalid, "the door's actionName could not be called");
        Go(Step::Stop);
        return;
    }
    case Arm::Puddle: {
        void* cls = OI::ClassByName(L"puddle_C");
        if (!cls) cls = R::FindClass(L"puddle_C");
        ue_wrap::FVector at{};
        if (!cls || !E::TryGetActorLocation(Me(), at)) return;
        at.X += kPuddleAside;
        at.Z += 500.f;
        void* const puddle = E::SpawnActor(cls, at, /*inertPawn=*/true);
        if (!puddle) return Say(RV::Outcome::Invalid, "a puddle_C did not spawn");
        g_puddle = puddle;
        g_puddleIndex = R::InternalIndexOf(puddle);
        MarkTripAsked();
        UE_LOGI("solo-trip: alone, a puddle_C asks for sl_goop");
        if (!CallLoadLevel(kGoop, puddle)) return Say(RV::Outcome::Invalid, "lib_C::loadLevel could not be called");
        Go(Step::Stop);
        return;
    }
    case Arm::Event:
        if (!StartEvent()) return Say(RV::Outcome::Invalid, "lib_C::setEvent did not resolve or run");
        Go(Step::EventOn);
        return;
    case Arm::Visit: {
        const uint32_t trips = LV::Stats().tripsStarted;
        if (!CallLoadLevel(kVisitMap, Me())) return Say(RV::Outcome::Invalid, "lib_C::loadLevel could not be called");
        if (LV::Stats().tripsStarted == trips)
            return Say(RV::Outcome::Fail, "the clip's trip was not taken with the host alone");
        Go(Step::VisitIn);
        return;
    }
    case Arm::Reload: return AskReload(Step::Stop);
    default: return;
    }
}

// ---- the trip -------------------------------------------------------------------------------------------------------
void AwaitStop(coop::net::Session& s, Arm arm) {
    if (RET::TravelsCancelled() > g_cancelledBefore)
        return Say(RV::Outcome::Fail, "the trip was refused with the host alone");
    if (g_stopped) {
        if (_wcsicmp(g_stopWorld.c_str(), kMain) != 0)
            return Say(RV::Outcome::Fail, "the session stopped after the travel, in '%ls'", g_stopWorld.c_str());
        if (arm == Arm::Reload && g_stopGeneration != g_worldBefore)
            return Say(RV::Outcome::Fail, "the session stopped only after the main map was loaded again");
        if (arm == Arm::Puddle && !g_puddleAtStop)
            return Say(RV::Outcome::Fail, "the puddle was ended before the session stopped");
        Go(Step::Arrive);
        return;
    }
    const std::wstring w = World();
    if (s.running() && arm == Arm::Reload && !w.empty() && WI::Generation() != g_worldBefore)
        return Say(RV::Outcome::Fail, "the main map was loaded again with the session still running");
    if (s.running() && !w.empty() && !In(kMain))
        Say(RV::Outcome::Fail, "the world changed to '%ls' with the session still running", w.c_str());
}

void Arrive(Arm arm) {
    const wchar_t* const want = arm == Arm::Puddle ? kGoop : arm == Arm::Reload ? kMain : kCaves;
    if (!In(want) || !Me()) return;
    if (arm == Arm::Reload && (WI::Generation() == g_worldBefore || WI::CurrentWorldKind() != WI::WorldKind::Gameplay ||
                               !E::GetController(Me())))
        return;  // the world before still stands, or the new one has no player at the controls yet
    if (ue_wrap::game_thread::TransparentBypassesArmed() != g_sleepsBefore)
        return Say(RV::Outcome::Fail, "the mod was put to sleep over the trip, as for the menu");
    if (arm == Arm::Puddle)
        return Say(RV::Outcome::Pass, "alone: the session stopped in the main map with the puddle standing, and "
                                      "sl_goop stands");
    if (arm == Arm::Reload) return Go(Step::Line);
    g_fileThere = SlotTime("in the destination");
    if (g_slotWrites == 0 || g_fileThere <= g_fileBefore)
        return Say(RV::Outcome::Fail, "the game's save before the trip did not write the host's slot (writes %u)",
                   g_slotWrites);
    Go(Step::Line);
}

void AwaitLine(coop::net::Session& s, Arm arm) {
    const unsigned said = RET::ClosedServerLinesSaid() - g_linesBefore;
    if (said == 0) return;
    if (said > 1) return Say(RV::Outcome::Fail, "the line about the closed server was said %u times", said);
    const bool row = HF::CountEmitted(RET::ClosedServerLine(), g_rowsAfter) >= 1;
    if (!row && HF::Read().toChat == g_chatBefore) return;  // still waiting for its row
    UE_LOGI("solo-trip: the line was said once in '%ls', %s", World().c_str(),
            row ? "a row of the game's hint feed" : "and a line went to our chat feed");
    if (arm == Arm::Reload)
        return s.running() ? Say(RV::Outcome::Fail, "a session runs after the reload, which nobody started")
                           : Say(RV::Outcome::Pass, "alone: the session stopped in the main map, which stands anew with "
                                                    "a player at its controls, and the line was said once");
    Go(Step::BackDoor);
}

// With a guest seated: the refused press is told and leaves the world and the session; a press that ran shows itself by
// the world it loads.
void AwaitTold(coop::net::Session& s) {
    if (WI::Generation() != g_worldBefore && !World().empty())
        return Say(RV::Outcome::Fail, "the main map was loaded again under a seated guest, the session %s",
                   s.running() ? "still running" : "ended");
    if (RET::TravelsCancelled() == g_cancelledBefore) return;
    if (HF::CountEmitted(RET::ClosedWayLine(), g_rowsAfter) < 1) return;
    if (!s.running() || !GuestStands(s)) return Say(RV::Outcome::Fail, "the refused press cost the session or its guest");
    Say(RV::Outcome::Pass, "with a guest seated: Go to main map was refused and told, the world and the session stand");
}

// Whether the door travels while the game counts an event: its own skipEvent.
bool DoorSkipsEvents(void* door) {
    int32_t off = -1;
    uint8_t mask = 0;
    return R::FindBoolProperty(R::ClassOf(door), L"skipEvent", off, mask) &&
           (static_cast<const uint8_t*>(door)[off] & mask) != 0;
}

void PressDoorBack() {
    void* const door = FindDoor(kMain);
    g_lacks = !door ? "a door that leads to the main map" : !Me() ? "a local player" : "a door the game lets him use";
    if (!door || !Me()) return;
    // The game counts an event whenever the camera is outside the main map's bounds (lib_C::getEvent), as it may be here.
    if (!DoorSkipsEvents(door) && !EventState(ue_wrap::save_capture::EventState::Off)) return;
    if (!PressDoor(door)) return Say(RV::Outcome::Invalid, "the caves' door back could not be pressed");
    Go(Step::Back);
}

void AwaitBack(coop::net::Session& s) {
    if (!In(kMain) || !Me() || WI::CurrentWorldKind() != WI::WorldKind::Gameplay) return;
    g_fileBack = SlotTime("after the way back");
    if (s.running()) return Say(RV::Outcome::Fail, "a session runs after the way back, which nobody started");
    const unsigned said = RET::ClosedServerLinesSaid() - g_linesBefore;
    if (said != 1) return Say(RV::Outcome::Fail, "the line about the closed server was said %u times", said);
    const int errors = ErrorLinesSince(g_logFrom);
    if (errors < 0) return Say(RV::Outcome::Invalid, "the log could not be read back");
    if (errors > 0) return Say(RV::Outcome::Fail, "%d lines at ERROR since the trip was asked", errors);
    Say(RV::Outcome::Pass, "alone: stop in the main map, sl_caves and back; the line once; %u world writes, %u to the "
                           "host's slot, 0 to the mod's; slot file moved there and %s on the way back",
        g_writes, g_slotWrites, g_fileBack > g_fileThere ? "moved again" : "did not move");
}

// ---- the event ------------------------------------------------------------------------------------------------------
void PressMainMenu(coop::net::Session& s, Arm arm, void* menu) {
    // The refused trip's stop and travel, had they been let through, ran while the pause menu opened.
    if (arm == Arm::Guest && (!s.running() || !In(kMain)))
        return Say(RV::Outcome::Fail, "the refused trip still ended the session");
    void* const fn = R::FindFunction(R::ClassOf(menu), P::name::PauseMenuQuitClickFn);
    if (!fn) return Say(RV::Outcome::Invalid, "the Main menu click handler was not found on ui_menu_C");
    const unsigned long long travels = RET::MenuTravelsSeen();
    const unsigned kept = LE::GameAnswersKept();
    const int32_t size = R::FunctionFrameSize(fn);
    std::vector<uint8_t> frame(size > 0 ? static_cast<size_t>(size) : 0, 0u);
    R::CallFunction(menu, fn, frame.empty() ? nullptr : frame.data());
    const bool left = RET::MenuTravelsSeen() > travels;
    if (arm == Arm::Guest)
        return left ? Say(RV::Outcome::Pass, "with a guest seated: the trip was refused and Main menu left in an event")
                    : Say(RV::Outcome::Fail, "with a guest seated, Main menu did not leave in an event");
    if (left) return Say(RV::Outcome::Fail, "alone: the Main menu press left the world during an event");
    if (LE::GameAnswersKept() == kept)
        return Say(RV::Outcome::Invalid, "the press never asked whether an event runs");
    if (!s.running() || !In(kMain)) return Say(RV::Outcome::Fail, "the session or the world did not stand");
    Say(RV::Outcome::Pass, "alone: Main menu asked the game during an event and stayed; the session runs");
}

// ---- the visit ------------------------------------------------------------------------------------------------------
void AwaitVisit() {
    if (!LV::Visiting()) return Say(RV::Outcome::Fail, "the visit ended before the player arrived");
    if (!LV::CurrentLevel() || E::GetCameraLocation().Z >= LV::kVisitFloorZ) return;
    Go(Step::VisitHit);
}

// The hit again until the player is dead: the game takes none while a new world's player is held unhurt (startInvinc).
void HitVisitor() {
    bool ragdoll = false, dead = false;
    if (!LV::Visiting()) return Say(RV::Outcome::Fail, "the visit ended before the player died in it");
    if (!Me() || !E::ReadMainPlayerRagdollState(Me(), ragdoll, dead)) return;
    if (dead) return Go(Step::VisitBack);
    static Clock::time_point s_next{};
    if (Clock::now() < s_next) return;
    s_next = Clock::now() + std::chrono::seconds(1);
    if (!E::InvokeAddPlayerDamage(Me(), 1000.f, /*blood=*/true))
        Say(RV::Outcome::Invalid, "the lethal hit that ends the visit did not run");
}

void AwaitVisitBack(coop::net::Session& s) {
    ue_wrap::FVector at{};
    if (LV::Visiting() || LV::ReturnPending() || !Me() || !E::TryGetActorLocation(Me(), at) ||
        at.Z <= LV::kVisitFloorZ)
        return;
    if (!s.running() || !In(kMain)) return Say(RV::Outcome::Fail, "the session or the main map did not stand");
    Say(RV::Outcome::Pass, "alone: the clip's trip arrived in the visited map and the player came back");
}

}  // namespace

void Tick(coop::net::Session* s) {
    const Arm arm = ArmNow();
    if (arm == Arm::Off || g_step == Step::Done || !s) return;
    g_session = s;
    if (g_step == Step::Ready) {
        if (!s->running() || s->role() != coop::net::Role::Host) return;
        if (g_since == Clock::time_point{}) g_since = Clock::now();
    }
    const auto bound = g_step != Step::Ready ? kStepBound : WithGuest(arm) ? kReadyBound : kReadyAloneBound;
    if (Clock::now() - g_since > bound && (g_step == Step::Ready || g_step == Step::BackDoor))
        return Say(RV::Outcome::Invalid, "no %s within the bound; lacking: %s", StepName(g_step), g_lacks);
    if (Clock::now() - g_since > bound)
        return Say(RV::Outcome::Invalid, "no %s within the bound", StepName(g_step));
    if (g_watching && g_ourWrites != 0)
        return Say(RV::Outcome::Fail, "%u save writes went to a slot of the mod's", g_ourWrites);
    switch (g_step) {
    case Step::Ready:     return Ready(*s, arm);
    case Step::Stop:      return AwaitStop(*s, arm);
    case Step::Arrive:    return Arrive(arm);
    case Step::Line:      return AwaitLine(*s, arm);
    case Step::BackDoor:  return PressDoorBack();
    case Step::Back:      return AwaitBack(*s);
    case Step::EventOn:
        if (!EventState(ue_wrap::save_capture::EventState::On)) return;
        if (!PS::SendEscape()) return Say(RV::Outcome::Invalid, "the Escape event was not found on the local player");
        Go(Step::Menu);
        return;
    case Step::Menu:
        if (!ui::pause_menu_state::IsPauseMenuOpen()) return;
        if (void* const menu = ue_wrap::ui_menu::PauseMenu()) PressMainMenu(*s, arm, menu);
        return;
    case Step::VisitIn:   return AwaitVisit();
    case Step::VisitHit:  return HitVisitor();
    case Step::VisitBack: return AwaitVisitBack(*s);
    case Step::Told:      return AwaitTold(*s);
    case Step::Done:      return;
    }
}

void OnSessionStop() {
    if (g_step != Step::Stop || !g_session || g_session->running()) return;
    g_stopped = true;
    g_stopWorld = World();
    g_stopGeneration = WI::Generation();
    g_puddleAtStop = g_puddle && R::IsLiveByIndex(g_puddle, g_puddleIndex);
    UE_LOGI("solo-trip: the session stopped with '%ls' standing", g_stopWorld.c_str());
}

}  // namespace coop::dev::solo_trip_drill
