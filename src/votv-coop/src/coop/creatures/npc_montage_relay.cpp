// coop/creatures/npc_montage_relay.cpp -- see coop/creatures/npc_montage_relay.h.

#include "coop/creatures/npc_montage_relay.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/creatures/class_memo.h"
#include "coop/creatures/npc_sync.h"
#include "coop/element/element.h"
#include "coop/element/registry.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/ufunction_hook.h"
#include "ue_wrap/facts/function_row.h"

#include <atomic>
#include <cstring>
#include <cwctype>
#include <string>

namespace coop::npc_montage_relay {
namespace {

namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace EL = coop::element;

UE_FACT_FN(kRowPlayMontage, "npc_montage_relay", L"PlayMontageCallbackProxy", L"CreateProxyObjectForPlayMontage",
           Declared);

// Classes whose montages cross on a lane of their own (by a lowercase part of the class name): the Geom Octa's
// (GeomOctaEvent runs the copy's own graph), the kerfurs' pat, the wisps' attacks and tears, the Igetis, the pyramid
// and the Soltomia.
constexpr const wchar_t* kOwnLane[] = {L"geomocta", L"kerfur", L"wisp", L"igetis", L"piramid", L"soltomia"};

std::atomic<N::Session*> g_session{nullptr};
bool g_hooked = false, g_refused = false, g_preArmed = false;
void* g_playFn = nullptr;
int32_t g_meshParam = -1;
Counters g_counters;
coop::creatures::ClassMemo g_copyClasses, g_animClasses;

// [dev] the arir drill's montage red (config_registry_rows_dev_arir.inc): the host reads each start and sends none.
bool RelayOff() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::npc_montage_off);
    return s;
}
// [dev] its copy red: a client's copy plays the montages its own graph starts.
bool CopyOff() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::npc_montage_copy_off);
    return s;
}

// The proxies the call returned since the last tick: read there, off the engine call the hook runs inside.
struct Pending {
    void* proxy;
    int32_t idx;
};
constexpr size_t kPendingCap = 64;
Pending g_pending[kPendingCap];
size_t g_pendingN = 0;

bool OwnLaneClass(void* cls) {
    std::wstring n = R::ToString(R::NameOf(cls));
    for (wchar_t& ch : n) ch = static_cast<wchar_t>(std::towlower(ch));
    for (const wchar_t* part : kOwnLane)
        if (n.find(part) != std::wstring::npos) return true;
    return false;
}

// A creature of the npc lane whose montages this lane carries: on a client every such actor is the host's copy (its own
// spawners are refused), so what its graph starts is its own decision. Kept per class once the lane's allowlist is
// whole (npc_sync::IsInstalled); asked each time before.
bool CarriedClass(void* cls) { return coop::npc_sync::IsAllowlistedClass(cls) && !OwnLaneClass(cls); }
bool CarriedCreature(void* actor) {
    if (coop::npc_sync::IsInstalled()) return g_copyClasses.Of(actor, &CarriedClass);
    return actor && R::IsLive(actor) && CarriedClass(R::ClassOf(actor));
}

// The Npc element `actor` is, or kInvalidId.
EL::ElementId NpcEid(void* actor) {
    if (!actor || !R::IsLive(actor)) return EL::kInvalidId;
    const EL::Registry& reg = EL::Registry::Get();
    const EL::ElementId eid = reg.EidForActor(actor);
    const EL::Element* el = eid == EL::kInvalidId ? nullptr : reg.Get(eid);
    return el && el->GetType() == EL::ElementType::Npc ? eid : EL::kInvalidId;
}

void Narrow(const std::wstring& w, char* out, size_t cap) {
    size_t i = 0;
    for (; i + 1 < cap && i < w.size(); ++i) out[i] = w[i] < 128 ? static_cast<char>(w[i]) : '?';
    out[i] = 0;
}

std::wstring Widen(const char* s, size_t cap) {
    std::wstring w;
    for (size_t i = 0; i < cap && s[i]; ++i) w.push_back(static_cast<wchar_t>(static_cast<unsigned char>(s[i])));
    return w;
}

bool IsAnimInstance(void* obj) {
    return g_animClasses.Of(obj, [](void* cls) {
        int hops = 0;
        for (; cls && hops < 8; cls = R::SuperStructOf(cls), ++hops)
            if (R::ToString(R::NameOf(cls)) == L"AnimInstance") return true;
        return false;
    });
}

