// harness/autotest/ground_hose_drill_common.cpp -- the garden hose drill's verdicts, waits, legs and fixtures. See
// ground_hose_drill.h.

#include "ground_hose_drill.h"

#include "disc_drills.h"   // co-located private header (src tree, not include/)
#include "harness/autotest/peer_signal.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/player/players_registry.h"
#include "coop/props/prop_key_index.h"
#include "coop/session/rig_verdict.h"
#include "coop/world/ground_hose_sync.h"

#include "ue_wrap/actors/ground_hose.h"
#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/devices/appliance.h"
#include "ue_wrap/engine/engine.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace harness::autotest::ground_hose_drill {
namespace {

namespace A = ue_wrap::appliance;
namespace E = ue_wrap::engine;
namespace H = ue_wrap::ground_hose;
namespace OI = ue_wrap::object_index;
namespace PS = harness::autotest::peer_signal;
namespace R = ue_wrap::reflection;
using disc_drill::OnGameThread;

constexpr const wchar_t* kFaucetPath = L"/Game/objects/faucet.faucet_C";
constexpr const char* kFailMark = "fail";
constexpr const char* kInvalidMark = "invalid";

std::string g_arm;   // empty until the run's mode is read

const char* ModeName(Mode m) { return m == Mode::Forge ? "forge" : m == Mode::Join ? "join" : "green"; }

// The arm a pair of reds names, or null. Each mode has its own reds, each on its own peer.
const char* ArmFor(Mode mode, const std::string& host, const std::string& client) {
    const bool hostOff = host == "off", clientOff = client == "off";
    switch (mode) {
        case Mode::Green:
            if (hostOff && clientOff) return "green";
            if (host == "no_state" && clientOff) return "red_state";
            if (hostOff && client == "no_intent") return "red_intent";
            return nullptr;
        case Mode::Forge:
            if (clientOff && hostOff) return "forge";
            if (clientOff && host == "no_judge") return "red_judge";
            return nullptr;
        case Mode::Join:
            if (clientOff && hostOff) return "join";
            if (clientOff && host == "no_join") return "red_join";
            return nullptr;
    }
    return nullptr;
}

// The other peer has said FAIL or INVALID: no wait of this peer goes on, and none says a second verdict.
bool Stopped() {
    std::string t;
    return PS::Peek(kFailMark, t) || PS::Peek(kInvalidMark, t);
}

bool ReadFlag(void* obj, const wchar_t* name, bool& out) {
    int32_t off = -1;
    uint8_t mask = 0;
    if (!obj || !R::FindBoolProperty(R::ClassOf(obj), name, off, mask) || off < 0 || !mask) return false;
    out = (static_cast<const uint8_t*>(obj)[off] & mask) != 0;
    return true;
}

std::string Arm() { return g_arm.empty() ? std::string(ModeName(ModeOfRun())) : g_arm; }

}  // namespace

Mode ModeOfRun() {
    if (coop::config::ReadEnv("VOTVCOOP_GROUND_HOSE_REJOIN") == "1") return Mode::Join;
    if (coop::config::ReadEnv("VOTVCOOP_GROUND_HOSE_FORGE") == "1") return Mode::Forge;
    return Mode::Green;
}

std::string OwnRed() { return coop::config::ResolveEnum(coop::config_registry::rows::ground_hose_red); }

bool SetArm(Mode mode, const std::string& hostRed, const std::string& clientRed) {
    const char* arm = ArmFor(mode, hostRed, clientRed);
    if (!arm)
        return Invalid("ground_hose_red host=" + hostRed + " client=" + clientRed + " is no arm of the " + ModeName(mode) +
                       " drill");
    g_arm = arm;
    return true;
}

// ---- the verdict -------------------------------------------------------------------------------------------------------

bool Fail(const char* leg, const std::string& why) {
    UE_LOGW("ground-hose: leg %hs MISSED -- %hs", leg, why.c_str());
    PS::Mark(kFailMark, leg);
    coop::rig_verdict::Say(kTag, coop::rig_verdict::Outcome::Fail, "%s: %s [arm %s]", leg, why.c_str(), Arm().c_str());
    return false;
}

