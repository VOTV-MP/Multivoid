// coop/dev/building_laid_drill_client.cpp -- the client's judgements of the laid pieces drill: each piece the host names is bound
// here to its element id, of the host's class (a string of lights with the host's point count), and the gone arm's copy ends with
// the host's piece. See coop/dev/building_laid_drill.h.

#include "building_laid_drill_detail.h"

#include "coop/building/building_apply.h"
#include "coop/dev/drill_marker.h"
#include "coop/element/building.h"
#include "coop/element/mirror_managers.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"

#include <cwchar>
#include <string>

namespace coop::dev::building_laid_drill::detail {

namespace DM = coop::dev::drill_marker;
namespace BA = coop::building_apply;

namespace {

enum class CSt { WaitStart, WaitAll, WaitGone, Finished };
CSt g_c = CSt::WaitStart;
uint64_t g_stepAt = 0;

void Go(CSt s) {
    g_c = s;
    g_stepAt = Now();
}

bool Late(const char* why) {
    if (Now() - g_stepAt <= kBoundMs) return false;
    Invalid("%s", why);
    return true;
}

bool MayStart() {
    return coop::net_pump::HasAnnouncedWorldReady() && coop::join_progress::CurrentPhase() == coop::join_progress::Phase::Idle;
}

void* CopyOf(uint32_t eid, std::wstring& cls) {
    const coop::element::Building* row = coop::element::BuildingMirrors().Get(eid);
    void* const actor = row ? row->LiveActor() : nullptr;
    if (actor) {
        const std::string& t = row->GetTypeName();
        cls.assign(t.begin(), t.end());
    }
    return actor;
}

enum class Judged { Held, Waits, Failed };

// One named piece, at the host's words (its building ops went before them on the one ordered stream): a bound copy of its class,
// an op the lane still holds (a class loading), or nothing, which is the FAIL.
Judged JudgeOne(uint32_t word) {
    const uint32_t eid = EidOfWord(word);
    std::wstring cls;
    void* const copy = CopyOf(eid, cls);
    if (!copy) {
        if (BA::IsPending(eid)) return Judged::Waits;
        Fail("the host's %ls eid %u reached no copy here (no op of it in the building lane)", ClassOf(ArmOfWord(word)), eid);
        return Judged::Failed;
    }
    if (_wcsicmp(cls.c_str(), ClassOf(ArmOfWord(word))) != 0) {
        Fail("eid %u is a '%ls' here, the host's is a %ls", eid, cls.c_str(), ClassOf(ArmOfWord(word)));
        return Judged::Failed;
    }
    if (ArmOfWord(word) == Arm::Lights) {
        const int points = LightPoints(copy);
        Fact("the string of lights eid %u holds %d points here, %u on the host", eid, points, ExtraOfWord(word));
        if (points != static_cast<int>(ExtraOfWord(word))) {
            Fail("the copy of the string of lights holds %d points, the host's %u", points, ExtraOfWord(word));
            return Judged::Failed;
        }
    }
    Fact("eid %u is bound here as a %ls", eid, cls.c_str());
    return Judged::Held;
}

}  // namespace

int JudgeWord(uint32_t word) {
    const Judged j = JudgeOne(word);
    return j == Judged::Held ? 0 : j == Judged::Waits ? 1 : 2;
}

void ClientTick(coop::net::Session& s) {
    if (coop::players::Registry::Get().LocalPeerId() != 1) return;  // slot 1 is the drill's client; a second one only watches
    switch (g_c) {
    case CSt::WaitStart:
        if (!MayStart()) return;
        DM::Send(s, DM::Tag::kLaid, kReady);
        Fact("joined -- told the host");
        return Go(CSt::WaitAll);
    case CSt::WaitAll: {
        if (!PeerSaid(kAllSent)) {
            Late("the host never named its pieces");
            return;
        }
        for (uint32_t i = 0; i < DataCount(); ++i) {
            const Judged j = JudgeOne(DataWordAt(i));
            if (j == Judged::Failed) return;
            if (j == Judged::Waits) {
                Late("a named piece's op never built its copy here");
                return;
            }
        }
        if (CurrentArm() != Arm::Gone) return Pass("every laid piece the host made is bound here as the host's");
        DM::Send(s, DM::Tag::kLaid, kSeen);
        return Go(CSt::WaitGone);
    }
    case CSt::WaitGone: {
        if (!PeerSaid(kGone)) {
            Late("the host never destroyed its rug");
            return;
        }
        const uint32_t eid = EidOfWord(DataWordAt(0));
        std::wstring cls;
        if (!CopyOf(eid, cls)) return Pass("the host's destroyed rug is gone here too");
        if (BA::DestroyHeld(eid)) {
            Late("the held destroy of the rug never ran");
            return;
        }
        return Fail("the copy of the rug eid %u stands after the host destroyed its own", eid);
    }
    case CSt::Finished:
        return;
    }
}

}  // namespace coop::dev::building_laid_drill::detail
