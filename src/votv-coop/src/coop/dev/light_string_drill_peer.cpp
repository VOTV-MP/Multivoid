// coop/dev/light_string_drill_peer.cpp -- see light_string_drill_detail.h.

#include "light_string_drill_detail.h"

#include "drill_turns.h"  // the turns and the marker (src-local)

#include "coop/dev/drill_hand.h"
#include "coop/player/hand_item.h"
#include "coop/player/players_registry.h"
#include "coop/world/light_string_sync.h"
#include "harness/session_runtime.h"

#include "ue_wrap/actors/inventory.h"
#include "ue_wrap/actors/light_string.h"
#include "ue_wrap/actors/prop_use.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/field_io.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_attach.h"
#include "ue_wrap/engine/hit_result.h"

#include <algorithm>
#include <cmath>
#include <sstream>

namespace coop::dev::light_string_drill::peer {
namespace {

namespace DM = coop::dev::drill_marker;
namespace E  = ue_wrap::engine;
namespace HI = coop::hand_item;
namespace LD = coop::light_string_sync::dev;
namespace LS = ue_wrap::light_string;
namespace R  = ue_wrap::reflection;
namespace TU = coop::dev::drill_turns;
using ue_wrap::FVector;

constexpr const wchar_t* kLitRow = L"xmaslights";
constexpr const wchar_t* kLitClass = L"prop_xmaslights_C";
constexpr const wchar_t* kDarkRow = L"xmaslights_0";
constexpr const wchar_t* kDarkClass = L"prop_xmaslights_nolight_C";
constexpr const wchar_t* kAxeRow = L"axe";
constexpr const wchar_t* kAxeClass = L"prop_axe_C";

int g_hung = 0;   // strings this machine hung, so that few share a place

std::string Narrow(const std::wstring& w) { return std::string(w.begin(), w.end()); }
std::wstring Wide(const std::string& s) { return std::wstring(s.begin(), s.end()); }

// This player's hand takes the item of `cls`, or empties with no class; a guest's is then announced.
bool TakeInHand(const wchar_t* row, const wchar_t* cls, bool guest) {
    bool took = false;
    TU::OnGT([&] { took = coop::dev::drill_hand::TakeIntoHandNow(row, cls); });
    return took && TU::Poll("the item in the hand", 15, [&] {
        void* const hand = HI::LocalHandActor();
        return hand && R::NameEquals(R::NameOf(R::ClassOf(hand)), cls) && (!guest || HI::OwnAnnounced(cls));
    });
}

// An empty hand, then the item: the host counts it as a new hold.
bool NewHold(bool noLight, bool guest) {
    bool emptied = false;
    TU::OnGT([&] { emptied = coop::dev::drill_hand::TakeIntoHandNow(L"None", nullptr); });
    if (!emptied || !TU::Poll("the empty hand", 15, [] {
            return !HI::LocalHandActor() && !HI::OwnAnnounced(kLitClass) && !HI::OwnAnnounced(kDarkClass);
        }))
        return false;
    return TakeInHand(noLight ? kDarkRow : kLitRow, noLight ? kDarkClass : kLitClass, guest);
}

bool Use(const wchar_t* verb) {
    void* const hand = HI::LocalHandActor();
    void* const fn = hand ? R::FindDispatchFunctionCached(R::ClassOf(hand), verb) : nullptr;
    ue_wrap::ParamFrame f(fn);
    return fn && f.valid() && f.Set<void*>(L"player", Me()) && ue_wrap::Call(hand, f);
}

// The key of a finished string this world did not have among `before`.
std::string NewKey(const std::vector<std::string>& before) {
    std::vector<void*> all;
    LS::List(all);
    for (void* o : all) {
        if (!LS::IsFinished(o)) continue;
        const std::string key = Narrow(LS::EnsureKey(o));
        if (!key.empty() && std::find(before.begin(), before.end(), key) == before.end()) return key;
    }
    return "";
}

// A guest's asks are all sent, then the marker behind them.
bool MarkAsks() {
    if (!Settle()) return false;
    bool sent = false;
    TU::OnGT([&] { sent = DM::Send(harness::session_runtime::Session(), DM::Tag::kLightString, 1); });
    return sent;
}

bool AwaitHost(const std::string& token) {
    return TU::AwaitMark(DM::Tag::kLightString, static_cast<uint32_t>(std::stoul(token))) && Settle();
}

// One ask past the guest's own game, with the item in its hand by a new hold.
std::string Forge(const std::string& kind, const std::string& key) {
    if (kind != "again" && !NewHold(false, true)) return "INVALID the guest: no string of lights came to the hand";
    if (kind == "axe" && !TakeInHand(kAxeRow, kAxeClass, true)) return "INVALID the guest: no axe came to the hand";
    bool sent = false;
    TU::OnGT([&] {
        std::vector<FVector> points = Line(Me(), kind == "points" ? 129 : kind == "step" || kind == "reach" ? 2 : 4);
        if (points.empty()) return;
        if (kind == "step") points[1] = FVector{points[0].X + 600.f, points[0].Y, points[0].Z};
        if (kind == "reach")
            for (FVector& p : points) p.X += 4000.f;
        sent = LD::SendLay(Wide(key), false, points);
    });
    return sent && MarkAsks() ? "ok" : "INVALID the guest's ask was not sent";
}

}  // namespace

void* Me() { return coop::players::Registry::Get().Local(); }

std::vector<std::string> Keys() {
    std::vector<void*> all;
    std::vector<std::string> keys;
    LS::List(all);
    for (void* o : all)
        if (LS::IsFinished(o)) keys.push_back(Narrow(LS::KeyOf(o)));
    std::sort(keys.begin(), keys.end());
    return keys;
}

std::string Joined(const std::vector<std::string>& keys) {
    std::string out;
    for (const std::string& k : keys) out += (out.empty() ? "" : std::string(1, kSep)) + k;
    return out;
}

void* Find(const std::string& key) {
    std::vector<void*> all;
    LS::List(all);
    for (void* o : all)
        if (LS::IsFinished(o) && LS::KeyOf(o) == Wide(key)) return o;
    return nullptr;
}

std::string Look(const std::string& key) {
    std::string out;
    TU::OnGT([&] {
        void* const string = Find(key);
        if (!string) return;
        out = LS::HasNoLight(string) ? "1" : "0";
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
    return n > 1 && !(y >> q);
}

int Items(bool noLight) {
    ue_wrap::inventory::LivePersonalStore store;
    if (!ue_wrap::inventory::ReadLivePersonalStore(store)) return -1;
    int n = 0;
    for (const auto& r : store.records)
        if (r.className == (noLight ? kDarkClass : kLitClass)) ++n;
    return n;
}

std::vector<FVector> Line(void* by, int n) {
    std::vector<FVector> out;
    FVector at{};
    if (!by || !E::TryGetActorLocation(by, at)) return out;
    const float side = 30.f * static_cast<float>(g_hung++ % 4);
    for (int i = 0; i < n; ++i) {
        const int row = i / 10, col = row % 2 ? 9 - i % 10 : i % 10;   // to and fro, each step 50 cm
        out.push_back({at.X + 150.f + side + 50.f * static_cast<float>(row), at.Y - 225.f + 50.f * static_cast<float>(col),
                       at.Z + 80.f});
    }
    return out;
}

std::string Hang(bool noLight, bool guest, void* by, int points, std::string& why) {
    if (!NewHold(noLight, guest)) return why = "no string of lights came to the hand", "";
    std::vector<std::string> before;
    std::string key;
    bool ran = false;
    TU::OnGT([&] {
        before = Keys();
        void* const root = Me() ? E::RootComponentOf(Me()) : nullptr;
        const std::vector<FVector> line = Line(by, points);
        ran = root && !line.empty();
        for (size_t i = 0; ran && i < line.size(); ++i) {
            void* const hand = HI::LocalHandActor();
            ran = hand && ue_wrap::hit_result::WriteField(Me(), L"hitResult", Me(), root, line[i]) &&
                  ue_wrap::field_io::WriteBoolProperty(hand, L"canPlace", true) && Use(L"playerHandUse_LMB");
        }
        ran = ran && Use(L"playerHandUse_RMB");
        // Read at once: a refused one is gone again within a round trip. The string born in this task is listed only once
        // the index has applied its birth.
        if (ran) {
            ue_wrap::object_index::DrainAll();
            key = NewKey(before);
        }
    });
    if (!ran) return why = "a click of the item did not run", "";
    if (key.empty() && !TU::Poll("the finished string", 10, [&] { return !(key = NewKey(before)).empty(); }))
        return why = "the clicks left no finished string", "";
    if (!TU::Poll("the item spent", 10, [noLight] {
            void* const hand = HI::LocalHandActor();
            return !hand || !R::NameEquals(R::NameOf(R::ClassOf(hand)), noLight ? kDarkClass : kLitClass);
        }))
        return why = "the item stayed in the hand", "";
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

bool Settle() {
    return TU::Poll("this peer's words and asks sent and applied", 60, [] { return LD::Drained(); });
}

// has, only, gone, count, release: after the host's marker. hang, press, grab, laytake, forge, takes: answered with the
// asks marked.
std::string RunCommand(int, const std::string& command) {
    std::istringstream in(command);
    std::string verb, a, b;
    in >> verb >> a >> b;
    if (verb == "has" || verb == "only" || verb == "gone") {
        if (!AwaitHost(b)) return "INVALID the host's marker never came";
        std::string keys;
        bool there = false;
        TU::OnGT([&] {
            keys = Joined(Keys());
            there = Find(a) != nullptr;
        });
        if (verb == "has") return there ? "ok " + Look(a) : "FAIL the guest has no string " + a;
        if (verb == "gone") return there ? "FAIL the string " + a + " still hangs at the guest" : "ok";
        std::vector<std::string> want;
        std::istringstream list(a);
        for (std::string k; std::getline(list, k, kSep);) want.push_back(k);
        std::sort(want.begin(), want.end());
        return keys == Joined(want) ? "ok" : "FAIL the guest holds [" + keys + "], not [" + Joined(want) + "]";
    }
    if (verb == "count") {
        if (!AwaitHost(a)) return "INVALID the host's marker never came";
        int lit = -1, dark = -1;
        uint32_t given = 0;
        TU::OnGT([&] {
            lit = Items(false);
            dark = Items(true);
            given = coop::light_string_sync::ReadCounters().given;
        });
        return TU::Text("ok %d %d %u", lit, dark, given);
    }
    if (verb == "hang") {
        std::string why;
        const std::string key = Hang(a == "dark", true, Me(), 4, why);
        if (key.empty()) return "INVALID the guest: " + why;
        return MarkAsks() ? "ok " + key : "INVALID the guest's ask was not sent";
    }
    if (verb == "hold") {
        TU::OnGT([&] { LD::HoldWords(a == "1"); });
        return "ok";
    }
    if (verb == "release") {
        // The marker came behind the host's words, which waited: they are applied together.
        if (!TU::AwaitMark(DM::Tag::kLightString, static_cast<uint32_t>(std::stoul(a)))) return "INVALID no host marker";
        TU::OnGT([] { LD::HoldWords(false); });
        return Settle() ? "ok" : "INVALID the guest's words were not all applied";
    }
    if (verb == "laytake") {
        // A hanging and a take of it, both by the game's own verbs, held back and sent in one tick.
        std::string why;
        TU::OnGT([] { LD::HoldAsks(true); });
        const std::string key = Hang(false, true, Me(), 4, why);
        const bool both = !key.empty() && TU::Poll("the hanging's ask", 30, [] { return LD::AsksWaiting() == 1; }) &&
                          Press(key) && TU::Poll("the take's ask", 30, [] { return LD::AsksWaiting() == 2; });
        TU::OnGT([] { LD::HoldAsks(false); });
        if (!both) return "INVALID the guest: its hanging and take were not both asked " + why;
        return MarkAsks() ? "ok " + key : "INVALID the guest's asks were not sent";
    }
    if (verb == "press") return Press(a) && MarkAsks() ? "ok" : "INVALID the guest's press did not run";
    if (verb == "grab") {
        // The host's take is done and its word waits here unapplied: the guest takes the copy it still sees.
        if (!TU::AwaitMark(DM::Tag::kLightString, static_cast<uint32_t>(std::stoul(b)))) return "INVALID no host marker";
        const bool pressed = Press(a);
        TU::OnGT([] { LD::HoldWords(false); });
        return pressed && MarkAsks() ? "ok" : "INVALID the guest's press did not run";
    }
    if (verb == "forge") return Forge(a, b);
    if (verb == "takes") {
        int sent = 0;
        TU::OnGT([&] {
            for (int i = 0; i < std::stoi(a); ++i) sent += LD::SendTake(Wide(b)) ? 1 : 0;
        });
        return sent == std::stoi(a) && MarkAsks() ? "ok" : "INVALID the guest's takes were not sent";
    }
    if (verb == "rejoin") return "ok";
    return "INVALID an unknown command";
}

}  // namespace coop::dev::light_string_drill::peer
