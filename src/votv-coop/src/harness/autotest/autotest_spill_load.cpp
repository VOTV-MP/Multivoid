// harness/autotest/autotest_spill_load.cpp -- TEST-ONLY: the spill drill's class-load leg, the rejoin step's last word.
// The rejoin's save carries every decal the host holds, and a class is loaded whenever any object that references it is, so no
// fixed class is safe to call unmet in the rejoined process. The choice is made live: once the rejoined client is world-ready
// and its replay checked, it walks the lane's table (spill_decal_class) for the first class its process has not loaded and
// tells the host (ClassLoadClient). The host asks its own lane for a decal of that class at a spot near it, through the lane's
// intent path as the rejoined client's slot (ClassLoadHost: the lane judges it, loads the class from the table on the host if
// need be, spawns the decal and sends the host's word), and the client must make every decal of it, the class loaded from the
// table. Red arm: spill_class_load_off. The leg ends on the client's word event for the class (made or refused); a bound only
// says INVALID. A poo's splat row is passed over (the host takes one only beside a poo). When every row is loaded (the world's
// own props load them), or the only unmet row is a poo's splat, the leg says `class-load NOT MEASURED -- <why>` and
// decides nothing: the verdict goes on without it.

#include "autotest_spill_detail.h"   // co-located private header (src tree, not include/)

#include "harness/autotest/peer_signal.h"

#include "coop/net/protocol.h"
#include "coop/net/wire_key_util.h"
#include "coop/session/rig_verdict.h"
#include "coop/world/spill_decal_class.h"
#include "coop/world/spill_intent_judge.h"
#include "coop/world/spill_sync.h"
#include "coop/world/spill_word_match.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/engine.h"

#include <algorithm>
#include <cstring>
#include <string>
#include <vector>

