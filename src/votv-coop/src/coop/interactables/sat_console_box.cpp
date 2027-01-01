// coop/interactables/sat_console_box.cpp -- see coop/interactables/sat_console_box.h.

#include "coop/interactables/sat_console_box.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"  // ParamOffset
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/desk/sat_console.h"
#include "ue_wrap/facts/function_row.h"

#include <atomic>
#include <cstring>

namespace coop::sat_console_box {
namespace {

namespace R  = ue_wrap::reflection;
namespace SC = ue_wrap::sat_console;
namespace sg = ue_wrap::script_gate;

UE_FACT_FN(kRowIn, "sat_console_box", L"panel_SATconsole_C",
           L"BndEvt__updName_K2Node_ComponentBoundEvent_0_ComponentBeginOverlapSignature__DelegateSignature", Declared);
UE_FACT_FN(kRowOut, "sat_console_box", L"panel_SATconsole_C",
           L"BndEvt__panel_SATconsole_updName_K2Node_ComponentBoundEvent_1_ComponentEndOverlapSignature__DelegateSignature",
           Declared);
constexpr int kTagIn = 0x53434249;   // 'SCBI'
constexpr int kTagOut = 0x5343424F;  // 'SCBO'

std::atomic<coop::net::Session*> g_session{nullptr};
Counts g_counts;
bool   g_watched = false;

enum class Who : uint8_t { NoPlayer, Own, Puppet };

// Whose step the event tells. The two events must answer alike for one puppet, or the box's count of the players in it
// drifts, so a puppet on its way out is still a puppet; with no player of our own yet, nobody is judged.
Who Stepper(const sg::Call& c) {
    static R::ParamOffset s_other(L"OtherActor");
    const int32_t off = c.function && c.locals ? s_other.Of(c.function) : -1;
    void* other = nullptr;
    if (off >= 0) std::memcpy(&other, c.locals + off, sizeof(other));
    void* const own = coop::players::Registry::Get().Local();
    if (!other || !own) return Who::NoPlayer;
    if (other == own) return Who::Own;
    return R::ClassNameOf(other) == L"mainPlayer_C" ? Who::Puppet : Who::NoPlayer;
}

// [dev] The drill's red: a puppet's step renames this machine's terminal, as before.
bool Red() {
    static const bool s_red = coop::config::ResolveFlag(coop::config_registry::rows::sat_box_off);
    return s_red;
}

bool InSession() {
    auto* const s = g_session.load(std::memory_order_acquire);
    return s && s->running();
}

// A puppet's step is refused with or without a running session, in and out alike: a puppet can still stand in a box when
// the session ends, and a step out let through after its step in was refused would leave the box's count of the players in
// it one short, and the console's screen dark.
sg::Verdict OnInPre(const sg::Call& c) {
    if (Stepper(c) != Who::Puppet) return sg::Verdict::Run;
    ++g_counts.puppetSteps;
    return Red() ? sg::Verdict::Run : sg::Verdict::Cancel;
}

sg::Verdict OnOutPre(const sg::Call& c) {
    return !Red() && Stepper(c) == Who::Puppet ? sg::Verdict::Cancel : sg::Verdict::Run;
}

// This player stepped in and the panel named itself on the terminal: it is the console shown from here on, as at its use.
void OnInPost(const sg::Call& c) {
    if (!c.object || !InSession() || Stepper(c) != Who::Own) return;
    ++g_counts.ownSteps;
    g_counts.ownPanel = SC::PanelName(c.object);
    void* const term = SC::LocalTerminal();
    if (Red() || !term || SC::ReadUsed(term) == c.object || !SC::WriteUsed(term, c.object)) return;
    UE_LOGI("sat_console_box: this player stepped up to console '%ls' -- the terminal shows it", g_counts.ownPanel.c_str());
}

}  // namespace

void Install(coop::net::Session* session) {
    g_session.store(session, std::memory_order_release);
    if (g_watched) return;
    g_watched = true;
    const bool in = sg::WatchName(kRowIn, kTagIn, OnInPre, OnInPost);
    const bool out = sg::WatchName(kRowOut, kTagOut, OnOutPre, nullptr);
    if (in && out) return;
    if (in) sg::UnwatchName(kRowIn, kTagIn, OnInPre, OnInPost);
    if (out) sg::UnwatchName(kRowOut, kTagOut, OnOutPre, nullptr);
    UE_LOGE("sat_console_box: a watch of the box did not register -- neither kept, another player at a console renames this "
            "machine's terminal");
}

const Counts& Read() { return g_counts; }

}  // namespace coop::sat_console_box
