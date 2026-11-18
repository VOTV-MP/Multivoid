// coop/dev/build_state_probe_keys.cpp -- the building-state probe's key-registry act: the host spawns a prop box near the
// client and names its key and a save-loaded prop's key; the client asks the game's own key-to-actor registry for both and
// says what it answered. See coop/dev/build_state_probe.h.

#include "build_state_probe_detail.h"

#include "coop/element/element.h"
#include "coop/element/registry.h"
#include "coop/net/net_clock.h"
#include "coop/props/prop_key_index.h"

#include "harness/autotest/peer_signal.h"

#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/world/keyed_objects.h"

#include <cstdint>
#include <string>
#include <vector>

namespace coop::dev::build_state_probe::detail {
namespace {

namespace PS = harness::autotest::peer_signal;
namespace PK = coop::prop_key_index;
namespace E  = ue_wrap::engine;

constexpr const wchar_t* kBoxPath = L"/Game/objects/prop_box.prop_box_C";
constexpr const char*    kGoSignal = "build_state_probe_keys_go";      // host to client: "<box key> <loaded key>"
constexpr const char*    kReplySignal = "build_state_probe_keys_done";  // client to host: what it found
constexpr uint64_t kPollMs = 250;
constexpr uint64_t kHostBoundMs = 300000;     // the client: the host's word comes within this
constexpr uint64_t kMirrorBoundMs = 90000;    // and both props are on the client within this of it
constexpr uint32_t kLateTicks = 120;          // the second ask of the registry, this many ticks after the first
constexpr uint32_t kSetupBoundTicks = 3000;

enum class HostStep : uint8_t { Spawn, End };
enum class ClientStep : uint8_t { Wait, Look, Late, End };

HostStep   g_host = HostStep::Spawn;
ClientStep g_client = ClientStep::Wait;
uint32_t   g_setupTick = 0;
bool       g_replied = false;
bool       g_sent = false;
uint64_t   g_stepMs = 0, g_nextPollMs = 0;
uint32_t   g_firstTick = 0;
std::wstring g_boxKey, g_loadedKey;
std::string  g_firstReading;

std::wstring Widen(const std::string& s) { return std::wstring(s.begin(), s.end()); }

bool Due(uint64_t now) {
    if (now < g_nextPollMs) return false;
    g_nextPollMs = now + kPollMs;
    return true;
}

bool WireableKey(const std::wstring& k) {
    return !k.empty() && k != L"None" && k.find(L' ') == std::wstring::npos;
}

// A save-loaded prop's key: the first prop in the key index that is not the probe's box.
std::wstring LoadedKeyOtherThan(void* box) {
    std::vector<PK::DebugEntry> all;
    PK::DebugCollect(all);
    for (const PK::DebugEntry& e : all)
        if (e.lane == PK::Lane::Prop && e.actor != box && WireableKey(e.key)) return e.key;
    return {};
}

// "hit" or "miss" for the game's registry, and the line that says it with the key index's own answer.
bool SayLookup(const char* what, const std::wstring& key, const char* when, std::string& summary) {
    void* indexed = PK::Find(key);
    void* gameActor = ue_wrap::keyed_objects::Resolve(key.c_str());
    const coop::element::ElementId eid = coop::element::Registry::Get().EidForActor(indexed);
    const coop::element::Element* el = eid != coop::element::kInvalidId ? coop::element::Registry::Get().Get(eid) : nullptr;
    Info("%s key '%s' %s: key index holds %s (element row=%d mirror=%d); the game's registry %s (available=%d, same actor=%d)",
         what, Narrow(key).c_str(), when, ClassOrNull(indexed).c_str(), el ? 1 : 0, el && el->IsMirror() ? 1 : 0,
         gameActor ? "answers a hit" : "answers a miss", ue_wrap::keyed_objects::Available() ? 1 : 0,
         gameActor && gameActor == indexed ? 1 : 0);
    summary += std::string(what) + "=" + (gameActor ? "hit" : "miss") + " ";
    return indexed != nullptr;
}

}  // namespace

Res TickKeysHost() {
    if (g_host == HostStep::End) return Res::Done;
    if (g_setupTick == 0) g_setupTick = PumpTick();
    ue_wrap::FVector at{}, fwd{};
    if (!Anchor(at, fwd)) {
        if (PumpTick() - g_setupTick < kSetupBoundTicks) return Res::Working;
        Unmeasured("m3", "the client's puppet was never placed");
        g_host = HostStep::End;
        return Res::Done;
    }
    void* cls = ue_wrap::asset_load::LoadObjectByPath(kBoxPath);
    void* box = cls ? E::SpawnActor(cls, Spot(at, fwd, -1)) : nullptr;
    g_boxKey = box ? ue_wrap::prop::GetInteractableKeyString(box) : std::wstring();
    g_loadedKey = LoadedKeyOtherThan(box);
    g_host = HostStep::End;
    if (!WireableKey(g_boxKey) || !WireableKey(g_loadedKey)) {
        Unmeasured("m3", "no keys to name (box '%s', loaded '%s')", Narrow(g_boxKey).c_str(), Narrow(g_loadedKey).c_str());
        return Res::Done;
    }
    Label(box, "keysBox");
    std::string unused;
    SayLookup("host box", g_boxKey, "on the host", unused);
    SayLookup("host save-loaded prop", g_loadedKey, "on the host", unused);
    PS::Mark(kGoSignal, Narrow(g_boxKey) + " " + Narrow(g_loadedKey));
    g_sent = true;
    Info("keys: the host spawned a prop box and told the client its key '%s' and the save-loaded prop's '%s'",
         Narrow(g_boxKey).c_str(), Narrow(g_loadedKey).c_str());
    return Res::Done;
}

bool KeysSent() { return g_sent; }

bool KeysHostReplied() {
    if (g_replied) return true;
    std::string text;
    if (!PS::Peek(kReplySignal, text)) return false;
    g_replied = true;
    Info("keys: the client reports %s", text.c_str());
    return true;
}

Res TickKeysClient() {
    const uint64_t now = coop::net::NowMs();
    switch (g_client) {
    case ClientStep::Wait: {
        if (g_stepMs == 0) g_stepMs = now;
        if (!Due(now)) return Res::Working;
        std::string text;
        if (!PS::Peek(kGoSignal, text)) {
            if (now - g_stepMs < kHostBoundMs) return Res::Working;
            Unmeasured("m3", "the host's keys never came");
            g_client = ClientStep::End;
            return Res::Done;
        }
        const size_t sp = text.find(' ');
        if (sp == std::string::npos) {
            Unmeasured("m3", "the host's keys did not parse: %s", text.c_str());
            g_client = ClientStep::End;
            return Res::Done;
        }
        g_boxKey = Widen(text.substr(0, sp));
        g_loadedKey = Widen(text.substr(sp + 1));
        g_stepMs = now;
        g_client = ClientStep::Look;
        return Res::Working;
    }
    case ClientStep::Look: {
        if (!Due(now)) return Res::Working;
        if (!PK::Find(g_boxKey) || !PK::Find(g_loadedKey)) {
            if (now - g_stepMs < kMirrorBoundMs) return Res::Working;
            Unmeasured("m3", "a prop was never on the client (box %s, loaded %s)", PK::Find(g_boxKey) ? "yes" : "no",
                       PK::Find(g_loadedKey) ? "yes" : "no");
            PS::Mark(kReplySignal, "unmeasured: a prop was never on the client");
            g_client = ClientStep::End;
            return Res::Done;
        }
        std::string summary;
        SayLookup("box mirror", g_boxKey, "first read", summary);
        SayLookup("save-loaded prop", g_loadedKey, "first read", summary);
        g_firstReading = summary;
        g_firstTick = PumpTick();
        g_client = ClientStep::Late;
        return Res::Working;
    }
    case ClientStep::Late: {
        if (PumpTick() - g_firstTick < kLateTicks) return Res::Working;
        std::string summary;
        SayLookup("box mirror", g_boxKey, "late read", summary);
        SayLookup("save-loaded prop", g_loadedKey, "late read", summary);
        PS::Mark(kReplySignal, "first: " + g_firstReading + "late: " + summary);
        g_client = ClientStep::End;
        return Res::Done;
    }
    default:
        return Res::Done;
    }
}

void ResetKeys() {
    g_host = HostStep::Spawn;
    g_client = ClientStep::Wait;
    g_setupTick = 0;
    g_replied = g_sent = false;
    g_stepMs = g_nextPollMs = 0;
    g_firstTick = 0;
    g_boxKey.clear();
    g_loadedKey.clear();
    g_firstReading.clear();
}

}  // namespace coop::dev::build_state_probe::detail
