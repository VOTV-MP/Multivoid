// coop/player/run_end_quit.cpp -- see coop/player/run_end_quit.h.

#include "coop/player/run_end_quit.h"

#include "coop/comms/chat_feed.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/host_alone.h"
#include "coop/net/session.h"
#include "coop/player/death_revive.h"
#include "coop/player/level_visit.h"
#include "coop/player/run_end_travel.h"
#include "l10n/l10n.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_pawn.h"
#include "ue_wrap/engine/engine_widget.h"
#include "ue_wrap/facts/function_row.h"

#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>

namespace coop::player::run_end_quit {
namespace {

namespace E   = ue_wrap::engine;
namespace R   = ue_wrap::reflection;
namespace RET = coop::player::run_end_travel;
namespace sg  = ue_wrap::script_gate;

UE_FACT_FN(kRowEnd, "run_end_quit", L"lib_C", L"End", Declared);
UE_FACT_FN(kRowWalkerTick, "run_end_quit", L"NewBlueprint5_C", L"ReceiveTick", Declared);
constexpr int kTagEnd = 0x52455145;   // 'REQE'
constexpr int kTagTick = 0x52455154;  // 'REQT'

// What is done after an ending is refused. Each but RemoveGun revives the player first.
enum class After : uint8_t { ReviveSwitchOff, ReviveDestroy, ReviveDestroyPicture, RemoveGun };

// One ending: the class that asks, the bool that says this is a catch and not the game's check of itself, and what is done
// after. The bool is one the script holds true once its own begin play found it in order; while it is false the same class
// closes the game as a check, which goes on. Null: every end of that class is a catch.
struct Ending {
    const wchar_t* cls;
    const wchar_t* catchMark;
    After after;
};
constexpr Ending kEndings[] = {
    {L"trigger_lockerLooker_C", nullptr,     After::ReviveSwitchOff},  // the camera has a clear line into the locker
    {L"prop_unwiseArir_C",      nullptr,     After::ReviveDestroy},    // the unwise Ariral was fed a varg
    {L"NewBlueprint7_C",        L"NewVar_6", After::ReviveDestroy},    // these three walk or fly at the player
    {L"NewBlueprint14_C",       L"NewVar_0", After::ReviveDestroy},
    {L"NewBlueprint18_C",       L"NewVar_0", After::ReviveDestroy},
    {L"prop_physgun_s_C",       nullptr,     After::RemoveGun},        // its begin play, where the mode has no weapons
};

enum class Red : uint8_t { Off, Let, Repeat, All, Gun };
Red TheRed() {
    static const Red r = [] {
        const std::string v = coop::config::ResolveEnum(::coop::config_registry::rows::quit_red);
        return v == "let" ? Red::Let : v == "repeat" ? Red::Repeat : v == "all" ? Red::All
             : v == "gun" ? Red::Gun : Red::Off;
    }();
    return r;
}

std::atomic<coop::net::Session*> g_session{nullptr};
DrillView g_view = nullptr;  // [dev] the drill's eye
// The author whose End was refused: the QuitGame it asks for next belongs to the same ending.
void*      g_ended = nullptr;
R::SlotId  g_endedId{};
// The locker looker as we switched it off. It looks on while its ending waits its 3 s, so a second ending is under way by
// then and asks once more.
void*      g_off = nullptr;
R::SlotId  g_offId{};
// The author last said to end the game, so an End that calls itself is one line.
void*      g_said = nullptr;
R::SlotId  g_saidId{};

// The bool `name` of `obj`, by its class's own property; false when it does not read.
bool ReadBool(void* obj, const wchar_t* name) {
    int32_t off = -1;
    uint8_t mask = 0;
    return R::FindBoolProperty(R::ClassOf(obj), name, off, mask) && off >= 0 &&
           (static_cast<const uint8_t*>(obj)[off] & mask) != 0;
}

const Ending* EndingOf(void* author) {
    if (!author || !R::IsLive(author)) return nullptr;
    void* const cls = R::ClassOf(author);
    for (const Ending& e : kEndings) {
        if (!R::NameEquals(R::NameOf(cls), e.cls)) continue;
        if (e.after == After::RemoveGun && TheRed() == Red::Gun) return nullptr;
        if (!e.catchMark || TheRed() == Red::All) return &e;
        return ReadBool(author, e.catchMark) ? &e : nullptr;
    }
    return nullptr;
}

// A session with someone else in it, and not the player's own quit; `needsRevive`: and a revive to answer with.
bool MayRefuse(void* author, bool needsRevive) {
    coop::net::Session* const s = g_session.load(std::memory_order_acquire);
    if (!s || !s->running() || coop::net::HostAlone(*s)) return false;
    const RET::Judgement v = RET::JudgeMenuTravel(author);
    if (v == RET::Judgement::RunPlayerAsked) return false;
    if (needsRevive && v != RET::Judgement::Cancel) {
        UE_LOGW("run_end_quit: the end by %ls goes on -- the revive is not available", R::ClassNameOf(author).c_str());
        return false;
    }
    return true;
}

void SayGoesOn(void* author, const wchar_t* via) {
    if (!author || !R::IsLive(author) || (g_said == author && R::IsLiveAt(author, g_saidId))) return;
    g_said = author;
    g_saidId = R::SlotOf(author);
    UE_LOGI("run_end_quit: the game is closed by %ls, through %ls -- not refused", R::ClassNameOf(author).c_str(), via);
}

// The locker looker is part of the level: its own trigger, index 0, stops its look and ends its event.
void SwitchOff(void* looker) {
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(looker), L"runTrigger"));
    const bool ok = f.valid() && f.Set<int32_t>(L"Index", 0) && ue_wrap::Call(looker, f);
    g_off = looker;
    g_offId = R::SlotOf(looker);
    UE_LOGI("run_end_quit: the locker looker is switched off (ok=%d)", ok ? 1 : 0);
}