bool Invalid(const std::string& why) {
    PS::Mark(kInvalidMark, "1");
    coop::rig_verdict::Say(kTag, coop::rig_verdict::Outcome::Invalid, "%s [arm %s]", why.c_str(), Arm().c_str());
    return false;
}

void Pass(const std::string& what) {
    coop::rig_verdict::Say(kTag, coop::rig_verdict::Outcome::Pass, "%s [arm %s]", what.c_str(), Arm().c_str());
}

// ---- waits -------------------------------------------------------------------------------------------------------------

bool Until(const std::string& what, int sec, const std::function<bool()>& pred) {
    for (int i = 0; i < sec * 10; ++i) {
        if (pred()) return true;
        if (Stopped()) return false;
        PS::detail::SleepStep();
    }
    return Invalid(what + " not within " + std::to_string(sec) + "s");
}

bool UntilGame(const std::string& what, int sec, const std::function<bool()>& pred) {
    return Until(what, sec, [&] {
        bool r = false;
        OnGameThread([&] { r = pred(); });
        return r;
    });
}

bool AwaitMark(const std::string& name, std::string& text, int sec) {
    return Until("the other peer's '" + name + "'", sec, [&] { return PS::Peek(name.c_str(), text); });
}

Counters Snap() {
    Counters c;
    OnGameThread([&] { c = coop::ground_hose_sync::ReadCounters(); });
    return c;
}

uint32_t RefusedTotal(const Counters& c) {
    uint32_t n = 0;
    for (uint32_t r : c.refused) n += r;
    return n;
}

bool IntentsHandled(const Counters& c, uint32_t sent) { return c.routesLaid + c.takesDone + RefusedTotal(c) >= sent; }

bool IntentsAnswered(const Counters& c, uint32_t sent) { return IntentsHandled(c, sent) && c.owedPending == 0; }

bool StatesHandled(const Counters& c, uint32_t sent) { return c.statesReceived >= sent && c.statesWaiting == 0; }

// ---- legs --------------------------------------------------------------------------------------------------------------

bool Act(const char* leg, bool host, bool sends, const std::function<bool()>& verb) {
    const std::string step = leg;
    const Counters before = Snap();
    bool done = true;
    if (verb) OnGameThread([&] { done = verb(); });
    if (!done) return false;
    // The lane's own send follows the game's announcement at its next drain; a send it withheld (a red arm) is counted too.
    if (sends &&
        !Until("this peer's lane to send for '" + step + "'", kBoundSec, [&] {
            const Counters c = Snap();
            return host ? c.statesAttempted > before.statesAttempted : c.intentsAttempted > before.intentsAttempted;
        }))
        return false;
    const Counters c = Snap();
    PS::Mark(("sent_" + step).c_str(), std::to_string(host ? c.statesSent : c.intentsSent));
    std::string ok;
    return AwaitMark("ok_" + step, ok, kBoundSec);
}

bool Checked(const char* leg, const char* what, const std::function<bool()>& seen, const std::function<std::string()>& detail) {
    // One read, in a task after a drain that left the object index whole: a hose spawned a task ago is listed.
    for (int i = 0; i < kBoundSec * 10; ++i) {
        int r = 0;   // 0 not yet, 1 there, 2 missing
        std::string why;
        OnGameThread([&] {
            if (!OI::IsSeeded() || OI::Backlog() != 0) return;
            r = seen() ? 1 : 2;
            if (r == 2 && detail) why = detail();
        });
        if (r == 1) {
            UE_LOGI("ground-hose: leg %hs OK -- %hs", leg, what);
            return true;
        }
        if (r == 2) return Fail(leg, std::string(what) + (why.empty() ? "" : ": ") + why);
        if (Stopped()) return false;
        PS::detail::SleepStep();
    }
    return Invalid(std::string("the object index did not catch up for '") + leg + "'");
}

