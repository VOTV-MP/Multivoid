// coop/interactables/surface_wash.cpp -- see coop/interactables/surface_wash.h for the design.

#include "coop/interactables/surface_wash.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/element/intent_authority.h"
#include "coop/interactables/washer_reach.h"
#include "coop/net/intent_bucket.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/net/wire_key_util.h"
#include "coop/player/hand_item.h"
#include "coop/session/net_pump.h"  // IsInAnnouncedWorld
#include "ue_wrap/core/component_calls.h"
#include "ue_wrap/core/hot_path_guard.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/world_identity.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/world/keyed_objects.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <map>
#include <set>
#include <string>

namespace coop::surface_wash {
namespace {

namespace HI = coop::hand_item;
namespace R = ue_wrap::reflection;
namespace sg = ue_wrap::script_gate;

UE_FACT_FN(kRowSink, "surface_wash", L"sink_C", L"cleanSponge", Declared);
UE_FACT_FN(kRowToilet, "surface_wash", L"toilet_C", L"cleanSponge", Declared);
UE_FACT_FN(kRowShower, "surface_wash", L"prop_shower_C", L"cleanSponge", Declared);
UE_FACT_FN(kRowUse, "surface_wash", L"toilet_C", L"actionOptionIndex", Declared);
constexpr int kTagSink = 0x53555701, kTagToilet = 0x53555702, kTagShower = 0x53555703, kTagUse = 0x53555704;  // 'SUW' 1..4

constexpr const wchar_t* kClasses[] = {L"sink_C", L"toilet_C", L"prop_shower_C"};
constexpr int kToilet = 1, kKinds = 3;

constexpr float kSendStep = 0.01f;   // a smaller change does not show
constexpr float kApplyEps = 0.0005f;
// The toilet's own roll is 0.1..0.15; the slack takes in a stroke's leftover sent with it.
constexpr float kUseMost = 0.16f;
// A sponge's reach, as the ATV's wash uses it (atv_wash.cpp); a use is the look-at trace's, doubled the same way. A
// washer's is coop/interactables/washer_reach.h.
constexpr float kHandReachUU = 400.0f;
constexpr const wchar_t* kSpongeCls = L"prop_sponge_C";
constexpr const wchar_t* kSprayCls = L"prop_waterShooter_C";
constexpr coop::net::IntentBudget kWashBudget{30.0f, 30.0f};
// The game lets a player use a toilet once in 180 s (mainPlayer_C::pooped).
constexpr coop::net::IntentBudget kUseBudget{2.0f, 1.0f / 60.0f};

std::atomic<coop::net::Session*> g_session{nullptr};
bool g_watchAsked = false;
void* g_running = nullptr;  // the fixture whose watched body runs, and its value before it; no watched body runs inside one
float g_before = 0.f;
std::map<std::wstring, float> g_owed;  // by fixture: the change not yet sent; read through Owed()
uint32_t g_owedGen = 0;
std::set<std::wstring> g_changed;      // HOST: the fixtures changed since this world began; it outlives the last guest
uint32_t g_changedGen = 0;
coop::net::IntentBucket g_wash[coop::net::kMaxPeers], g_use[coop::net::kMaxPeers];
uint32_t g_sent = 0, g_applied = 0, g_refused = 0;

uint64_t NowMs() {
    using namespace std::chrono;
    return static_cast<uint64_t>(duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
}

// The wash drill's red arms.
enum class Red : uint8_t { Off, Send, Judge, Host, Join };
Red RedArm() {
    static const Red red = [] {
        const std::string v = coop::config::ResolveEnum(::coop::config_registry::rows::fixture_wash_red);
        return v == "send" ? Red::Send : v == "judge" ? Red::Judge : v == "host" ? Red::Host : v == "join" ? Red::Join : Red::Off;
    }();
    return red;
}

// The fixture's place in kClasses, by descent, or -1.
int KindOf(void* actor) {
    void* const cls = actor ? R::ClassOf(actor) : nullptr;
    for (int i = 0; cls && i < kKinds; ++i) {
        void* base[1] = {ue_wrap::object_index::ClassByName(kClasses[i])};
        if (base[0] && R::IsDescendantOfAny(cls, base, 1)) return i;
    }
    return -1;
}

float* CleanOf(void* actor) {
    static R::InstanceOffset s_off[kKinds] = {R::InstanceOffset(L"clean"), R::InstanceOffset(L"clean"), R::InstanceOffset(L"clean")};
    const int kind = KindOf(actor);
    const int32_t off = kind >= 0 ? s_off[kind].Of(actor) : -1;
    return off >= 0 ? reinterpret_cast<float*>(static_cast<char*>(actor) + off) : nullptr;
}

std::wstring KeyOf(void* actor) {
    static R::InstanceOffset s_key(L"Key");
    const int32_t off = s_key.Of(actor);
    if (off < 0) return {};
    const std::wstring key = R::ToString(*reinterpret_cast<const R::FName*>(static_cast<const char*>(actor) + off));
    return key == L"None" ? std::wstring() : key;
}

std::set<std::wstring>& Changed() {
    const uint32_t gen = ue_wrap::world_identity::Generation();
    if (gen != g_changedGen) {
        g_changed.clear();
        g_changedGen = gen;
    }
    return g_changed;
}

// A change not yet sent is this world's: a new world's fixtures owe nothing of the last one's.
std::map<std::wstring, float>& Owed() {
    const uint32_t gen = ue_wrap::world_identity::Generation();
    if (gen != g_owedGen) {
        g_owed.clear();
        g_owedGen = gen;
    }
    return g_owed;
}

// A client's change, or the host's value: to all, or to `slot` alone.
bool Send(coop::net::Session& s, int slot, const std::wstring& key, float value) {
    coop::net::SurfaceWashPayload p{};
    coop::net::WireKeyFromString(key, p.key);
    p.value = value;
    return slot == 0 ? s.SendReliable(coop::net::ReliableKind::SurfaceWash, &p, sizeof(p))
                     : s.SendReliableToSlot(slot, coop::net::ReliableKind::SurfaceWash, &p, sizeof(p));
}

// The value written and the fixture's own upd run, which clamps it and shows it.
void Write(void* actor, float& clean, float value) {
    clean = value;
    ue_wrap::component_calls::CallParamlessNamed(actor, L"upd");
}

sg::Verdict OnPre(const sg::Call& call) {
    g_running = nullptr;
    coop::net::Session* const s = g_session.load(std::memory_order_acquire);
    const float* const clean = s && call.object ? CleanOf(call.object) : nullptr;
    if (clean && s->connected() && s->role() == coop::net::Role::Client && coop::washer_reach::IsHostsDrop(call))
        return sg::Verdict::Cancel;
    if (clean) {
        g_before = *clean;
        g_running = call.object;
    }
    return sg::Verdict::Run;
}

void OnPost(const sg::Call& call) {
    if (!g_running || call.object != g_running) return;
    g_running = nullptr;
    coop::net::Session* const s = g_session.load(std::memory_order_acquire);
    const float* const clean = s ? CleanOf(call.object) : nullptr;
    if (!clean) return;
    const float change = *clean - g_before;
    if (change == 0.f) return;
    const bool host = s->role() == coop::net::Role::Host;
    if (RedArm() == Red::Send && !host) return;
    if (!host && !coop::net_pump::IsInAnnouncedWorld(call.object)) return;  // a client's own load; the host announces none
    const std::wstring key = KeyOf(call.object);
    if (key.empty()) return;
    if (RedArm() == Red::Host && host) return;
    if (host) Changed().insert(key);  // with nobody connected too: a joiner may be loading
    if (!s->connected()) return;
    float& owed = Owed()[key];
    owed += change;
    if (std::fabs(owed) < kSendStep && *clean > 0.f && *clean < 1.f) return;
    if (!Send(*s, 0, key, host ? *clean : std::clamp(owed, -1.f, 1.f))) return;  // kept, and sent with the next change
    owed = 0.f;
    if (++g_sent == 1) UE_LOGI("surface_wash: this player changed '%ls' -- %s", key.c_str(), host ? "every client is told" : "the host is asked");
}

void OnClientsChange(coop::net::Session& session, const std::wstring& key, float change, uint8_t slot) {
    const char* why = nullptr;
    coop::element::IntentSubject subject{};
    void* actor = nullptr;
    float* clean = nullptr;
    const bool use = change < 0.f;
    if (!std::isfinite(change) || change == 0.f || change > 1.f || change < -kUseMost) {
        why = "malformed";
    } else if (!(use ? g_use[slot].Take(kUseBudget, NowMs()) : g_wash[slot].Take(kWashBudget, NowMs()))) {
        why = "paced";
    } else if (!(actor = key.empty() ? nullptr : ue_wrap::keyed_objects::Resolve(key.c_str())) || !(clean = CleanOf(actor))) {
        why = "no sink, toilet or shower by that key";
    } else {
        HI::ApplyOwedNow(session, slot);  // the hand the wash was made with
        const bool spray = !use && !HI::HeldClassIsA(slot, kSpongeCls) && HI::HeldClassIsA(slot, kSprayCls);
        if (use && KindOf(actor) != kToilet)
            why = "only a toilet gets dirty";
        else if (!use && !spray && !HI::HeldClassIsA(slot, kSpongeCls) && RedArm() != Red::Judge)
            why = "nothing in hand that washes";
        else if (!(subject = coop::element::IntentTarget::ForClientIntent(
                                 session, slot, spray ? coop::washer_reach::kDropReachCm : kHandReachUU)
                                 .Authorize(actor)))
            why = coop::element::OutcomeName(subject.outcome);
    }
    if (why) {
        const uint32_t n = ++g_refused;
        if ((n & (n - 1)) == 0)
            UE_LOGI("surface_wash: DENY slot=%u '%ls' %+.3f -- %s (%.0f uu of %.0f, #%u)", static_cast<unsigned>(slot), key.c_str(), change,
                    why, subject.distUU, subject.reachUU, n);
        if (clean) Send(session, slot, key, *clean);  // its copy takes the host's value back
        return;
    }
    float to = std::clamp(*clean + change, 0.f, 1.f);
    if (to > 1.f - kApplyEps) to = 1.f;
    Write(actor, *clean, to);
    Changed().insert(key);
    Send(session, 0, key, to);
    if (++g_applied == 1 || use || to >= 1.f)
        UE_LOGI("surface_wash: slot %u's %s of '%ls' applied here, clean now %.3f (%.0f uu of %.0f)", static_cast<unsigned>(slot),
                use ? "use" : "wash", key.c_str(), to, subject.distUU, subject.reachUU);
}

}  // namespace

void Install(coop::net::Session* session) {
    g_session.store(session, std::memory_order_release);
    if (g_watchAsked) return;
    g_watchAsked = true;
    const struct { const ue_wrap::facts::Function& row; int tag; const char* what; } watches[] = {
        {kRowSink, kTagSink, "a sink's wash"}, {kRowToilet, kTagToilet, "a toilet's wash"},
        {kRowShower, kTagShower, "a shower's wash"}, {kRowUse, kTagUse, "a toilet's use"}};
    for (const auto& w : watches)
        if (!sg::WatchName(w.row, w.tag, &OnPre, &OnPost)) UE_LOGE("surface_wash: the watch on %s was refused -- it stays on its player's copy", w.what);
}

void OnMessage(coop::net::Session& session, const coop::net::SurfaceWashPayload& payload, uint8_t senderSlot) {
    UE_ASSERT_GAME_THREAD("surface_wash::OnMessage");
    const std::wstring key = coop::net::StringFromWireKey(payload.key);
    if (session.role() == coop::net::Role::Host) {
        if (senderSlot >= 1 && senderSlot < coop::net::kMaxPeers && session.IsSlotWorldReady(senderSlot))
            OnClientsChange(session, key, payload.value, senderSlot);
        return;
    }
    if (senderSlot != 0 || key.empty() || !std::isfinite(payload.value) || payload.value < 0.f || payload.value > 1.f) return;
    void* const actor = ue_wrap::keyed_objects::Resolve(key.c_str());
    float* const clean = actor ? CleanOf(actor) : nullptr;
    if (!clean) {
        UE_LOGW("surface_wash: the host's value of '%ls' found no fixture here", key.c_str());
        return;
    }
    if (std::fabs(*clean - payload.value) < kApplyEps) return;
    Write(actor, *clean, payload.value);
    if (++g_applied == 1) UE_LOGI("surface_wash: '%ls' takes the host's %.3f", key.c_str(), payload.value);
}

void QueueConnectBroadcastForSlot(int slot) {
    coop::net::Session* const s = g_session.load(std::memory_order_acquire);
    if (!s || s->role() != coop::net::Role::Host || slot < 1 || slot >= coop::net::kMaxPeers || RedArm() == Red::Join) return;
    int told = 0;
    for (const std::wstring& key : Changed()) {
        void* const actor = ue_wrap::keyed_objects::Resolve(key.c_str());
        const float* const clean = actor ? CleanOf(actor) : nullptr;
        if (clean && Send(*s, slot, key, *clean)) ++told;
    }
    if (told) UE_LOGI("surface_wash: slot %d told %d fixture(s) changed since this world began", slot, told);
}

void OnDisconnect() {
    if (g_sent || g_applied || g_refused) UE_LOGI("surface_wash: session end -- sent=%u applied=%u refused=%u", g_sent, g_applied, g_refused);
    g_sent = g_applied = g_refused = 0;
    g_owed.clear();
    g_running = nullptr;
    for (auto& b : g_wash) b.Reset();
    for (auto& b : g_use) b.Reset();
}

}  // namespace coop::surface_wash