// The walker's own picture of itself is a widget on the viewport, which would stay there past its actor.
void TakeDownPicture(void* walker) {
    static R::InstanceOffset sUi{L"ui"};
    const int32_t off = sUi.Of(walker);
    void* const ui = off >= 0 ? *reinterpret_cast<void**>(static_cast<uint8_t*>(walker) + off) : nullptr;
    if (ui && R::IsLive(ui) && !E::RemoveWidgetFromViewport(ui))
        UE_LOGW("run_end_quit: the walker's picture did not come off the screen");
}

// Once the script that asked has returned: the author is what stands in the way of the player it caught.
void EndAuthor(void* author, After after) {
    if (TheRed() == Red::Repeat) return;
    const R::SlotId id = R::SlotOf(author);
    ue_wrap::game_thread::Post([author, id, after] {
        if (!R::IsLiveAt(author, id)) return;
        if (after == After::ReviveSwitchOff) return SwitchOff(author);
        if (after == After::ReviveDestroyPicture) TakeDownPicture(author);
        const std::wstring cls = R::ClassNameOf(author);
        const bool ok = E::DestroyActor(author);
        UE_LOGI("run_end_quit: the %ls that ended the run is gone (ok=%d)", cls.c_str(), ok ? 1 : 0);
    });
}

// Refused: the player is revived, or for the gun told why, and the author is ended once its script has returned.
void Answer(void* author, const wchar_t* via, After after) {
    g_ended = author;
    g_endedId = R::SlotOf(author);
    const std::wstring cls = R::ClassNameOf(author);
    if (after == After::RemoveGun) {
        UE_LOGW("run_end_quit: REFUSED %ls by %ls -- the game's mode has no weapons; the game stays open and the gun goes",
                via, cls.c_str());
        coop::chat_feed::Push(std::string(l10n::T("The Super Physgun is only allowed in Sandbox mode.")),
                              coop::chat_feed::Keep::Transient);
    } else {
        UE_LOGW("run_end_quit: REFUSED %ls by %ls -- the game is closing itself to end the run and others are in this "
                "session, so it stays open and the player is revived", via, cls.c_str());
        coop::death_revive::NoteRunEndCancelled(author, cls.c_str(), /*authorIsLocalPawn=*/false);
    }
    if (g_view) g_view(author, /*refused=*/true);
    EndAuthor(author, after);
}

sg::Verdict OnEndPre(const sg::Call& c) {
    if (coop::level_visit::JudgeEnd(c)) return sg::Verdict::Cancel;  // a visited map's end is the visit's own
    static R::ParamOffset sCtx(L"__WorldContext");
    const int32_t at = c.function ? sCtx.Of(c.function) : -1;
    void* author = nullptr;
    if (at >= 0 && c.locals) std::memcpy(&author, c.locals + at, sizeof(author));
    return Refuse(author, L"lib_C::End") ? sg::Verdict::Cancel : sg::Verdict::Run;
}

// Of the two classes with the short name NewBlueprint5_C only the walker, with NewVar_5, clears the screen. Asked once per
// class object.
bool IsScreenWalker(void* cls) {
    static void* s_yes = nullptr;
    static void* s_no = nullptr;
    static R::SlotId s_yesId{}, s_noId{};
    if (cls == s_yes && R::IsLiveAt(cls, s_yesId)) return true;
    if (cls == s_no && R::IsLiveAt(cls, s_noId)) return false;
    const bool yes = R::FindPropertyOffset(cls, L"NewVar_5") >= 0;
    (yes ? s_yes : s_no) = cls;
    (yes ? s_yesId : s_noId) = R::SlotOf(cls);
    return yes;
}

