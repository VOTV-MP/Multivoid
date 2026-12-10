// coop/props/craft_sync.cpp -- see coop/props/craft_sync.h.
//
// 0.9.0n. prop_workbench_C::craftItem(result) is a custom event: its Update fills `objectCrafts` from the props in its
// box; when `result` is one of them, the recipe (list_craftrecipes, the row `result` names without its last character,
// which picks the recipe's own or its reverse ingredients) is added to the save slot's learned recipes, each ingredient
// prop in the box is destroyed (a depleting one only spent), each result spawned above the bench and the 2D `craftsound`
// played (GameplayStatics::PlaySound2D, the bench's ubergraph its caller); a `result` the box cannot make shows the
// "Cannot craft" hint instead. The crafting menu runs it on the machine whose player picked. saveSlot_C::addRecipe
// (itemToFind) returns when `crafts` holds the name; else it adds it, shows the "New craft recipe added" hint and
// refreshes the crafting book. The workbench's craft is its only caller. A joiner's world is the host's live save slot,
// captured through the game's own save path (ue_wrap/engine/save_capture), so the `crafts` it loads are what the host
// knew at the capture. The session's pre-world gate drops a live CraftRecipe to a slot before its world-ready, so a recipe
// learned between the capture and then reaches the joiner through SendJoin, the world-ready replay of the whole list.

#include "coop/props/craft_sync.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/element/element.h"
#include "coop/element/registry.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/requester_feedback/requester_feedback.h"
#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/field_io.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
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

