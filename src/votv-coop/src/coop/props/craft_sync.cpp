// coop/props/craft_sync.cpp -- see coop/props/craft_sync.h.
//
// 0.9.0n. prop_workbench_C::craftItem(result) is a custom event: its Update fills `objectCrafts` from the props in its
// box; when `result` is one of them, the recipe (list_craftrecipes, the row `result` names without its last character,
// which picks the recipe's own or its reverse ingredients) is added to the save slot's learned recipes, each ingredient
// prop in the box is destroyed (a depleting one only spent), each result spawned above the bench and the 2D `craftsound`
// played (GameplayStatics::PlaySound2D, the bench's ubergraph its caller). The crafting menu runs it on the machine whose
// player picked. saveSlot_C::addRecipe(itemToFind) returns when `crafts` holds the name; else it adds it, shows the
// "New craft recipe added" hint and refreshes the crafting book. The workbench's craft is its only caller.

#include "coop/props/craft_sync.h"

#include "coop/element/element.h"
#include "coop/element/registry.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/field_io.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/ufunction_hook.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_audio.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/world/economy.h"

#include <windows.h>

#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace coop::craft_sync {
namespace {

namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace H  = ue_wrap::ufunction_hook;
namespace sg = ue_wrap::script_gate;
namespace EL = coop::element;

UE_FACT_FN(kRowCraft, "craft_sync", L"prop_workbench_C", L"craftItem", Declared);
UE_FACT_FN(kRowAddRecipe, "craft_sync", L"saveSlot_C", L"addRecipe", Declared);
UE_FACT_FN(kRowPlaySound2D, "craft_sync", L"GameplayStatics", L"PlaySound2D", Dispatch);
constexpr int kTag = 0x43524146;        // 'CRAF'
constexpr int kTagRecipe = 0x43524152;  // 'CRAR'

constexpr const wchar_t* kBenchClass = L"prop_workbench_C";
constexpr float kReachCm = 400.f;
constexpr uint64_t kGapMs = 500;

N::Session* g_session = nullptr;
bool g_watched = false, g_settled = false;
bool g_running = false;   // HOST: the craft it runs for a client
uint64_t g_lastAt[N::kMaxPeers] = {};
uint32_t g_asked = 0, g_taken = 0, g_refused = 0;

// Recipes: the host's learned, waiting to go out.
std::vector<std::wstring> g_learned;
uint32_t g_recipesSent = 0, g_recipesTaken = 0;

// The craft sound: the PlaySound2D pre-hook, the host's sounds waiting to go out, and the counters.
void* g_fn2D = nullptr;
bool g_hookFailed = false, g_hookArmed = false;
int32_t g_off2DSound = -1;
std::vector<ue_wrap::FVector> g_sounds;
uint32_t g_soundsPlayed = 0, g_soundsRefused = 0;

bool IsHost() { return g_session && g_session->running() && g_session->role() == N::Role::Host; }
bool IsClient() { return g_session && g_session->running() && g_session->role() == N::Role::Client; }

bool IsBench(void* obj) { return obj && R::IsLive(obj) && R::NameEquals(R::NameOf(R::ClassOf(obj)), kBenchClass); }

// A recipe pick as the menu writes it (a list_craftrecipes row name and a 0 or 1), or a row name: letters, digits and
// underscores.
bool ValidName(const std::wstring& s, size_t cap) {
    if (s.empty() || s.size() >= cap) return false;
    for (wchar_t c : s)
        if (!((c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z') || (c >= L'0' && c <= L'9') || c == L'_')) return false;
    return true;
}

void* CraftSound() {
    static void* s_sound = nullptr;
    if (!s_sound || !R::IsLive(s_sound)) s_sound = R::FindObject(L"craftsound");
    return s_sound && R::IsLive(s_sound) ? s_sound : nullptr;
}

// The craft sound at the bench, as a placed sound with the game's default attenuation.
void PlayAt(const ue_wrap::FVector& at) {
    void* const me = coop::players::Registry::Get().Local();
    void* const sound = CraftSound();
    if (!me || !sound) return;
    static void* s_att = nullptr;
    if (!s_att || !R::IsLive(s_att)) s_att = ue_wrap::asset_load::LoadObjectByPath(L"/Game/audio/misc/att_default.att_default");
    E::PlaySoundAtLocation(me, sound, at, s_att, 1.f, 1.f);
    ++g_soundsPlayed;
}

// CLIENT: its own craft is the host's to run.
sg::Verdict OnCraftPre(const sg::Call& c) {
    if (c.tag != kTag || !IsClient() || !g_session->connected()) return sg::Verdict::Run;
    const int32_t off = c.function ? R::FindPropertyOffset(c.function, L"result") : -1;
    const std::wstring pick = off >= 0 && c.locals ? ue_wrap::field_io::ReadFStringAt(c.locals, off) : std::wstring();
    const EL::ElementId eid = IsBench(c.object) ? EL::Registry::Get().EidForActor(c.object) : EL::kInvalidId;
    if (eid == EL::kInvalidId || pick.size() < 2 || !ValidName(pick, sizeof(N::CraftAskPayload::result))) {
        UE_LOGW("craft_sync: CLIENT a craft that cannot be named to the host (bench eid %u, pick '%ls') -- refused",
                static_cast<unsigned>(eid), pick.c_str());
        return sg::Verdict::Cancel;
    }
    N::CraftAskPayload p{};
    p.eid = static_cast<uint32_t>(eid);
    for (size_t i = 0; i < pick.size(); ++i) p.result[i] = static_cast<char>(pick[i]);
    if (g_session->SendReliable(N::ReliableKind::CraftAsk, &p, sizeof(p)) && ++g_asked <= 4)
        UE_LOGI("craft_sync: CLIENT crafted '%ls' at bench eid %u -- asked of the host", pick.c_str(), p.eid);
    return sg::Verdict::Cancel;
}

// The save slot's learned recipes (`crafts`, a TArray<FName>).
struct Crafts {
    const R::FName* data;
    int32_t num, max;
};
bool ReadCrafts(void* save, Crafts& out) {
    const int32_t off = save ? R::FindPropertyOffset(R::ClassOf(save), L"crafts") : -1;
    if (off < 0) return false;
    out = *reinterpret_cast<const Crafts*>(static_cast<const char*>(save) + off);
    return true;
}

// HOST: a recipe its save learned, to go to every client. addRecipe takes its name by reference, which its frame does not
// hold, so the name is the entry it appended to `crafts`.
int32_t g_craftsBefore = -1;
sg::Verdict OnAddRecipePre(const sg::Call& c) {
    Crafts a{};
    g_craftsBefore = c.tag == kTagRecipe && IsHost() && ReadCrafts(c.object, a) ? a.num : -1;
    return sg::Verdict::Run;
}
void OnAddRecipePost(const sg::Call& c) {
    Crafts a{};
    if (c.tag != kTagRecipe || !IsHost() || g_craftsBefore < 0 || !ReadCrafts(c.object, a) || a.num <= g_craftsBefore ||
        !a.data)
        return;
    const std::wstring s = R::ToString(a.data[a.num - 1]);
    if (ValidName(s, sizeof(N::CraftRecipePayload::name)) && s != L"None") g_learned.push_back(s);
}

// The bench's own 2D craft sound, refused on every peer while connected: the host plays it at the bench instead.
sg::Verdict OnPlaySound2DPre(void* /*context*/, void* source, const uint8_t* parms) {
    if (!parms || g_off2DSound < 0 || !IsBench(source)) return sg::Verdict::Run;
    void* const sound = *reinterpret_cast<void* const*>(parms + g_off2DSound);
    if (!sound || sound != CraftSound()) return sg::Verdict::Run;
    ++g_soundsRefused;
    ue_wrap::FVector at{};
    if (IsHost() && E::TryGetActorLocation(source, at) && g_sounds.size() < 16) g_sounds.push_back(at);
    return sg::Verdict::Cancel;
}

void InstallSoundHook() {
    if (g_fn2D || g_hookFailed) return;
    const ue_wrap::facts::Resolved fn = ue_wrap::facts::Resolve(kRowPlaySound2D);
    if (!fn) return;
    g_off2DSound = R::FindParamOffset(fn.Fn(), L"Sound");
    if (g_off2DSound < 0 || !H::InstallPreHook(fn, &OnPlaySound2DPre, /*armed=*/false)) {
        g_hookFailed = true;
        UE_LOGE("craft_sync: no pre hook on PlaySound2D (Sound %d) -- the craft sound stays the crafter's 2D sound",
                g_off2DSound);
        return;
    }
    g_fn2D = fn.Fn();
}

void SendRecipe(const std::wstring& name, int slot) {
    N::CraftRecipePayload p{};
    for (size_t i = 0; i < name.size() && i + 1 < sizeof(p.name); ++i) p.name[i] = static_cast<char>(name[i]);
    const bool ok = slot < 0 ? g_session->SendReliable(N::ReliableKind::CraftRecipe, &p, sizeof(p))
                             : g_session->SendReliableToSlot(slot, N::ReliableKind::CraftRecipe, &p, sizeof(p));
    if (ok) ++g_recipesSent;
}

void HostFlush() {
    for (const std::wstring& name : g_learned) {
        SendRecipe(name, -1);
        UE_LOGI("craft_sync: HOST its save learned the recipe '%ls' -- sent to every client", name.c_str());
    }
    g_learned.clear();
    for (const ue_wrap::FVector& at : g_sounds) {
        PlayAt(at);
        N::EventCuePayload p{};
        p.cueId = kCueCraftSound;
        p.x = at.X;
        p.y = at.Y;
        p.z = at.Z;
        g_session->SendReliable(N::ReliableKind::EventCue, &p, sizeof(p));
    }
    g_sounds.clear();
}

}  // namespace

void Install(N::Session* session) {
    g_session = session;
    if (g_watched) return;
    g_watched = true;
    if (!sg::WatchName(kRowCraft, kTag, &OnCraftPre, nullptr))
        UE_LOGE("craft_sync: the watch on the workbench's craftItem was refused");
    if (!sg::WatchName(kRowAddRecipe, kTagRecipe, &OnAddRecipePre, &OnAddRecipePost))
        UE_LOGE("craft_sync: the watch on the save slot's addRecipe was refused");
}

void Tick() {
    if (g_watched && !g_settled) {
        sg::ResolvePendingNames();
        if (sg::NameWatchSettled(kRowCraft, kTag) && sg::NameWatchSettled(kRowAddRecipe, kTagRecipe)) {
            g_settled = true;
            const bool live = sg::NameWatchLive(kRowCraft, kTag) && sg::NameWatchLive(kRowAddRecipe, kTagRecipe);
            if (live) UE_LOGI("craft_sync: the watches on the workbench's craft and the save's learned recipes are live");
            else UE_LOGE("craft_sync: a craft watch is not live -- a client's craft or a learned recipe stays on one machine");
        }
    }
    InstallSoundHook();
    const bool connected = g_session && g_session->connected() && (IsHost() || IsClient());
    if (g_fn2D && g_hookArmed != connected) {
        H::SetArmed(g_fn2D, &OnPlaySound2DPre, connected);
        g_hookArmed = connected;
    }
    if (!connected) {
        g_learned.clear();
        g_sounds.clear();
        return;
    }
    if (IsHost()) HostFlush();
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
    const bool valid = pick.size() >= 2 && ValidName(pick, sizeof(p.result));
    if (!reach || soon || !valid) {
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

void OnRecipe(const N::CraftRecipePayload& p) {
    if (!IsClient()) return;
    std::wstring name;
    for (size_t i = 0; i < sizeof(p.name) && p.name[i]; ++i) name.push_back(static_cast<wchar_t>(p.name[i]));
    void* const slot = ue_wrap::economy::SaveSlotPtr();
    if (!ValidName(name, sizeof(p.name)) || name == L"None" || !slot) return;
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(slot), L"addRecipe"));
    if (!f.valid() || !f.Set<R::FName>(L"itemToFind", ue_wrap::fname_utils::StringToFName(name))) return;
    const bool ran = ue_wrap::Call(slot, f);
    if (ran && ++g_recipesTaken <= 8) UE_LOGI("craft_sync: CLIENT the host's save learned '%ls' -- this save too", name.c_str());
}

bool OnCue(const N::EventCuePayload& p) {
    if (p.cueId != kCueCraftSound) return false;
    if (IsClient() && std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z))
        PlayAt(ue_wrap::FVector{p.x, p.y, p.z});
    return true;
}

void SendJoin(int slot) {
    void* const save = IsHost() ? ue_wrap::economy::SaveSlotPtr() : nullptr;
    Crafts a{};
    if (!ReadCrafts(save, a)) return;
    size_t sent = 0;
    for (int32_t i = 0; a.data && i < a.num && i < 512; ++i) {
        const std::wstring name = R::ToString(a.data[i]);
        if (!ValidName(name, sizeof(N::CraftRecipePayload::name)) || name == L"None") continue;
        SendRecipe(name, slot);
        ++sent;
    }
    UE_LOGI("craft_sync: slot %d's world is ready -- %zu learned recipe(s) sent to it", slot, sent);
}


void OnDisconnect() {
    if (g_asked || g_taken || g_refused || g_recipesSent || g_recipesTaken || g_soundsPlayed || g_soundsRefused)
        UE_LOGI("craft_sync: session end -- asked %u, crafts run for clients %u, refused %u; recipes sent %u, taken %u; "
                "sounds played %u, 2D refused %u", g_asked, g_taken, g_refused, g_recipesSent, g_recipesTaken,
                g_soundsPlayed, g_soundsRefused);
    g_asked = g_taken = g_refused = g_recipesSent = g_recipesTaken = 0;
    g_learned.clear();
    g_sounds.clear();
    for (uint64_t& t : g_lastAt) t = 0;
}

}  // namespace coop::craft_sync
