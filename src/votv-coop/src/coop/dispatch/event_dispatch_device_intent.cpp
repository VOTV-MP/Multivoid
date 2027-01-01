// coop/dispatch/event_dispatch_device_intent.cpp -- the reliable-kind case bodies of the presses on the station's fixed
// devices: a client asks the HOST to use a door, a security camera, a keypad, the coffee maker, the drive eraser, the
// drone console, the main desk or the base computer (its tab, its power button, the reset of its loose parts); the
// words of the computer's photo album go both ways. The
// switch below is the family's membership declaration; nothing re-lists it.
//
// Read the case for its gate: most are CLIENT->HOST and are checked here or in the module, and EraserPressIntent,
// DeskVerb and DeskPingVerdict carry the host's answer as well. Family contract per coop/dispatch/event_dispatch.h:
// returns true iff msg.kind is in this family.

#include "event_dispatch.h"  // co-located private header (src tree, not include/)

#include "coop/interactables/camera_toggle_intent.h"  // CLIENT->HOST use of a security camera, or its laptop light button
#include "coop/interactables/door_verb_intent.h"  // CLIENT->HOST press, hit or pry of a base door
#include "coop/interactables/keypad_verbs.h"  // CLIENT->HOST digit, submit, cancel, keycard, reset
#include "coop/interactables/laptop_camera.h"  // CLIENT->HOST what the PC's user did to its cameras
#include "coop/interactables/laptop_tab.h"  // CLIENT->HOST the PC user's tab
#include "coop/interactables/laptop_power_intent.h"  // CLIENT->HOST press of the base computer's power button
#include "coop/interactables/laptop_parts_reset.h"   // CLIENT->HOST reset of the base computer's loose parts
#include "coop/interactables/drone_call_intent.h"  // CLIENT->HOST press of the drone console
#include "coop/interactables/eraser_press_intent.h"  // CLIENT->HOST press of the drive eraser; HOST->CLIENT its show
#include "coop/interactables/desk_ping_sync.h"    // a ping's verdict on the main desk, and its answers
#include "coop/interactables/desk_verb_intent.h"  // a press on the main desk's save family, and its answers
#include "coop/interactables/coffee_intent.h"
#include "coop/photo/album_host.h"  // a guest's word about the photo album
#include "coop/photo/album_sync.h"  // the host's words about it

#include "ue_wrap/core/log.h"

#include <cmath>
#include <cstring>

