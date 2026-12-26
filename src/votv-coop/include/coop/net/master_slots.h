// coop/net/master_slots.h -- which master servers this player can talk to, and which one they
// chose. There are exactly two slots: the official one (protocol.h's kOfficialMaster, labelled
// "Public"; a lab run's `dev.public_master_override` replaces its address) and a Custom one whose address is the `net.master_custom` row (empty = none set).
// The choice is the `net.master` row, written when the player picks a tab in the server browser.
// Every master contact that is not about an existing lobby reads the chosen slot here -- the list
// fetch, a new host's announce, the update check, the thanks list -- and a join goes through the
// chosen master too, since the list on screen is its and a lobby id means nothing on another. Our masters are independent shards (a
// lobby, its rendezvous and its relay live on one of them), so one list is shown at a time and
// only the chosen master learns the player's address. MTA divergence: its client merges replicas
// of one list (CServerBrowser.MasterServerManager.cpp); ours would merge lobbies that live apart.
// Thread-safe.

#pragma once

#include "coop/net/online_services.h"
#include "l10n/mark.h"

#include <cstdint>
#include <string>
#include <vector>

namespace coop::net::master_slots {

struct Slot {
    std::string label;   // what the browser's tab says: kOfficialLabel or kCustomLabel
    std::string url;     // the master's address in the HTTP client's grammar ("host:port" is TLS);
                         // empty for a Custom slot with no usable address
    online_services::Origin origin = online_services::Origin::Typed;   // Public for the official slot, Custom for the other
};

// A label is also the `net.master` row's value, an answer's key and a log word, so the stored text stays English;
// a screen looks it up under "master tab" where it draws it, and a name it does not know shows as it is.
inline constexpr const char* kOfficialLabel = L10N_MARK_C("master tab", "Public");
inline constexpr const char* kCustomLabel   = L10N_MARK_C("master tab", "Custom");
inline constexpr int kOfficialIndex = 0;
inline constexpr int kCustomIndex   = 1;

// Where a player sets the Custom address, as the browser's notice says it: the row of the mod's settings section.
inline constexpr const char* kCustomMasterPlace = L10N_MARK("Settings > Multiplayer: Connection > Custom master server");

// The two slots for a Custom address text: the official one, then Custom, whose url is the text
// (a path after the port dropped, as the HTTP client drops it) or empty when the text is empty or
// not an address the client can dial; then `rejected` says why. Pure.
std::vector<Slot> Compose(const std::string& customText, std::string* rejected);

// How an old multivoid.ini's retired `net.masters` list reads: a comma-separated list of
// `label=address` entries, `default` standing for the official masters. The first entry whose host
// is not the project's own is the player's custom master; empty when there is none. `label`, when
// asked, gets that entry's label ("" for a bare address). Pure.
std::string FirstCustomOfOldList(const std::string& oldList, std::string* label = nullptr);

// Reads the rows and settles the selection, logging the slots once. Idempotent, and every
// accessor below runs it on first use, so no reader depends on boot order. A Custom address from
// the environment is a test's: it is the slot shown at the start whether or not it is usable, so a
// test's client never reaches production unasked (an unusable one dials nothing, and every contact
// fails where it is made), and a tab click on that run is not written to the ini. A test's Public
// slot answers at the `dev.public_master_override` address instead of the production one (an
// unusable one leaves the slot with no address), so a lab run reaches production on neither tab.
void Init();

// While the online-services switch is off the Public slot comes back with an empty url, read live on each call
// (the stored slots keep the real one); the Custom slot is never touched by the switch.
std::vector<Slot> List();
int  SelectedIndex();
Slot Selected();

// The player chose slot `index`: it becomes current and, when the Custom address is not a test's
// from the environment, its label is written to the ini -- file I/O, so a click's cost, not a
// tick's. False for an index out of range.
bool Select(int index);

// Why slot `index` has no address to contact, for the browser's notice; None when it has one. Public: the
// switch is off (OnlineServicesOff, read live), else its dev override was set but cannot be dialled (Rejected).
// Custom, which never reads the switch: Rejected (its text was set but is not an address the client can dial)
// or Empty (none set).
enum class OffReason : uint8_t { None, Empty, Rejected, OnlineServicesOff };
OffReason Reason(int index);

// Which slot's address `url` is, by the slot that produced it: the Custom slot's address wins (so a Custom
// address equal to ours stays the player's own), then the Public slot's stored address, else Typed.
online_services::Origin OriginOf(const std::string& url);

// True when a contact to master address `url` is the Public slot's and the online-services switch is off. An EMPTY
// url is the Public slot's too when the chosen slot is Public with the switch off (Selected() hands out no address
// then), and not when the chosen slot is a Custom one with none set. Any thread; no contact.
bool ServicesOffFor(const std::string& url);

// The first time per tag since the switch last changed, when the chosen slot is the Public one with the switch off:
// logs `online: <tag> not started: online services off`. Returns whether it is off, so a caller says it and stops.
// Any thread.
bool SayIfOff(const char* tag);

// Slot `index`'s stored address, whether the switch is on or off (Selected() and List() hide the Public one while off):
// the key a cache of that master's word is kept under. Empty for an index out of range. Never a contact.
std::string StoredUrl(int index);

// Whether Select writes the choice to the ini: false while the Custom address is the environment's.
bool ChoiceIsRemembered();

// How a log line that names a master or an endpoint on a master's host prints it: the matching slot's label, so such a line
// does not spell out an address the player did not type; else endpoint_log::LogEndpoint.
std::string LogName(const std::string& endpoint);

// The signaling relay on the chosen master's host, for a P2P session dialled with no master in
// the loop (a test, or a `gen:` line); empty when the chosen slot has no address. A lobby's own
// rendezvous comes from its master's answer.
std::string DefaultSignalingUrl();

}  // namespace coop::net::master_slots
