// coop/interactables/sat_console_table.cpp -- see coop/interactables/sat_console_table.h.

#include "coop/interactables/sat_console_table.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"

#include <cwctype>

namespace coop::sat_console_table {
namespace {

// The commands that rest on the shared world. The calibration (sd.cal, sd.calall) writes the dishes;
// sv.request writes the slotted floppy's data; sv.eject spawns the disc; sauce.get a gift box on every
// call; the rest read the world's servers, dishes, towers, generators and clock. Read off
// ui_console.enterCommand's switch.
const wchar_t* const kHostCommands[] = {
    L"sv.ping", L"sd.cal", L"sd.calch", L"sd.calall", L"sv.hash", L"tr.check", L"tw.check", L"time",
    L"sv.request", L"sv.eject", L"sv.check", L"cr.check", L"sauce.get", L"sv.upgrades",
    // Under the game rule funnySetting: a door alienated, a dingus, the rufus and thiccfus spawns and
    // their removal, the llama and its soul, the madness at night.
    L"summon_alien", L"alien", L"maxwell", L"argemwell", L"gnarpwell", L"eriewell",
    L"gooseworx.rufus", L"rufus.fuckoff", L"gooseworx.thiccfus", L"llama.saatana", L"madness.combat",
};

// The debug rows that rest on the shared world: the events' list and their scrape, the two deletes,
// the drone sack's respawn, the moon, the reputation, the game rules, and the two flags a lightning
// strike's world effects read, ligh_env (its environment damage) and ligh_exp (its explosion, which
// pushes, burns and damages).
const wchar_t* const kHostDebugRows[] = {
    L"events", L"del.wg", L"del.murderfur", L"scrape", L"moonphase", L"moontype", L"rep", L"rules",
    L"respawn_sack", L"ligh_env", L"ligh_exp",
};

// The commands whose effect or answer is the typist's machine's: its compass, its log and its scrolling, its desk's radar and
// sounds.
const wchar_t* const kOwnCommands[] = {
    L"sv.target", L"scr", L"rd.filter", L"snd.toggle", L"clr", L"pos.target", L"rd.clearTrack",
};

// The debug rows that are the typist's: the meta log and its file, the strike's flash, light and particles on its screen,
// the PC screen on the viewport, the damage notifications.
const wchar_t* const kOwnDebugRows[] = {
    L"metalog_exp", L"metalog_out", L"ligh_flash", L"ligh_light", L"ligh_particle", L"enable_pc_ui", L"dmg_notif",
};

// The commands of kHostCommands that spawn on every call; the others that spawn stop at one live (a dingus,
// the llama's soul, the madness) or need something to spawn from (the ejected disc).
const wchar_t* const kSpawnEveryCall[] = {L"sauce.get", L"gooseworx.rufus", L"gooseworx.thiccfus"};

// The commands that only print, to whoever typed them: a joke, or a switch that does nothing here. They take no argument.
const wchar_t* const kPrintCommands[] = {
    L"amogus", L"among_us", L"amongus", L"argemia", L"bingus", L"c", L"cake", L"execute_duende51", L"floppa", L"god",
    L"impulse", L"noclip", L"sogga", L"sv.cheats", L"vargfren", L"debug help",
};

// The commands of kHostCommands that take a name of the world: a server's (the terminal's findServer), a dish's
// (its findDish).
const wchar_t* const kServerCommands[] = {L"sv.ping", L"sv.check", L"sv.upgrades"};
const wchar_t* const kDishCommands[] = {L"sd.cal"};

bool EqualsNoCase(const std::wstring& a, const wchar_t* b) {
    size_t i = 0;
    for (; i < a.size() && b[i]; ++i)
        if (std::towlower(a[i]) != std::towlower(b[i])) return false;
    return i == a.size() && b[i] == L'\0';
}

template <size_t N>
bool Listed(const std::wstring& word, const wchar_t* const (&list)[N]) {
    for (const wchar_t* w : list)
        if (EqualsNoCase(word, w)) return true;
    return false;
}

// enterCommand: n = the first space. With none the command and the argument are both the whole line;
// with a leading one the command is the whole line and the argument what follows that space; otherwise
// the command is what precedes the space and the argument what follows it.
void Split(const std::wstring& line, std::wstring& command, std::wstring& arg) {
    const size_t space = line.find(L' ');
    command = (space == std::wstring::npos || space == 0) ? line : line.substr(0, space);
    arg = space == std::wstring::npos ? line : line.substr(space + 1);
}

// A command or a debug row the host runs by its name.
bool NamedForHost(const std::wstring& command, const std::wstring& arg) {
    return Listed(command, kHostCommands) || (EqualsNoCase(command, L"debug") && Listed(arg, kHostDebugRows));
}

// [dev] The print drill's red: a line that only prints runs where it was typed, as before.
bool PrintsHere() {
    static const bool s_red = coop::config::ResolveFlag(coop::config_registry::rows::sat_print_off);
    return s_red;
}

}  // namespace

Runs Classify(const std::wstring& line) {
    std::wstring command, arg;
    Split(line, command, arg);
    if (NamedForHost(command, arg)) return Runs::OnHost;
    if (Listed(command, kOwnCommands) || (EqualsNoCase(command, L"debug") && Listed(arg, kOwnDebugRows)))
        return Runs::Here;
    // What is left only prints: `debug help`, a joke's answer, the "err" of a line no command names. Its console prints it.
    return PrintsHere() ? Runs::Here : Runs::OnHost;
}

bool Known(const std::wstring& line) {
    std::wstring command, arg;
    Split(line, command, arg);
    return NamedForHost(command, arg) || Listed(line, kPrintCommands);
}

Takes ArgumentOf(const std::wstring& line, std::wstring& arg) {
    std::wstring command, rest;
    Split(line, command, rest);
    const bool wholeName = line.find(L' ') == std::wstring::npos || Listed(line, kPrintCommands) ||
                           (EqualsNoCase(command, L"debug") && Listed(rest, kHostDebugRows));
    arg = wholeName ? std::wstring() : rest;
    if (Listed(command, kServerCommands)) return Takes::Server;
    return Listed(command, kDishCommands) ? Takes::Dish : Takes::Nothing;
}

bool SpawnsEveryCall(const std::wstring& line) {
    std::wstring command, arg;
    Split(line, command, arg);
    return Listed(command, kSpawnEveryCall);
}

std::wstring CommandOf(const std::wstring& line) {
    std::wstring command, arg;
    Split(line, command, arg);
    return command;
}

bool Conflicts(const std::wstring& line, const std::wstring& running) {
    const std::wstring a = CommandOf(line), b = CommandOf(running);
    const bool aAll = EqualsNoCase(a, L"sd.calall"), bAll = EqualsNoCase(b, L"sd.calall");
    const bool aOne = EqualsNoCase(a, L"sd.cal"), bOne = EqualsNoCase(b, L"sd.cal");
    return (aAll && (bAll || bOne)) || (aOne && bAll);
}

}  // namespace coop::sat_console_table
