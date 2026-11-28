// coop/props/craft_sync.cpp -- see coop/props/craft_sync.h.
//
// 0.9.0n. prop_workbench_C::craftItem(result) is a custom event: its Update fills `objectCrafts` from the props in its
// box; when `result` is one of them, the recipe (list_craftrecipes, the row `result` names without its last character,
// which picks the recipe's own or its reverse ingredients) is added to the save slot's learned recipes, each ingredient
// prop in the box is destroyed (a depleting one only spent), each result spawned above the bench and the 2D `craftsound`
// played. The crafting menu runs it on the machine whose player picked.

#include "coop/props/craft_sync.h"

#include "coop/element/element.h"
#include "coop/element/registry.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/field_io.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_audio.h"
#include "ue_wrap/facts/function_row.h"

#include <windows.h>

#include <cstdint>
#include <cstring>
#include <string>

namespace coop::craft_sync {
namespace {

namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace sg = ue_wrap::script_gate;
namespace EL = coop::element;

UE_FACT_FN(kRowCraft, "craft_sync", L"prop_workbench_C", L"craftItem", Declared);
constexpr int kTag = 0x43524146;  // 'CRAF'

constexpr const wchar_t* kBenchClass = L"prop_workbench_C";
constexpr float kReachCm = 400.f;
constexpr uint64_t kGapMs = 500;

N::Session* g_session = nullptr;
bool g_watched = false, g_settled = false;
bool g_running = false;   // HOST: the craft it runs for a client
uint64_t g_lastAt[N::kMaxPeers] = {};
uint32_t g_asked = 0, g_taken = 0, g_refused = 0;

bool IsHost() { return g_session && g_session->running() && g_session->role() == N::Role::Host; }
bool IsClient() { return g_session && g_session->running() && g_session->role() == N::Role::Client; }

bool IsBench(void* obj) { return obj && R::IsLive(obj) && R::NameEquals(R::NameOf(R::ClassOf(obj)), kBenchClass); }

// A recipe pick as the menu writes it: a list_craftrecipes row name and a 0 or 1, letters, digits and underscores.
bool ValidPick(const std::wstring& s) {
    if (s.size() < 2 || s.size() >= sizeof(N::CraftAskPayload::result)) return false;
    for (wchar_t c : s)
        if (!((c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z') || (c >= L'0' && c <= L'9') || c == L'_')) return false;
    return true;
}

void PlayCraftSound(void* bench) {
    static void* s_sound = nullptr;
    if (!s_sound || !R::IsLive(s_sound)) s_sound = R::FindObject(L"craftsound");
    if (s_sound) E::PlaySound2D(bench, s_sound, 1.f, 1.f, 0.f, true);
}

// CLIENT: its own craft is the host's to run.
sg::Verdict OnCraftPre(const sg::Call& c) {
    if (c.tag != kTag || !IsClient() || !g_session->connected()) return sg::Verdict::Run;
    const int32_t off = c.function ? R::FindPropertyOffset(c.function, L"result") : -1;
    const std::wstring pick = off >= 0 && c.locals ? ue_wrap::field_io::ReadFStringAt(c.locals, off) : std::wstring();
    const EL::ElementId eid = IsBench(c.object) ? EL::Registry::Get().EidForActor(c.object) : EL::kInvalidId;
    if (eid == EL::kInvalidId || !ValidPick(pick)) {
        UE_LOGW("craft_sync: CLIENT a craft that cannot be named to the host (bench eid %u, pick '%ls') -- refused",
                static_cast<unsigned>(eid), pick.c_str());
        return sg::Verdict::Cancel;
    }
    N::CraftAskPayload p{};
    p.eid = static_cast<uint32_t>(eid);
    for (size_t i = 0; i < pick.size(); ++i) p.result[i] = static_cast<char>(pick[i]);
    if (g_session->SendReliable(N::ReliableKind::CraftAsk, &p, sizeof(p))) {
        PlayCraftSound(c.object);
        if (++g_asked <= 4)
            UE_LOGI("craft_sync: CLIENT crafted '%ls' at bench eid %u -- asked of the host", pick.c_str(), p.eid);
    }
    return sg::Verdict::Cancel;
}

}  // namespace

void Install(N::Session* session) {
    g_session = session;
    if (g_watched) return;
    g_watched = true;
    if (!sg::WatchName(kRowCraft, kTag, &OnCraftPre, nullptr))
        UE_LOGE("craft_sync: the watch on the workbench's craftItem was refused");
}

void Tick() {
    if (!g_watched || g_settled) return;
    sg::ResolvePendingNames();
    if (!sg::NameWatchSettled(kRowCraft, kTag)) return;
    g_settled = true;
    if (sg::NameWatchLive(kRowCraft, kTag)) UE_LOGI("craft_sync: the watch on the workbench's craft is live");
    else UE_LOGE("craft_sync: the workbench watch is not live -- a client's craft stays on its own machine");
}

void OnAsk(int senderSlot, const N::CraftAskPayload& p) {
    if (!IsHost() || senderSlot <= 0 || senderSlot >= static_cast<int>(N::kMaxPeers) || g_running) return;
    std::wstring pick;
    for (size_t i = 0; i < sizeof(p.result) && p.result[i]; ++i) pick.push_back(static_cast<wchar_t>(p.result[i]));
    void* const bench = EL::LiveActorOfType(static_cast<EL::ElementId>(p.eid), EL::ElementType::Prop);
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(static_cast<uint8_t>(senderSlot));
    void* const body = rp && rp->valid() ? rp->GetActor() : nullptr;
    ue_wrap::FVector at{}, me{};
    const bool reach = IsBench(bench) && body && E::TryGetActorLocation(bench, at) && E::TryGetActorLocation(body, me) &&
                       (at.X - me.X) * (at.X - me.X) + (at.Y - me.Y) * (at.Y - me.Y) + (at.Z - me.Z) * (at.Z - me.Z) <=
                           kReachCm * kReachCm;
    const uint64_t now = ::GetTickCount64();
    const bool soon = g_lastAt[senderSlot] && now < g_lastAt[senderSlot] + kGapMs;
    if (!reach || soon || !ValidPick(pick)) {
        if (++g_refused <= 4)
            UE_LOGW("craft_sync: HOST slot %d's craft '%ls' at bench eid %u refused (%s)", senderSlot, pick.c_str(), p.eid,
                    !IsBench(bench) ? "no workbench" : !reach ? "not within reach" : soon ? "too soon" : "a malformed pick");
        return;
    }
    g_lastAt[senderSlot] = now;
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(bench), L"craftItem"));
    const int32_t off = f.valid() ? f.ParamOffset(L"result") : -1;
    if (off < 0 || !ue_wrap::field_io::WriteFStringField(f.data(), off, pick)) return;
    g_running = true;
    const bool ran = ue_wrap::Call(bench, f);
    g_running = false;
    if (++g_taken <= 4)
        UE_LOGI("craft_sync: HOST ran slot %d's craft '%ls' at bench eid %u (ran=%d)", senderSlot, pick.c_str(), p.eid,
                ran ? 1 : 0);
}

void OnDisconnect() {
    if (g_asked || g_taken || g_refused)
        UE_LOGI("craft_sync: session end -- asked %u, crafts run for clients %u, refused %u", g_asked, g_taken, g_refused);
    g_asked = g_taken = g_refused = 0;
    for (uint64_t& t : g_lastAt) t = 0;
}

}  // namespace coop::craft_sync
