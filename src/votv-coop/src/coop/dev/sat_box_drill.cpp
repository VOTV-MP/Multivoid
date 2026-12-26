// coop/dev/sat_box_drill.cpp -- see coop/dev/sat_box_drill.h. Each step ends on a state this peer reads or a word the other
// said; the bound only says INVALID.

#include "coop/dev/sat_box_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_chat.h"
#include "coop/dev/sat_console_drill_holds.h"  // DrillPanels: the two consoles every drill picks
#include "coop/interactables/sat_console_box.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"
#include "coop/session/teleport_client.h"
#include "coop/text/utf8_codec.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/desk/sat_console.h"
#include "ue_wrap/engine/engine.h"

#include <chrono>
#include <cstdint>
#include <string>

namespace coop::dev::sat_box_drill {
namespace {

namespace BX = coop::sat_console_box;
namespace DC = coop::dev::drill_chat;
namespace RV = coop::rig_verdict;
namespace SC = ue_wrap::sat_console;
using Clock = std::chrono::steady_clock;

constexpr const wchar_t* kName = L"boxdrill";  // lower case: init lowers every name it is given
constexpr const char* kStepped = "[SAT-BOX] slot 1 at ";  // then "<console> shows <console>;"
constexpr auto kBound = std::chrono::seconds(120);

enum class Step : uint8_t { Ready, Puppet, Word, Over };

Step              g_step = Step::Ready;
Clock::time_point g_since{};
uint32_t          g_base = 0;      // the steps in already counted when the drill began
std::string       g_panel;         // the console slot 1 is put at
bool              g_joined = false;  // slot 1: its base was taken
bool              g_moved = false;

bool On() {
    static const bool s_on = coop::config::ResolveFlag(coop::config_registry::rows::sat_box_drill);
    return s_on;
}

void End(RV::Outcome how, const std::string& why) {
    RV::Say("sat_box", how, "%s", why.c_str());
    g_step = Step::Over;
}

// The host's terminal named, slot 1 sent. False: not yet.
bool Begin(coop::net::Session& s) {
    void* const term = SC::LocalTerminal();
    void* first = nullptr;
    void* second = nullptr;
    ue_wrap::FVector at{};
    if (!term || !coop::dev::sat_console_drill::DrillPanels(first, second) ||
        !ue_wrap::engine::TryGetActorLocation(second, at))
        return false;
    g_panel = coop::text::ToUtf8(SC::PanelName(second));
    g_base = BX::Read().puppetSteps;
    if (!SC::CallInit(term, kName, false, nullptr)) return false;
    if (!coop::teleport_client::OrderToPose(s, 1, at, ue_wrap::FRotator{0.f, 0.f, 0.f})) return false;
    UE_LOGI("[SAT-BOX] the host's terminal is named, slot 1 sent to console '%s'", g_panel.c_str());
    return true;
}

void HostTick(coop::net::Session& s) {
    if (g_step == Step::Ready) {
        if (!s.IsSlotWorldReady(1)) return;
        if (g_since == Clock::time_point{}) g_since = Clock::now();
        if (Begin(s)) {
            g_step = Step::Puppet;
            g_since = Clock::now();
            return;
        }
    }
    if (Clock::now() - g_since > kBound) {
        End(RV::Outcome::Invalid, g_step == Step::Ready    ? "no terminal, no two consoles, or slot 1 was not sent"
                                  : g_step == Step::Puppet ? "slot 1's puppet never stepped into a console's box here"
                                                           : "slot 1 never said what its terminal shows");
        return;
    }
    if (g_step == Step::Puppet) {
        if (BX::Read().puppetSteps == g_base) return;
        std::wstring name;
        void* const term = SC::LocalTerminal();
        if (!term || !SC::ReadName(term, name)) { End(RV::Outcome::Invalid, "the host's terminal did not read"); return; }
        if (name != kName) {
            End(RV::Outcome::Fail, "slot 1 stepped up to a console and the host's terminal is named '" +
                                       coop::text::ToUtf8(name) + "'");
            return;
        }
        g_step = Step::Word;
        return;
    }
    std::string shows;
    if (g_step != Step::Word || !DC::SeenRestOf(kStepped + g_panel + " shows ", &shows)) return;
    if (shows == g_panel + ";")
        End(RV::Outcome::Pass, "slot 1 at console " + g_panel + ": the host's terminal kept its name, slot 1's shows it");
    else
        End(RV::Outcome::Fail, "slot 1 stands at console " + g_panel + " and its terminal shows " + shows);
}

// Slot 1: each step of its own player is told, with the console its terminal shows a tick later.
void GuestTick() {
    if (!coop::net_pump::HasAnnouncedWorldReady()) return;
    if (!g_joined) {
        g_joined = true;
        g_base = BX::Read().ownSteps;
        DC::SeenHas(kStepped);  // starts the record of what is said
        return;
    }
    if (BX::Read().ownSteps == g_base) return;
    if (!g_moved) { g_moved = true; return; }
    g_moved = false;
    g_base = BX::Read().ownSteps;
    void* const term = SC::LocalTerminal();
    const std::wstring shown = term ? SC::PanelName(SC::ReadUsed(term)) : std::wstring();
    DC::Say(kStepped + coop::text::ToUtf8(BX::Read().ownPanel) + " shows " + coop::text::ToUtf8(shown) + ";");
}

}  // namespace

void Tick(coop::net::Session* session) {
    if (!On() || !session || !session->connected() || g_step == Step::Over) return;
    if (session->role() == coop::net::Role::Host) HostTick(*session);
    else if (coop::players::Registry::Get().LocalPeerId() == 1) GuestTick();
}

void OnDisconnect() {
    g_step = Step::Ready;
    g_since = {};
    g_base = 0;
    g_panel.clear();
    g_joined = g_moved = false;
}

}  // namespace coop::dev::sat_box_drill