namespace coop::craft_sync {
namespace {

namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace H  = ue_wrap::ufunction_hook;
namespace OI = ue_wrap::object_index;
namespace sg = ue_wrap::script_gate;
namespace EL = coop::element;
namespace RF = coop::requester_feedback;

UE_FACT_FN(kRowCraft, "craft_sync", L"prop_workbench_C", L"craftItem", Declared);
UE_FACT_FN(kRowAddRecipe, "craft_sync", L"saveSlot_C", L"addRecipe", Declared);
UE_FACT_FN(kRowAddHint, "craft_sync", nullptr, L"addHint", AnyClass);
UE_FACT_FN(kRowPlaySound2D, "craft_sync", L"GameplayStatics", L"PlaySound2D", Dispatch);
constexpr int kTag = 0x43524146;        // 'CRAF'
constexpr int kTagRecipe = 0x43524152;  // 'CRAR'
constexpr int kTagHint = 0x43524148;    // 'CRAH'

constexpr const wchar_t* kBenchClass = L"prop_workbench_C";
constexpr float kReachCm = 400.f;
constexpr uint64_t kGapMs = 500;

N::Session* g_session = nullptr;
bool g_watched = false, g_settled = false;
bool g_noCraftWatch = false, g_noAddWatch = false, g_noHintWatch = false;   // a watch the gate refused at Install
uint64_t g_lastAt[N::kMaxPeers] = {};
uint32_t g_asked = 0, g_taken = 0, g_refused = 0;
bool g_saidHold = false, g_saidDown = false, g_saidSendFail = false;

// Recipes: the counters and the client's quiet span.
uint32_t g_recipesSent = 0, g_recipesTaken = 0;
bool g_quiet = false;

// The craft sound: the PlaySound2D pre-hook, the sound it recognises (by name, interned once, then by pointer) and the
// counters.
constexpr int kHookResolveTicks = 600;   // ticks a missing PlaySound2D row or name library is waited for
void* g_fn2D = nullptr;
bool g_hookFailed = false;
int g_hookResolveTries = 0;
int32_t g_off2DSound = -1;
R::FName g_craftSoundName{};
ue_wrap::CachedObjRef g_craftSound;
uint32_t g_soundsPlayed = 0, g_soundsRefused = 0;

// The dev red arms: never set in a shipped run.
bool AskOff() {
    static const bool s = coop::config::ResolveFlag(::coop::config_registry::rows::craft_ask_off);
    return s;
}
bool RecipeLiveOff() {
    static const bool s = coop::config::ResolveFlag(::coop::config_registry::rows::craft_recipe_live_off);
    return s;
}

bool RecipeJoinOff() {
    static const bool s = coop::config::ResolveFlag(::coop::config_registry::rows::craft_recipe_join_off);
    return s;
}

bool BenchKindsOff() {
    static const bool s = coop::config::ResolveFlag(::coop::config_registry::rows::craft_bench_kinds_off);
    return s;
}

bool IsHost() { return g_session && g_session->running() && g_session->role() == N::Role::Host; }
bool IsClient() { return g_session && g_session->running() && g_session->role() == N::Role::Client; }

// The workbench's class, found again when a world reload has re-created it.
ue_wrap::CachedObjRef g_benchClass;

// A workbench or one of its kinds: the portable bench and the cutting board are prop_workbench_C's children, declare no
// craftItem of their own and craft through its. The class is resolved once and compared by pointer up the chain.
bool IsBench(void* obj) {
    if (!obj || !R::IsLive(obj)) return false;
    if (!g_benchClass.Alive()) g_benchClass.Set(OI::ClassByName(kBenchClass));
    void* const base = g_benchClass.Get();
    void* const cls = R::ClassOf(obj);
    if (!base || !cls) return false;
    return BenchKindsOff() ? cls == base : R::IsDescendantOfAny(cls, &base, 1);
}

// A recipe pick as the menu writes it (a list_craftrecipes row name and a 0 or 1), or a row name: letters, digits and
// underscores.
bool ValidName(const std::wstring& s, size_t cap) {
    if (s.empty() || s.size() >= cap) return false;
    for (wchar_t c : s)
        if (!((c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z') || (c >= L'0' && c <= L'9') || c == L'_')) return false;
    return true;
}

// The bench's craft sound: the held object, else found by name (a GUObjectArray walk) at most once in five seconds, for a
// cue on a peer that has not yet seen the sound played; a cue in between is not played.
void* CraftSound() {
    if (void* const held = g_craftSound.Get()) return held;
    static uint64_t s_nextFindMs = 0;
    const uint64_t now = ::GetTickCount64();
    if (now < s_nextFindMs) return nullptr;
    s_nextFindMs = now + 5000;
    void* const found = R::FindObject(L"craftsound");
    if (!found || !R::IsLive(found)) return nullptr;
    g_craftSound.Set(found);
    return found;
}

// Whether `sound` (a PlaySound2D's parameter) is the craft sound: a pointer compare against the held object, else a compare
// of its FName against the one interned at install (no name is rendered); the object is held once seen.
bool IsCraftSound(void* sound) {
    if (!sound) return false;
    if (g_craftSound.Is(sound)) return true;
    const R::FName& n = R::NameOf(sound);
    if (n.ComparisonIndex != g_craftSoundName.ComparisonIndex || n.Number != g_craftSoundName.Number) return false;
    g_craftSound.Set(sound);
    return true;
}

// The craft sound at the bench, as a placed sound with the game's default attenuation.
void PlayAt(const ue_wrap::FVector& at) {
    void* const me = coop::players::Registry::Get().Local();
    void* const sound = CraftSound();
    if (!me || !sound) return;
    static ue_wrap::CachedObjRef s_att;
    void* att = s_att.Get();
    if (!att) {
        att = ue_wrap::asset_load::LoadObjectByPath(L"/Game/audio/misc/att_default.att_default");
        s_att.Set(att);
    }
    E::PlaySoundAtLocation(me, sound, at, att, 1.f, 1.f);
    ++g_soundsPlayed;
}

// HOST: a craft it will not run, counted, said (the first four) and denied to the asker with the game's refusal sound.
void Refuse(int slot, const std::wstring& pick, uint32_t eid, const char* why) {
    if (++g_refused <= 4)
        UE_LOGW("craft_sync: HOST slot %d's craft '%ls' at bench eid %u refused (%s)", slot, pick.c_str(), eid, why);
    RF::Deny(*g_session, static_cast<uint8_t>(slot));
}

// CLIENT: its own craft is the host's to run. A client whose link is down refuses it: the craft would run on this copy alone.
sg::Verdict OnCraftPre(const sg::Call& c) {
    if (c.tag != kTag || !IsClient() || AskOff()) return sg::Verdict::Run;
    if (!g_session->connected()) {
        if (!g_saidDown) {
            g_saidDown = true;
            UE_LOGW("craft_sync: CLIENT a craft while the link is down -- refused, it would run on this copy alone (said once)");
        }
        return sg::Verdict::Cancel;
    }
    static void* s_fn = nullptr;
    static int32_t s_off = -1;
    if (c.function != s_fn || s_off < 0) {
        s_fn = c.function;
        s_off = c.function ? R::FindPropertyOffset(c.function, L"result") : -1;
    }
    const int32_t off = s_off;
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
    if (!g_session->SendReliable(N::ReliableKind::CraftAsk, &p, sizeof(p))) {
        if (!g_saidSendFail) {
            g_saidSendFail = true;
            UE_LOGW("craft_sync: CLIENT the ask for '%ls' at bench eid %u could not be sent -- the craft is lost (said once)",
                    pick.c_str(), p.eid);
        }
    } else if (++g_asked <= 4) {
        UE_LOGI("craft_sync: CLIENT crafted '%ls' at bench eid %u -- asked of the host", pick.c_str(), p.eid);
    }
    return sg::Verdict::Cancel;
}

// The save slot's learned recipes (`crafts`, a TArray<FName>).
struct Crafts {
    const R::FName* data;
    int32_t num, max;
};
R::InstanceOffset g_craftsOff{L"crafts"};
bool ReadCrafts(void* save, Crafts& out) {
    const int32_t off = g_craftsOff.Of(save);
    if (off < 0) return false;
    out = *reinterpret_cast<const Crafts*>(static_cast<const char*>(save) + off);
    return true;
}

// To every client (`slot` < 0) or to one.
void SendRecipe(const std::wstring& name, int slot) {
    N::CraftRecipePayload p{};
    for (size_t i = 0; i < name.size() && i + 1 < sizeof(p.name); ++i) p.name[i] = static_cast<char>(name[i]);
    const bool ok = slot < 0 ? g_session->SendReliable(N::ReliableKind::CraftRecipe, &p, sizeof(p))
                             : g_session->SendReliableToSlot(slot, N::ReliableKind::CraftRecipe, &p, sizeof(p));
    if (ok) ++g_recipesSent;
}

// HOST: a recipe its save learned goes to every client at once. addRecipe takes its name by reference, which its frame
// does not hold, so the name is the entry it appended to `crafts`.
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
    if (!ValidName(s, sizeof(N::CraftRecipePayload::name)) || s == L"None" || RecipeLiveOff()) return;
    SendRecipe(s, -1);
    UE_LOGI("craft_sync: HOST its save learned the recipe '%ls' -- sent to every client", s.c_str());
}

// CLIENT: a recipe the host's book holds is learned here without its hint: the "new recipe" hint belongs to the player
// who crafted (the host's own craft shows it on the host; a client's is forwarded to that client by its scope).
sg::Verdict OnHintPre(const sg::Call& c) { return c.tag == kTagHint && g_quiet ? sg::Verdict::Cancel : sg::Verdict::Run; }

// The bench's own 2D craft sound, refused on every peer while a session runs: the host plays it at the bench for everyone.
// It is told by its Sound parameter first (a pointer compare) and then by its source's class. Installed after the requester
// feedback's own PlaySound2D hook, so this one runs first (ufunction_hook nests the last installed outermost): a craft run
// for a client inside its scope never reaches the feedback's hook, which would send the sound to the asker alone.
sg::Verdict OnPlaySound2DPre(void* /*context*/, void* source, const uint8_t* parms) {
    if (!parms || g_off2DSound < 0 || (!IsHost() && !IsClient())) return sg::Verdict::Run;
    if (!IsCraftSound(*reinterpret_cast<void* const*>(parms + g_off2DSound)) || !IsBench(source)) return sg::Verdict::Run;
    ++g_soundsRefused;
    ue_wrap::FVector at{};
    if (IsHost() && E::TryGetActorLocation(source, at)) {
        PlayAt(at);
        N::EventCuePayload p{};
        p.cueId = kCueCraftSound;
        p.x = at.X;
        p.y = at.Y;
        p.z = at.Z;
        g_session->SendReliable(N::ReliableKind::EventCue, &p, sizeof(p));
    }
    return sg::Verdict::Cancel;
}

// Once the requester feedback's seams stand (or are refused for good), so this hook is the outer of the two. The craft
// sound's FName is interned here, once. A row or the name library that is still missing after kHookResolveTicks ticks ends
// the attempts, said once.
void InstallSoundHook() {
    if (g_fn2D || g_hookFailed || (!RF::Ready() && !RF::Refused())) return;
    const ue_wrap::facts::Resolved fn = ue_wrap::facts::Resolve(kRowPlaySound2D);
    if (!fn || !ue_wrap::fname_utils::Resolved()) {
        if (++g_hookResolveTries >= kHookResolveTicks) {
            g_hookFailed = true;
            UE_LOGE("craft_sync: PlaySound2D or the name library did not resolve in %d ticks -- the craft sound stays the "
                    "crafter's 2D sound", kHookResolveTicks);
        }
        return;
    }
    g_craftSoundName = ue_wrap::fname_utils::StringToFName(L"craftsound");
    g_off2DSound = R::FindParamOffset(fn.Fn(), L"Sound");
    if (g_craftSoundName.ComparisonIndex == 0 || g_off2DSound < 0 || !H::InstallPreHook(fn, &OnPlaySound2DPre, /*armed=*/true)) {
        g_hookFailed = true;
        UE_LOGE("craft_sync: no pre hook on PlaySound2D (Sound %d, name %d) -- the craft sound stays the crafter's 2D sound",
                g_off2DSound, g_craftSoundName.ComparisonIndex);
        return;
    }
    g_fn2D = fn.Fn();
}

}  // namespace

void Install(N::Session* session) {
    g_session = session;
    if (g_watched) return;
    g_watched = true;
    g_noCraftWatch = !sg::WatchName(kRowCraft, kTag, &OnCraftPre, nullptr);
    if (g_noCraftWatch) UE_LOGE("craft_sync: the watch on the workbench's craftItem was refused");
    g_noAddWatch = !sg::WatchName(kRowAddRecipe, kTagRecipe, &OnAddRecipePre, &OnAddRecipePost);
    if (g_noAddWatch) UE_LOGE("craft_sync: the watch on the save slot's addRecipe was refused");
    g_noHintWatch = !sg::WatchName(kRowAddHint, kTagHint, &OnHintPre, nullptr);
    if (g_noHintWatch)
        UE_LOGE("craft_sync: the watch on addHint was refused -- a recipe the host's save learned shows its hint here too");
}

void Tick() {
    if (g_watched && !g_settled) {
        sg::ResolvePendingNames();
        // A refused registration never settles, so it counts as settled here: the names are scanned until the others are.
        if ((g_noCraftWatch || sg::NameWatchSettled(kRowCraft, kTag)) &&
            (g_noAddWatch || sg::NameWatchSettled(kRowAddRecipe, kTagRecipe)) &&
            (g_noHintWatch || sg::NameWatchSettled(kRowAddHint, kTagHint))) {
            g_settled = true;
            const bool live = !g_noCraftWatch && !g_noAddWatch && !g_noHintWatch && sg::NameWatchLive(kRowCraft, kTag) &&
                              sg::NameWatchLive(kRowAddRecipe, kTagRecipe) && sg::NameWatchLive(kRowAddHint, kTagHint);
            if (live) UE_LOGI("craft_sync: the watches on the workbench's craft, the learned recipes and the hint are live");
            else UE_LOGE("craft_sync: a craft watch is not live -- a client's craft or a learned recipe stays on one machine");
        }
    }
    InstallSoundHook();
}

void OnAsk(int senderSlot, const N::CraftAskPayload& p) {
    if (!IsHost() || senderSlot <= 0 || senderSlot >= static_cast<int>(N::kMaxPeers)) return;
    if (!RF::Ready()) {
        ++g_refused;
        if (!g_saidHold) {
            g_saidHold = true;
            UE_LOGW("craft_sync: HOST slot %d's craft is refused: the host's feedback seams are not up, so its hints and "
                    "sounds could not reach it (said once)", senderSlot);
        }
        return;
    }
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
        Refuse(senderSlot, pick, p.eid,
               !IsBench(bench) ? "no workbench" : !reach ? "not within reach" : soon ? "too soon" : "a malformed pick");
        return;
    }
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(bench), L"craftItem"));
    const int32_t off = f.valid() ? f.ParamOffset(L"result") : -1;
    if (off < 0 || !ue_wrap::field_io::WriteFStringField(f.data(), off, pick)) {
        Refuse(senderSlot, pick, p.eid, "the bench's craftItem frame does not take the pick");
        return;
    }
    g_lastAt[senderSlot] = now;
    bool ran;
    {
        RF::Scope feedback(static_cast<uint8_t>(senderSlot), 0);   // its "Cannot craft" and "New craft recipe added" go to the asker
        ran = ue_wrap::Call(bench, f);
    }
    if (++g_taken <= 4)
        UE_LOGI("craft_sync: HOST ran slot %d's craft '%ls' at bench eid %u (ran=%d)", senderSlot, pick.c_str(), p.eid,
                ran ? 1 : 0);
}

