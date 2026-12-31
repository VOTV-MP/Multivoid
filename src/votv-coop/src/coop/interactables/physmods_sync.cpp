// coop/interactables/physmods_sync.cpp -- see coop/interactables/physmods_sync.h. The panels, the watches on the
// desk's two verbs, the canonical array and the join.

#include "coop/interactables/physmods_sync.h"

#include "coop/interactables/desk_input_sync.h"  // RepaintCapLevelOrDefer
#include "coop/interactables/desk_snd_fx.h"  // ScopedWireApply (the shared desk wire guard)
#include "coop/interactables/physmods_ask.h"
#include "coop/interactables/physmods_judge.h"
#include "coop/interactables/physmods_shared.h"
#include "coop/net/session.h"

#include "ue_wrap/desk/console_desk.h"
#include "ue_wrap/desk/phys_mods.h"
#include "ue_wrap/engine/engine_component.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection_props.h"  // FindParamOffset
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/facts/function_row.h"

#include <atomic>
#include <chrono>
#include <cstring>
#include <vector>

namespace coop::physmods_sync {
namespace {

namespace PM = ue_wrap::phys_mods;
namespace CD = ue_wrap::console_desk;
namespace N  = coop::net;
namespace sg = ue_wrap::script_gate;
using Clock = std::chrono::steady_clock;

std::atomic<N::Session*> g_session{nullptr};

// The parked canonical's wait for the desk instance: nothing announces its placing, so it is read once a second.
constexpr auto kParkedRetry = std::chrono::milliseconds(1000);
Clock::time_point g_nextParkedTry{};

// A canonical array that arrived before the desk resolved (a joiner's replay
// racing its world load) parks here and applies at resolve.
uint8_t g_pendingCanon[kWireSlots] = {};
bool    g_havePendingCanon = false;

// The drill's reads, game thread: canonical arrays written into this peer's desk, the slot sounds this peer was
// told to play, and on the host the calls of a panel's plug function by wire slot.
uint64_t g_adopted = 0;
uint64_t g_sounds = 0;
uint32_t g_plugCalls[kWireSlots] = {};

// The refiner's cap label reads the Auto Processing module's presence, and the game repaints it from neither a plug
// nor an unplug (updPhysMods leaves it), so every peer repaints it whenever that presence changes, by any writer.
void RepaintCapLabelIfModuleChanged(const uint8_t before[PM::kSlots], const uint8_t after[PM::kSlots]) {
    if (PM::HasAutoProcessing(before) != PM::HasAutoProcessing(after))
        coop::desk_input_sync::RepaintCapLevelOrDefer();
}

// ---- the panels ----------------------------------------------------------------------------------------------------
bool DeskRead(uint8_t* out) { return PM::EnsureResolved() && PM::ReadArray(out); }

bool DeskWrite(const uint8_t* in) {
    coop::desk_snd_fx::ScopedWireApply guard;
    return PM::WriteArray(in);
}

void DeskRepaint(const uint8_t* before, const uint8_t* now) {
    coop::desk_snd_fx::ScopedWireApply guard;
    PM::CallUpdPhysMods();
    // Unread, the label is repainted anyway: a join's first canonical can land over a desk that read nothing.
    if (before) RepaintCapLabelIfModuleChanged(before, now);
    else coop::desk_input_sync::RepaintCapLevelOrDefer();
}

void* DeskComponent(int i) { return PM::SlotComponent(CD::Instance(), i); }

void DeskSound(void* component, bool in) {
    PM::CallSoundPlug(ue_wrap::engine::GetComponentLocation(component), in);
}

constexpr Panel kPanels[] = {
    {0, PM::kSlots, &DeskRead, &DeskWrite, &DeskRepaint, &PM::IsModuleAllowed, &DeskComponent, &PM::IsHot, &DeskSound},
};
static_assert(PM::kSlots <= kWireSlots, "the canonical array holds every panel's slots");

bool AdoptCanonical(const uint8_t* bytes, bool live) {
    bool all = true;
    for (const Panel& panel : kPanels) {
        uint8_t before[kWireSlots] = {};
        const bool had = panel.read(before);
        const uint8_t* const now = bytes + panel.first;
        if (!panel.write(now)) {
            all = false;
            continue;
        }
        panel.repaint(had ? before : nullptr, now);
        for (int i = 0; live && had && i < panel.count; ++i)
            if (before[i] != now[i]) PlaySlotSound(panel.first + i, now[i] != 0);
    }
    if (all) ++g_adopted;
    return all;
}

// ---- the watches ---------------------------------------------------------------------------------------------------
// The edits from play are the desk's two verbs that write the array (its ubergraph's control flow):
// plugInModule, a module into an empty slot, which the in-hand use (playerUsedOn) and a module dropped
// onto a slot (the slots' overlap events) both run; and actionOptionIndex, the E press, whose one write
// is the unplug: the slot's module is reborn into the hand and the slot goes to 0. playerHitWith is an
// empty body on the desk. setData writes the array wholesale on a save load and is not an edit, so a
// joiner's load sends nothing; nor are this lane's own applies, which write the array and run
// updPhysMods, never a verb. A connected client's verb is judged at its entry (physmods_ask). The host's
// runs: its body snapshots the array at entry, and a change sends the canonical at exit. Neither verb runs
// the other; a module reborn onto a slot's trigger would plug inside the press, so after a send every
// enclosing body's snapshot moves to the array as sent, and a change is sent once.
UE_FACT_FN(kRowPlugInModule, "physmods_sync", L"analogDScreenTest_C", L"plugInModule", Declared);
UE_FACT_FN(kRowActionOptionIndex, "physmods_sync", L"analogDScreenTest_C", L"actionOptionIndex", Declared);
constexpr int kTagPlug  = 0x504C5547;  // 'PLUG'
constexpr int kTagPress = 0x50505253;  // 'PPRS'
bool g_watchTried = false;

struct InFlight {
    int     depth;  // the body's place on the gate's chain of watched bodies
    void*   stack;
    uint8_t before[PM::kSlots];
};
std::vector<InFlight> g_inFlight;  // game thread only

// The gate's own chain is the scope: a body at depth d has only its ancestors below it, so an entry
// at d or deeper belongs to a body that ended without its post (another watcher's Cancel, or a fault
// the firewall absorbed, skips every post). Such an entry goes, and the stack never outgrows the chain.
void DropFrom(int depth) {
    while (!g_inFlight.empty() && g_inFlight.back().depth >= depth) g_inFlight.pop_back();
}

sg::Verdict OnEditPre(const sg::Call& call) {
    auto* s = g_session.load(std::memory_order_acquire);
    if (s && s->role() == N::Role::Client) {
        if (!s->connected()) return sg::Verdict::Run;
        return call.tag == kTagPlug ? coop::physmods_ask::OnPlug(call) : coop::physmods_ask::OnPress(call);
    }
    if (call.tag == kTagPlug) {
        const int slot = SlotOfComponent(ObjectParam(call, L"slot"));
        if (slot >= 0) ++g_plugCalls[slot];
        if (coop::physmods_judge::MakingModule::Active()) return sg::Verdict::Cancel;
    }
    DropFrom(call.depth);
    InFlight f{call.depth, call.stack, {}};
    if (DeskRead(f.before)) g_inFlight.push_back(f);
    return sg::Verdict::Run;
}

void OnEditPost(const sg::Call& call) {
    DropFrom(call.depth + 1);
    if (g_inFlight.empty() || g_inFlight.back().depth != call.depth || g_inFlight.back().stack != call.stack)
        return;  // its entry read no array
    uint8_t before[PM::kSlots];
    std::memcpy(before, g_inFlight.back().before, PM::kSlots);
    g_inFlight.pop_back();
    uint8_t live[PM::kSlots];
    if (!PM::ReadArray(live) || std::memcmp(before, live, PM::kSlots) == 0) return;
    auto* s = g_session.load(std::memory_order_acquire);
    if (s && s->connected()) SendCanonical(-1, true);
    RepaintCapLabelIfModuleChanged(before, live);
    for (InFlight& outer : g_inFlight) std::memcpy(outer.before, live, PM::kSlots);
}

}  // namespace

N::Session* Session() { return g_session.load(std::memory_order_acquire); }

void* ObjectParam(const sg::Call& call, const wchar_t* name) {
    const int32_t off = ue_wrap::reflection::FindParamOffset(call.function, name);
    if (off < 0 || !call.locals) return nullptr;
    const uint8_t* const ref = sg::OutParamPtr(call, off);
    return *reinterpret_cast<void* const*>(ref ? ref : call.locals + off);
}

const Panel* PanelAt(int slot) {
    for (const Panel& panel : kPanels)
        if (slot >= panel.first && slot < panel.first + panel.count) return &panel;
    return nullptr;
}

int SlotOfComponent(void* component) {
    if (!component) return -1;
    for (const Panel& panel : kPanels)
        for (int i = 0; i < panel.count; ++i)
            if (panel.component(i) == component) return panel.first + i;
    return -1;
}

bool ReadSlot(int slot, uint8_t& byte) {
    const Panel* const panel = PanelAt(slot);
    uint8_t arr[kWireSlots] = {};
    if (!panel || !panel->read(arr)) return false;
    byte = arr[slot - panel->first];
    return true;
}

void PlaySlotSound(int slot, bool in) {
    const Panel* const panel = PanelAt(slot);
    void* const component = panel ? panel->component(slot - panel->first) : nullptr;
    if (!component) return;
    ++g_sounds;
    panel->sound(component, in);
}

void SendCanonical(int onlySlot, bool live) {
    auto* s = Session();
    if (!s) return;
    N::PhysModsStatePayload p{};
    p.op = static_cast<uint8_t>(N::ModulesOp::Canonical);
    p.byte = live ? 1 : 0;
    for (const Panel& panel : kPanels)
        if (!panel.read(p.bytes + panel.first)) return;
    if (onlySlot >= 0)
        s->SendReliableToSlot(onlySlot, N::ReliableKind::PhysModsState, &p, sizeof(p));
    else
        s->SendReliable(N::ReliableKind::PhysModsState, &p, sizeof(p));
}

void Install(N::Session* session) {
    g_session.store(session, std::memory_order_release);
    if (g_watchTried) return;
    g_watchTried = true;
    const bool plug = sg::WatchName(kRowPlugInModule, kTagPlug, &OnEditPre, &OnEditPost);
    const bool press = sg::WatchName(kRowActionOptionIndex, kTagPress, &OnEditPre, &OnEditPost);
    if (plug && press)
        UE_LOGI("physmods_sync: the plug-in and press watches are registered");
    else
        UE_LOGE("physmods_sync: a watch was refused (plug=%d press=%d) -- a client's module edit runs on the client", plug ? 1 : 0,
                press ? 1 : 0);
}

void Tick() {
    auto* s = Session();
    if (!s || !s->running()) return;
    if (s->role() == N::Role::Host) coop::physmods_judge::Tick();
    else coop::physmods_ask::Tick();
    if (!g_havePendingCanon) return;
    const auto now = Clock::now();
    if (now < g_nextParkedTry) return;
    g_nextParkedTry = now + kParkedRetry;
    if (!PM::EnsureResolved() || !CD::Instance()) return;
    g_havePendingCanon = false;
    if (AdoptCanonical(g_pendingCanon, false))
        UE_LOGI("physmods: parked canonical applied at desk resolve");
    else
        UE_LOGW("physmods: parked canonical not written at desk resolve (WriteArray refused it)");
}

void OnPhysMods(const N::PhysModsStatePayload& p, uint8_t senderSlot) {
    auto* s = Session();
    if (!s) return;
    const bool isHost = (s->role() == N::Role::Host);
    const auto op = static_cast<N::ModulesOp>(p.op);
    if (op == N::ModulesOp::PlugAsk || op == N::ModulesOp::UnplugAsk) {
        if (isHost) coop::physmods_judge::OnAsk(senderSlot, p);
        else UE_LOGW("physmods: ask op=%u reached a client -- protocol violation, dropping", p.op);
        return;
    }
    if (isHost) return;  // the canonical and the answers are the host's to send
    if (senderSlot != 0) {
        UE_LOGW("physmods: op=%u from non-host slot=%u -- dropping", p.op, senderSlot);
        return;
    }
    if (op == N::ModulesOp::Answer) {
        coop::physmods_ask::OnAnswer(p);
        return;
    }
    if (op != N::ModulesOp::Canonical) return;
    if (!PM::EnsureResolved() || !CD::Instance()) {
        std::memcpy(g_pendingCanon, p.bytes, kWireSlots);
        g_havePendingCanon = true;
        UE_LOGI("physmods: canonical parked (desk unresolved)");
        return;
    }
    // A client's own verbs write nothing, so adopting the canonical eats nothing.
    if (AdoptCanonical(p.bytes, p.byte != 0) && (g_adopted % 8) == 1)
        UE_LOGI("physmods: canonical adopted (n=%llu)", (unsigned long long)g_adopted);
}

void QueueConnectBroadcastForSlot(int slot) {
    auto* s = Session();
    if (!s || s->role() != N::Role::Host) return;
    if (!PM::EnsureResolved() || !CD::Instance()) return;
    SendCanonical(slot, false);
    UE_LOGI("physmods: canonical -> joiner slot %d", slot);
}

bool IsUnpanelledModuleClass(void* cls) {
    if (!PM::EnsureResolved() || !PM::IsModuleClass(cls)) return false;
    const uint8_t byte = PM::ByteForClass(cls);
    for (const Panel& panel : kPanels)
        if (panel.takes(byte)) return false;
    return true;
}

namespace dev {
uint64_t CanonicalsAdopted() { return g_adopted; }
uint64_t SoundsAsked() { return g_sounds; }
uint32_t PlugCalls(int slot) { return slot >= 0 && slot < kWireSlots ? g_plugCalls[slot] : 0; }
}  // namespace dev

void OnClientWorldReady() { coop::physmods_ask::OnClientWorldReady(); }

void OnDisconnect() {
    g_havePendingCanon = false;
    g_inFlight.clear();
    g_nextParkedTry = {};
    coop::physmods_ask::OnDisconnect();
    coop::physmods_judge::OnDisconnect();
}

}  // namespace coop::physmods_sync
