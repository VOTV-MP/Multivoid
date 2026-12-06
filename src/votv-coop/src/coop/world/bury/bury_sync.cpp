// coop/world/bury/bury_sync.cpp -- see coop/world/bury/bury_sync.h.

#include "coop/world/bury/bury_sync.h"

#include "coop/world/bury/bury_choke.h"
#include "coop/world/bury/bury_client.h"
#include "coop/world/bury/bury_dig_client.h"
#include "coop/world/bury/bury_dig_host.h"
#include "coop/world/bury/bury_hole_choke.h"
#include "coop/world/bury/bury_hole_client.h"
#include "coop/world/bury/bury_hole_host.h"
#include "coop/world/bury/bury_host.h"
#include "coop/world/bury/bury_throw_client.h"
#include "coop/world/bury/bury_throw_host.h"
#include "coop/world/bury/bury_use_client.h"
#include "coop/world/bury/bury_use_host.h"
#include "coop/world/bury/bury_wire.h"

namespace coop::bury_sync {

void Install(coop::net::Session* session) {
    coop::bury_choke::Install(session);
    coop::bury_hole_choke::Install(session);
    coop::bury_dig_client::Install(session);
    coop::bury_throw_client::Install(session);
    coop::bury_use_client::Install(session);
    coop::bury_dig_host::Install(session);
    coop::bury_throw_host::Install(session);
    coop::bury_host::Install(session);
    coop::bury_hole_host::Install(session);
    coop::bury_use_host::Install(session);
}

void Tick() {
    coop::bury_wire::Flush();
    coop::bury_choke::Tick();
    coop::bury_hole_choke::Tick();
    coop::bury_dig_client::Tick();
    coop::bury_throw_client::Tick();
    coop::bury_use_client::Tick();
    coop::bury_host::Tick();
    coop::bury_hole_host::Tick();
    coop::bury_use_host::Tick();
    coop::bury_client::Tick();
    coop::bury_hole_client::Tick();
}

void OnDisconnect() {
    coop::bury_client::OnDisconnect();
    coop::bury_choke::OnDisconnect();
    coop::bury_hole_choke::OnDisconnect();
    coop::bury_dig_client::OnDisconnect();
    coop::bury_dig_host::OnDisconnect();
    coop::bury_throw_host::OnDisconnect();
    coop::bury_throw_client::OnDisconnect();
    coop::bury_host::OnDisconnect();
    coop::bury_hole_host::OnDisconnect();
    coop::bury_hole_client::OnDisconnect();
    coop::bury_use_host::OnDisconnect();
    coop::bury_use_client::OnDisconnect();
    coop::bury_wire::Clear();   // an open window of refusals is said now
}

}  // namespace coop::bury_sync