void OnRecipe(const N::CraftRecipePayload& p) {
    if (!IsClient()) return;
    std::wstring name;
    for (size_t i = 0; i < sizeof(p.name) && p.name[i]; ++i) name.push_back(static_cast<wchar_t>(p.name[i]));
    void* const slot = ue_wrap::economy::SaveSlotPtr();   // not loaded yet: dropped, the host's join send covers it
    if (!ValidName(name, sizeof(p.name)) || name == L"None" || !slot) return;
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(slot), L"addRecipe"));
    if (!f.valid() || !f.Set<R::FName>(L"itemToFind", ue_wrap::fname_utils::StringToFName(name))) return;
    g_quiet = true;
    const bool ran = ue_wrap::Call(slot, f);
    g_quiet = false;
    if (ran && ++g_recipesTaken <= 8) UE_LOGI("craft_sync: CLIENT the host's save learned '%ls' -- this save too", name.c_str());
}

bool OnCue(const N::EventCuePayload& p) {
    if (p.cueId != kCueCraftSound) return false;
    if (IsClient() && std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z))
        PlayAt(ue_wrap::FVector{p.x, p.y, p.z});
    return true;
}

void SendJoin(int slot) {
    if (!IsHost()) return;
    Crafts a{};
    size_t sent = 0;
    if (!RecipeJoinOff() && ReadCrafts(ue_wrap::economy::SaveSlotPtr(), a)) {
        for (int32_t i = 0; a.data && i < a.num && i < 512; ++i) {
            const std::wstring name = R::ToString(a.data[i]);
            if (!ValidName(name, sizeof(N::CraftRecipePayload::name)) || name == L"None") continue;
            SendRecipe(name, slot);
            ++sent;
        }
    }
    UE_LOGI("craft_sync: slot %d's world is ready -- %zu learned recipe(s) sent to it", slot, sent);
}

Tally Counters() { return Tally{g_asked, g_taken, g_refused, g_recipesSent, g_recipesTaken}; }

void OnDisconnect() {
    if (g_asked || g_taken || g_refused || g_recipesSent || g_recipesTaken || g_soundsPlayed || g_soundsRefused)
        UE_LOGI("craft_sync: session end -- asked %u, crafts run for clients %u, refused %u; recipes sent %u, taken %u; "
                "sounds played %u, 2D refused %u", g_asked, g_taken, g_refused, g_recipesSent, g_recipesTaken,
                g_soundsPlayed, g_soundsRefused);
    g_asked = g_taken = g_refused = g_recipesSent = g_recipesTaken = 0;
    g_soundsPlayed = g_soundsRefused = 0;
    g_saidHold = g_saidDown = g_saidSendFail = g_quiet = false;
    for (uint64_t& t : g_lastAt) t = 0;
}

}  // namespace coop::craft_sync
