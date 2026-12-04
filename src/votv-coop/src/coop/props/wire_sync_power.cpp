// coop/props/wire_sync_power.cpp -- the wire parts a host's circuit lights, and how a client shows them. See
// coop/props/wire_sync.h.

#include "wire_sync_detail.h"

#include "coop/element/element.h"
#include "coop/element/registry.h"
#include "coop/net/session.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"

#include <windows.h>

#include <unordered_map>

namespace coop::wire_sync::detail {
namespace {

namespace EL = coop::element;

constexpr uint64_t kOnForMs = 300;      // a part passed within this long is on (a steady circuit's passes: 110-220 ms apart)
constexpr uint64_t kPowerEveryMs = 50;  // HOST: how often the parts' edges go out

// What a client shows of a part its host says is on.
enum class Show : uint8_t { None, Replay, Jet, Turbine };
Show ShowOf(void* part) {
    static const wchar_t* const kReplay[] = {L"prop_wireComponent_bulb_C",      L"prop_wireComponent_pixel_C",
                                             L"prop_wireComponent_polarized_C", L"prop_wireComponent_polarizedRef_C",
                                             L"prop_wireComponent_piezo_C",     L"prop_wireComponent_laserSensor_C",
                                             L"prop_wireComponent_laser_C",     L"prop_wireComponent_tpBeam_C"};
    // The part's class or one it descends from (the teleport orb is a teleport beam).
    for (void* cls = part && R::IsLive(part) ? R::ClassOf(part) : nullptr; cls; cls = R::SuperStructOf(cls)) {
        const R::FName& n = R::NameOf(cls);
        for (const wchar_t* c : kReplay)
            if (R::NameEquals(n, c)) return Show::Replay;
        if (R::NameEquals(n, L"prop_wireComponent_jet_C")) return Show::Jet;
        if (R::NameEquals(n, L"prop_wireComponent_turbine_C")) return Show::Turbine;
    }
    return Show::None;
}

// A part is on while its circuit passed it within kOnForMs or within the last kOnForFrames host frames: a host frame that
// stalls past kOnForMs (a save, a load) is not a power lost, which would blink every lit part off and on for the clients.
constexpr uint64_t kOnForFrames = 4;
uint64_t g_frame = 0;   // HOST: the lane's ticks
struct Lit { uint64_t last; bool sent; uint64_t lastFrame; };
std::unordered_map<uint32_t, Lit> g_lit;   // HOST: the parts that show, by eid

struct Shown { Show show; };
std::unordered_map<uint32_t, Shown> g_on;   // CLIENT: the parts the host says are on

void RunPart(void* part) {
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(part), L"wirePass"));
    if (!f.valid()) return;
    f.Set<void*>(L"wire", nullptr);
    ue_wrap::Call(part, f);
}

void Effects(void* part, Show s, bool on) {
    const wchar_t* comps[2] = {L"particlesystem", s == Show::Jet ? L"rozbeam_loop" : L"underwaterloop"};
    if (on && s == Show::Turbine) {
        const bool* uw = Field<bool>(part, L"underwater");
        if (uw && !*uw) return;
    }
    for (const wchar_t* name : comps) {
        void** c = Field<void*>(part, name);
        if (!c || !*c || !R::IsLive(*c)) continue;
        ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(*c), on ? L"Activate" : L"Deactivate"));
        if (!f.valid()) continue;
        if (on) f.Set<bool>(L"bReset", false);
        ue_wrap::Call(*c, f);
    }
}

}  // namespace

void NotePassed(void* part) {
    if (!IsHost() || !IsPart(part) || ShowOf(part) == Show::None) return;
    if (const uint32_t eid = EidOf(part)) {
        Lit& l = g_lit[eid];
        l.last = ::GetTickCount64();
        l.lastFrame = g_frame;
    }
}

void PowerTick(uint64_t frame) {
    g_frame = frame;
    const uint64_t now = ::GetTickCount64();
    if (IsClient()) {
        g_applying = true;
        for (const auto& [eid, s] : g_on) {
            if (s.show != Show::Replay) continue;
            void* const a = EL::LiveActorOfType(eid, EL::ElementType::Prop);
            if (IsPart(a)) RunPart(a);
        }
        g_applying = false;
        return;
    }
    if (!IsHost()) return;
    static uint64_t s_next = 0;
    if (now < s_next) return;
    s_next = now + kPowerEveryMs;
    N::WirePowerPayload p{};
    for (auto it = g_lit.begin(); it != g_lit.end();) {
        const bool on = now < it->second.last + kOnForMs || g_frame <= it->second.lastFrame + kOnForFrames;
        if (on != it->second.sent) {
            if (p.n == N::kWirePowerMax) {
                g_session->SendReliable(N::ReliableKind::WirePower, &p, sizeof(p));
                p = N::WirePowerPayload{};
            }
            p.eid[p.n] = it->first;
            p.on[p.n++] = on ? 1 : 0;
            it->second.sent = on;
            if (on) ++g_partsOn;
        }
        if (!on && now > it->second.last + 10000) it = g_lit.erase(it);
        else ++it;
    }
    if (p.n) g_session->SendReliable(N::ReliableKind::WirePower, &p, sizeof(p));
}

void SendPowerTo(int slot) {
    N::WirePowerPayload p{};
    for (const auto& [eid, l] : g_lit)
        if (l.sent && p.n < N::kWirePowerMax) { p.eid[p.n] = eid; p.on[p.n++] = 1; }
    if (p.n) g_session->SendReliableToSlot(slot, N::ReliableKind::WirePower, &p, sizeof(p));
}

void OnPowerMsg(const N::WirePowerPayload& p) {
    if (!IsClient()) return;
    for (int i = 0; i < p.n && i < N::kWirePowerMax; ++i) {
        void* const a = EL::LiveActorOfType(p.eid[i], EL::ElementType::Prop);
        const Show s = IsPart(a) ? ShowOf(a) : Show::None;
        if (p.on[i]) {
            g_on[p.eid[i]] = {s};
            if (s == Show::Jet || s == Show::Turbine) Effects(a, s, true);
            if (++g_partsOn <= 8) UE_LOGI("wire_sync: CLIENT part eid %u on", p.eid[i]);
        } else {
            g_on.erase(p.eid[i]);
            if (s == Show::Jet || s == Show::Turbine) Effects(a, s, false);
        }
    }
}

void PowerReset() {
    g_lit.clear();
    g_on.clear();
}

}  // namespace coop::wire_sync::detail