namespace coop::event_feed {

bool HandleDeviceIntentEvent(net::Session& session,
                             const net::Session::ReliableMessage& msg) {
    switch (msg.kind) {
    case net::ReliableKind::DoorVerbIntent: {
        // CLIENT->HOST: a client pressed, hit or pried a base door, and the host runs the same entry
        // verb on its own copy. The door's resolve, the reach and the rate live in the module; the
        // format lives here. coop::door_verb_intent::OnDoorVerbIntent.
        if (session.role() != net::Role::Host) {
            UE_LOGW("event_feed: DoorVerbIntent received on a client -- dropping");
            break;
        }
        if (msg.senderPeerSlot < 1 || msg.senderPeerSlot >= net::kMaxPeers) {
            UE_LOGW("event_feed: DoorVerbIntent from invalid senderPeerSlot=%d -- dropping",
                    msg.senderPeerSlot);
            break;
        }
        if (msg.payloadLen < sizeof(net::DoorVerbIntentPayload)) {
            UE_LOGW("event_feed: DoorVerbIntent payload too short (%zu < %zu)",
                    static_cast<size_t>(msg.payloadLen), sizeof(net::DoorVerbIntentPayload));
            break;
        }
        net::DoorVerbIntentPayload p{};
        std::memcpy(&p, msg.payload, sizeof(p));
        // The trust boundary: one of the three verbs, and a damage a door's body can take -- finite
        // and not negative, since it becomes the panels' interpolation speed.
        if (p.verb > net::door_verb::kPry) {
            UE_LOGW("event_feed: DoorVerbIntent verb=%u out of range -- dropping",
                    static_cast<unsigned>(p.verb));
            break;
        }
        if (!std::isfinite(p.damage) || p.damage < 0.f) {
            UE_LOGW("event_feed: DoorVerbIntent damage=%f unusable -- dropping",
                    static_cast<double>(p.damage));
            break;
        }
        coop::door_verb_intent::OnDoorVerbIntent(session, p,
                                                 static_cast<uint8_t>(msg.senderPeerSlot));
        break;
    }
    case net::ReliableKind::CameraToggleIntent: {
        // CLIENT->HOST: a client used a security camera or pressed the laptop's camera-light button,
        // and the host sets the bit to the value that client wanted. The camera's resolve, the reach
        // and the rate live in the module; the format lives here.
        // coop::camera_toggle_intent::OnCameraToggleIntent.
        if (session.role() != net::Role::Host) {
            UE_LOGW("event_feed: CameraToggleIntent received on a client -- dropping");
            break;
        }
        if (msg.senderPeerSlot < 1 || msg.senderPeerSlot >= net::kMaxPeers) {
            UE_LOGW("event_feed: CameraToggleIntent from invalid senderPeerSlot=%d -- dropping",
                    msg.senderPeerSlot);
            break;
        }
        if (msg.payloadLen < sizeof(net::CameraToggleIntentPayload)) {
            UE_LOGW("event_feed: CameraToggleIntent payload too short (%zu < %zu)",
                    static_cast<size_t>(msg.payloadLen), sizeof(net::CameraToggleIntentPayload));
            break;
        }
        net::CameraToggleIntentPayload p{};
        std::memcpy(&p, msg.payload, sizeof(p));
        // The trust boundary: one of the two bits, and a value that is a bool.
        if (p.bit > net::camera_toggle::kLight || p.desired > 1) {
            UE_LOGW("event_feed: CameraToggleIntent bit=%u desired=%u out of range -- dropping",
                    static_cast<unsigned>(p.bit), static_cast<unsigned>(p.desired));
            break;
        }
        coop::camera_toggle_intent::OnCameraToggleIntent(session, p,
                                                         static_cast<uint8_t>(msg.senderPeerSlot));
        break;
    }
    case net::ReliableKind::LaptopTabReport: {
        // CLIENT->HOST: the peer holding the PC's claim switched the laptop widget's tab. Whether the sender holds
        // the claim, the index against the host's own switcher and the pace live in the module; the format lives
        // here. coop::laptop_tab::OnReport.
        if (session.role() != net::Role::Host) {
            UE_LOGW("event_feed: LaptopTabReport received on a client -- dropping");
            break;
        }
        if (msg.senderPeerSlot < 1 || msg.senderPeerSlot >= net::kMaxPeers) {
            UE_LOGW("event_feed: LaptopTabReport from invalid senderPeerSlot=%d -- dropping",
                    msg.senderPeerSlot);
            break;
        }
        if (msg.payloadLen < sizeof(net::LaptopTabPayload)) {
            UE_LOGW("event_feed: LaptopTabReport payload too short (%zu < %zu)",
                    static_cast<size_t>(msg.payloadLen), sizeof(net::LaptopTabPayload));
            break;
        }
        net::LaptopTabPayload p{};
        std::memcpy(&p, msg.payload, sizeof(p));
        coop::laptop_tab::OnReport(session, p, static_cast<uint8_t>(msg.senderPeerSlot));
        break;
    }
    case net::ReliableKind::LaptopCameraReport: {
        // CLIENT->HOST: what the PC's user did to the laptop's cameras. The claim, the values and the answer are the
        // module's; the format lives here. coop::laptop_camera::OnReport.
        if (session.role() != net::Role::Host) {
            UE_LOGW("event_feed: LaptopCameraReport received on a client -- dropping");
            break;
        }
        if (msg.senderPeerSlot < 1 || msg.senderPeerSlot >= net::kMaxPeers) {
            UE_LOGW("event_feed: LaptopCameraReport from invalid senderPeerSlot=%d -- dropping",
                    msg.senderPeerSlot);
            break;
        }
        if (msg.payloadLen != sizeof(net::LaptopCameraPayload)) {
            UE_LOGW("event_feed: LaptopCameraReport payload of %zu bytes, not %zu -- dropping",
                    static_cast<size_t>(msg.payloadLen), sizeof(net::LaptopCameraPayload));
            break;
        }
        net::LaptopCameraPayload p{};
        std::memcpy(&p, msg.payload, sizeof(p));
        coop::laptop_camera::OnReport(session, p, static_cast<uint8_t>(msg.senderPeerSlot));
        break;
    }
    case net::ReliableKind::AlbumAsk:
    case net::ReliableKind::AlbumState: {
        // The photo album's words: a guest's go to the host's judge (coop::album_host::OnAsk), the host's to the guest's
        // album (coop::album_sync::OnState). The values are the modules'.
        const bool ask = msg.kind == net::ReliableKind::AlbumAsk;
        if (msg.payloadLen != sizeof(net::AlbumPayload) || msg.senderPeerSlot < 0 || msg.senderPeerSlot >= net::kMaxPeers) {
            UE_LOGW("event_feed: %s of %zu bytes from senderPeerSlot=%d -- dropping", ask ? "AlbumAsk" : "AlbumState",
                    static_cast<size_t>(msg.payloadLen), msg.senderPeerSlot);
            break;
        }
        net::AlbumPayload p{};
        std::memcpy(&p, msg.payload, sizeof(p));
        if (ask)
            coop::album_host::OnAsk(session, p, static_cast<uint8_t>(msg.senderPeerSlot));
        else
            coop::album_sync::OnState(session, p, static_cast<uint8_t>(msg.senderPeerSlot));
        break;
    }
    case net::ReliableKind::LaptopPowerIntent:
        // CLIENT->HOST: the role, slot, length and value checks are the module's.
        coop::laptop_power_intent::OnReliable(session, msg.payload, msg.payloadLen, msg.senderPeerSlot);
        break;
    case net::ReliableKind::PcPartsResetIntent:
        // CLIENT->HOST: the role, slot, length and value checks are the module's.
        coop::laptop_parts_reset::OnReliable(session, msg.payload, msg.payloadLen, msg.senderPeerSlot);
        break;
    case net::ReliableKind::KeypadIntent: {
        // CLIENT->HOST: a client typed, submitted, cancelled, swiped a keycard or used a pass changer
        // on a keypad, and the host runs the verb on its own copy. The keypad's resolve, the reach,
        // the held item and the rate live in the module; the format lives here.
        // coop::keypad_verbs::OnKeypadIntent.
        if (session.role() != net::Role::Host) {
            UE_LOGW("event_feed: KeypadIntent received on a client -- dropping");
            break;
        }
        if (msg.senderPeerSlot < 1 || msg.senderPeerSlot >= net::kMaxPeers) {
            UE_LOGW("event_feed: KeypadIntent from invalid senderPeerSlot=%d -- dropping",
                    msg.senderPeerSlot);
            break;
        }
        if (msg.payloadLen < sizeof(net::KeypadIntentPayload)) {
            UE_LOGW("event_feed: KeypadIntent payload too short (%zu < %zu)",
                    static_cast<size_t>(msg.payloadLen), sizeof(net::KeypadIntentPayload));
            break;
        }
        net::KeypadIntentPayload p{};
        std::memcpy(&p, msg.payload, sizeof(p));
        // The trust boundary: a known verb, and a digit that is one.
        if (p.verb > net::keypad_intent::kMax ||
            (p.verb == net::keypad_intent::kDigit && p.arg > 9)) {
            UE_LOGW("event_feed: KeypadIntent verb=%u arg=%u out of range -- dropping",
                    static_cast<unsigned>(p.verb), static_cast<unsigned>(p.arg));
            break;
        }
        coop::keypad_verbs::OnKeypadIntent(session, p, static_cast<uint8_t>(msg.senderPeerSlot));
        break;
    }
    case net::ReliableKind::CoffeeActionIntent: {
        if (session.role() != net::Role::Host || msg.senderPeerSlot < 1 || msg.senderPeerSlot >= net::kMaxPeers) {
            UE_LOGW("event_feed: CoffeeActionIntent dropped (role or sender slot %d)", msg.senderPeerSlot);
            break;
        }
        net::CoffeeActionIntentPayload p{};
        if (msg.payloadLen != sizeof(p)) { coop::coffee_intent::CountDropped(coop::coffee_intent::Drop::Size); break; }
        std::memcpy(&p, msg.payload, sizeof(p));
        if (p.key.len > sizeof(p.key.data)) { coop::coffee_intent::CountDropped(coop::coffee_intent::Drop::Key); break; }
        coop::coffee_intent::OnAction(session, p, static_cast<uint8_t>(msg.senderPeerSlot));
        break;
    }
    case net::ReliableKind::EraserPressIntent: {
        // CLIENT->HOST: a client pressed the drive eraser's delete button; the host tests the sender's reach, waits for
        // its slot to hold the named drive and presses it. HOST->CLIENT: what the host's eraser did, for this peer's
        // eraser to show (coop::eraser_press_intent::OnEraserPressIntent).
        const bool fromClient = session.role() == net::Role::Host && msg.senderPeerSlot >= 1 &&
                                msg.senderPeerSlot < net::kMaxPeers;
        const bool fromHost = session.role() == net::Role::Client && msg.senderPeerSlot == 0;
        if ((!fromClient && !fromHost) || msg.payloadLen < sizeof(net::EraserPressIntentPayload)) {
            UE_LOGW("event_feed: EraserPressIntent dropped (role, sender slot %d or length %zu)", msg.senderPeerSlot,
                    static_cast<size_t>(msg.payloadLen));
            break;
        }
        net::EraserPressIntentPayload p{};
        std::memcpy(&p, msg.payload, sizeof(p));
        coop::eraser_press_intent::OnEraserPressIntent(session, p, static_cast<uint8_t>(msg.senderPeerSlot));
        break;
    }
    case net::ReliableKind::DroneFlyIntent: {
        // CLIENT->HOST drone request: a client pressed the keyboard or leave-timer face. The
        // console is not named -- it is baked into the level and no lane keys it -- so the host
        // resolves the one the sender stands at from its own world and re-tests the lid there,
        // then runs the button's own verb. That resolve, the lid and the rate live in the module;
        // the format lives here.
        // coop::drone_call_intent::OnDroneFlyIntent.
        if (session.role() != net::Role::Host) {
            UE_LOGW("event_feed: DroneFlyIntent received on a client -- dropping");
            break;
        }
        if (msg.senderPeerSlot < 1 || msg.senderPeerSlot >= net::kMaxPeers) {
            UE_LOGW("event_feed: DroneFlyIntent from invalid senderPeerSlot=%d -- dropping",
                    msg.senderPeerSlot);
            break;
        }
        if (msg.payloadLen < sizeof(net::DroneFlyIntentPayload)) {
            UE_LOGW("event_feed: DroneFlyIntent payload too short (%zu < %zu)",
                    static_cast<size_t>(msg.payloadLen), sizeof(net::DroneFlyIntentPayload));
            break;
        }
        net::DroneFlyIntentPayload p{};
        std::memcpy(&p, msg.payload, sizeof(p));
        if (p.verb > net::drone_verb::kMax) {
            UE_LOGW("event_feed: DroneFlyIntent verb=%u has no lane -- dropping",
                    static_cast<unsigned>(p.verb));
            break;
        }
        UE_LOGI("[DRONE-CALL] RECEIVED slot=%d", msg.senderPeerSlot);
        coop::drone_call_intent::OnDroneFlyIntent(session, p,
                                                  static_cast<uint8_t>(msg.senderPeerSlot));
        break;
    }
    case net::ReliableKind::DeskVerb: {
        // CLIENT->HOST a press on the desk's save family its gate refused; HOST->that CLIENT the verdict and a
        // decode's profile stat. The identity, the reach and the rate live
        // in the module, the format here. coop::desk_verb_intent.
        if (msg.payloadLen < sizeof(net::DeskVerbPayload)) {
            UE_LOGW("event_feed: DeskVerb payload too short (%zu < %zu)",
                    static_cast<size_t>(msg.payloadLen), sizeof(net::DeskVerbPayload));
            break;
        }
        net::DeskVerbPayload p{};
        std::memcpy(&p, msg.payload, sizeof(p));
        coop::desk_verb_intent::OnMessage(session, p, msg.senderPeerSlot);
        break;
    }
    case net::ReliableKind::DeskPingVerdict: {
        // CLIENT->HOST the verdict of a ping its gate refused; HOST->that CLIENT a refusal or the find. The
        // priming, the refusals and the answers live in the module, the format here. coop::desk_ping_sync.
        if (msg.payloadLen < sizeof(net::DeskPingVerdictPayload)) {
            UE_LOGW("event_feed: DeskPingVerdict payload too short (%zu < %zu)",
                    static_cast<size_t>(msg.payloadLen), sizeof(net::DeskPingVerdictPayload));
            break;
        }
        net::DeskPingVerdictPayload p{};
        std::memcpy(&p, msg.payload, sizeof(p));
        coop::desk_ping_sync::OnMessage(session, p, msg.senderPeerSlot);
        break;
    }
    default:
        return false;  // not a device-intent kind -> event_feed tries the next family
    }
    return true;  // a device-intent kind was matched (processed or validation-dropped)
}

}  // namespace coop::event_feed
