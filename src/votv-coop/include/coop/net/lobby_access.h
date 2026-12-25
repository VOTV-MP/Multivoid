// coop/net/lobby_access.h -- the password a running host asks of who joins. The start carries it (Config::lobbyPassword) and
// the host may change it while the game runs, so admission, the list's beat and the Players page read this live value and
// never the config. A member of Session. MTA keeps one string that SetPassword changes and every join reads afresh
// (CMainConfig.cpp:984-998, CGame.cpp:1788). Any thread; its own mutex.

#pragma once

#include <cstdint>
#include <mutex>
#include <string>

namespace coop::net {

class LobbyAccess {
public:
    struct Value {
        std::string password;           // empty: nobody is asked
        uint32_t    generation = 0;     // moves with every change and only grows, across starts too
    };

    // A host session's start, before its net thread is made: the value the start carried, under a new generation.
    void Seed(const std::string& password);
    // A client session's start, before it runs: the value kept is an earlier host's and answers for nobody now.
    void Unseed();
    // A change by the host. False, and nothing moves, when the password is the same.
    bool Set(const std::string& password);

    Value Current() const;   // a copy, so the reader holds no lock
    bool  Locked() const;    // a password is asked
    bool  Seeded() const;    // a host session's start seeded it and no client's followed

    static bool RunSelftest();

private:
    mutable std::mutex mutex_;
    Value              value_;
    bool               seeded_ = false;
};

}  // namespace coop::net
