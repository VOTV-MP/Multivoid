// coop/comms/chat_circle_selftest.cpp -- the selftest of who hears (coop/comms/chat_circle.h): the edge of the circle, the
// places that are not known, sixteen slots and the four cases of nobody near. In memory, on made-up places.

#include "coop/comms/chat_circle.h"

#include "ue_wrap/core/log.h"

#include <limits>

namespace coop::chat_circle {

bool RunSelftest() {
    int pass = 0, total = 0;
    auto check = [&](bool ok, const char* what) {
        ++total;
        if (ok) { ++pass; return; }
        UE_LOGE("chat-circle selftest FAIL: %s", what);
    };

    constexpr uint16_t kMetres = 15;
    Place places[coop::players::kMaxPeers];
    places[0] = {true, 0.f, 0.f, 0.f};
    places[1] = {true, 1500.f, 0.f, 0.f};   // on the edge
    places[2] = {true, 0.f, 1501.f, 0.f};   // one centimetre past it
    places[3] = {false, 0.f, 0.f, 0.f};     // unknown
    places[4] = {true, std::numeric_limits<float>::quiet_NaN(), 0.f, 0.f};
    const uint32_t seated = 0x1F;

    check(Hears(places, seated, 0, kMetres) == 0x03, "the edge is inside, a step past it is not, unknown and NaN are not");
    check(Hears(places, seated, 3, kMetres) == 0x08, "an unknown speaker is heard by itself alone");
    check(Hears(places, seated, 4, kMetres) == 0x10, "a speaker at no number is heard by itself alone");
    check(Hears(places, seated, 0, 0) == seated, "0 metres reaches every seated slot, known or not");
    check(Hears(places, 0x03, 2, kMetres) == 0x04, "a speaker that is not seated hears itself, and nobody far");
    check(Hears(places, seated & ~0x02u, 0, kMetres) == 0x01, "a near slot that is not seated does not hear");
    {
        Place all[coop::players::kMaxPeers];
        for (int i = 0; i < coop::players::kMaxPeers; ++i) all[i] = {true, 10.f * static_cast<float>(i), 0.f, 0.f};
        check(Hears(all, 0xFFFF, 15, kMetres) == 0xFFFF, "sixteen near slots all hear");
    }

    check(!NobodyNear(0x01, 0x01, 0, 0), "alone in the lobby is not nobody near");
    check(!NobodyNear(0x03, 0x07, 0, 0), "somebody heard");
    check(NobodyNear(0x03, 0x07, 0x02, 0), "only a player with a hidden plate heard");
    check(NobodyNear(0x01, 0x07, 0, 0), "nobody heard");

    if (pass == total) {
        UE_LOGI("chat-circle selftest: ALL PASS (%d checks)", total);
        return true;
    }
    UE_LOGE("chat-circle selftest: %d/%d checks passed", pass, total);
    return false;
}

}  // namespace coop::chat_circle
