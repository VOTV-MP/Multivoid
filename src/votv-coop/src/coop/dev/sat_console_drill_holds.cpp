// coop/dev/sat_console_drill_holds.cpp -- see coop/dev/sat_console_drill_holds.h.

#include "coop/dev/sat_console_drill_holds.h"

#include "coop/interactables/claim_classes.h"
#include "coop/interactables/device_occupancy.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"  // HasAnnouncedWorldReady

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/desk/device_screen.h"
#include "ue_wrap/desk/sat_console.h"

#include <windows.h>

#include <algorithm>
#include <cstdint>
#include <string>

namespace coop::dev::sat_console_drill {

bool DrillPanels(void*& hostPanel, void*& clientPanel) {
    void* panels[16];
    const size_t n = ue_wrap::sat_console::Panels(panels, 16);
    if (n < 2) return false;
    std::sort(panels, panels + n, [](void* a, void* b) {
        return ue_wrap::sat_console::PanelName(a) < ue_wrap::sat_console::PanelName(b);
    });
    hostPanel = panels[0];
    clientPanel = panels[1];
    return true;
}

namespace {
constexpr uint64_t kEnterFrames = 3;   // the panel's own DelayFrames between entering the interface and the terminal's Enter
uint64_t g_enterAt = 0;                // the tick at which the terminal's Enter is called, as the panel's chain does
}  // namespace

bool EnterConsole(void* panel) {
    void* const player = coop::players::Registry::Get().Local();
    void* const term = ue_wrap::sat_console::LocalTerminal();
    if (!player || !term || !ue_wrap::sat_console::WriteUsed(term, panel) ||
        !ue_wrap::device_screen::EnterInterface(player, term))
        return false;
    g_enterAt = coop::net_pump::TickSerial() + kEnterFrames;
    return true;
}

void TickEnterTail() {
    if (!g_enterAt || coop::net_pump::TickSerial() < g_enterAt) return;
    g_enterAt = 0;
    if (void* const term = ue_wrap::sat_console::LocalTerminal()) ue_wrap::sat_console::CallEnter(term);
}

bool HoldsConsole(void* panel, uint8_t slot) {
    const std::wstring key = coop::device_occupancy::SatClaimKey(panel);
    return !key.empty() && coop::device_occupancy::HolderOf(key.c_str()) == slot;
}

void ResetEnterTail() { g_enterAt = 0; }

namespace holds {
namespace {

namespace SC = ue_wrap::sat_console;
namespace DS = ue_wrap::device_screen;
namespace DO = coop::device_occupancy;

constexpr uint64_t kCheckEveryMs = 250;
constexpr uint8_t  kHostSlot = 0;
constexpr uint8_t  kClientSlot = 1;
constexpr uint8_t  kFree = 0xFF;

// HOST: Arm, Enter (waiting for its own claim), Hold (watching it). CLIENT: Arm (waiting for the host's claim), Both
// (its own entered), Leave (its console let go), Refuse (the host's console entered), Done.
enum class Step : uint8_t { Arm, Enter, Hold, Both, Leave, Refuse, Done };
Step         g_step = Step::Arm;
int          g_session = 1;
uint64_t     g_nextCheckMs = 0;
std::wstring g_hostKey, g_clientKey;   // the claim key of the host's console and of the client's
void*        g_hostPanel = nullptr;
void*        g_clientPanel = nullptr;
bool         g_left = false;           // CLIENT, Leave: the exit was made
bool         g_bothSaid = false;       // HOST, Hold: the second console's hold was said

void Fail(const char* why) {
    UE_LOGW("[SAT-DRILL] FAIL in session %d (holds): %s", g_session, why);
    g_step = Step::Done;
}

void Abandon(const char* why) {
    UE_LOGW("[SAT-DRILL] ABANDONED in session %d (holds): %s", g_session, why);
    g_step = Step::Done;
}

bool Due() {
    const uint64_t now = ::GetTickCount64();
    if (now < g_nextCheckMs) return false;
    g_nextCheckMs = now + kCheckEveryMs;
    return true;
}

uint8_t HolderOf(const std::wstring& key) { return DO::HolderOf(key.c_str()); }

// Whether this peer can act: its player, the desk's terminal, and the two consoles with their claim keys.
bool Ready(void*& player, void*& term) {
    player = coop::players::Registry::Get().Local();
    term = SC::LocalTerminal();
    if (!player || !term || !ue_wrap::reflection::IsLive(player)) return false;
    if (g_hostKey.empty()) {
        if (!DrillPanels(g_hostPanel, g_clientPanel)) return false;
        g_hostKey = DO::SatClaimKey(g_hostPanel);
        g_clientKey = DO::SatClaimKey(g_clientPanel);
        if (g_hostKey.empty() || g_clientKey.empty()) {
            g_hostKey.clear();
            return false;
        }
    }
    return true;
}

void HostTick(coop::net::Session* s) {
    void* player = nullptr;
    void* term = nullptr;
    if (g_step == Step::Arm) {
        if (!s->IsSlotWorldReady(kClientSlot) || !Ready(player, term)) return;
        if (!EnterConsole(g_hostPanel)) {
            Abandon("the host could not enter its console");
            return;
        }
        UE_LOGI("[SAT-DRILL] host: entered console '%ls'", SC::PanelName(g_hostPanel).c_str());
        g_step = Step::Enter;
        return;
    }
    if (!Due()) return;
    if (g_step == Step::Enter) {
        if (HolderOf(g_hostKey) == kHostSlot) g_step = Step::Hold;
        return;
    }
    if (g_step != Step::Hold) return;
    // The host's hold stays the host's for the whole run: the client's entries are judged at the host's table.
    if (HolderOf(g_hostKey) != kHostSlot) {
        Fail("the host's hold of its console was lost to another player's entry");
        return;
    }
    if (!g_bothSaid && HolderOf(g_clientKey) == kClientSlot) {
        g_bothSaid = true;
        UE_LOGI("[SAT-DRILL] host: both consoles are held -- this host at '%ls', the client at '%ls'",
                SC::PanelName(g_hostPanel).c_str(), SC::PanelName(g_clientPanel).c_str());
    }
}

void ClientTick() {
    if (g_step == Step::Done || coop::players::Registry::Get().LocalPeerId() != kClientSlot) return;
    if (!Due()) return;
    if (g_step == Step::Arm && (!coop::net_pump::HasAnnouncedWorldReady() ||
                                coop::join_progress::CurrentPhase() != coop::join_progress::Phase::Idle))
        return;
    void* player = nullptr;
    void* term = nullptr;
    if (!Ready(player, term)) return;
    const bool in = DS::ReadActiveInterface(player) != nullptr;
    switch (g_step) {
    case Step::Arm:
        // The host's claim is the event that says the second console is the one to take.
        if (HolderOf(g_hostKey) != kHostSlot) return;
        if (!EnterConsole(g_clientPanel)) {
            Abandon("this client could not enter its console");
            return;
        }
        UE_LOGI("[SAT-DRILL] client: the host holds '%ls'; entered console '%ls'", SC::PanelName(g_hostPanel).c_str(),
                SC::PanelName(g_clientPanel).c_str());
        g_step = Step::Both;
        return;
    case Step::Both:
        if (HolderOf(g_clientKey) == kClientSlot && HolderOf(g_hostKey) == kHostSlot) {
            UE_LOGI("[SAT-DRILL] client: both consoles are held at once -- the host at '%ls', this client at '%ls'",
                    SC::PanelName(g_hostPanel).c_str(), SC::PanelName(g_clientPanel).c_str());
            g_step = Step::Leave;
            return;
        }
        if (!in) Fail("the second console was refused: this client was put out of it while the host held the first");
        return;
    case Step::Leave:
        // The claim is released at the interface's falling edge, which the occupancy poll reads: a second entry with the
        // terminal still the active interface would be no new edge.
        if (!g_left) {
            g_left = true;
            DS::ForceExitInterface(player);
            return;
        }
        if (in || HolderOf(g_clientKey) != kFree) return;
        if (!EnterConsole(g_hostPanel)) {
            Abandon("this client could not enter the host's console");
            return;
        }
        if (DS::ReadActiveInterface(player) == nullptr) {
            Abandon("the entry into the host's console did not take");
            return;
        }
        UE_LOGI("[SAT-DRILL] client: left its console; entered the host's '%ls'", SC::PanelName(g_hostPanel).c_str());
        g_step = Step::Refuse;
        return;
    case Step::Refuse:
        if (HolderOf(g_hostKey) != kHostSlot) {
            Fail("this client's entry into the host's console took or freed the host's hold");
            return;
        }
        if (in) return;   // the refusal puts it out once the panel's own enter has run
        UE_LOGI("[SAT-DRILL] client DONE in session %d (holds): two consoles held at once (the host at '%ls', this client "
                "at '%ls'); this client's entry into the host's console was refused, the host's hold kept -- PASS",
                g_session, SC::PanelName(g_hostPanel).c_str(), SC::PanelName(g_clientPanel).c_str());
        g_step = Step::Done;
        return;
    default:
        return;
    }
}

}  // namespace

void Tick(coop::net::Session* s) {
    if (!s || g_step == Step::Done) return;
    // The red arm (sat_console_one_key) makes every console claim the one key "sat", which is no device class; the
    // drill gives it one, so the host grants it as before.
    static bool classRegistered = false;
    if (!classRegistered) {
        classRegistered = true;
        coop::claim_classes::Register({L"sat", coop::claim_classes::Match::Exact, 0, 0,
                                       coop::claim_classes::kDefaultEndBoundSec, 0});
    }
    if (s->role() == coop::net::Role::Host) HostTick(s);
    else ClientTick();
}

void OnDisconnect() {
    ++g_session;
    g_step = Step::Arm;
    g_nextCheckMs = 0;
    g_hostKey.clear();
    g_clientKey.clear();
    g_hostPanel = g_clientPanel = nullptr;
    g_left = false;
    g_bothSaid = false;
    ResetEnterTail();
}

}  // namespace holds
}  // namespace coop::dev::sat_console_drill
