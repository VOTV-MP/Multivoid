// coop/dev/light_string_drill.cpp -- the host's steps of the drill; see coop/dev/light_string_drill.h.

#include "coop/dev/light_string_drill.h"

#include "drill_creature_stage.h"      // the players stood ready (src-local)
#include "drill_turns.h"               // the turns and the verdict (src-local)
#include "light_string_drill_detail.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/frame_gaps.h"  // what drill_stage::Frames counts
#include "coop/dev/presented_frame.h"
#include "coop/net/session.h"
#include "coop/world/light_string_sync.h"
#include "harness/autotest.h"  // IsClientRole
#include "harness/session_runtime.h"

#include "ue_wrap/actors/item_spawn.h"
#include "ue_wrap/actors/prop.h"
#include "ue_wrap/engine/engine.h"

#include <algorithm>
#include <sstream>
#include <string>
#include <vector>

namespace coop::dev::light_string_drill {
namespace {

namespace DM = coop::dev::drill_marker;
namespace DS = coop::dev::drill_stage;
namespace E  = ue_wrap::engine;
namespace LD = coop::light_string_sync::dev;
namespace LN = coop::light_string_sync;
namespace PS = harness::autotest::peer_signal;
namespace TU = coop::dev::drill_turns;
using ue_wrap::FVector;

constexpr int kGuest = 1;                   // the guest's slot
constexpr int kLong = 130;                  // points: past what the host takes from a guest
constexpr size_t kShortBound = 8;           // step E's bound on the points of a string the host reads
constexpr int kSettleFrames = 5;            // presented frames after which an act of the host's has been heard
constexpr const char* kRejoin = "rejoin";

uint32_t g_guestMarks = 0;   // the guest's markers awaited so far

LN::Counters Count() {
    LN::Counters c;
    TU::OnGT([&] { c = LN::ReadCounters(); });
    return c;
}
uint32_t Refused(const LN::Counters& c, LN::Refusal why) { return c.refused[static_cast<size_t>(why)]; }

std::vector<std::string> HostKeys() {
    std::vector<std::string> keys;
    TU::OnGT([&] { keys = peer::Keys(); });
    return keys;
}
bool HostHas(const std::string& key) {
    bool there = false;
    TU::OnGT([&] { there = peer::Find(key) != nullptr; });
    return there;
}
int HostItems() {
    int n = -1;
    TU::OnGT([&] { n = peer::Items(false); });
    return n;
}

// A command that reads the guest: sent with the marker behind all the host has said, which the guest waits for.
bool Tell(const std::string& command, std::string& answer) {
    if (!peer::Settle()) return TU::Invalid("the host's words were not all sent"), false;
    const uint32_t token = TU::Mark(DM::Tag::kLightString);
    return token != 0 && TU::Ask(command + " " + std::to_string(token), 90, answer) == TU::Answer::Ok;
}
bool Tell(const std::string& command) {
    std::string answer;
    return Tell(command, answer);
}

// A command in which the guest asks: its answer, then its marker behind the asks, then the host's answers sent.
bool Act(const std::string& command, std::string& answer) {
    if (TU::Ask(command, 120, answer) != TU::Answer::Ok) return false;
    ++g_guestMarks;
    if (TU::Poll("the guest's marker", 60, [] { return DM::Count(DM::Tag::kLightString) >= g_guestMarks; }) &&
        peer::Settle())
        return true;
    return TU::Invalid("the guest's asks never came"), false;
}
bool Act(const std::string& command) {
    std::string answer;
    return Act(command, answer);
}

bool GuestCount(int& lit, int& dark, uint32_t& given) {
    std::string answer;
    if (!Tell("count", answer)) return false;
    std::istringstream in(answer);
    return static_cast<bool>(in >> lit >> dark >> given);
}

bool BothSee(const std::string& key) {
    std::string there;
    if (!Tell("has " + key, there)) return false;
    if (peer::SameLook(peer::Look(key), there)) return true;
    return TU::Fail("the string %s differs between the host and the guest", key.c_str()), false;
}

std::string HostHangs(bool noLight, void* by, int points) {
    std::string why;
    const std::string key = peer::Hang(noLight, false, by, points, why);
    if (key.empty()) TU::Invalid("the host: %s", why.c_str());
    return key;
}

// What an act of the host's leaves is there a few presented frames on: the seam hands an end out at its next drain.
bool Settled() {
    if (DS::Frames(kSettleFrames)) return true;
    return TU::Invalid("no frames were presented"), false;
}

// The host's end of a string, heard: its word to the guest is in the host's outbox, or sent.
bool Ended(uint32_t before) {
    if (!Settled()) return false;
    if (Count().ended > before) return true;
    return TU::Fail("the host never heard the string's end"), false;
}

bool HostTakes(const std::string& key) {
    const int had = HostItems();
    const uint32_t ended = Count().ended;
    if (!peer::Press(key)) return TU::Invalid("the host's own take did not run"), false;
    if (!Settled()) return false;
    const int has = HostItems();
    if (HostHas(key) || has != had + 1)
        return TU::Fail("the host's own take left it with %d items for %d", has, had), false;
    return Ended(ended);
}

bool HostDestroys(const std::string& key) {
    const uint32_t ended = Count().ended;
    bool ran = false;
    TU::OnGT([&] {
        if (void* const string = peer::Find(key)) ran = (E::DestroyActor(string), true);
    });
    if (!ran) return TU::Fail("the host has no string %s to end", key.c_str()), false;
    return Ended(ended);
}

// Step A's part with nobody else: also the whole of the `alone` arm.
bool AloneHangs(std::string& longKey, std::string& litKey) {
    const std::string first = HostHangs(false, peer::Me(), 4);
    if (first.empty() || !HostTakes(first)) return false;
    longKey = HostHangs(false, peer::Me(), kLong);
    litKey = longKey.empty() ? "" : HostHangs(false, peer::Me(), 4);
    if (litKey.empty()) return false;
    if (HostHas(longKey) && HostHas(litKey)) return true;
    return TU::Fail("a string the host hung alone does not stand"), false;
}

// Two words of one key in one tick, on each side: what the first of them builds is there for the second.
bool OneTick() {
    std::string answer;
    if (TU::Ask("hold 1", 30, answer) != TU::Answer::Ok) return false;
    const std::string x = HostHangs(false, DS::Puppet(), 4);
    if (x.empty()) return false;
    // Its first word has left before its second is made: one ended before the lane's tick is never told.
    if (!peer::Settle()) return TU::Invalid("the host's words were not all sent"), false;
    if (!HostDestroys(x)) return false;
    if (!peer::Settle()) return TU::Invalid("the host's words were not all sent"), false;
    const uint32_t token = TU::Mark(DM::Tag::kLightString);
    if (!token || TU::Ask("release " + std::to_string(token), 90, answer) != TU::Answer::Ok) return false;
    if (!Tell("gone " + x) || !Tell("only " + peer::Joined(HostKeys()))) return false;

    TU::OnGT([] { LD::ResetBudgets(kGuest); });
    int lit = 0, lit2 = 0, dark = 0;
    uint32_t given = 0, given2 = 0;
    const LN::Counters before = Count();
    std::string g;
    if (!GuestCount(lit, dark, given) || !Act("laytake", g)) return false;
    const LN::Counters now = Count();
    if (now.laid != before.laid + 1) return TU::Fail("the host did not hang the guest's string %s", g.c_str()), false;
    if (HostHas(g) || now.taken != before.taken + 1)
        return TU::Fail("the host keeps %s, hung and taken by the guest in one tick", g.c_str()), false;
    if (!GuestCount(lit2, dark, given2)) return false;
    if (lit2 != lit + 1 || given2 != given + 1)
        return TU::Fail("a string hung and taken in one tick gave the guest %d items", lit2 - lit), false;
    return Tell("gone " + g);
}

bool StepB() {
    TU::StepIs("B");
    const std::string h = HostHangs(false, DS::Puppet(), 4);
    if (h.empty() || !BothSee(h)) return false;
    const std::string dark = HostHangs(true, DS::Puppet(), 4);
    if (dark.empty() || !BothSee(dark)) return false;
    if (peer::Look(dark).compare(0, 1, "1") != 0) return TU::Fail("the string without light is lit on the host"), false;

    LN::Counters before = Count();
    std::string g;
    if (!Act("hang lit", g)) return false;
    if (!HostHas(g) || Count().laid != before.laid + 1)
        return TU::Fail("the host did not hang the guest's string %s", g.c_str()), false;
    if (!Tell("only " + peer::Joined(HostKeys())) || !BothSee(g)) return false;

    int lit = 0, lit2 = 0, darks = 0;
    uint32_t given = 0, given2 = 0;
    before = Count();
    if (!GuestCount(lit, darks, given)) return false;
    TU::OnGT([] { LD::SayGrantTwice(true); });
    const bool asked = Act("press " + h);
    TU::OnGT([] { LD::SayGrantTwice(false); });
    if (!asked || !GuestCount(lit2, darks, given2)) return false;
    if (HostHas(h) || Count().taken != before.taken + 1) return TU::Fail("the host did not take %s down", h.c_str()), false;
    if (lit2 != lit + 1 || given2 != given + 1)
        return TU::Fail("a take granted and said twice gave the guest %d items", lit2 - lit), false;
    if (!Tell("gone " + h)) return false;

    if (!HostTakes(g) || !Tell("gone " + g) || !GuestCount(lit, darks, given)) return false;
    if (lit != lit2) return TU::Fail("the host's take of the guest's string changed the guest's items"), false;

    // Both take one, each before it has heard of the other's.
    const std::string b = HostHangs(false, DS::Puppet(), 4);
    if (b.empty() || !BothSee(b)) return false;
    std::string answer;
    if (TU::Ask("hold 1", 30, answer) != TU::Answer::Ok) return false;
    const int had = HostItems();
    if (!HostTakes(b) || !peer::Settle()) return false;
    const uint32_t token = TU::Mark(DM::Tag::kLightString);
    if (!token || !Act("grab " + b + " " + std::to_string(token)) || !GuestCount(lit2, darks, given2)) return false;
    const int made = HostItems() - had + lit2 - lit;
    if (made != 1) return TU::Fail("the string both took gave %d items", made), false;
    if (!Tell("gone " + b) || !OneTick()) return false;
    TU::StepPassed();
    return true;
}

// One ask past the guest's game, refused for `why` alone, with nothing hung.
bool Forged(const std::string& kind, const std::string& key, LN::Refusal why) {
    const size_t strings = HostKeys().size();
    TU::OnGT([] { LD::ResetBudgets(kGuest); });
    const LN::Counters before = Count();
    if (!Act("forge " + kind + " " + key)) return false;
    LN::Counters want = before;
    ++want.refused[static_cast<size_t>(why)];
    const LN::Counters now = Count();
    if (std::equal(std::begin(now.refused), std::end(now.refused), std::begin(want.refused)) && now.laid == before.laid &&
        HostKeys().size() == strings)
        return true;
    return TU::Fail("the ask '%s' was not refused as %s alone: laid %u for %u, strings %zu for %zu", kind.c_str(),
                    LN::RefusalName(why), now.laid, before.laid, HostKeys().size(), strings),
           false;
}

// A second ask on a hold the first one spent.
bool SpentHold() {
    TU::OnGT([] { LD::ResetBudgets(kGuest); });
    const uint32_t laid = Count().laid;
    const std::string key = "lsdrill_spent";
    if (!Act("forge good " + key)) return false;
    if (Count().laid != laid + 1 || !HostHas(key)) return TU::Fail("the first ask of a good hold hung nothing"), false;
    if (!HostDestroys(key) || !Tell("gone " + key)) return false;
    return Forged("again", "lsdrill_spent2", LN::Refusal::NotHeld);
}

bool UnknownTakes() {
    constexpr uint32_t kTakes = 20;
    TU::OnGT([] { LD::ResetBudgets(kGuest); });
    const LN::Counters before = Count();
    const ULONGLONG from = ::GetTickCount64();
    if (!Act("takes " + std::to_string(kTakes) + " lsdrill_unknown")) return false;
    const LN::Counters now = Count();
    const double seconds = static_cast<double>(::GetTickCount64() - from) / 1000.0;
    const uint32_t sent = now.answersSent - before.answersSent, dropped = now.answersDropped - before.answersDropped;
    if (sent + dropped + now.owed != kTakes)
        return TU::Fail("%u takes: %u answered, %u dropped, %u owed", kTakes, sent, dropped, now.owed), false;
    // The reply budget: a burst of 4, then 2 a second.
    if (sent > 5 + 2 * seconds) return TU::Fail("%u answers in %.1f s, past the reply budget", sent, seconds), false;
    if (Refused(now, LN::Refusal::Budget) == Refused(before, LN::Refusal::Budget))
        return TU::Fail("%u takes at once and none was past the budget", kTakes), false;
    return true;
}

// A real hanging refused: the guest's share is full. Its item comes back with its class.
bool FullShare() {
    const size_t strings = HostKeys().size();
    TU::OnGT([] {
        LD::ResetBudgets(kGuest);
        LD::PresetShare(kGuest, LN::kMaxShare);
    });
    int lit = 0, dark = 0, lit2 = 0, dark2 = 0;
    uint32_t given = 0, given2 = 0;
    const LN::Counters before = Count();
    std::string g;
    const bool asked = GuestCount(lit, dark, given) && Act("hang dark", g);
    TU::OnGT([] { LD::PresetShare(kGuest, 0); });
    if (!asked || !GuestCount(lit2, dark2, given2)) return false;
    const LN::Counters now = Count();
    if (Refused(now, LN::Refusal::Share) != Refused(before, LN::Refusal::Share) + 1 || now.laid != before.laid ||
        HostKeys().size() != strings)
        return TU::Fail("a hanging past the player's share was not refused"), false;
    if (dark2 != dark + 1 || lit2 != lit)
        return TU::Fail("the refused hanging gave back %d dark and %d lit items", dark2 - dark, lit2 - lit), false;
    return Tell("gone " + g);
}

bool StepC() {
    TU::StepIs("C");
    std::wstring propKey;
    void* prop = nullptr;
    TU::OnGT([&] {
        FVector at{};
        if (peer::Me() && E::TryGetActorLocation(peer::Me(), at)) prop = ue_wrap::item_spawn::Spawn(L"prop_box_C", at);
        if (prop) propKey = ue_wrap::prop::GetInteractableKeyString(prop);
    });
    if (propKey.empty() || propKey == L"None") return TU::Invalid("no keyed prop to name"), false;
    if (!Forged("points", "lsdrill_points", LN::Refusal::TooMany) || !Forged("step", "lsdrill_step", LN::Refusal::Step) ||
        !Forged("reach", "lsdrill_reach", LN::Refusal::Reach) || !SpentHold() ||
        !Forged("axe", "lsdrill_axe", LN::Refusal::NotHeld) ||
        !Forged("good", std::string(propKey.begin(), propKey.end()), LN::Refusal::KeyTaken) ||
        !Forged("good", "basedoor_signalroom", LN::Refusal::KeyTaken) || !UnknownTakes() || !FullShare())
        return false;
    TU::StepPassed();
    return true;
}

bool ShareIsOne(const char* when) {
    size_t share = 0;
    TU::OnGT([&] { share = LD::ShareOf(kGuest); });
    if (share == 1) return true;
    return TU::Fail("%s the guest's share counts %zu, not its one string", when, share), false;
}

// D, then E on the same rejoin.
bool StepsDAndE() {
    TU::StepIs("D");
    const std::string x = HostHangs(false, DS::Puppet(), 4);
    if (x.empty() || !BothSee(x) || !HostDestroys(x) || !Tell("gone " + x)) return false;
    std::string mine;
    if (!Act("hang lit", mine)) return false;
    if (!HostHas(mine) || !ShareIsOne("after it hung")) return false;

    const uint32_t kept = Count().kept;
    TU::OnGT([] { LD::SetWireBound(kShortBound); });   // for the set the guest is sent when it comes again
    std::string answer;
    if (TU::Ask(kRejoin, 60, answer) != TU::Answer::Ok) return false;
    if (!TU::Poll("the guest to leave", 600, [] { return !harness::session_runtime::Session().IsSlotWorldReady(kGuest); }))
        return TU::Invalid("the guest never left"), false;
    if (!DS::GuestAlive() || !ShareIsOne("after the guest, the only one, left and came again")) return false;
    TU::StepPassed();

    TU::StepIs("E");
    const bool same = Tell("only " + peer::Joined(HostKeys()));
    const uint32_t keptNow = Count().kept;
    TU::OnGT([] { LD::SetWireBound(0); });
    if (!same) return false;
    if (keptNow <= kept) return TU::Fail("no string was named by its key alone"), false;
    TU::StepPassed();
    return true;
}

void Lead() {
    if (!PS::Begin(TU::Tag()) || !DS::HostUp()) return;

    TU::StepIs("A");
    std::string longKey, litKey;
    if (!AloneHangs(longKey, litKey)) return;
    UE_LOGI("light_string_drill: the host is ready for its guest");
    if (!DS::GuestAlive() || !BothSee(longKey) || !BothSee(litKey)) return;
    TU::StepPassed();

    if (!StepB() || !StepC() || !StepsDAndE()) return;
    const uint32_t dropped = Count().answersDropped;
    if (dropped) return TU::Fail("%u answers were dropped", dropped);
    TU::PassAll();
}

// The host with nobody: A's own part.
void Alone() {
    if (!DS::HostUp()) return;
    TU::StepIs("A");
    std::string longKey, litKey;
    if (!AloneHangs(longKey, litKey)) return;
    TU::StepPassed();
    TU::PassAll();
}

void SayReadyToRejoin() { UE_LOGI("light_string_drill: guest ready to rejoin"); }

}  // namespace

void OnBoot() {
    if (coop::config::ResolveEnum(::coop::config_registry::rows::light_string_drill) != "off")
        coop::dev::presented_frame::Need("frame_gaps/light_string_drill");
}

DWORD WINAPI Thread(LPVOID) {
    const std::string arm = coop::config::ResolveEnum(::coop::config_registry::rows::light_string_drill);
    const bool client = harness::autotest::IsClientRole();
    TU::Open("lightstring", "lightstring");
    TU::OnGT([] { coop::dev::frame_gaps::Start(); });
    if (arm == "alone") {
        if (!client) Alone();
    } else if (arm == "on") {
        if (client) TU::RunGuest(&DS::GuestReady, kRejoin, &SayReadyToRejoin, &peer::RunCommand);
        else Lead();
    }
    return 0;
}

}  // namespace coop::dev::light_string_drill