bool Judge(const char* leg, const char* what, const Settled& settled, const std::function<bool()>& seen,
           const std::function<std::string()>& detail, Counters* at) {
    const std::string step = leg;
    std::string word;
    if (!AwaitMark("sent_" + step, word, kBoundSec)) return false;
    const uint32_t sent = static_cast<uint32_t>(std::strtoul(word.c_str(), nullptr, 10));
    if (!UntilGame("this peer's lane to handle what '" + step + "' sent", kBoundSec,
                   [&] { return settled(coop::ground_hose_sync::ReadCounters(), sent); }))
        return false;
    if (at) *at = Snap();
    if (!Checked(leg, what, seen, detail)) return false;
    PS::Mark(("ok_" + step).c_str(), "1");
    return true;
}

// ---- the fixture -------------------------------------------------------------------------------------------------------

namespace {

std::string Narrow(const std::wstring& w) { return std::string(w.begin(), w.end()); }
std::wstring Widen(const std::string& s) { return std::wstring(s.begin(), s.end()); }

std::string Field(const std::wstring& w) { return w.empty() ? std::string("-") : Narrow(w); }
std::wstring Unfield(const std::string& s) { return s == "-" ? std::wstring() : Widen(s); }

void AppendVec(std::string& out, const ue_wrap::FVector& v) {
    char b[80];
    std::snprintf(b, sizeof(b), "|%.2f|%.2f|%.2f", v.X, v.Y, v.Z);
    out += b;
}

bool ReadVec(const std::vector<std::string>& t, size_t at, ue_wrap::FVector& v) {
    if (at + 3 > t.size()) return false;
    v.X = std::strtof(t[at].c_str(), nullptr);
    v.Y = std::strtof(t[at + 1].c_str(), nullptr);
    v.Z = std::strtof(t[at + 2].c_str(), nullptr);
    return true;
}

}  // namespace

std::string EndsLine(const Fix& fx) {
    std::string out = fx.hostRed + "|" + Field(fx.fk) + "|" + Field(fx.fk2) + "|" + Field(fx.s1) + "|" + Field(fx.s2) + "|" +
                      Field(fx.box);
    AppendVec(out, fx.fkAt);
    AppendVec(out, fx.fk2At);
    AppendVec(out, fx.connector);
    return out;
}

bool ParseEnds(const std::string& line, Fix& fx) {
    std::vector<std::string> t;
    for (size_t from = 0;;) {
        const size_t bar = line.find('|', from);
        t.push_back(line.substr(from, bar == std::string::npos ? std::string::npos : bar - from));
        if (bar == std::string::npos) break;
        from = bar + 1;
    }
    if (t.size() != 15 || t[0].empty()) return false;
    fx.hostRed = t[0];
    fx.fk = Unfield(t[1]);
    fx.fk2 = Unfield(t[2]);
    fx.s1 = Unfield(t[3]);
    fx.s2 = Unfield(t[4]);
    fx.box = Unfield(t[5]);
    return !fx.fk.empty() && ReadVec(t, 6, fx.fkAt) && ReadVec(t, 9, fx.fk2At) && ReadVec(t, 12, fx.connector);
}

ue_wrap::FVector Near(float dx, float dy) {
    void* pawn = coop::players::Registry::Get().Local();
    ue_wrap::FVector me{};
    if (pawn) E::TryGetActorLocation(pawn, me);
    return {me.X + dx, me.Y + dy, me.Z};
}

std::wstring SpawnFaucet(const std::wstring& key, const ue_wrap::FVector& at) {
    void* cls = ue_wrap::asset_load::LoadObjectByPath(kFaucetPath);
    void* made = cls ? E::SpawnActor(cls, at) : nullptr;
    if (!made) return {};
    if (!key.empty()) {
        const int32_t off = R::FindPropertyOffset(R::ClassOf(made), L"Key");
        const R::FName name = ue_wrap::fname_utils::StringToFName(key.c_str());
        if (off >= 0) std::memcpy(static_cast<uint8_t*>(made) + off, &name, sizeof(name));
    }
    A::EnsureResolved();
    return A::GetKeyString(made);
}

