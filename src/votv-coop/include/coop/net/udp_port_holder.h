// coop/net/udp_port_holder.h -- which other process holds a UDP port, by the system's own table. A listen cannot answer it: the
// session's listen binds a dual-stack [::] socket, which Windows grants beside another program's IPv4 socket on the same port, and
// every IPv4 datagram then goes to that program (measured with that bind order). So a host is asked about before it listens.
//
// The rule (Find) is a pure function over the table's rows; Query reads the table and names the holder's program. No engine, any
// thread.

#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace coop::net::udp_port_holder {

// One socket of the system's UDP table, as far as the rule reads it.
struct Row {
    uint16_t port = 0;
    bool     loopback = false;   // bound to a loopback address: nothing from outside this machine reaches it
    uint32_t pid = 0;
};

// The process that holds `port`: the first row with it that is not on loopback and is not `ownPid`'s, or nullopt when the port is
// free of others.
std::optional<uint32_t> Find(const std::vector<Row>& rows, uint16_t port, uint32_t ownPid);

struct Held {
    uint32_t    pid = 0;
    std::string program;               // its file name in UTF-8, empty when the process cannot be opened; a personal value
    bool        sameProgram = false;   // it runs the same program file name as this process: another copy of the game
};

// The holder of `port` now, over both address families, or nullopt: free, or the table could not be read (said in the log).
// `countOwn` also counts this process's sockets, for the drill that holds the port itself.
std::optional<Held> Query(uint16_t port, bool countOwn);

// The rule over made-up tables. Logs; true when every check passed. Once per process.
bool RunSelftest();

}  // namespace coop::net::udp_port_holder