// CLIENT (armed while a client session runs): a montage a copy's own graph starts is refused before it plays, so the
// call returns null and the graph binds nothing to it; the host's start is the one this copy plays (OnReliable).
ue_wrap::script_gate::Verdict OnPlayPre(void* /*context*/, void* /*source*/, const uint8_t* parms) {
    void* mesh = nullptr;
    if (parms && g_meshParam >= 0) std::memcpy(&mesh, parms + g_meshParam, sizeof(mesh));
    void* const owner = mesh && R::IsLive(mesh) ? R::OuterOf(mesh) : nullptr;
    if (!CarriedCreature(owner)) return ue_wrap::script_gate::Verdict::Run;
    if (CopyOff()) {
        if (++g_counters.ownRan <= 3) UE_LOGI("npc_montage: this copy's own montage on %ls runs (npc_montage_copy_off)",
                                             R::ClassNameOf(owner).c_str());
        return ue_wrap::script_gate::Verdict::Run;
    }
    if (++g_counters.ownRefused <= 3 || (g_counters.ownRefused % 100) == 0)
        UE_LOGI("npc_montage: this copy's own montage on %ls refused (#%u) -- the host's plays", R::ClassNameOf(owner).c_str(),
                g_counters.ownRefused);
    return ue_wrap::script_gate::Verdict::Cancel;
}

void OnPlayPost(void* /*context*/, void* /*source*/, void* proxy) {
    if (!proxy || g_pendingN >= kPendingCap) return;
    g_pending[g_pendingN++] = Pending{proxy, R::InternalIndexOf(proxy)};
}

// The proxy's anim instance: UPlayMontageCallbackProxy keeps it as its first member after its five delegates, a
// TWeakObjectPtr {index, serial} (PlayMontageCallbackProxy.h), checked here to be an AnimInstance.
void* AnimOf(void* proxy) {
    static int32_t s_off = -2;
    if (s_off == -2) {
        const int32_t last = R::FindPropertyOffset(R::ClassOf(proxy), L"OnNotifyEnd");
        s_off = last >= 0 ? last + 16 : -1;
    }
    if (s_off < 0) return nullptr;
    int32_t weak[2];
    std::memcpy(weak, static_cast<uint8_t*>(proxy) + s_off, sizeof(weak));
    void* const anim = R::ResolveWeakObject(weak[0], weak[1]);
    return anim && IsAnimInstance(anim) ? anim : nullptr;
}

void* CallObj(void* self, const wchar_t* fn, void* montage = nullptr) {
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(self), fn));
    if (!f.valid() || (montage && !f.Set<void*>(L"Montage", montage)) || !ue_wrap::Call(self, f)) return nullptr;
    return f.Get<void*>(L"ReturnValue");
}

float CallFloat(void* self, const wchar_t* fn, void* montage) {
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(self), fn));
    if (!f.valid() || !f.Set<void*>(L"Montage", montage) || !ue_wrap::Call(self, f)) return 0.f;
    return f.Get<float>(L"ReturnValue");
}

void Drain(N::Session& s) {
    const size_t n = g_pendingN;
    g_pendingN = 0;
    for (size_t i = 0; i < n; ++i) {
        void* const proxy = g_pending[i].proxy;
        if (!R::IsLive(proxy) || R::InternalIndexOf(proxy) != g_pending[i].idx) continue;
        void* const anim = AnimOf(proxy);
        void* const mesh = anim ? CallObj(anim, L"GetOwningComponent") : nullptr;
        void* const owner = mesh ? R::OuterOf(mesh) : nullptr;
        const EL::ElementId eid = NpcEid(owner);
        if (eid == EL::kInvalidId || !CarriedCreature(owner)) continue;
        void* const montage = CallObj(anim, L"GetCurrentActiveMontage");
        if (!montage) continue;
        ++g_counters.seen;
        if (RelayOff()) {
            if (g_counters.seen <= 3) UE_LOGI("npc_montage: %ls (eid %u) started a montage -- not sent (npc_montage_off)",
                                              R::ClassNameOf(owner).c_str(), eid);
            continue;
        }
        N::NpcMontagePayload p{};
        p.eid = eid;
        p.rate = CallFloat(anim, L"Montage_GetPlayRate", montage);
        p.start = CallFloat(anim, L"Montage_GetPosition", montage);
        Narrow(R::ToString(R::NameOf(mesh)), p.component, sizeof(p.component));
        Narrow(R::ToString(R::NameOf(montage)), p.montage, sizeof(p.montage));
        {
            ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(anim), L"Montage_GetCurrentSection"));
            if (f.valid() && f.Set<void*>(L"Montage", montage) && ue_wrap::Call(anim, f))
                Narrow(R::ToString(f.Get<R::FName>(L"ReturnValue")), p.section, sizeof(p.section));
        }
        const bool sent = s.SendReliable(N::ReliableKind::NpcMontage, &p, sizeof(p));
        if (sent) ++g_counters.sent;
        if (g_counters.sent <= 5 || (g_counters.sent % 100) == 0)
            UE_LOGI("npc_montage: %ls (eid %u) starts %s on %s, section %s at %.2f s (sent=%d, #%u)",
                    R::ClassNameOf(owner).c_str(), eid, p.montage, p.component, p.section, p.start, sent ? 1 : 0, g_counters.sent);
    }
}

