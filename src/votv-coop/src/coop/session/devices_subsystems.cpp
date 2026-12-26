// coop/session/devices_subsystems.cpp -- see coop/session/devices_subsystems.h.

#include "coop/session/devices_subsystems.h"

#include "coop/dev/perf_probe.h"
#include "coop/interactables/comp_sync.h"
#include "coop/interactables/console_state_sync.h"
#include "coop/interactables/device_occupancy.h"
#include "coop/interactables/floppybox_sync.h"  // the disc crate LIFO lane
#include "coop/interactables/laptop_buffer_sync.h"  // the PC buffer quad lane
#include "coop/interactables/laptop_power.h"  // the base computer's power level
#include "coop/interactables/laptop_power_intent.h"  // a client's press of its power button
#include "coop/interactables/laptop_parts_reset.h"   // a client's reset of the computer's loose parts
#include "coop/interactables/laptop_tab.h"  // the tab the PC's user is on
#include "coop/interactables/meadow_db_sync.h"  // meadow signal-DB mirror (multiset shadow + join seed)
#include "coop/interactables/oven_progress_sync.h"  // the oven's screws and lid
#include "coop/interactables/portable_pc_lid.h"  // the portable PC's lid lane
#include "coop/interactables/signal_catch_sync.h"
#include "coop/interactables/signal_sync.h"
#include "coop/photo/album_sync.h"
#include "coop/photo/photo_delivery_hold.h"
#include "coop/photo/photo_story.h"
#include "coop/photo/photo_trip.h"
#include "coop/photo/photography_plus_sync.h"
#include "coop/props/container_contents_sync.h"  // the world-container GObjStack slice
#include "coop/props/container_view_close.h"  // a view into a container ends where the player's reach does
#include "coop/props/prop_save_data.h"
#include "coop/props/record_feeder.h"   // the per-peer feeder of a key too big for the blob lane
#include "coop/session/desk_subsystems.h"
#include "coop/world/email_sync.h"
#include "ue_wrap/core/walk_timer.h"  // per-sync [WALK-TIME] attribution (diagnostic)

