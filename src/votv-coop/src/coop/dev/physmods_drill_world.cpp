// coop/dev/physmods_drill_world.cpp -- see coop/dev/physmods_drill.h. What a peer reads of its desk, its world and its
// hands, and the calls the drill makes on them.

#include "physmods_drill_detail.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/director/director.h"  // LookAt
#include "coop/dev/drill_marker.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"  // IsHandAxisActor
#include "coop/player/players_registry.h"

#include "ue_wrap/actors/inventory.h"
#include "ue_wrap/actors/prop_use.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/desk/analog_desk.h"
#include "ue_wrap/desk/console_desk.h"
#include "ue_wrap/desk/phys_mods.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_component.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/engine/engine_pawn.h"
#include "ue_wrap/engine/engine_player_verbs.h"

#include <cmath>
#include <set>
#include <string>

namespace coop::dev::physmods_drill::detail {
namespace {

namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace PM = ue_wrap::phys_mods;
namespace CD = ue_wrap::console_desk;
namespace AD = ue_wrap::analog_desk;
namespace DM = coop::dev::drill_marker;

constexpr int kTypeProbe = 64;  // the game's module types lie below this

// The names of the classes a module of any type is, as a save record names them.
const std::set<std::wstring>& ModuleClassNames() {
    static std::set<std::wstring> s;
    if (s.empty())
        for (int b = 1; b < kTypeProbe; ++b)
            if (void* const cls = PM::ClassForByte(static_cast<uint8_t>(b))) s.insert(R::ToString(R::NameOf(cls)));
    return s;
}

bool IsModuleOfAnyKind(void* cls, void* /*anyInstance*/) { return PM::IsModuleClass(cls); }

constexpr int kAllSlots = PM::kSlots + PM::kRadarSlots;

// The desk's array and then the radar's, as the wire numbers them.
bool ReadModules(uint8_t (&arr)[kAllSlots]) {
    return PM::EnsureResolved() && PM::ReadArray(arr) && PM::ReadRadar(arr + PM::kSlots);
}

void* PanelOf(int slot) { return slot < PM::kSlots ? CD::Instance() : PM::Radar(); }

void* ComponentOf(int slot) {
    if (!PM::EnsureResolved()) return nullptr;
    return slot < PM::kSlots ? PM::SlotComponent(CD::Instance(), slot) : PM::RadarSlotComponent(slot - PM::kSlots);
}

}  // namespace

uint32_t Token(Word word, int senderSlot, uint32_t value) {
    return (static_cast<uint32_t>(word) << 24) | ((static_cast<uint32_t>(senderSlot) & 0xFFu) << 16) | (value & 0xFFFFu);
}

void Say(coop::net::Session& s, Word word, uint32_t value) {
    const int me = s.role() == coop::net::Role::Host ? 0
                       : static_cast<int>(coop::players::Registry::Get().LocalPeerId());
    DM::Send(s, DM::Tag::kModules, Token(word, me, value));
}

void SayTo(coop::net::Session& s, int slot, Word word, uint32_t value) {
    DM::SendToSlot(s, slot, DM::Tag::kModules, Token(word, 0, value));
}

int SlotByte(int slot) {
    uint8_t arr[kAllSlots];
    if (slot < 0 || slot >= kAllSlots || !ReadModules(arr)) return -1;
    return arr[slot];
}

int FilledSlots() {
    uint8_t arr[kAllSlots];
    if (!ReadModules(arr)) return 0;
    int n = 0;
    for (const uint8_t b : arr) n += b ? 1 : 0;
    return n;
}

uint8_t HandByte(void* player) {
    E::MainPlayerGrabState hands{};
    if (!player || !E::ReadMainPlayerGrabState(player, hands) || !hands.holdingActor || !R::IsLive(hands.holdingActor))
        return 0;
    return PM::ModuleByte(hands.holdingActor);
}

void* Grip(void* player) {
    E::MainPlayerGrabState hands{};
    // The game's own pointer outlives a module the host ended, until the collector clears it.
    if (!player || !E::ReadMainPlayerGrabState(player, hands) || !hands.grabbingActor) return nullptr;
    return R::IsLive(hands.grabbingActor) ? hands.grabbingActor : nullptr;
}

int Carried() {
    ue_wrap::inventory::PlayerInventory inv;
    if (!ue_wrap::inventory::ReadAll(inv)) return 0;
    const std::set<std::wstring>& modules = ModuleClassNames();
    int n = 0;
    for (const auto& record : inv.inventory) n += modules.count(record.className) ? 1 : 0;
    for (const auto& held : inv.hold) n += modules.count(held.data.className) ? 1 : 0;
    return n;
}

std::vector<void*> WorldModules() {
    std::vector<void*> out;
    for (void* const actor : ue_wrap::object_index::InstancesWhere(&IsModuleOfAnyKind))
        if (R::IsLive(actor) && !coop::hand_item::IsHandAxisActor(actor)) out.push_back(actor);
    return out;
}

void* NearestModule(uint8_t byte, const ue_wrap::FVector& at, float maxCm) {
    void* best = nullptr;
    float bestSq = maxCm * maxCm;
    for (void* const actor : WorldModules()) {
        ue_wrap::FVector p{};
        if (PM::ModuleByte(actor) != byte || !E::TryGetActorLocation(actor, p)) continue;
        const float dx = p.X - at.X, dy = p.Y - at.Y, dz = p.Z - at.Z;
        const float sq = dx * dx + dy * dy + dz * dz;
        if (sq < bestSq) { bestSq = sq; best = actor; }
    }
    return best;
}

uint8_t Type(int n) {
    static std::vector<uint8_t> s;
    if (s.empty() && PM::EnsureResolved())
        for (int b = 1; b < kTypeProbe; ++b)
            if (PM::IsModuleAllowed(static_cast<uint8_t>(b)) && PM::ClassForByte(static_cast<uint8_t>(b)))
                s.push_back(static_cast<uint8_t>(b));
    return s.empty() ? 0 : s[static_cast<size_t>(n) % s.size()];
}

uint8_t RadarType() {
    if (!PM::EnsureResolved()) return 0;
    for (int b = 1; b < kTypeProbe; ++b)
        if (PM::IsRadarModuleAllowed(static_cast<uint8_t>(b)) && PM::ClassForByte(static_cast<uint8_t>(b)))
            return static_cast<uint8_t>(b);
    return 0;
}

bool SlotAt(int slot, ue_wrap::FVector& at) {
    void* const component = ComponentOf(slot);
    return component && E::TryGetComponentLocation(component, at);
}

bool SlotFacing(int slot, ue_wrap::FVector& out) {
    void* const component = slot < PM::kSlots ? ComponentOf(slot) : nullptr;
    ue_wrap::FRotator turn{};
    if (!component || !E::TryGetComponentWorldRotation(component, turn)) return false;
    const float yaw = turn.Yaw * 3.14159265f / 180.f;
    out = ue_wrap::FVector{std::cos(yaw), std::sin(yaw), 0.f};
    return true;
}

void KeepDeskCold() {
    void* const desk = CD::Instance();
    int32_t off = -1;
    uint8_t mask = 0;
    if (!desk || !R::FindBoolProperty(R::ClassOf(desk), L"coldswapEnabled", off, mask)) return;
    uint8_t& b = reinterpret_cast<uint8_t*>(desk)[off];
    if (b & mask) b = static_cast<uint8_t>(b & ~mask);
}

void LookAtPoint(void* player, const ue_wrap::FVector& at) {
    if (void* const controller = player ? E::GetController(player) : nullptr)
        E::SetControlRotation(controller, coop::director::LookAt(E::GetCameraLocation(), at));
}

void* MakeModule(uint8_t byte, const ue_wrap::FVector& at) {
    void* const cls = PM::ClassForByte(byte);
    if (!cls) return nullptr;
    void* const module = E::BeginDeferredSpawn(cls, at, ue_wrap::FRotator{});
    return module && E::FinishDeferredSpawn(module, at, ue_wrap::FRotator{}) ? module : nullptr;
}

bool PlugModuleInto(void* module, int slot, void* player) {
    void* const desk = CD::Instance();
    return desk && module && player && PM::CallPlugInModule(desk, module, slot, player);
}

bool PressSlot(int slot, void* player) {
    if (slot >= PM::kSlots) return player && PM::CallRadarPressSlot(player, slot - PM::kSlots);  // the radar's follow
    void* const desk = CD::Instance();
    return desk && player && PM::CallPressSlot(desk, player, slot);
}

bool UseHeld(int slot, void* player) {
    void* const panel = PanelOf(slot);
    E::MainPlayerGrabState hands{};
    ue_wrap::FVector at{};
    if (!panel || !player || !SlotAt(slot, at) || !E::ReadMainPlayerGrabState(player, hands) || !hands.holdingActor)
        return false;
    void* const component = ComponentOf(slot);
    return ue_wrap::prop_use::CallPlayerUsedOn(panel, player, component, at, component, hands.holdingActor,
                                               R::FName{});
}

bool DropHeld(void* player) {
    return player && E::InvokeMainPlayerSimulateDrop(player, /*dontWakeup=*/false, /*place=*/true,
                                                     /*dontCollect=*/true);
}

// The module moved before the slot, turned as the slot is, so it touches no neighbour. The engine reports the touch
// inside the move, and the game's own overlap plugs it.
bool PutBefore(void* module, int slot) {
    constexpr float kBeforeCm = 20.f;  // the slot's trigger and the module are one mesh, 47 cm deep
    void* const component = ComponentOf(slot);
    ue_wrap::FVector at{}, facing{};
    ue_wrap::FRotator turn{};
    return module && component && SlotAt(slot, at) && SlotFacing(slot, facing) &&
           E::TryGetComponentWorldRotation(component, turn) &&
           E::SetActorLocationAndRotation(
               module, ue_wrap::FVector{at.X + facing.X * kBeforeCm, at.Y + facing.Y * kBeforeCm, at.Z}, turn);
}

// What a player's drop or throw does when it reaches the slot before the module has its id: the hand's own drop, a new
// actor, touching the slot's trigger while no peer knows it. The flight from the hand to the slot is what is cut short.
bool DropInto(void* player, int slot) {
    return DropHeld(player) && !HandByte(player) && PutBefore(E::ReadMainPlayerDroppedItem(player), slot);
}

// Before anyone joins, so each joiner reads it as the host's: a slot behind its plate is out of every module's reach.
bool TakePlatesOff() {
    void* const desk = AD::Find();
    uint8_t bits = 0;
    if (!AD::ReadPlates(desk, bits)) return false;
    constexpr uint8_t kTwo = 0x3;  // the top left and the bottom left: on in the low half, unbolted in the high
    const uint8_t now = static_cast<uint8_t>((bits & ~kTwo) | (kTwo << 4));
    const bool ok = AD::WritePlateArrays(desk, now) && AD::CallUpdPanels(desk);
    UE_LOGI("[MODULES-DRILL] the desk's plates were on=0x%x unbolted=0x%x, the two before its slots are off now (ok=%d)",
            bits & 0xFu, bits >> 4, ok ? 1 : 0);
    return ok;
}

uint32_t LocalReds() {
    uint32_t reds = 0;
    if (coop::config::ResolveFlag(coop::config_registry::rows::module_end_off)) reds |= kRedEnd;
    if (coop::config::ResolveFlag(coop::config_registry::rows::module_make_off)) reds |= kRedMake;
    if (coop::config::ResolveFlag(coop::config_registry::rows::module_birth_touch)) reds |= kRedBirth;
    if (coop::config::ResolveFlag(coop::config_registry::rows::module_ask_off)) reds |= kRedAsk;
    if (coop::config::ResolveFlag(coop::config_registry::rows::module_guard_off)) reds |= kRedGuard;
    return reds;
}

}  // namespace coop::dev::physmods_drill::detail