void* Field(void* o, const std::wstring& name) {
    const int32_t off = o ? R::FindPropertyOffset(R::ClassOf(o), name.c_str()) : -1;
    void* const v = off >= 0 ? *reinterpret_cast<void**>(static_cast<char*>(o) + off) : nullptr;
    return v && R::IsLive(v) ? v : nullptr;
}

}  // namespace

void Install(N::Session* session) { g_session.store(session, std::memory_order_release); }

void Tick() {
    N::Session* const s = g_session.load(std::memory_order_acquire);
    if (!s) return;
    if (!g_hooked && !g_refused) {
        const ue_wrap::facts::Resolved fn = ue_wrap::facts::Resolve(kRowPlayMontage);
        if (!fn) return;
        g_playFn = fn.Fn();
        g_meshParam = R::FindParamOffset(g_playFn, L"InSkeletalMeshComponent");
        if (g_meshParam < 0 || !ue_wrap::ufunction_hook::InstallPreHook(fn, &OnPlayPre) ||
            !ue_wrap::ufunction_hook::InstallPostHook(fn, &OnPlayPost)) {
            g_refused = true;
            UE_LOGE("npc_montage: no hooks on CreateProxyObjectForPlayMontage (mesh param %d) -- a creature's montages play "
                    "where its graph runs alone", g_meshParam);
            return;
        }
        g_hooked = true;
        UE_LOGI("npc_montage: a creature's montage starts are watched");
    }
    const bool client = s->connected() && s->role() == N::Role::Client;
    if (client != g_preArmed && ue_wrap::ufunction_hook::SetArmed(g_playFn, &OnPlayPre, client)) g_preArmed = client;
    if (!s->connected() || client) {
        g_pendingN = 0;
        return;
    }
    Drain(*s);
}

void OnReliable(const N::NpcMontagePayload& p) {
    N::Session* const s = g_session.load(std::memory_order_acquire);
    if (!s || s->role() != N::Role::Client) return;
    const EL::Element* el = EL::Registry::Get().Get(p.eid);
    void* const actor = el ? el->GetActor() : nullptr;
    if (!actor || !R::IsLive(actor)) return;   // no copy here yet: a start is not replayed
    const std::wstring comp = Widen(p.component, sizeof(p.component));
    void* mesh = Field(actor, comp);
    if (!mesh && comp == L"CharacterMesh0") mesh = Field(actor, L"Mesh");
    static void* s_getAnim = nullptr;
    static void* s_play = nullptr;
    static void* s_jump = nullptr;
    if (!s_getAnim)
        if (void* sk = R::FindClass(L"SkeletalMeshComponent")) s_getAnim = R::FindFunction(sk, L"GetAnimInstance");
    if (!s_play || !s_jump)
        if (void* ai = R::FindClass(L"AnimInstance")) {
            s_play = R::FindFunction(ai, L"Montage_Play");
            s_jump = R::FindFunction(ai, L"Montage_JumpToSection");
        }
    void* anim = nullptr;
    if (mesh && s_getAnim) {
        ue_wrap::ParamFrame g(s_getAnim);
        if (g.valid() && ue_wrap::Call(mesh, g)) anim = g.Get<void*>(L"ReturnValue");
    }
    void* const montage = R::FindObject(Widen(p.montage, sizeof(p.montage)).c_str(), L"AnimMontage");
    bool played = false, jumped = false;
    if (anim && montage && s_play) {
        ue_wrap::ParamFrame f(s_play);
        if (f.valid()) {
            f.Set<void*>(L"MontageToPlay", montage);
            f.Set<float>(L"InPlayRate", p.rate > 0.f ? p.rate : 1.f);
            f.Set<float>(L"InTimeToStartMontageAt", p.start);
            played = ue_wrap::Call(anim, f);
        }
        const std::wstring section = Widen(p.section, sizeof(p.section));
        if (played && s_jump && !section.empty() && section != L"None") {
            ue_wrap::ParamFrame j(s_jump);
            if (j.valid()) {
                j.Set<R::FName>(L"SectionName", ue_wrap::fname_utils::StringToFName(section));
                j.Set<void*>(L"Montage", montage);
                jumped = ue_wrap::Call(anim, j);
            }
        }
    }
    if (played) {
        ++g_counters.played;
        g_counters.lastPlayedEid = p.eid;
    }
    if (g_counters.played <= 5 || (g_counters.played % 100) == 0 || !played)
        UE_LOGI("npc_montage: the host's %s on %ls's %s, section %s, played here (mesh=%d anim=%d montage=%d played=%d "
                "jumped=%d)", p.montage, R::ClassNameOf(actor).c_str(), p.component, p.section, mesh ? 1 : 0,
                anim ? 1 : 0, montage ? 1 : 0, played ? 1 : 0, jumped ? 1 : 0);
}

void OnDisconnect() {
    g_pendingN = 0;
    g_session.store(nullptr, std::memory_order_release);
}

const Counters& GetCounters() { return g_counters; }

}  // namespace coop::npc_montage_relay