std::wstring SpawnProp(const wchar_t* path, const ue_wrap::FVector& at) {
    void* cls = ue_wrap::asset_load::LoadObjectByPath(path);
    void* made = cls ? E::SpawnActor(cls, at) : nullptr;
    return made ? ue_wrap::prop::GetInteractableKeyString(made) : std::wstring();
}

void* Faucet(const std::wstring& key) { return H::FindFaucet(key); }
void* Prop(const std::wstring& key) { return coop::prop_key_index::Find(key); }

void* HoseByKey(const std::wstring& key) {
    std::vector<void*> hoses;
    H::ListHoses(hoses);
    for (void* h : hoses)
        if (H::KeyOf(h) == key) return h;
    return nullptr;
}

bool Sprays(void* sprinkler) {
    bool on = false;
    return ReadFlag(sprinkler, L"active", on) && on;
}

bool FaucetOn(void* faucet) {
    bool on = false;
    return ReadFlag(faucet, L"active", on) && on;
}

namespace {

constexpr const wchar_t* kCoilPath = L"/Game/objects/prop_hose.prop_hose_C";

// The hose class, loaded by this peer's own laying: a coil would have loaded it. A peer is only laid a hose by the lane,
// which loads the class itself.
bool HoseLoaded() {
    if (H::HoseClass()) return true;
    ue_wrap::asset_load::LoadObjectByPath(kCoilPath);
    return H::HoseClass() != nullptr;
}

}  // namespace

void* LayHose(const std::wstring& key, void* faucet, void* sprinkler) {
    ue_wrap::FVector con{}, end{};
    if (!HoseLoaded() || !faucet || !H::FaucetConnector(faucet, con)) return nullptr;
    if (sprinkler) {
        if (!E::TryGetActorLocation(sprinkler, end)) return nullptr;
    } else {
        end = {con.X + 300.f, con.Y, con.Z};
    }
    void* hose = H::Spawn(con);
    ue_wrap::save_record::SaveRecord rec;
    if (!hose || !H::Capture(hose, rec)) return nullptr;
    rec.key = key;
    rec.vectors = {{{con.X, con.Y, con.Z}, {(con.X + end.X) / 2, (con.Y + end.Y) / 2, end.Z}, {end.X, end.Y, end.Z}}};
    rec.names = {{A::GetKeyString(faucet), sprinkler ? ue_wrap::prop::GetInteractableKeyString(sprinkler) : std::wstring(L"None")}};
    return H::Apply(hose, rec, faucet, sprinkler, ue_wrap::save_record::ClassLoad::Immediate) ? hose : nullptr;
}

bool TiedHose(void* h, const std::wstring& fk, const std::wstring& sk) {
    void* f = Faucet(fk);
    void* s = sk.empty() ? nullptr : Prop(sk);
    return h && f && !H::IsLaying(h) && H::FaucetOf(h) == f && (sk.empty() || (s && H::SprinklerOf(h) == s));
}

bool Tied(const std::wstring& key, const std::wstring& fk, const std::wstring& sk) { return TiedHose(HoseByKey(key), fk, sk); }

std::string Reading(const std::wstring& key, const std::wstring& fk, const std::wstring& sk) {
    void* h = HoseByKey(key);
    void* f = Faucet(fk);
    void* s = sk.empty() ? nullptr : Prop(sk);
    char b[160];
    std::snprintf(b, sizeof(b), "hose here=%d laying=%d faucet here=%d tied=%d sprinkler here=%d tied=%d sprays=%d", h ? 1 : 0,
                  h && H::IsLaying(h) ? 1 : 0, f ? 1 : 0, h && f && H::FaucetOf(h) == f ? 1 : 0, s ? 1 : 0,
                  h && s && H::SprinklerOf(h) == s ? 1 : 0, Sprays(s) ? 1 : 0);
    return b;
}

}  // namespace harness::autotest::ground_hose_drill
