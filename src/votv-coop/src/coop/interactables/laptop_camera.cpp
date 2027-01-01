// coop/interactables/laptop_camera.cpp -- see coop/interactables/laptop_camera.h. The watches on the game's own
// functions and the lane's entries, each handed to the role's side: laptop_camera_host or laptop_camera_client, both on
// laptop_camera_words.

#include "coop/interactables/laptop_camera.h"

#include "laptop_camera_client.h"  // co-located private headers (src tree, not include/)
#include "laptop_camera_host.h"
#include "laptop_camera_words.h"

#include "coop/interactables/device_occupancy.h"
#include "coop/interactables/interactable_sync.h"
#include "coop/net/session.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/devices/security_camera.h"
#include "ue_wrap/engine/world_identity.h"
#include "ue_wrap/facts/function_row.h"

#include <atomic>

namespace coop::laptop_camera {
namespace {

namespace sg = ue_wrap::script_gate;
namespace SC = ue_wrap::security_camera;
namespace IS = coop::interactable_sync;
namespace DO = coop::device_occupancy;
namespace wire = words::wire;

// The one body that lights a camera: the camera slot's button calls it, and it puts out the camera the widget had.
UE_FACT_FN(kRowSetCam, "laptop_camera", L"ui_laptop_C", L"setCam", Declared);
// The two bodies that turn a camera: a slider's drag, and the remote-control module's keys, on every frame.
UE_FACT_FN(kRowSetAngle, "laptop_camera", L"prop_camera_bad_C", L"setAngle", Declared);
UE_FACT_FN(kRowAddAngle, "laptop_camera", L"prop_camera_bad_C", L"addAngle", Declared);
// A camera's own load rewrites its aim and its name.
UE_FACT_FN(kRowLoadData, "laptop_camera", L"prop_camera_bad_C", L"loadData", Declared);
// The name box of a camera's slot writes the name when its text is committed, or it loses the focus.
UE_FACT_FN(kRowNameCommit, "laptop_camera", L"uicomp_camSlot_C",
           L"BndEvt__umg_camSlot_EditableTextBox_342_K2Node_ComponentBoundEvent_2_OnEditableTextBoxCommittedEvent__DelegateSignature",
           Declared);
// The cursed camera's tick, whose night roll writes a random name.
UE_FACT_FN(kRowCursedTick, "laptop_camera", L"prop_camera_cursed_C", L"ReceiveTick", Declared);

constexpr int kTagNameCommit = 0x4C434E4D;  // 'LCNM'
constexpr int kTagCursedTick = 0x4C434354;  // 'LCCT'
constexpr int kTagSetCam = 0x4C43504B;    // 'LCPK'
constexpr int kTagSetAngle = 0x4C43414E;  // 'LCAN'
constexpr int kTagAddAngle = 0x4C434144;  // 'LCAD'
constexpr int kTagLoadData = 0x4C434C44;  // 'LCLD'

std::atomic<coop::net::Session*> g_session{nullptr};

coop::net::Session* Running() {
    auto* s = g_session.load(std::memory_order_acquire);
    return s && s->running() ? s : nullptr;
}

bool IsHost(const coop::net::Session& s) { return s.role() == coop::net::Role::Host; }

bool Changed(coop::net::Session& s, void* cam, uint8_t bit) {
    return IsHost(s) ? host::Changed(s, cam, bit) : client::Changed(s, cam, bit);
}

// The post of setCam. A viewer's machine never runs it (its createRC binds keys), and the lane's apply never calls it.
void OnSetCam(const sg::Call& call) {
    coop::net::Session* s = Running();
    if (!s || !DO::LocalHolds(words::kClaim)) return;
    void* cam = SC::LaptopCamOf(call.object);
    if (!cam) return;  // a drone: the game leaves the last camera lit, and so does the lane
    words::SeeAim(cam);
    if (IsHost(*s)) host::Pick(*s, cam);
    else client::Pick(*s, cam);
}

// The post of setAngle and addAngle.
void OnAim(const sg::Call& call) {
    if (words::Applying()) return;
    coop::net::Session* s = Running();
    if (!s || !DO::LocalHolds(words::kClaim)) return;
    words::Aim now;
    if (!words::ReadAim(call.object, now) || words::AimTold(call.object, now)) return;
    if (Changed(*s, call.object, wire::kChangedAim)) words::TellAim(call.object, now);
}

// The post of a slot's name box commit. A drone's slot holds no camera.
void OnNameCommit(const sg::Call& call) {
    coop::net::Session* s = Running();
    if (!s || !DO::LocalHolds(words::kClaim)) return;
    if (void* cam = SC::SlotCamOf(call.object)) Changed(*s, cam, wire::kChangedName);
}

void OnCursedTick(const sg::Call& call) {
    coop::net::Session* s = Running();
    if (s && IsHost(*s)) host::OnCursedTick(*s, call.object);
}

void OnLoadData(const sg::Call& call) {
    coop::net::Session* s = Running();
    if (s && !IsHost(*s)) client::OnLoadData(call.object);
}

// Both camera indexes were rebuilt.
void OnIndexed() {
    coop::net::Session* s = Running();
    if (!s) return;
    if (IsHost(*s)) host::OnIndexed(*s);
    else if (s->connected()) client::OnIndexed(*s);
}

// What was known of a world's cameras goes with it.
void OnWorldChange() noexcept {
    words::ForgetLit();
    words::ForgetCameras();
    host::OnWorldChange();
    client::OnWorldChange();
}

struct Watch { const ue_wrap::facts::Function* row; int tag; sg::PostFn post; };
const Watch kWatches[] = {
    { &kRowSetCam, kTagSetCam, &OnSetCam },
    { &kRowSetAngle, kTagSetAngle, &OnAim },
    { &kRowAddAngle, kTagAddAngle, &OnAim },
    { &kRowLoadData, kTagLoadData, &OnLoadData },
    { &kRowNameCommit, kTagNameCommit, &OnNameCommit },
    { &kRowCursedTick, kTagCursedTick, &OnCursedTick },
};
constexpr int kWatchCount = static_cast<int>(sizeof(kWatches) / sizeof(kWatches[0]));
// Each watch registers once: a refusal (a full gate table) is final, and said once.
enum class Reg : uint8_t { Pending, Registered, Refused };
Reg g_reg[kWatchCount] = {};

void RegisterWatches() {
    bool fresh = false;
    for (int i = 0; i < kWatchCount; ++i) {
        if (g_reg[i] != Reg::Pending) continue;
        fresh = true;
        if (sg::WatchName(*kWatches[i].row, kWatches[i].tag, nullptr, kWatches[i].post)) {
            g_reg[i] = Reg::Registered;
            continue;
        }
        g_reg[i] = Reg::Refused;
        UE_LOGE("laptop_camera: the script-body gate refused the watch on '%ls' -- for the rest of this process what "
                "it changes on a camera is not shown to the others", kWatches[i].row->Name());
    }
    if (!fresh) return;
    int live = 0;
    for (int i = 0; i < kWatchCount; ++i) {
        if (g_reg[i] == Reg::Registered && sg::NameWatchLive(*kWatches[i].row, kWatches[i].tag)) ++live;
    }
    if (live == kWatchCount) {
        UE_LOGI("laptop_camera: the camera watches are registered (%d)", live);
    } else {
        UE_LOGE("laptop_camera: %d of %d camera watches are dead (refused, or judged dead by the gate)",
                kWatchCount - live, kWatchCount);
    }
}

}  // namespace

void Install(coop::net::Session* session) {
    g_session.store(session, std::memory_order_release);
    ue_wrap::world_identity::AddWorldChangeListener(&OnWorldChange);
    IS::SetCameraIndexedListener(&OnIndexed);
    RegisterWatches();
}

void Tick(coop::net::Session& session) {
    words::FlushRefusals();
    if (!session.running()) return;
    if (IsHost(session)) host::Tick(session);
    else client::Tick(session);
}

void OnReport(coop::net::Session& session, const coop::net::LaptopCameraPayload& p, uint8_t senderSlot) {
    if (!IsHost(session)) return;
    if (senderSlot < 1 || senderSlot >= coop::net::kMaxPeers) return;
    host::OnReport(session, p, senderSlot);
}

void OnState(coop::net::Session& session, const coop::net::LaptopCameraPayload& p, uint8_t senderSlot) {
    if (session.role() != coop::net::Role::Client) return;
    if (senderSlot != 0) {
        words::Refuse(senderSlot, "a camera state from a slot other than the host's");
        return;
    }
    client::OnState(p);
}

void QueueConnectBroadcastForSlot(int peerSlot) {
    coop::net::Session* s = Running();
    if (!s || !IsHost(*s)) return;
    if (peerSlot < 1 || peerSlot >= static_cast<int>(coop::net::kMaxPeers)) return;
    host::QueueConnectBroadcastForSlot(*s, peerSlot);
}

void OnPeerLeft(int slot) {
    if (slot < 1 || slot >= static_cast<int>(coop::net::kMaxPeers)) return;
    host::OnPeerLeft(slot);
}

void OnDisconnect(coop::subsystems::DisconnectEdge edge) {
    words::ClearRefusals();
    words::ForgetCameras();
    host::OnDisconnect(edge);
    client::OnDisconnect();
    if (edge != coop::subsystems::DisconnectEdge::LastPeerLeft) words::ForgetLit();  // the host keeps what is lit
}

namespace dev {
Reads Read() { return Reads{host::Judged(), client::Applied(), host::Waiting() + client::Waiting()}; }
std::wstring LitKey() { return words::LitKey(); }
bool JoinWordApplied(const std::wstring& key) { return client::JoinWordApplied(key); }
uint32_t HeldForKey() { return client::HeldForKey(); }
}  // namespace dev

}  // namespace coop::laptop_camera
