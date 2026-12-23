// coop/content_fetch/fetch_selftest.h -- what the selftest's two files share: the check counter, two made-up kinds and a
// client, a table of its own with what it sent and what landed. Private to coop/content_fetch.

#pragma once

#include "fetch_table.h"

#include "ue_wrap/core/log.h"

#include <cstring>
#include <memory>
#include <vector>

namespace coop::content_fetch::selftest {

struct Checker {
    int pass = 0;
    int total = 0;
    void operator()(bool ok, const char* what) {
        ++total;
        if (ok) {
            ++pass;
            return;
        }
        ue_wrap::log::WriteUncaptured(ue_wrap::log::Level::Error, "content_fetch selftest FAIL: %s", what);
    }
};

inline constexpr uint8_t  kA = 1, kB = 2;
inline constexpr uint32_t kSize = 100;
inline constexpr Gates    kOpen{0x06, 0x06}, kShut{0, 0}, kShowOnly{0x06, 0}, kFetchOnly{0, 0x06};

inline Id Mk(uint16_t n) {
    Id id{};
    std::memcpy(id.data(), &n, sizeof(n));
    id[31] = 0x5F;
    return id;
}

inline std::shared_ptr<void> Product() { return std::make_shared<int>(1); }

// A client: its table, what it sent and what landed.
struct Client {
    FetchTable           t;
    std::vector<FileKey> wants, landed;
    std::vector<Event>   events;
    Landed               answer = Landed::Kept;
    uint64_t             now = 1000;
    uint64_t             stream = 0;

    explicit Client(uint32_t largest = 1u << 20) {
        t.SetKind(kA, largest);
        t.SetKind(kB, largest);
    }
    void Pump(Gates g = kOpen) {
        t.Pump(now, g, [this](uint8_t kind, const Id& id) {
            wants.push_back(FileKey{kind, id});
            return true;
        });
    }
    void Land(Gates g = kOpen) {
        t.Land(g, [this](uint8_t kind, const Id& id, void*) {
            landed.push_back(FileKey{kind, id});
            return answer;
        });
    }
    bool Admit(const Id& id, uint32_t bytes = kSize, uint8_t kind = kA) { return t.Admit(++stream, kind, id, bytes); }
    bool Whole(const Id& id, uint32_t bytes = kSize) { return Admit(id, bytes) && t.Arrived(stream, Product()); }
    bool Ask(const Id& id, uint32_t bytes = kSize, uint8_t kind = kA) {
        const size_t before = wants.size();
        t.Need(kind, id, bytes);
        Pump();
        return wants.size() == before + 1;
    }
    // How many ends of `what` with `why` were told since the last call.
    int Said(Told what, const char* why) {
        events.clear();
        t.Collect(events);
        int n = 0;
        for (const Event& e : events) n += e.what == what && std::strcmp(e.rule, why) == 0;
        return n;
    }
};

// The cases of the sink, the host and the two wired to each other (fetch_selftest_wire.cpp).
void TestSink(Checker& check);
void TestHost(Checker& check);
void TestPair(Checker& check);

}  // namespace coop::content_fetch::selftest
