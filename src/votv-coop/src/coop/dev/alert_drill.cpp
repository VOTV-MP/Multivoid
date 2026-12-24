// coop/dev/alert_drill.cpp -- see coop/dev/alert_drill.h.

#include "coop/dev/alert_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/sat_console_drill_holds.h"  // EnterConsole, HoldsConsole
#include "coop/interactables/server_farm.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/desk/phys_mods.h"
#include "ue_wrap/desk/sat_console.h"
#include "ue_wrap/devices/serverbox.h"

#include <windows.h>

#include <cstdint>
#include <string>
#include <vector>

namespace coop::dev::alert_drill {
namespace {

namespace PM = ue_wrap::phys_mods;
namespace RV = coop::rig_verdict;
namespace SB = ue_wrap::serverbox;
namespace SC = ue_wrap::sat_console;
namespace SD = coop::dev::sat_console_drill;

constexpr const char* kTag = "alert";
constexpr uint8_t  kRootSlot = 1, kIdleSlot = 2;
constexpr uint8_t  kServerAlert = 1;    // enum_physicalModules' Server Alert
constexpr int32_t  kBandType = 123;     // a repair type no roll makes
constexpr uint64_t kSettleMs = 5000;    // the stage set to the break, and the break seen to the verdict
constexpr uint64_t kStageMs  = 300000;  // INVALID past this: a peer missing, or the break never seen

enum class Step : uint8_t { Stage, Settle, Broken, Over };

struct Run {
    Step step = Step::Stage;
    uint64_t started = 0, since = 0, nextLook = 0;
    bool entered = false;   // SLOT 1: at the ROOT console
    std::wstring server;    // the broken server's name
};
Run g_run;

void Go(Step step) {
    g_run.step = step;
    g_run.since = ::GetTickCount64();
}

void Invalid(const char* why) {
    RV::Say(kTag, RV::Outcome::Invalid, "%s", why);
    Go(Step::Over);
}

// The desk's Server Alert module in its first free slot, by the array the game reads.
bool FitModule() {
    uint8_t mods[PM::kSlots] = {};
    if (!PM::EnsureResolved() || !PM::ReadArray(mods)) return false;
    for (const uint8_t m : mods)
        if (m == kServerAlert) return true;
    for (uint8_t& m : mods) {
        if (m != 0) continue;
        m = kServerAlert;
        return PM::WriteArray(mods) && PM::CallUpdPhysMods();
    }
    return false;
}

bool BreakOne() {
    std::vector<coop::server_farm::Box> boxes;
    coop::server_farm::Read(boxes);
    for (const coop::server_farm::Box& b : boxes) {
        void* const box = b.box;
        if (!box || SB::ReadIsBroken(box)) continue;
        if (!SB::CallBreakServer(box) || !SB::ReadIsBroken(box)) continue;  // a $srv floppy spared it
        SB::RepairState r;
        if (!SB::ReadRepairState(box, r)) return false;
        r.minigame = kBandType;
        g_run.server = SB::ReadName(box);
        return SB::WriteRepairState(box, r) && !g_run.server.empty();
    }
    return false;
}

// CLIENT: whether the server the host broke is broken here.
bool SeeBroken() {
    std::vector<coop::server_farm::Box> boxes;
    coop::server_farm::Read(boxes);
    for (const coop::server_farm::Box& b : boxes) {
        void* const box = b.box;
        SB::RepairState r;
        if (!box || !SB::ReadIsBroken(box) || !SB::ReadRepairState(box, r) || r.minigame != kBandType) continue;
        g_run.server = SB::ReadName(box);
        return !g_run.server.empty();
    }
    return false;
}

// The alert's words are the game's, in its language; the name it quotes is the server's.
void Judge() {
    std::wstring log;
    void* const term = SC::LocalTerminal();
    if (!term || !SC::ReadLog(term, log)) {
        Invalid("this machine's terminal log did not read");
        return;
    }
    const std::wstring quoted = L"\"" + g_run.server + L"\"";
    int lines = 0;
    for (size_t at = log.find(quoted); at != std::wstring::npos; at = log.find(quoted, at + quoted.size())) ++lines;
    void* const used = SC::ReadUsed(term);
    RV::Say(kTag, lines == 1 ? RV::Outcome::Pass : RV::Outcome::Fail,
            "server '%ls' broke; this terminal, at %s, names it %d time(s)", g_run.server.c_str(),
            !used ? "no console" : used == SC::RootPanel() ? "the ROOT console" : "another console", lines);
    Go(Step::Over);
}

void HostStage(coop::net::Session& session) {
    void* const root = SC::RootPanel();
    if (!root || !session.IsSlotWorldReady(kIdleSlot) || !SD::HoldsConsole(root, kRootSlot)) return;
    UE_LOGI("[ALERT] slot 1 holds the ROOT console and slot 2 is in its world");
    Go(Step::Settle);
}

void ClientStage(uint8_t slot) {
    if (!coop::net_pump::IsWorldSettled()) return;
    if (slot == kRootSlot && !g_run.entered) {
        void* const root = SC::RootPanel();
        if (!root || !SC::LocalTerminal()) return;
        if (!SD::EnterConsole(root)) {
            Invalid("slot 1 could not enter the ROOT console");
            return;
        }
        g_run.entered = true;
        UE_LOGI("[ALERT] entered the ROOT console");
    }
    if (SeeBroken()) Go(Step::Broken);
}

}  // namespace

void Tick(coop::net::Session* session) {
    static const bool on = coop::config::ResolveFlag(::coop::config_registry::rows::alert_drill);
    if (!on || !session || g_run.step == Step::Over || !session->connected()) return;
    SD::TickEnterTail();
    const uint64_t now = ::GetTickCount64();
    if (now < g_run.nextLook) return;
    g_run.nextLook = now + 250;
    if (!SB::EnsureResolved() || !SB::EnsureBreakResolved() || !SB::EnsureRepairResolved()) return;
    if (!g_run.started) g_run.started = now;
    const bool host = session->role() == coop::net::Role::Host;
    switch (g_run.step) {
    case Step::Stage:
        if (host) HostStage(*session);
        else ClientStage(static_cast<uint8_t>(coop::players::Registry::Get().LocalPeerId()));
        if (g_run.step == Step::Stage && now - g_run.started > kStageMs)
            Invalid(host ? "slot 1 at the ROOT console and slot 2 in its world never stood together" : "the host's broken server never showed here");
        break;
    case Step::Settle:
        if (now - g_run.since < kSettleMs) break;
        if (!FitModule()) {
            Invalid("the Server Alert module did not go into the desk");
        } else if (!BreakOne()) {
            Invalid("no healthy server broke");
        } else {
            UE_LOGI("[ALERT] server '%ls' broken", g_run.server.c_str());
            Go(Step::Broken);
        }
        break;
    case Step::Broken:
        if (now - g_run.since >= kSettleMs) Judge();
        break;
    default: break;
    }
}

void OnDisconnect() { g_run = Run{}; }

}  // namespace coop::dev::alert_drill
