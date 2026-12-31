// coop/dev/light_string_drill.cpp -- see coop/dev/light_string_drill.h.

#include "coop/dev/light_string_drill.h"

#include "drill_creature_stage.h"  // the players stood ready (src-local)
#include "drill_turns.h"           // the turns and the verdict (src-local)

#include "harness/autotest.h"  // IsClientRole

#include "coop/dev/drill_hand.h"
#include "coop/player/hand_item.h"
#include "coop/player/players_registry.h"

#include "ue_wrap/actors/inventory.h"
#include "ue_wrap/actors/light_string.h"
#include "ue_wrap/actors/prop_use.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/field_io.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_attach.h"
#include "ue_wrap/engine/hit_result.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <sstream>
#include <string>
#include <vector>

namespace coop::dev::light_string_drill {
namespace {

namespace DS = coop::dev::drill_stage;
namespace E  = ue_wrap::engine;
namespace LS = ue_wrap::light_string;
namespace PS = harness::autotest::peer_signal;
namespace R  = ue_wrap::reflection;
namespace TU = coop::dev::drill_turns;
using ue_wrap::FVector;

constexpr int kPoints = 4;
constexpr const wchar_t* kItemClass = L"prop_xmaslights_C";

std::atomic<bool> g_cut{false};   // HOST: slot 1's save was cut
int g_hung = 0;                   // strings this machine hung, so no two share a place

void* Me() { return coop::players::Registry::Get().Local(); }
std::string Narrow(const std::wstring& w) { return std::string(w.begin(), w.end()); }
std::wstring Wide(const std::string& s) { return std::wstring(s.begin(), s.end()); }

// Game thread, both.
std::vector<std::string> Keys() {
    std::vector<void*> all;
    std::vector<std::string> keys;
    LS::List(all);
    for (void* o : all)
        if (LS::IsFinished(o)) keys.push_back(Narrow(LS::KeyOf(o)));
    std::sort(keys.begin(), keys.end());
    return keys;
}
void* Find(const std::string& key) {
    std::vector<void*> all;
    LS::List(all);
    for (void* o : all)
        if (LS::IsFinished(o) && LS::KeyOf(o) == Wide(key)) return o;
    return nullptr;
}

int Items() {
    int n = -1;
    TU::OnGT([&] {
        ue_wrap::inventory::LivePersonalStore store;
        if (!ue_wrap::inventory::ReadLivePersonalStore(store)) return;
        n = 0;
        for (const auto& r : store.records)
            if (r.className == kItemClass) ++n;
    });
    return n;
}

bool ItemInHand() {
    void* const hand = coop::hand_item::LocalHandActor();
    return hand && R::NameEquals(R::NameOf(R::ClassOf(hand)), kItemClass);
}

bool Use(const wchar_t* verb) {
    void* const hand = coop::hand_item::LocalHandActor();
    void* const fn = hand ? R::FindDispatchFunctionCached(R::ClassOf(hand), verb) : nullptr;
    ue_wrap::ParamFrame f(fn);
    return fn && f.valid() && f.Set<void*>(L"player", Me()) && ue_wrap::Call(hand, f);
}

// A string hung near `by` with the item in this player's hand: the look put on each point, the clicks' own bodies run.
// The key of what hangs, or empty with `why`.
std::string Hang(void* by, std::string& why) {
    std::vector<std::string> before;
    bool took = false;
    TU::OnGT([&] {
        before = Keys();
        took = coop::dev::drill_hand::TakeIntoHandNow(L"xmaslights", kItemClass);
    });
    if (!took || !TU::Poll("the item in the hand", 15, [] { return ItemInHand(); })) return why = "no string of lights came to the hand", "";
    bool ran = true;
    TU::OnGT([&] {
        FVector at{};
        void* const root = Me() ? ue_wrap::engine::RootComponentOf(Me()) : nullptr;
        ran = root && E::TryGetActorLocation(by, at);
        const float side = 60.f * static_cast<float>(g_hung++);
        for (int i = 0; ran && i < kPoints; ++i) {
            const FVector p{at.X + 120.f + side, at.Y - 150.f + 100.f * static_cast<float>(i), at.Z + 60.f + 20.f * static_cast<float>(i % 2)};
            void* const hand = coop::hand_item::LocalHandActor();
            ran = hand && ue_wrap::hit_result::WriteField(Me(), L"hitResult", Me(), root, p) &&
                  ue_wrap::field_io::WriteBoolProperty(hand, L"canPlace", true) && Use(L"playerHandUse_LMB");
        }
        ran = ran && Use(L"playerHandUse_RMB");
    });
    if (!ran) return why = "a click of the item did not run", "";
    std::string key;
    TU::Poll("the finished string", 10, [&] {
        for (const std::string& k : Keys())
            if (std::find(before.begin(), before.end(), k) == before.end()) key = k;
        return !key.empty() && key != "None";
    });
    if (key.empty()) return why = "the clicks left no finished string", "";
    if (!TU::Poll("the item spent", 10, [] { return !ItemInHand(); })) return why = "the item stayed in the hand", "";
    return key;
}

bool Press(const std::string& key) {
    bool ran = false;
    TU::OnGT([&] {
        void* const string = Find(key);
        ran = string && ue_wrap::prop_use::CallActionOptionIndex(string, Me(), nullptr, FVector{}, LS::kRemoveAction, nullptr);
    });
    return ran;
}

bool Gone(const std::string& key) {
    return TU::Poll("the string gone", 15, [&] { return !Find(key); });
}

std::string Joined(const std::vector<std::string>& keys) {
    std::string out;
    for (const std::string& k : keys) out += (out.empty() ? "" : ",") + k;
    return out;
}

// The string as this world has it: its lights, then its points.
std::string Look(const std::string& key) {
    std::string out;
    TU::OnGT([&] {
        void* const string = Find(key);
        if (!string) return;
        out = std::to_string(LS::LightCount(string));
        for (const FVector& p : LS::Points(string)) out += TU::Text(" %.1f %.1f %.1f", p.X, p.Y, p.Z);
    });
    return out;
}

bool SameLook(const std::string& a, const std::string& b) {
    std::istringstream x(a), y(b);
    float p = 0.f, q = 0.f;
    int n = 0;
    while (x >> p) {
        if (!(y >> q) || std::fabs(p - q) > 1.f) return false;
        ++n;
    }
    return n == 1 + 3 * kPoints && !(y >> q);
}

bool Holds(std::vector<std::string> want) {
    std::sort(want.begin(), want.end());
    return TU::Poll("the strings that should hang", 20, [&] { return Keys() == want; });
}

std::string KeysNow() {
    std::string out;
    TU::OnGT([&] { out = Joined(Keys()); });
    return out;
}

// ---- the guest ----

std::string RunCommand(int, const std::string& command) {
    const size_t gap = command.find(' ');
    const std::string verb = command.substr(0, gap), arg = gap == std::string::npos ? "" : command.substr(gap + 1);
    if (verb == "only") return Holds(TU::Split(arg)) ? "ok" : "FAIL the guest holds [" + KeysNow() + "], not [" + arg + "]";
    if (verb == "look") return "ok " + Look(arg);
    if (verb == "hang") {
        std::string why;
        const std::string key = Hang(Me(), why);
        return key.empty() ? "INVALID the guest: " + why : "ok " + key;
    }
    if (verb == "take" || verb == "grab") {
        const int had = Items();
        if (!Press(arg) && verb == "take") return "INVALID the guest's press did not run";
        if (!Gone(arg)) return "FAIL the string the guest took still hangs there";
        ::Sleep(2000);
        const int got = Items() - had;
        if (verb == "take" && got != 1) return TU::Text("FAIL the guest took a string and has %d items of it", got);
        return TU::Text("ok %d", got);
    }
    return "INVALID an unknown command";
}

// ---- the host ----

std::string HostHangs(void* by) {
    std::string why;
    const std::string key = Hang(by, why);
    if (key.empty()) TU::Invalid("the host: %s", why.c_str());
    return key;
}

bool GuestHolds(const std::vector<std::string>& want) { return TU::Asked("only " + Joined(want), 40); }

bool BothSee(const std::string& key) {
    std::string there;
    if (TU::Ask("look " + key, 30, there) != TU::Answer::Ok) return false;
    const std::string here = Look(key);
    if (SameLook(here, there)) return true;
    return TU::Fail("the string is %s here and %s at the guest", here.c_str(), there.c_str()), false;
}

bool HostTakes(const std::string& key) {
    const int had = Items();
    if (!Press(key) || !Gone(key)) return TU::Invalid("the host's own take did not run"), false;
    ::Sleep(1000);
    if (Items() == had + 1) return true;
    return TU::Invalid("the host's own take gave no item"), false;
}

void Lead() {
    if (!PS::Begin(TU::Tag()) || !DS::HostUp()) return;

    TU::StepIs("join");
    const std::string a = HostHangs(Me()), b = a.empty() ? "" : HostHangs(Me());
    if (b.empty()) return;
    if (g_cut.load()) return TU::Invalid("the guest's save was cut before the host's strings hung");
    if (!TU::Poll("the guest's save cut", 600, [] { return g_cut.load(); })) return TU::Invalid("no save was cut for the guest");
    if (!HostTakes(a)) return;
    const std::string c = HostHangs(Me());
    if (c.empty() || !DS::GuestAlive()) return;
    if (!GuestHolds({b, c}) || !BothSee(b) || !BothSee(c)) return;
    TU::StepPassed();

    TU::StepIs("host");
    const std::string d = HostHangs(DS::Puppet());
    if (d.empty() || !GuestHolds({b, c, d}) || !BothSee(d)) return;
    TU::StepPassed();

    TU::StepIs("guest");
    std::string g;
    if (TU::Ask("hang", 60, g) != TU::Answer::Ok) return;
    if (!Holds({b, c, d, g})) return TU::Fail("the guest hung %s and the host holds [%s]", g.c_str(), KeysNow().c_str());
    ::Sleep(2000);
    if (!GuestHolds({b, c, d, g}) || !BothSee(g)) return;
    TU::StepPassed();

    TU::StepIs("taken");
    if (!TU::Asked("take " + d, 40)) return;
    if (!Holds({b, c, g}) || !GuestHolds({b, c, g})) return TU::Fail("after the guest's take the host holds [%s]", KeysNow().c_str());
    TU::StepPassed();

    TU::StepIs("back");
    if (!HostTakes(g) || !GuestHolds({b, c})) return;
    TU::StepPassed();

    TU::StepIs("both");
    const std::string e = HostHangs(DS::Puppet());
    if (e.empty() || !GuestHolds({b, c, e})) return;
    const int had = Items();
    const int n = TU::Send("grab " + e);
    ::Sleep(100);
    Press(e);
    std::string got;
    if (TU::Await(n, 40, got, [] { return false; }, [] {}) != TU::Answer::Ok) return;
    if (!Gone(e)) return TU::Fail("the string both took still hangs on the host");
    const int made = Items() - had + std::atoi(got.c_str());
    if (made != 1) return TU::Fail("the string both took gave %d items", made);
    if (!GuestHolds({b, c})) return;
    TU::StepPassed();
    TU::PassAll();
}

}  // namespace

void NoteCaptured(int peerSlot) {
    if (peerSlot == 1) g_cut.store(true);
}

DWORD WINAPI Thread(LPVOID) {
    TU::Open("light_string", "lightstring");
    if (harness::autotest::IsClientRole()) TU::RunGuest(&DS::GuestReady, "", [] {}, &RunCommand);
    else Lead();
    return 0;
}

}  // namespace coop::dev::light_string_drill
