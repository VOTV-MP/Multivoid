//! Where the other sides are. The program has the real ones, and nothing it reads can change
//! them: only a caller of the library can, which is the test with its false Discord.

use crate::clock::Clock;
use hyper::Uri;

/// `Default` is the real world.
#[derive(Default)]
pub struct Endpoints {
    pub clock: Clock,
    /// Somebody standing in for Discord and the list server.
    pub stand_in: Option<StandIn>,
}

#[derive(Clone)]
pub struct StandIn {
    /// The gateway's address, `ws://host:port`.
    pub gateway: String,
    /// Where the REST calls go in plain HTTP, `host:port`.
    pub rest: String,
    /// The list's address, which may be plain HTTP here.
    pub list: Uri,
}