namespace coop::subsystems::devices {

void Tick(coop::net::Session& session) {
    namespace PP = coop::dev::perf_probe;
    { PP::Scope _s{PP::Bucket::Interactable}; ue_wrap::ScopedWalkTimer _w{"sync:laptop_tab"}; coop::laptop_tab::Tick(session); }  // the tab watches until live, the refusal window, and a tab report owed by its pace; BEFORE the occupancy poll, so a leaving user's last tab goes ahead of the claim's release
    { PP::Scope _s{PP::Bucket::Interactable}; ue_wrap::ScopedWalkTimer _w{"sync:device_occupancy"}; coop::device_occupancy::Tick(); }  // device occupancy: activeInterface edge poll + pending claim retry
    { PP::Scope _s{PP::Bucket::Interactable}; ue_wrap::ScopedWalkTimer _w{"sync:console_state"}; coop::console_state_sync::Tick(); }  // signal-catcher: host sky poll / client mirror sweep / desk + dish owner streams
    { PP::Scope _s{PP::Bucket::Interactable}; ue_wrap::ScopedWalkTimer _w{"sync:signal_catch"}; coop::signal_catch_sync::Tick(); }  // the catch and cleared detectors, 1 Hz
    { PP::Scope _s{PP::Bucket::Interactable}; ue_wrap::ScopedWalkTimer _w{"sync:propsave"}; coop::prop_save_data::Drive(); }  // budgeted park applies + the 1 Hz assembler sweep
    { PP::Scope _s{PP::Bucket::Interactable}; ue_wrap::ScopedWalkTimer _w{"sync:recordFeeder"}; coop::props::record_feeder::Tick(); }  // a key too big for the blob lane: one turn per peer and lane, O(1) when idle
    { PP::Scope _s{PP::Bucket::Interactable}; ue_wrap::ScopedWalkTimer _w{"sync:laptop_intent"}; coop::laptop_power_intent::Tick(session); }  // HOST: the queued power presses, each sender at its rate
    { PP::Scope _s{PP::Bucket::Interactable}; ue_wrap::ScopedWalkTimer _w{"sync:parts_reset"}; coop::laptop_parts_reset::Tick(session); }  // HOST: the queued resets of the computer's parts, each sender at its rate
    { PP::Scope _s{PP::Bucket::Interactable}; ue_wrap::ScopedWalkTimer _w{"sync:laptop_power"}; coop::laptop_power::Tick(session); }  // CLIENT: the computer against the host's level, after an edge
    { PP::Scope _s{PP::Bucket::Interactable}; ue_wrap::ScopedWalkTimer _w{"sync:pc_lid"}; coop::portable_pc_lid::Tick(); }  // the lid's watch until live, then the held lid edges (1 Hz while any)
    { PP::Scope _s{PP::Bucket::Interactable}; ue_wrap::ScopedWalkTimer _w{"sync:laptop_quad"}; coop::laptop_buffer_sync::Tick(); }  // quad int pre-filter poll (4 Hz)
    { PP::Scope _s{PP::Bucket::Interactable}; ue_wrap::ScopedWalkTimer _w{"sync:floppybox"}; coop::floppybox_sync::Tick(); }  // box sweep (1 Hz)
    { PP::Scope _s{PP::Bucket::Interactable}; ue_wrap::ScopedWalkTimer _w{"sync:containerContents"}; coop::props::container_contents_sync::Tick(); }  // edge-driven dirty drain (4 Hz gate)
    { PP::Scope _s{PP::Bucket::Interactable}; ue_wrap::ScopedWalkTimer _w{"sync:containerView"}; coop::props::container_view_close::Tick(); }  // a client's view into a container, closed out of reach
    coop::subsystems::desk::Tick();
    { PP::Scope _s{PP::Bucket::Interactable}; ue_wrap::ScopedWalkTimer _w{"sync:email"}; coop::email_sync::Tick(); }  // email shadow poll (1 Hz; appends -> chunked broadcast, shrinks -> content-keyed deletes)
    { PP::Scope _s{PP::Bucket::Interactable}; ue_wrap::ScopedWalkTimer _w{"sync:album"}; coop::album_sync::Tick(); }  // the photo album against what was last seen (4 Hz), one arrived picture a tick
    { PP::Scope _s{PP::Bucket::Interactable}; ue_wrap::ScopedWalkTimer _w{"sync:photo_plus"}; coop::photography_plus_sync::Tick(); }  // the Photography Plus mod's written values
    coop::photo_story::Tick();  // CLIENT: the mod starts no story event of its own, and its task is judged by the host's place
    coop::photo_trip::Tick();  // CLIENT: a photograph brought back from another level (a bool read once looked)
    coop::photo_delivery_hold::Tick();  // HOST: a drone held for the mod is let go (a bool read while none is)
    { PP::Scope _s{PP::Bucket::Interactable}; ue_wrap::ScopedWalkTimer _w{"sync:signal"}; coop::signal_sync::Tick(); }  // saved-signals shadow poll (same shape on gamemode.savedSignals_0)
    { PP::Scope _s{PP::Bucket::Interactable}; ue_wrap::ScopedWalkTimer _w{"sync:meadow"}; coop::meadow_db_sync::Tick(); }  // meadow-DB: the writers' watches until settled, the pen's drain once the database is back, then retries (1 Hz) while a line, a tombstone or an owed order waits
    { PP::Scope _s{PP::Bucket::Interactable}; ue_wrap::ScopedWalkTimer _w{"sync:comp"}; coop::comp_sync::Tick(); }  // the refiner: the host's stream and comp_data edges, the mirror's world edges
}

}  // namespace coop::subsystems::devices