namespace harness::autotest::spill_drill {
namespace {

namespace E = ue_wrap::engine;
namespace PS = harness::autotest::peer_signal;
namespace RV = coop::rig_verdict;
using PS::AwaitText;
using PS::Mark;

constexpr int kSlot = 1;   // the rejoined client's slot, whose intent the host's lane judges

}  // namespace

bool ClassLoadHost() {
    // The rejoined client says lc_ready as the first step of its leg; any earlier verdict of its (a failed check, an INVALID)
    // comes as rejoin_done. That word ends this wait: the host asks for no decal, and the caller reads it and judges.
    std::string ready;
    if (!PS::WaitFor("the rejoined client's lc_ready or rejoin_done", 150,
                     [&] { std::string word; return PS::Peek("lc_ready", ready) || PS::Peek("rejoin_done", word); }))
        return false;
    if (ready.empty()) return true;
    if (ready.rfind("NOTMEASURED", 0) == 0) {
        UE_LOGI("spill-drill: class-load NOT MEASURED -- %s", ready.c_str() + 12);
        return true;
    }
    if (ready.rfind("INVALID", 0) == 0) {
        RV::Say("spill-drill", RV::Outcome::Invalid, "the rejoined client: %s", ready.c_str());
        return false;
    }
    const std::wstring cls = Widen(ready);   // the class the client has not loaded
    const auto ended = [&](const char* why) {
        Mark("lc_rows", "ABORT");
        RV::Say("spill-drill", RV::Outcome::Invalid, "%s (%s)", why, ready.c_str());
        return false;
    };
    // A spot beside the host, within the client's reach: the host's lane judges the intent as it judges a client's own.
    std::vector<void*> before;
    uint32_t refused0 = 0;
    bool asked = false;
    OnGameThread([&] {
        ue_wrap::FVector at{};
        if (!Me() || !E::TryGetActorLocation(Me(), at)) return;
        before = Decals(cls.c_str());
        refused0 = coop::spill_sync::Blood().refused_all;
        coop::net::SpillPayload p{};
        coop::net::WireKeyFromString(cls, p.cls);
        p.loc[0] = at.X;
        p.loc[1] = at.Y + 200.f;
        p.loc[2] = at.Z;
        p.scale[0] = p.scale[1] = p.scale[2] = 1.f;
        p.process = 100.f;
        p.origin = static_cast<uint8_t>(kSlot);
        coop::spill_sync::OnIntent(kSlot, p);
        asked = true;
    });
    if (!asked) return ended("the host's own place could not be read");
    // The lane's tick judges the intent and makes the decal: the event is the decal standing, or the lane's refusal of it.
    std::vector<void*> laid;
    bool refused = false;
    WaitFor([&] {
        laid.clear();
        for (void* d : Decals(cls.c_str()))
            if (std::find(before.begin(), before.end(), d) == before.end()) laid.push_back(d);
        refused = coop::spill_sync::Blood().refused_all > refused0;
        return !laid.empty() || refused;
    }, 30);
    if (laid.empty()) return ended(refused ? "the host's lane refused the intent for the class" : "the host's lane made no decal of the class within 30 s");
    std::string rows;
    OnGameThread([&] { rows = Rows(laid); });
    UE_LOGI("spill-drill: the host's lane made %zu %hs decal(s), a class the rejoined client had not loaded", laid.size(), ready.c_str());
    Mark("lc_rows", rows);
    return true;
}

bool ClassLoadClient() {
    // The first row of the lane's table this process has not loaded: the class the host's word will need the lane to load.
    std::wstring cls;
    bool poo = false;
    OnGameThread([&] {
        for (size_t i = 0; i < coop::spill_sync::DecalClassCount() && cls.empty(); ++i) {
            const wchar_t* name = coop::spill_sync::DecalClassName(i);
            if (coop::spill_sync::DecalClassLoadedHere(name)) continue;
            if (coop::spill_sync::KindOf(name) == coop::spill_sync::Kind::Poo) poo = true;
            else cls = name;
        }
    });
    if (cls.empty()) {   // the world's own props load every class: the leg is not measured, and the verdict goes on without it
        const std::string why = poo ? "the only table class not loaded here is a poo's splat, which the host takes only beside a poo"
                                    : "every table class is already loaded here";
        UE_LOGI("spill-drill: class-load NOT MEASURED -- %s", why.c_str());
        Mark("lc_ready", "NOTMEASURED " + why);
        return true;
    }
    const std::string name = Narrow(cls);
    uint32_t made0 = 0, refused0 = 0;
    OnGameThread([&] {
        made0 = coop::spill_sync::WordsMade(cls.c_str());
        refused0 = coop::spill_sync::Blood().refused_all;
    });
    Mark("lc_ready", name);
    std::string text;
    if (!AwaitText("lc_rows", text, 120) || text == "ABORT") return false;
    const auto rows = ParseRows(text);
    // Each word of the host's is made here or refused, and the lane counts which: the event the decals are read at.
    if (!WaitFor([&] {
            return (coop::spill_sync::WordsMade(cls.c_str()) - made0) + (coop::spill_sync::Blood().refused_all - refused0) >= rows.size();
        }, 60)) {
        RejoinSays("INVALID the lane met no word of the host's " + name + " within 60 s");
        return false;
    }
    OnGameThread([&] {
        const uint32_t refused = coop::spill_sync::Blood().refused_all - refused0;
        UE_LOGI("spill-drill: the rejoined client's lane made %u and refused %u of the host's %zu %hs words",
                coop::spill_sync::WordsMade(cls.c_str()) - made0, refused, rows.size(), name.c_str());
        Check(refused == 0, "the rejoined client's lane refused no word of a class it had not met");
        Check(coop::spill_sync::LoadedFromTable(cls.c_str()), "the lane loaded the class from its table");
        Check(AllHere(rows), "every decal of the host's word of that class lies here at its place");
        LogOff("rejoin load", rows);
    });
    return true;
}

}  // namespace harness::autotest::spill_drill
