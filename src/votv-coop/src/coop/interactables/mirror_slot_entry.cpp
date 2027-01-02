// coop/interactables/mirror_slot_entry.cpp -- see coop/interactables/mirror_slot_entry.h.

#include "coop/interactables/mirror_slot_entry.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/guest_acts_red.h"  // [dev] the guest's acts drill's red arm
#include "coop/element/registry.h"    // EidForActor: a synced prop
#include "coop/net/session.h"
#include "coop/player/players_registry.h"  // Local: this player's own grab
#include "coop/props/prop_drive_stream.h"  // IsParked: a module the host's stream moves here
#include "coop/props/remote_prop.h"  // IsActorUnderAnyDrive: a prop a remote player carries

#include "ue_wrap/engine/engine_mainplayer.h"  // IsMainPlayerGrabbing
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"  // FindParamOffset
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/facts/function_row.h"

#include <atomic>
#include <cstdint>
#include <string>

namespace coop::mirror_slot_entry {
namespace {

namespace R  = ue_wrap::reflection;
namespace sg = ue_wrap::script_gate;

std::atomic<coop::net::Session*> g_session{nullptr};

// The devices whose overlap takes a prop, and whose take reaches the other peers through a lane or the relayed
// destroy: a receiver port's insert (coop/interactables/drive_sync's slot line), a desk or radar slot's module
// (coop/interactables/physmods_sync), the rack's (coop/interactables/drive_rack_sync), the tape wall's reel boxes
// (coop/interactables/tape_caddy_sync), and the takes that consume the prop -- a reel case's lid or reel and a drive
// box's drive -- whose record crosses by coop/props/prop_record_refresh, the prop's destroy relayed. A device whose
// take no lane carries is not here: refusing a mirror there would only hide that its state never crosses.
UE_FACT_FN(kRowDriveSlotPortOverlap, "mirror_slot_entry", L"driveSlot_C",
           L"BndEvt__driveSlot_drivePort_play_K2Node_ComponentBoundEvent_0_ComponentBeginOverlapSignature__DelegateSignature",
           Declared);
UE_FACT_FN(kRowDriveRackOverlap, "mirror_slot_entry", L"prop_driveRack_C", L"ReceiveActorBeginOverlap", Declared);
UE_FACT_FN(kRowBoxOverlap, "mirror_slot_entry", L"prop_box_C", L"ReceiveActorBeginOverlap", Declared);
UE_FACT_FN(kRowReelboxTriggerOverlap, "mirror_slot_entry", L"prop_reelbox_C",
           L"BndEvt__prop_reelbox_trigger_K2Node_ComponentBoundEvent_0_ComponentBeginOverlapSignature__DelegateSignature",
           Declared);
UE_FACT_FN(kRowTapesReelboxSmallOverlap, "mirror_slot_entry", L"wallunit_tapes_C",
           L"BndEvt__wallunit_tapes_reelbox_small_K2Node_ComponentBoundEvent_1_ComponentBeginOverlapSignature__DelegateSignature",
           Declared);
UE_FACT_FN(kRowTapesReelboxBigOverlap, "mirror_slot_entry", L"wallunit_tapes_C",
           L"BndEvt__wallunit_tapes_reelbox_big_K2Node_ComponentBoundEvent_0_ComponentBeginOverlapSignature__DelegateSignature",
           Declared);
UE_FACT_FN(kRowDeskMod1Overlap, "mirror_slot_entry", L"analogDScreenTest_C",
           L"BndEvt__analogDScreenTest_mod1_K2Node_ComponentBoundEvent_9_ComponentBeginOverlapSignature__DelegateSignature",
           Declared);
UE_FACT_FN(kRowDeskMod2Overlap, "mirror_slot_entry", L"analogDScreenTest_C",
           L"BndEvt__analogDScreenTest_mod2_K2Node_ComponentBoundEvent_10_ComponentBeginOverlapSignature__DelegateSignature",
           Declared);
UE_FACT_FN(kRowDeskMod3Overlap, "mirror_slot_entry", L"analogDScreenTest_C",
           L"BndEvt__analogDScreenTest_mod3_K2Node_ComponentBoundEvent_11_ComponentBeginOverlapSignature__DelegateSignature",
           Declared);
UE_FACT_FN(kRowDeskMod4Overlap, "mirror_slot_entry", L"analogDScreenTest_C",
           L"BndEvt__analogDScreenTest_mod4_K2Node_ComponentBoundEvent_12_ComponentBeginOverlapSignature__DelegateSignature",
           Declared);
UE_FACT_FN(kRowDeskMod5Overlap, "mirror_slot_entry", L"analogDScreenTest_C",
           L"BndEvt__analogDScreenTest_mod5_K2Node_ComponentBoundEvent_13_ComponentBeginOverlapSignature__DelegateSignature",
           Declared);
UE_FACT_FN(kRowDeskMod6Overlap, "mirror_slot_entry", L"analogDScreenTest_C",
           L"BndEvt__analogDScreenTest_mod6_K2Node_ComponentBoundEvent_14_ComponentBeginOverlapSignature__DelegateSignature",
           Declared);
UE_FACT_FN(kRowDeskMod7Overlap, "mirror_slot_entry", L"analogDScreenTest_C",
           L"BndEvt__analogDScreenTest_mod7_K2Node_ComponentBoundEvent_15_ComponentBeginOverlapSignature__DelegateSignature",
           Declared);
UE_FACT_FN(kRowDeskMod8Overlap, "mirror_slot_entry", L"analogDScreenTest_C",
           L"BndEvt__analogDScreenTest_mod8_K2Node_ComponentBoundEvent_16_ComponentBeginOverlapSignature__DelegateSignature",
           Declared);
UE_FACT_FN(kRowDeskMod9Overlap, "mirror_slot_entry", L"analogDScreenTest_C",
           L"BndEvt__analogDScreenTest_mod9_K2Node_ComponentBoundEvent_17_ComponentBeginOverlapSignature__DelegateSignature",
           Declared);
UE_FACT_FN(kRowDeskMod10Overlap, "mirror_slot_entry", L"analogDScreenTest_C",
           L"BndEvt__analogDScreenTest_mod10_K2Node_ComponentBoundEvent_18_ComponentBeginOverlapSignature__DelegateSignature",
           Declared);
UE_FACT_FN(kRowDeskMod11Overlap, "mirror_slot_entry", L"analogDScreenTest_C",
           L"BndEvt__analogDScreenTest_mod11_K2Node_ComponentBoundEvent_19_ComponentBeginOverlapSignature__DelegateSignature",
           Declared);
UE_FACT_FN(kRowDeskMod12Overlap, "mirror_slot_entry", L"analogDScreenTest_C",
           L"BndEvt__analogDScreenTest_mod12_K2Node_ComponentBoundEvent_20_ComponentBeginOverlapSignature__DelegateSignature",
           Declared);
UE_FACT_FN(kRowRadarMod1Overlap, "mirror_slot_entry", L"panel_radar_C",
           L"BndEvt__panel_radar_meshmodule1_K2Node_ComponentBoundEvent_0_ComponentBeginOverlapSignature__DelegateSignature",
           Declared);
UE_FACT_FN(kRowRadarMod2Overlap, "mirror_slot_entry", L"panel_radar_C",
           L"BndEvt__panel_radar_meshmodule2_K2Node_ComponentBoundEvent_1_ComponentBeginOverlapSignature__DelegateSignature",
           Declared);
UE_FACT_FN(kRowRadarMod3Overlap, "mirror_slot_entry", L"panel_radar_C",
           L"BndEvt__panel_radar_meshmodule3_K2Node_ComponentBoundEvent_2_ComponentBeginOverlapSignature__DelegateSignature",
           Declared);
UE_FACT_FN(kRowRadarMod4Overlap, "mirror_slot_entry", L"panel_radar_C",
           L"BndEvt__panel_radar_meshmodule4_K2Node_ComponentBoundEvent_3_ComponentBeginOverlapSignature__DelegateSignature",
           Declared);

// The drone's own take of a sack is a call of its class, not an overlap entry: a client's drone would destroy its own
// copy, a destroy that reaches the host and takes the host's sack while the host's drone never put it on.
UE_FACT_FN(kRowDroneSackOn, "mirror_slot_entry", L"drone_C", L"putSackOn", Declared);

struct Entry {
    const ue_wrap::facts::Function* row;
};
const Entry kEntries[] = {
    {&kRowDriveSlotPortOverlap},
    {&kRowDriveRackOverlap},
    {&kRowBoxOverlap},
    {&kRowReelboxTriggerOverlap},
    {&kRowTapesReelboxSmallOverlap},
    {&kRowTapesReelboxBigOverlap},
    {&kRowDeskMod1Overlap},
    {&kRowDeskMod2Overlap},
    {&kRowDeskMod3Overlap},
    {&kRowDeskMod4Overlap},
    {&kRowDeskMod5Overlap},
    {&kRowDeskMod6Overlap},
    {&kRowDeskMod7Overlap},
    {&kRowDeskMod8Overlap},
    {&kRowDeskMod9Overlap},
    {&kRowDeskMod10Overlap},
    {&kRowDeskMod11Overlap},
    {&kRowDeskMod12Overlap},
    {&kRowRadarMod1Overlap},
    {&kRowRadarMod2Overlap},
    {&kRowRadarMod3Overlap},
    {&kRowRadarMod4Overlap},
};
constexpr int kEntryCount = static_cast<int>(sizeof(kEntries) / sizeof(kEntries[0]));
// The first entries take by touch: the port, the rack, the drive box, the reel case and the tape wall's two reel boxes.
// The rest are the module slots.
constexpr int kTouchEntries = 6;
constexpr int kTagBase = 0x4D534C00;  // 'MSL' and the entry's index
constexpr int kTagSack = kTagBase + 0x80;

enum class Reg : uint8_t { Pending, Registered, Refused };
Reg g_reg[kEntryCount] = {};
bool g_registered = false;
uint64_t g_refused = 0, g_letRun = 0, g_sackRefused = 0;

// Each entry's OtherActor parameter, found by its name in the entry's own frame at its first call (a component's
// begin-overlap delegate carries it second, an actor's ReceiveActorBeginOverlap first): kUnread until then, -1 when
// the entry has none, said once.
constexpr int32_t kUnread = INT32_MIN;
int32_t g_actorOff[kEntryCount] = {};

// [dev] subject_drill=carryred: the control, whose entries run whoever carries the prop.
bool Control() {
    static const bool red =
        coop::config::ResolveEnum(::coop::config_registry::rows::subject_drill) == std::string("carryred");
    return red;
}

// Why a take is left to another machine's world.
enum class Why : uint8_t { None, CarriedProp, StreamedProp, CarriedDevice, NotHeld };
constexpr const char* kWhy[] = {"", "a prop a remote player carries", "a prop the host streams",
                                "the device a remote player carries", "a synced prop this player does not hold"};

// CLIENT, the takes by touch: what a hand carries is taken by its carrier's world, what no hand carries by the host's.
// True for a prop with an element id that this player's own grab holds neither itself nor by the device.
bool NotInThisPlayersHands(void* device, void* prop) {
    if (coop::element::Registry::Get().EidForActor(prop) == coop::element::kInvalidId) return false;
    void* const self = coop::players::Registry::Get().Local();
    return !(self && (ue_wrap::engine::IsMainPlayerGrabbing(self, prop) ||
                      ue_wrap::engine::IsMainPlayerGrabbing(self, device)));
}

sg::Verdict Refuse(void* device, void* prop, Why why) {
    const char* const what = kWhy[static_cast<size_t>(why)];
    if (Control()) {
        if (++g_letRun <= 20)
            UE_LOGW("mirror_slot_entry: [control] %ls takes %ls, %s", R::ClassNameOf(device).c_str(),
                    R::ClassNameOf(prop).c_str(), what);
        return sg::Verdict::Run;
    }
    if (++g_refused <= 20 || g_refused % 100 == 0)
        UE_LOGI("mirror_slot_entry: %ls does not take %ls, %s -- %s (%llu refused)", R::ClassNameOf(device).c_str(),
                R::ClassNameOf(prop).c_str(), what,
                why == Why::StreamedProp || why == Why::NotHeld ? "the host's world does" : "its carrier's world does",
                static_cast<unsigned long long>(g_refused));
    return sg::Verdict::Cancel;
}

// The entry and a prop that is not this world's to take: a remote player's carried prop or device (a rack or a reel case
// taking a resting prop), and on a client a synced prop in nobody's hand here. The desk's and radar panel's module entries
// ask the host's stream instead, on a client: props/module_hand judges who brought a module. Our own calls are no
// exception: a carried mirror only ever moves by the pose drive's teleport, whose overlap update fires the entry inside
// that call.
sg::Verdict OnEntryPre(const sg::Call& call) {
    auto* s = g_session.load(std::memory_order_acquire);
    if (!s || !s->connected() || !call.locals) return sg::Verdict::Run;
    const int index = call.tag - kTagBase;
    if (index < 0 || index >= kEntryCount) return sg::Verdict::Run;
    int32_t& off = g_actorOff[index];
    if (off == kUnread) {
        off = R::FindParamOffset(call.function, L"OtherActor");
        if (off < 0)
            UE_LOGE("mirror_slot_entry: %ls::%ls has no OtherActor parameter -- this entry refuses nothing",
                    kEntries[index].row->Class(), kEntries[index].row->Name());
    }
    if (off < 0) return sg::Verdict::Run;
    void* actor = *reinterpret_cast<void* const*>(call.locals + off);
    if (!actor) return sg::Verdict::Run;
    Why why = Why::None;
    if (coop::remote_prop::IsActorUnderAnyDrive(actor)) {
        why = Why::CarriedProp;
    } else if (s->role() == coop::net::Role::Client) {
        if (index >= kTouchEntries) {
            if (coop::prop_drive_stream::IsParked(actor)) why = Why::StreamedProp;
        } else if (coop::dev::guest_acts_red::Is("touch")) {
            if (coop::prop_drive_stream::IsParked(actor)) why = Why::StreamedProp;
        } else if (NotInThisPlayersHands(call.object, actor)) {
            why = Why::NotHeld;
        }
    }
    if (why == Why::None && coop::remote_prop::IsActorUnderAnyDrive(call.object)) why = Why::CarriedDevice;
    return why == Why::None ? sg::Verdict::Run : Refuse(call.object, actor, why);
}

// CLIENT: the drone's take of a sack, refused whoever carries it. The host's drone meets the host's copy and takes it for
// every peer: its state shows the sack on the drone and the sack's destroy removes the copy.
sg::Verdict OnSackPre(const sg::Call& call) {
    auto* s = g_session.load(std::memory_order_acquire);
    if (!s || !s->connected() || s->role() != coop::net::Role::Client || call.tag != kTagSack) return sg::Verdict::Run;
    if (++g_sackRefused <= 5 || g_sackRefused % 100 == 0)
        UE_LOGI("mirror_slot_entry: this client's drone does not take a sack -- the host's drone takes it (%llu refused)",
                static_cast<unsigned long long>(g_sackRefused));
    return sg::Verdict::Cancel;
}

}  // namespace

void Install(coop::net::Session* session) {
    g_session.store(session, std::memory_order_release);
    if (g_registered) return;
    g_registered = true;
    for (int32_t& off : g_actorOff) off = kUnread;
    for (int i = 0; i < kEntryCount; ++i)
        g_reg[i] = sg::WatchName(*kEntries[i].row, kTagBase + i, &OnEntryPre, nullptr)
                       ? Reg::Registered : Reg::Refused;
    if (!sg::WatchName(kRowDroneSackOn, kTagSack, &OnSackPre, nullptr) || !sg::NameWatchLive(kRowDroneSackOn, kTagSack))
        UE_LOGE("mirror_slot_entry: %ls::%ls is unwatched -- a client's drone takes sacks in its own world",
                kRowDroneSackOn.Class(), kRowDroneSackOn.Name());
    else
        UE_LOGI("mirror_slot_entry: the drone's take of its sack is watched");
    int live = 0;
    for (int i = 0; i < kEntryCount; ++i)
        if (g_reg[i] == Reg::Registered && sg::NameWatchLive(*kEntries[i].row, kTagBase + i)) ++live;
    if (live == kEntryCount) {
        UE_LOGI("mirror_slot_entry: the %d device entries are watched (a receiver port, the rack, a drive box, a reel "
                "case, the tape wall's two reel boxes, the desk's twelve module slots, the radar's four)", kEntryCount);
        return;
    }
    for (int i = 0; i < kEntryCount; ++i)
        if (g_reg[i] == Reg::Refused || !sg::NameWatchLive(*kEntries[i].row, kTagBase + i))
            UE_LOGE("mirror_slot_entry: %ls::%ls is unwatched -- that device takes a remote player's carried prop on "
                    "every peer", kEntries[i].row->Class(), kEntries[i].row->Name());
}

uint64_t Refused() { return g_refused; }

void OnDisconnect() {
    if (g_refused || g_letRun || g_sackRefused)
        UE_LOGI("mirror_slot_entry: session end -- %llu entries refused, %llu let run by the control, %llu sack takes refused",
                static_cast<unsigned long long>(g_refused), static_cast<unsigned long long>(g_letRun),
                static_cast<unsigned long long>(g_sackRefused));
    g_refused = g_letRun = g_sackRefused = 0;
}

}  // namespace coop::mirror_slot_entry