// The walker's movement, from its own script. Each tick adds 0.016667 to NewVar_1; once that passes NewVar_4 it steps
// towards the camera less 155 cm in Z, both steps measured along the straight line: X and Y move at 500 cm/s for
// 0.111113 s, Z at 10000 cm/s for 0.016667 s. Then, while NewVar_0 is false and it is within 25 cm of that point on each
// axis, it clears the screen. The 1 cm over the script's 25 keeps a rounding difference from letting such a step run.
constexpr float kTickSeconds = 0.016667f;
constexpr float kBelowCameraCm = 155.f;
constexpr float kStepXYCm = 500.f * 0.111113f;
constexpr float kStepZCm = 10000.f * 0.016667f;
constexpr float kCatchCm = 25.f + 1.f;

// True when the tick about to run is the step that clears the screen. The locations are read on a stepping tick alone.
bool StepCatches(void* walker) {
    static R::InstanceOffset sScreen{L"NewVar_5"}, sClock{L"NewVar_1"}, sPeriod{L"NewVar_4"};
    static R::BoolOffset sCaught{L"NewVar_0"};
    const int32_t screen = sScreen.Of(walker), clock = sClock.Of(walker), period = sPeriod.Of(walker);
    int32_t caughtAt = -1;
    uint8_t caughtMask = 0;
    if (screen < 0 || clock < 0 || period < 0 || !sCaught.Of(walker, caughtAt, caughtMask)) return false;
    const uint8_t* const base = static_cast<const uint8_t*>(walker);
    // A null NewVar_5 is the script's own check to answer.
    if (!*reinterpret_cast<void* const*>(base + screen) || (base[caughtAt] & caughtMask) != 0) return false;
    float since = 0.f, every = 0.f;
    std::memcpy(&since, base + clock, sizeof(since));
    std::memcpy(&every, base + period, sizeof(every));
    if (!(since + kTickSeconds > every)) return false;
    ue_wrap::FVector camera{}, at{};
    ue_wrap::FRotator look{};
    if (!E::TryGetCameraActorPose(camera, look) || !E::TryGetActorLocation(walker, at)) return false;
    const float dx = camera.X - at.X, dy = camera.Y - at.Y, dz = camera.Z - kBelowCameraCm - at.Z;
    const float far = std::sqrt(dx * dx + dy * dy + dz * dz);
    const float leftXY = far > kStepXYCm ? 1.f - kStepXYCm / far : 0.f;  // what of the way remains after the step
    const float leftZ = far > kStepZCm ? 1.f - kStepZCm / far : 0.f;
    return std::fabs(dx) * leftXY <= kCatchCm && std::fabs(dy) * leftXY <= kCatchCm && std::fabs(dz) * leftZ <= kCatchCm;
}

sg::Verdict OnWalkerTickPre(const sg::Call& c) {
    void* const walker = c.object;
    if (!walker || TheRed() == Red::Let || !IsScreenWalker(R::ClassOf(walker))) return sg::Verdict::Run;
    // Answered once: its ticks stay off until the posted destroy.
    if (g_ended == walker && R::IsLiveAt(walker, g_endedId) && TheRed() != Red::Repeat) return sg::Verdict::Cancel;
    if (!StepCatches(walker) || !MayRefuse(walker, /*needsRevive=*/true)) return sg::Verdict::Run;
    Answer(walker, L"ReceiveTick", After::ReviveDestroyPicture);
    return sg::Verdict::Cancel;
}

}  // namespace

bool Refuse(void* author, const wchar_t* via) {
    const Ending* const e = TheRed() == Red::Let ? nullptr : EndingOf(author);
    if (e) {
        if (g_ended == author && R::IsLiveAt(author, g_endedId)) {
            g_ended = nullptr;
            return true;
        }
        if (g_off == author && R::IsLiveAt(author, g_offId) && !ReadBool(author, L"run")) {
            UE_LOGI("run_end_quit: refused %ls by the locker looker, already switched off -- the rest of an answered "
                    "ending", via);
            return true;
        }
        if (MayRefuse(author, e->after != After::RemoveGun)) {
            Answer(author, via, e->after);
            return true;
        }
    }
    SayGoesOn(author, via);
    return g_view && author && g_view(author, /*refused=*/false);
}

void Install(coop::net::Session* session) {
    g_session.store(session, std::memory_order_release);
    static bool s_tried = false;
    if (s_tried) return;
    s_tried = true;
    coop::level_visit::SetQuitJudge(&Refuse);
    const bool end = sg::WatchName(kRowEnd, kTagEnd, &OnEndPre, nullptr);
    const bool tick = sg::WatchName(kRowWalkerTick, kTagTick, &OnWalkerTickPre, nullptr);
    if (end && tick)
        UE_LOGI("run_end_quit: lib_C::End and the walker's tick are watched -- a creature that closes the game to end the "
                "run is answered in a session with others");
    else
        UE_LOGE("run_end_quit: a watch was refused (End=%d walker=%d) -- such an ending closes the game", end ? 1 : 0,
                tick ? 1 : 0);
}

void SetDrillView(DrillView view) { g_view = view; }

}  // namespace coop::player::run_end_quit
