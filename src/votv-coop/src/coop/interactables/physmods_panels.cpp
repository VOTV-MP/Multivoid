// coop/interactables/physmods_panels.cpp -- see coop/interactables/physmods_panels.h. The desk's row and the radar's,
// what is read of them by wire slot, and the canonical array's way out.

#include "coop/interactables/physmods_panels.h"

#include "coop/interactables/desk_input_sync.h"  // RepaintCapLevelOrDefer
#include "coop/interactables/desk_snd_fx.h"  // ScopedWireApply (the shared desk wire guard)
#include "coop/net/session.h"

#include "ue_wrap/desk/analog_desk.h"  // LookingAtPanel
#include "ue_wrap/desk/console_desk.h"
#include "ue_wrap/desk/phys_mods.h"
#include "ue_wrap/engine/engine_component.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection_props.h"  // FindParamOffset
#include "ue_wrap/core/script_gate.h"

#include <atomic>

namespace coop::physmods_panels {
namespace {

namespace PM = ue_wrap::phys_mods;
namespace CD = ue_wrap::console_desk;
namespace N  = coop::net;
namespace sg = ue_wrap::script_gate;

std::atomic<N::Session*> g_session{nullptr};

uint64_t g_sounds = 0;  // the drill's read, game thread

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

bool DeskOnScreen(void* desk) { return ue_wrap::analog_desk::LookingAtPanel(desk) >= 0; }

bool RadarRead(uint8_t* out) { return PM::EnsureResolved() && PM::ReadRadar(out); }

bool RadarWrite(const uint8_t* in) {
    coop::desk_snd_fx::ScopedWireApply guard;
    return PM::WriteRadar(in);
}

void RadarRepaint(const uint8_t* /*before*/, const uint8_t* /*now*/) {
    coop::desk_snd_fx::ScopedWireApply guard;
    PM::CallUpdRadarModules();
}

bool RadarHot() { return false; }
bool RadarOnScreen(void* /*radar*/) { return false; }

void RadarSound(void* component, bool in) {
    PM::CallRadarSoundPlug(ue_wrap::engine::GetComponentLocation(component), in);
}

// The desk's row is first: the cap label reads the start of the wire array as the desk's.
constexpr Panel kPanels[kPanelCount] = {
    {0, PM::kSlots, &DeskRead, &DeskWrite, &DeskRepaint, &PM::IsModuleAllowed, &DeskComponent, &PM::IsHot, &DeskOnScreen,
     &DeskSound},
    {PM::kSlots, PM::kRadarSlots, &RadarRead, &RadarWrite, &RadarRepaint, &PM::IsRadarModuleAllowed,
     &PM::RadarSlotComponent, &RadarHot, &RadarOnScreen, &RadarSound},
};
static_assert(PM::kSlots + PM::kRadarSlots == kWireSlots, "the canonical array holds every panel's slots");

}  // namespace

void RepaintCapLabelIfModuleChanged(const uint8_t* before, const uint8_t* after) {
    if (PM::HasAutoProcessing(before) != PM::HasAutoProcessing(after))
        coop::desk_input_sync::RepaintCapLevelOrDefer();
}

bool ReadPanels(uint8_t* out) {
    for (const Panel& panel : kPanels)
        if (!panel.read(out + panel.first)) return false;
    return true;
}

void SetSession(N::Session* session) { g_session.store(session, std::memory_order_release); }

N::Session* Session() { return g_session.load(std::memory_order_acquire); }

const Panel (&Panels())[kPanelCount] { return kPanels; }

bool DeskHot() { return kPanels[0].hot(); }  // the desk's row is first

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
    if (!ReadPanels(p.bytes)) {
        static bool said = false;
        if (!said) UE_LOGW("physmods: a panel's module array does not read -- no canonical is sent");
        said = true;
        return;
    }
    if (onlySlot >= 0)
        s->SendReliableToSlot(onlySlot, N::ReliableKind::PhysModsState, &p, sizeof(p));
    else
        s->SendReliable(N::ReliableKind::PhysModsState, &p, sizeof(p));
}

namespace dev {
uint64_t SoundsAsked() { return g_sounds; }
}  // namespace dev

}  // namespace coop::physmods_panels
