// coop/player/run_end_quit.cpp -- see coop/player/run_end_quit.h.

#include "coop/player/run_end_quit.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/player/death_revive.h"
#include "coop/player/run_end_travel.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine_pawn.h"
#include "ue_wrap/facts/function_row.h"

#include <cstdint>
#include <cstring>
#include <string>

namespace coop::player::run_end_quit {
namespace {

namespace R   = ue_wrap::reflection;
namespace RET = coop::player::run_end_travel;
namespace sg  = ue_wrap::script_gate;

UE_FACT_FN(kRowEnd, "run_end_quit", L"lib_C", L"End", Declared);
constexpr int kTagEnd = 0x52455145;  // 'REQE'

// One ending: the class that asks, and the bool its script holds true once its own begin play found it in order. While that
// is false the same class closes the game as a check, which goes on. Null: the class makes no such check.
struct Ending {
    const wchar_t* cls;
    const wchar_t* inOrder;
};
constexpr Ending kEndings[] = {
    {L"trigger_lockerLooker_C", nullptr},        // the camera has a clear line to the thing in the locker
    {L"prop_unwiseArir_C",      nullptr},        // the unwise Ariral was fed a varg
    {L"NewBlueprint5_C",        L"NewVar_3"},    // these four walk or fly at the player and reach the camera or the body
    {L"NewBlueprint7_C",        L"NewVar_6"},
    {L"NewBlueprint14_C",       L"NewVar_0"},
    {L"NewBlueprint18_C",       L"NewVar_0"},
};

enum class Red : uint8_t { Off, Let, Repeat, All };
Red TheRed() {
    static const Red r = [] {
        const std::string v = coop::config::ResolveEnum(::coop::config_registry::rows::quit_red);
        return v == "let" ? Red::Let : v == "repeat" ? Red::Repeat : v == "all" ? Red::All : Red::Off;
    }();
    return r;
}

unsigned long long g_refused = 0;
// The author whose End was refused: the QuitGame it asks for next belongs to the same ending.
void*      g_ended = nullptr;
R::SlotId  g_endedId{};
// The locker looker as we switched it off. It looks on while its ending waits its 3 s, so a second ending is under way by
// then and asks once more.
void*      g_off = nullptr;
R::SlotId  g_offId{};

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
        if (!e.inOrder || TheRed() == Red::All) return &e;
        return ReadBool(author, e.inOrder) ? &e : nullptr;
    }
    return nullptr;
}

// The locker looker is part of the level: its own trigger, index 0, stops its look and ends its event.
void SwitchOff(void* looker) {
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(looker), L"runTrigger"));
    const bool ok = f.valid() && f.Set<int32_t>(L"Index", 0) && ue_wrap::Call(looker, f);
    g_off = looker;
    g_offId = R::SlotOf(looker);
    UE_LOGI("run_end_quit: the locker looker is switched off (ok=%d)", ok ? 1 : 0);
}

// Once the script that asked has returned: the author is what stands in the way of the player it caught.
void EndAuthor(void* author) {
    if (TheRed() == Red::Repeat) return;
    const R::SlotId id = R::SlotOf(author);
    ue_wrap::game_thread::Post([author, id] {
        if (!R::IsLiveAt(author, id)) return;
        if (R::NameEquals(R::NameOf(R::ClassOf(author)), L"trigger_lockerLooker_C")) return SwitchOff(author);
        const std::wstring cls = R::ClassNameOf(author);
        const bool ok = ue_wrap::engine::DestroyActor(author);
        UE_LOGI("run_end_quit: the %ls that ended the run is gone (ok=%d)", cls.c_str(), ok ? 1 : 0);
    });
}

sg::Verdict OnEndPre(const sg::Call& c) {
    static R::ParamOffset sCtx(L"__WorldContext");
    const int32_t at = c.function ? sCtx.Of(c.function) : -1;
    void* author = nullptr;
    if (at >= 0 && c.locals) std::memcpy(&author, c.locals + at, sizeof(author));
    return Refuse(author, L"lib_C::End") ? sg::Verdict::Cancel : sg::Verdict::Run;
}

}  // namespace

bool Refuse(void* author, const wchar_t* via) {
    if (TheRed() == Red::Let || !EndingOf(author)) return false;
    if (g_ended == author && R::IsLiveAt(author, g_endedId)) {
        g_ended = nullptr;
        return true;
    }
    if (g_off == author && R::IsLiveAt(author, g_offId) && !ReadBool(author, L"run")) {
        UE_LOGI("run_end_quit: refused %ls by the locker looker, already switched off -- the rest of an answered ending", via);
        return true;
    }
    const RET::Judgement v = RET::JudgeMenuTravel(author);
    if (v != RET::Judgement::Cancel) {
        if (v == RET::Judgement::RunNoRevive)
            UE_LOGW("run_end_quit: %ls by %ls goes on -- the revive is not available", via, R::ClassNameOf(author).c_str());
        return false;
    }
    ++g_refused;
    g_ended = author;
    g_endedId = R::SlotOf(author);
    const std::wstring cls = R::ClassNameOf(author);
    UE_LOGW("run_end_quit: REFUSED %ls by %ls -- the game is closing itself to end the run and this is a co-op session, so it "
            "stays open and the player is revived", via, cls.c_str());
    coop::death_revive::NoteRunEndCancelled(author, cls.c_str(), /*authorIsLocalPawn=*/false);
    EndAuthor(author);
    return true;
}

void Install() {
    static bool s_tried = false;
    if (s_tried) return;
    s_tried = true;
    if (sg::WatchName(kRowEnd, kTagEnd, &OnEndPre, nullptr))
        UE_LOGI("run_end_quit: lib_C::End is watched -- a creature that closes the game to end the run is refused in a session");
    else
        UE_LOGE("run_end_quit: the watch on lib_C::End was refused -- such an ending closes the game");
}

unsigned long long EndingsRefused() { return g_refused; }

}  // namespace coop::player::run_end_quit
