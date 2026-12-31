// coop/dev/console_drill_alert.cpp -- the `alert` part of console_drill: a broken server's alert stands once on every
// player's terminal, and the desk's Server Alert rings on every console.
//
// Slot 1 enters the ROOT console; slot 2 does not. The host fits the Server Alert module and breaks one server by the
// server breaker's own path. Its word "broken" leaves once the ROOT console's lines went to both guests: the alert's
// blob, the alarm's cue, those lines and this word share one ordered lane, so a guest answers when the word is in. The
// panel's line names no server (the box calls Server Alert with none), so it is counted by its own words.

#include "coop/dev/sat_console_drill_holds.h"  // EnterConsole, HoldsConsole
#include "coop/interactables/sat_console_sync.h"
#include "coop/interactables/server_farm.h"
#include "coop/interactables/serverbox_sync.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "console_drill_detail.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/desk/console_desk.h"
#include "ue_wrap/desk/device_screen.h"
#include "ue_wrap/desk/phys_mods.h"
#include "ue_wrap/desk/sat_console.h"
#include "ue_wrap/devices/serverbox.h"
#include "ue_wrap/engine/engine.h"

#include <cstdint>
#include <string>
#include <vector>

namespace coop::dev::console_drill::detail::alert {
namespace {

namespace CD = coop::dev::sat_console_drill;
namespace E  = ue_wrap::engine;
namespace PM = ue_wrap::phys_mods;
namespace R  = ue_wrap::reflection;
namespace SB = ue_wrap::serverbox;
namespace SC = ue_wrap::sat_console;
namespace SS = coop::serverbox_sync;

constexpr uint8_t kAlertModule = 1;   // the desk's Server Alert module byte
constexpr const wchar_t* kLine = L"requires maintenance";
constexpr uint64_t kGuests = 2;

int g_step = 0;             // HOST
int g_lines = 0;            // the alert's lines on this terminal before the break
uint32_t g_rang = 0;        // the alarm's rings here before the break
uint64_t g_returned = 0;    // HOST: the console lines told to guests before the break

// How often the alert's line stands on this machine's terminal; -1 when the terminal does not read.
int Lines() {
    std::wstring log;
    void* const term = SC::LocalTerminal();
    if (!term || !SC::ReadLog(term, log)) return -1;
    int lines = 0;
    for (size_t at = log.find(kLine); at != std::wstring::npos; at = log.find(kLine, at + 1)) ++lines;
    return lines;
}

void SetBool(void* o, const wchar_t* name, bool on) {
    int32_t off = -1;
    uint8_t mask = 0;
    if (!o || !R::FindBoolProperty(R::ClassOf(o), name, off, mask) || off < 0) return;
    uint8_t& b = static_cast<uint8_t*>(o)[off];
    b = on ? static_cast<uint8_t>(b | mask) : static_cast<uint8_t>(b & ~mask);
}

// HOST: the Server Alert module into a free desk slot by the desk's own plugInModule, cold swap held off for the plug as
// the physmods drill does, and the console on, as a powered desk's.
bool PlugAlert(void* desk, void* me) {
    uint8_t mods[PM::kSlots] = {};
    if (!PM::ReadArray(mods)) return false;
    int slot = -1;
    for (int i = 0; i < PM::kSlots; ++i) {
        if (mods[i] == kAlertModule) slot = -2;
        if (slot == -1 && mods[i] == 0) slot = i;
    }
    if (slot >= 0) {
        void* const cls = PM::ClassForByte(kAlertModule);
        ue_wrap::FVector at{};
        E::TryGetActorLocation(me, at);
        void* const module = cls ? E::SpawnActor(cls, ue_wrap::FVector{at.X, at.Y, at.Z + 50.f}) : nullptr;
        int32_t co = -1;
        uint8_t cm = 0;
        const bool haveCold = R::FindBoolProperty(R::ClassOf(desk), L"coldswapEnabled", co, cm) && co >= 0;
        const bool wasCold = haveCold && (static_cast<uint8_t*>(desk)[co] & cm);
        if (wasCold) static_cast<uint8_t*>(desk)[co] &= static_cast<uint8_t>(~cm);
        const bool plugged = module && PM::IsModuleAllowed(kAlertModule) && PM::CallPlugInModule(desk, module, slot, me);
        if (wasCold) static_cast<uint8_t*>(desk)[co] |= cm;
        if (!plugged) return false;
    } else if (slot == -1) {
        return false;   // the desk is full and holds no Server Alert module
    }
    SetBool(desk, L"active_console", true);
    return true;
}

// HOST: the first whole server broken by the server breaker's own path, break_type(its type), which calls the console's
// Server Alert. A box that resists it stays whole and the next is tried.
bool BreakOne() {
    std::vector<coop::server_farm::Box> boxes;
    coop::server_farm::Read(boxes);
    for (const coop::server_farm::Box& box : boxes) {
        void* const b = box.box;
        if (!b || SB::ReadIsBroken(b)) continue;
        const int32_t to = R::FindPropertyOffset(R::ClassOf(b), L"type");
        ue_wrap::ParamFrame f(to >= 0 ? R::FindDispatchFunctionCached(R::ClassOf(b), L"break_type") : nullptr);
        if (f.valid() && f.Set<int32_t>(L"type", *reinterpret_cast<int32_t*>(static_cast<char*>(b) + to)) &&
            ue_wrap::Call(b, f) && SB::ReadIsBroken(b))
            return true;
    }
    return false;
}

// HOST: the alarm's sound, its length and its looping bit, said at the ring: a sound that does not loop plays out by
// itself (the lane carries only the start).
void SayAlarmSound() {
    void* const sat = SC::RootPanel();
    const int32_t co = sat ? R::FindPropertyOffset(R::ClassOf(sat), L"serverDown") : -1;
    void* const comp = co >= 0 ? *reinterpret_cast<void**>(static_cast<char*>(sat) + co) : nullptr;
    const int32_t so = comp ? R::FindPropertyOffset(R::ClassOf(comp), L"Sound") : -1;
    void* const snd = so >= 0 ? *reinterpret_cast<void**>(static_cast<char*>(comp) + so) : nullptr;
    const int32_t dO = snd ? R::FindPropertyOffset(R::ClassOf(snd), L"Duration") : -1;
    const float dur = dO >= 0 ? *reinterpret_cast<const float*>(static_cast<const char*>(snd) + dO) : -1.f;
    int32_t lo = -1;
    uint8_t lm = 0;
    const int loops = snd && R::FindBoolProperty(R::ClassOf(snd), L"bLooping", lo, lm) && lo >= 0
                          ? ((static_cast<const uint8_t*>(snd)[lo] & lm) ? 1 : 0) : -1;
    UE_LOGI("[CONSOLE-DRILL] the alarm's sound %ls (%ls), Duration %.2f s, looping %d",
            snd ? R::ToString(R::NameOf(snd)).c_str() : L"(none)",
            snd ? R::ToString(R::NameOf(R::ClassOf(snd))).c_str() : L"-", dur, loops);
}

// HOST: the module fitted and one server broken, with the counts read just before.
void Break() {
    void* const me = coop::players::Registry::Get().Local();
    void* const desk = ue_wrap::console_desk::EnsureResolved() ? ue_wrap::console_desk::Instance() : nullptr;
    if (!me || !desk || !PM::EnsureResolved() || !SB::EnsureResolved() || !SB::EnsureBreakResolved()) return;
    if (!PlugAlert(desk, me)) return Invalid("the host could not plug the Server Alert module into its desk");
    g_lines = Lines();
    if (g_lines < 0) return Invalid("the host's terminal log did not read");
    g_rang = SS::LaneCounts().alertsRangHere;
    g_returned = coop::sat_console_sync::LaneCounts().linesReturned;
    if (!BreakOne()) return Invalid("the host found no whole server to break");
    // The break ran the console's Server Alert inside it, so its alarm has rung here or never will.
    if (SS::LaneCounts().alertsRangHere == g_rang) return Invalid("the host broke a server and its own alarm did not ring");
    SayAlarmSound();
    Enter("the ROOT console's lines on their way to the guests");
    g_step = 3;
}

// HOST: both guests' two answers.
void JudgeGuests() {
    if (!Have(Word::AlertLine, 1) || !Have(Word::AlertLine, 2) || !Have(Word::AlertSiren, 1) || !Have(Word::AlertSiren, 2))
        return;
    if (SS::LaneCounts().alertsRangHere - g_rang > 1) return Invalid("a second server broke during the part");
    uint32_t v = 0;
    for (uint8_t slot = 1; slot <= 2; ++slot) {
        Take(Word::AlertLine, slot, v);
        if (!Judge(Check::AlertLine, v == 1, "slot %u's terminal holds the server alert %u time(s)", slot, v)) return;
    }
    if (!Close(Check::AlertLine)) return;
    for (uint8_t slot = 1; slot <= 2; ++slot) {
        Take(Word::AlertSiren, slot, v);
        if (!Judge(Check::Siren, v != 0, "slot %u's console %s at the host's server alarm", slot,
                   v ? "rang" : "did not ring"))
            return;
    }
    if (!Close(Check::Siren)) return;
    NextPart();
}

}  // namespace

void Host(coop::net::Session& s) {
    switch (g_step) {
    case 0:
        Say(s, Word::AlertBegin);
        Enter("the guests' words that they are ready, slot 1 at the ROOT console");
        g_step = 1;
        break;
    case 1: {
        void* const root = SC::RootPanel();
        if (!root || !Have(Word::AlertReady, 1) || !Have(Word::AlertReady, 2) || !CD::HoldsConsole(root, 1)) return;
        Enter("the host's desk, modules and servers to resolve");
        g_step = 2;
        break;
    }
    case 2: Break(); break;
    case 3: {
        // Each guest is told the ROOT console's lines; the host's word goes behind them.
        if (coop::sat_console_sync::LaneCounts().linesReturned < g_returned + kGuests) return;
        Say(s, Word::AlertBroken);
        const int own = Lines() - g_lines;
        if (!Judge(Check::AlertLine, own == 1, "the host's terminal holds the server alert %d time(s)", own)) return;
        Enter("each guest's two answers");
        g_step = 4;
        break;
    }
    case 4: JudgeGuests(); break;
    }
}

bool Guest(coop::net::Session& s, Word word, uint32_t, int& step) {
    void* const me = coop::players::Registry::Get().Local();
    if (!me || !SC::LocalTerminal()) return false;
    const bool atRoot = coop::players::Registry::Get().LocalPeerId() == 1;
    if (word == Word::AlertBegin) {
        if (atRoot) {
            void* const root = SC::RootPanel();
            if (!root) return false;
            if (step == 0) {
                if (!CD::EnterConsole(root)) {
                    Stuck(s, "it could not enter the ROOT console");
                    return false;
                }
                step = 1;
            }
            if (!CD::HoldsConsole(root, 1)) return false;
        }
        g_lines = Lines();
        if (g_lines < 0) {
            Stuck(s, "its terminal log did not read");
            return false;
        }
        g_rang = SS::LaneCounts().alertsRung;
        Say(s, Word::AlertReady);
        return true;
    }
    const int now = Lines();
    Say(s, Word::AlertLine, now > g_lines ? static_cast<uint32_t>(now - g_lines) : 0u);
    Say(s, Word::AlertSiren, SS::LaneCounts().alertsRung > g_rang ? 1u : 0u);
    if (atRoot) ue_wrap::device_screen::ForceExitInterface(me);
    return true;
}

void Reset() {
    g_step = 0;
    g_lines = 0;
    g_rang = 0;
    g_returned = 0;
}

}  // namespace coop::dev::console_drill::detail::alert
