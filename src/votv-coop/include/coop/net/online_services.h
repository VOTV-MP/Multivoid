// coop/net/online_services.h -- the one switch over the PUBLIC services (our master, our relays, and
// the STUN and TURN our master hands out), and the backstop that refuses a contact to them while it
// is off. An address the player typed is their own consent and is never governed here. The switch
// is the `net.online_services` row; it governs contacts that START, so a session already under way
// keeps its own. Any thread.

#pragma once

#include <cstdint>

namespace coop::net::online_services {

// Subscribes to the row, then reads it into the mirror below. Idempotent; On() runs it on first use.
void Init();

// The switch, from an atomic mirror the row's subscriber keeps. Any thread.
bool On();

// `fn` is called each time the switch changes, from the row's subscriber (the game thread, through the config
// notifier) after the mirror holds the new value. A listener registered twice is called once.
void OnChange(void (*fn)());

// Which slot produced an address: Public = our master, our relays, the STUN/TURN our master handed
// out; Custom = the player's Custom master; Typed = an address typed into net.signaling, net.stun or
// net.turn*.
enum class Origin : uint8_t { Public, Custom, Typed };

// One contact, as the backstop sees it.
struct Contact {
    const char* tag;            // names the caller in a log line (a literal)
    bool sessionOwned = false;  // a request a running session makes for itself: heartbeat, visibility,
                                // leave, its signaling
};

// False exactly when `origin` is Public, the switch is off and the contact is not the running
// session's own; then logs `online: LEAK <tag>` once per tag. Firing means a caller failed to stop
// earlier: it is a defect detector, never a filter.
bool MayContact(Origin origin, const Contact& contact);

// How many `online: LEAK` lines MayContact has said since the process began, so a drill sees one in-process the moment it is
// said. Any thread.
uint32_t LeakCount();

}  // namespace coop::net::online_services
