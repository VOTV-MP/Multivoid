// coop/dev/show_drill_judge.cpp -- what the creature shows' drill compares. A show's key is its op and the index, in
// the class's lists (coop/creatures/creature_show_table), of its asset or its component; both machines build those
// lists alike. The host counts what was put for each creature, through the host half's observer; the guest counts
// what each mirror played, through pre hooks of its own on the natives, parted into what the copy half played for
// the host and what the copy did by itself. A Geom Octa's sound at a place is keyed by its volume and pitch too: its
// angry hum and the idle hum its own copy plays are one asset. A hook renders no name and allocates nothing.

#include "show_drill_internal.h"

#include "../creatures/npc_mirror_families.h"  // ParkedFamilyOf, the row a look was sent for
#include "coop/creatures/creature_show_copy.h"  // InApply
#include "coop/creatures/creature_show_host.h"  // SetSentObserver, SendingKept
#include "coop/creatures/creature_show_table.h"
#include "coop/creatures/npc_mirror_brain.h"
#include "coop/element/registry.h"

#include "ue_wrap/actors/puppet.h"  // GetComponentSkeletalMeshAsset
#include "ue_wrap/core/field_io.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/object_path.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/ufunction_hook.h"
#include "ue_wrap/engine/creature_presenter.h"
#include "ue_wrap/facts/function_row.h"

#include <cmath>
#include <cstring>
#include <cstdio>
#include <cwchar>
#include <cwctype>
#include <map>
#include <tuple>

namespace coop::dev::show_drill {
namespace {

namespace N  = coop::net;
namespace B  = coop::npc_mirror_brain;
namespace T  = coop::creature_show_table;
namespace HS = coop::creature_show_host;
namespace R  = ue_wrap::reflection;
namespace sg = ue_wrap::script_gate;
namespace H  = ue_wrap::ufunction_hook;
namespace CP = ue_wrap::creature_presenter;

// ---- the counts ----

struct Row {
    uint32_t eid;
    uint8_t op;
    uint16_t index;
    uint32_t variant;  // a sound at a place: its volume and pitch in hundredths
    uint32_t sent, kept;  // the host's
    uint32_t held;        // the host's: kept from the striker, whose own machine plays it
    uint32_t ours, own;   // the guest's
};
constexpr int kRows = 512;
Row g_rows[kRows];
int g_rowCount = 0;

struct Stat {
    uint32_t eid;
    SentStat sent;
};
constexpr int kStats = 64;
Stat g_stats[kStats];
int g_statCount = 0;

bool g_full = false;       // a count did not fit
uint32_t g_noLists = 0;    // plays of a mirror whose class had no lists yet

constexpr const char* kOpName[N::kCreatureShowOps] = {"SoundAt", "EffectAt", "Montage", "AudioPlay",
                                                     "AudioStop", "Burst", "Look", "EffectOn",
                                                     "SoundFlat", "ParticleStop"};

bool ByAsset(uint8_t op) {
    return op == N::kCreatureShowSoundAt || op == N::kCreatureShowEffectAt || op == N::kCreatureShowMontage ||
           op == N::kCreatureShowEffectOn || op == N::kCreatureShowSoundFlat;
}

uint32_t VariantOf(float volume, float pitch) {
    return (static_cast<uint32_t>(std::lround(volume * 100.f)) << 16) |
           (static_cast<uint32_t>(std::lround(pitch * 100.f)) & 0xFFFFu);
}

Row* RowFor(uint32_t eid, uint8_t op, uint16_t index, uint32_t variant) {
    for (int i = 0; i < g_rowCount; ++i) {
        Row& r = g_rows[i];
        if (r.eid == eid && r.op == op && r.index == index && r.variant == variant) return &r;
    }
    if (g_rowCount >= kRows) {
        g_full = true;
        return nullptr;
    }
    Row& r = g_rows[g_rowCount++];
    r = Row{eid, op, index, variant, 0, 0, 0, 0, 0};
    return &r;
}

// The host half's observer: one show put for a creature.
void OnSent(const N::CreatureShowPayload& p, int slot, bool held) {
    const uint32_t variant = p.op == N::kCreatureShowSoundAt ? VariantOf(p.volume, p.pitch) : 0;
    const uint16_t index = ByAsset(p.op) ? p.asset : static_cast<uint16_t>(p.component);
    if (held) {  // not a send: the striker was spared it
        if (Row* const r = RowFor(p.eid, p.op, index, variant)) ++r->held;
        return;
    }
    Stat* stat = nullptr;
    for (int i = 0; i < g_statCount && !stat; ++i)
        if (g_stats[i].eid == p.eid) stat = &g_stats[i];
    if (!stat) {
        if (g_statCount >= kStats) {
            g_full = true;
            return;
        }
        stat = &g_stats[g_statCount++];
        *stat = Stat{p.eid, {}};
    }
    ++stat->sent.messages;
    if (slot >= 0) ++stat->sent.toJoiner;
    if (p.op == N::kCreatureShowLook) {
        if (p.section >= N::kCreatureShowLooks) return;
        stat->sent.looks[p.section] = p.value;
        stat->sent.looked |= static_cast<uint8_t>(1u << p.section);
        return;
    }
    if (p.op == N::kCreatureShowMontage) stat->sent.montageAt = p.position;
    if (slot < 0) ++stat->sent.outside;
    Row* const r = RowFor(p.eid, p.op, index, variant);
    if (!r) return;
    ++r->sent;
    if (HS::SendingKept()) ++r->kept;
}

// ---- the names ----

std::wstring Lower(std::wstring s) {
    for (wchar_t& c : s) c = static_cast<wchar_t>(std::towlower(c));
    return s;
}

// The asset's own name, or the component's member, of a key.
std::wstring NameOf(const T::Lists& lists, uint8_t op, uint16_t index) {
    if (ByAsset(op)) {
        if (index >= lists.assets.size()) return L"unlisted";
        const std::wstring& path = lists.assets[index].path;
        return path.substr(path.find_last_of(L"./") + 1);
    }
    return index < lists.components.size() ? lists.components[index].name : std::wstring(L"unlisted");
}

std::string Described(const T::Lists* lists, uint8_t op, uint16_t index, uint32_t variant) {
    std::string out = std::string(kOpName[op < N::kCreatureShowOps ? op : 0]) + " " +
                      (lists ? Narrow(NameOf(*lists, op, index)) : std::to_string(index));
    if (op == N::kCreatureShowSoundAt && variant) {
        char text[32];
        std::snprintf(text, sizeof(text), " v%.2f p%.2f", (variant >> 16) / 100.0, (variant & 0xFFFFu) / 100.0);
        out += text;
    }
    return out;
}

// What the creature's object property `property` holds; null when it has none.
void* HeldBy(void* actor, const wchar_t* property) {
    const int32_t off = R::FindPropertyOffset(R::ClassOf(actor), property);
    return off < 0 ? nullptr : *reinterpret_cast<void**>(static_cast<uint8_t*>(actor) + off);
}

bool Is(const Row& r, const T::Lists& lists, void* actor, Want want) {
    std::wstring name = NameOf(lists, r.op, r.index);
    // An audio component is also known by the sound it holds.
    if (r.op == N::kCreatureShowAudioPlay && r.index < lists.components.size()) {
        void* const component =
            *reinterpret_cast<void**>(static_cast<uint8_t*>(actor) + lists.components[r.index].offset);
        if (component && R::IsLive(component)) name += ue_wrap::object_path::Of(CP::AudioSound(component));
    }
    name = Lower(name);
    const auto has = [&](const wchar_t* part) { return name.find(part) != std::wstring::npos; };
    switch (want) {
    case Want::Attack:
        return r.op == N::kCreatureShowMontage && has(L"attack");
    case Want::Impact:
        // The zombie's own components say whether its swing hit.
        return r.op == N::kCreatureShowAudioPlay && (has(L"attack_hit") || has(L"attack_miss"));
    case Want::Voice:
        return (r.op == N::kCreatureShowSoundAt || r.op == N::kCreatureShowAudioPlay) &&
               (has(L"alert") || has(L"call") || has(L"idle"));
    case Want::Plays:
        return r.op == N::kCreatureShowAudioPlay;
    case Want::HelmetBreak:  // the sound only the class's default object names
        return r.op == N::kCreatureShowSoundAt && r.index < lists.assets.size() &&
               lists.assets[r.index].object == HeldBy(actor, L"sound_destroyHeadArmor");
    case Want::AnyMontage:
        return r.op == N::kCreatureShowMontage;
    case Want::AngryHum:  // at full volume and half pitch; the idle hum is half volume and full pitch
        return r.op == N::kCreatureShowSoundAt && has(L"oct") && has(L"loop") && (r.variant >> 16) >= 90 &&
               (r.variant & 0xFFFFu) <= 75;
    }
    return false;
}

uint32_t Count(uint32_t eid, void* actor, Want want, bool kept) {
    const T::Lists* const lists = actor ? T::Of(R::ClassOf(actor)) : nullptr;
    if (!lists) return 0;
    uint32_t n = 0;
    for (int i = 0; i < g_rowCount; ++i) {
        const Row& r = g_rows[i];
        if (r.eid == eid && r.sent && Is(r, *lists, actor, want)) n += kept ? r.kept : r.sent;
    }
    return n;
}

// ---- the guest's hooks ----

UE_FACT_FN(kRowPlayAt, "show_drill", L"GameplayStatics", L"PlaySoundAtLocation", Declared);
UE_FACT_FN(kRowSpawnSoundAt, "show_drill", L"GameplayStatics", L"SpawnSoundAtLocation", Declared);
UE_FACT_FN(kRowEmitterAt, "show_drill", L"GameplayStatics", L"SpawnEmitterAtLocation", Declared);
UE_FACT_FN(kRowMontage, "show_drill", L"PlayMontageCallbackProxy", L"CreateProxyObjectForPlayMontage", Declared);
UE_FACT_FN(kRowEmitterOn, "show_drill", L"GameplayStatics", L"SpawnEmitterAttached", Declared);
UE_FACT_FN(kRowPlayFlat, "show_drill", L"GameplayStatics", L"PlaySound2D", Declared);
UE_FACT_FN(kRowAudioPlay, "show_drill", L"AudioComponent", L"Play", Declared);
UE_FACT_FN(kRowAudioStop, "show_drill", L"AudioComponent", L"Stop", Declared);
UE_FACT_FN(kRowActivate, "show_drill", L"ActorComponent", L"Activate", Declared);
UE_FACT_FN(kRowDeactivate, "show_drill", L"ActorComponent", L"Deactivate", Declared);

// SetSound is no play and has no hook. The verbs from kAudioPlay on run on a component.
enum Verb : int {
    kPlayAt, kSpawnSoundAt, kEmitterAt, kMontage, kEmitterOn, kPlayFlat, kAudioPlay, kAudioStop, kActivate,
    kDeactivate, kVerbs
};

struct Native {
    const ue_wrap::facts::Function* row;
    const wchar_t* owner;  // the parameter naming whose the play is; null for a component's verb
    const wchar_t* asset;
};
const Native kNative[kVerbs] = {
    {&kRowPlayAt, L"WorldContextObject", L"Sound"},
    {&kRowSpawnSoundAt, L"WorldContextObject", L"Sound"},
    {&kRowEmitterAt, L"WorldContextObject", L"EmitterTemplate"},
    {&kRowMontage, L"InSkeletalMeshComponent", L"MontageToPlay"},
    {&kRowEmitterOn, L"AttachToComponent", L"EmitterTemplate"},
    {&kRowPlayFlat, L"WorldContextObject", L"Sound"},
    {&kRowAudioPlay, nullptr, nullptr},
    {&kRowAudioStop, nullptr, nullptr},
    {&kRowActivate, nullptr, nullptr},
    {&kRowDeactivate, nullptr, nullptr},
};
int32_t g_ownerAt[kVerbs], g_assetAt[kVerbs], g_volumeAt[kVerbs], g_pitchAt[kVerbs];

void OnPlay(int verb, void* context, const uint8_t* parms) {
    void* creature = nullptr;
    if (verb >= kAudioPlay) {
        creature = R::OuterOf(context);
    } else {
        creature = H::ReadParam<void*>(parms, g_ownerAt[verb], nullptr);
        if (creature && !B::IsMarkedMirror(creature)) creature = R::OuterOf(creature);  // a mesh component
    }
    if (!creature || !B::IsMarkedMirror(creature)) return;
    const coop::element::ElementId eid = coop::element::Registry::Get().EidForActor(creature);
    if (eid == coop::element::kInvalidId) return;

    uint8_t op = 0;
    if (verb == kPlayAt || verb == kSpawnSoundAt) {
        op = N::kCreatureShowSoundAt;
    } else if (verb == kEmitterAt) {
        op = N::kCreatureShowEffectAt;
    } else if (verb == kMontage) {
        op = N::kCreatureShowMontage;
    } else if (verb == kEmitterOn) {
        op = N::kCreatureShowEffectOn;
    } else if (verb == kPlayFlat) {
        op = N::kCreatureShowSoundFlat;
    } else {
        const bool audio = CP::IsAudioComponent(context);
        const bool starts = verb == kAudioPlay || verb == kActivate;
        if (audio)
            op = starts ? N::kCreatureShowAudioPlay : N::kCreatureShowAudioStop;
        else if (CP::IsParticleComponent(context))
            op = verb == kActivate ? N::kCreatureShowBurst : N::kCreatureShowParticleStop;
        else
            return;
    }
    const T::Lists* const lists = T::Peek(R::ClassOf(creature));
    if (!lists) {
        ++g_noLists;
        return;
    }
    int index = -1;
    uint32_t variant = 0;
    if (verb >= kAudioPlay) {
        index = T::ComponentIndex(*lists, creature, context);
    } else {
        void* const asset = H::ReadParam<void*>(parms, g_assetAt[verb], nullptr);
        if (!asset) return;  // the call plays nothing
        index = T::AssetIndex(*lists, asset);
        if (op == N::kCreatureShowSoundAt)
            variant = VariantOf(H::ReadParam<float>(parms, g_volumeAt[verb], 1.f),
                                H::ReadParam<float>(parms, g_pitchAt[verb], 1.f));
    }
    const uint16_t at = index < 0 ? N::kCreatureShowNone : static_cast<uint16_t>(index);
    Row* const r = RowFor(static_cast<uint32_t>(eid), op, at, variant);
    if (!r) return;
    if (coop::creature_show_copy::InApply())
        ++r->ours;
    else
        ++r->own;
}

template <int V>
sg::Verdict Pre(void* context, void* /*sourceObject*/, const uint8_t* parms) {
    OnPlay(V, context, parms);
    return sg::Verdict::Run;
}
constexpr H::PreNativeCallback kPre[kVerbs] = {&Pre<0>, &Pre<1>, &Pre<2>, &Pre<3>, &Pre<4>,
                                               &Pre<5>, &Pre<6>, &Pre<7>, &Pre<8>, &Pre<9>};

// ---- alone ----

void* g_zombieClass = nullptr;
Alone g_alone;

void OnStart(int verb, void* component) {
    if (verb == kActivate && !CP::IsAudioComponent(component)) return;
    void* const creature = R::OuterOf(component);
    if (!creature || R::ClassOf(creature) != g_zombieClass) return;
    ++g_alone.seen;
    const uintptr_t bit = B::HostRunBit();
    uintptr_t bits = 0;
    if (bit && (sg::FindMarkedScope(component, bit, &bits) > 0 || sg::FindMarkedScope(creature, bit, &bits) > 0))
        ++g_alone.marked;
}

template <int V>
sg::Verdict Started(void* context, void* /*sourceObject*/, const uint8_t* /*parms*/) {
    OnStart(V, context);
    return sg::Verdict::Run;
}

bool Hook(const ue_wrap::facts::Function& row, const ue_wrap::facts::Resolved& fn, H::PreNativeCallback callback) {
    if (fn && H::InstallPreHook(fn, callback, /*armed=*/true)) return true;
    UE_LOGE("show: the pre hook on %ls is not in", row.Name());
    return false;
}

}  // namespace

std::string Narrow(const std::wstring& s) { return std::string(s.begin(), s.end()); }

std::string MeshName(void* actor) {
    void* const body = actor ? ComponentNamed(actor, L"Mesh") : nullptr;
    void* const mesh = body && CP::IsMeshComponent(body) ? ue_wrap::puppet::GetComponentSkeletalMeshAsset(body) : nullptr;
    return mesh ? Narrow(R::ToString(R::NameOf(mesh))) : "none";
}

void ListenSent() { HS::SetSentObserver(&OnSent); }

SentStat StatOf(uint32_t eid) {
    for (int i = 0; i < g_statCount; ++i)
        if (g_stats[i].eid == eid) return g_stats[i].sent;
    return {};
}

int32_t LastLook(uint32_t eid, void* cls, Shown what) {
    using Look = coop::npc_mirror_brain::Look;
    const Look::Kind kind = what == Shown::Armour ? Look::Kind::Float : Look::Kind::ActorHidden;
    const coop::npc_mirror_brain::Family* const family = coop::npc_mirror_brain::ParkedFamilyOf(cls);
    const SentStat sent = StatOf(eid);
    for (size_t i = 0; family && i < family->lookCount; ++i)
        if (family->looks[i].kind == kind) return (sent.looked & (1u << i)) ? sent.looks[i] : -1;
    return -1;
}

bool NamedSound(uint32_t eid, void* cls, const wchar_t* part, bool played) {
    const T::Lists* const lists = cls ? T::Of(cls) : nullptr;
    for (int i = 0; lists && i < g_rowCount; ++i) {
        const Row& r = g_rows[i];
        if (r.eid != eid || r.op != N::kCreatureShowSoundAt || !(played ? r.ours : r.sent)) continue;
        if (r.index < lists->assets.size() && lists->assets[r.index].path.find(part) != std::wstring::npos) return true;
    }
    return false;
}

uint32_t CountSent(uint32_t eid, void* actor, Want want) { return Count(eid, actor, want, false); }
uint32_t CountKept(uint32_t eid, void* actor, Want want) { return Count(eid, actor, want, true); }

std::string SentList(uint32_t eid, bool octa) {
    struct Told {
        uint32_t sent = 0, held = 0;
    };
    std::map<std::tuple<uint8_t, uint16_t, uint32_t>, Told> sent;
    for (int i = 0; i < g_rowCount; ++i) {
        const Row& r = g_rows[i];
        if (r.eid != eid || (!r.sent && !r.held)) continue;
        Told& t = sent[{r.op, r.index, octa ? r.variant : 0}];
        t.sent += r.sent;
        t.held += r.held;
    }
    std::string out;
    for (const auto& [key, n] : sent) {
        char text[64];
        std::snprintf(text, sizeof(text), "%s%u.%u.%u=%u/%u", out.empty() ? "" : ",",
                      static_cast<unsigned>(std::get<0>(key)), static_cast<unsigned>(std::get<1>(key)),
                      static_cast<unsigned>(std::get<2>(key)), static_cast<unsigned>(n.sent),
                      static_cast<unsigned>(n.held));
        out += text;
    }
    return out.empty() ? "-" : out;
}

std::string SaySent(uint32_t eid, void* cls) {
    const T::Lists* const lists = cls ? T::Of(cls) : nullptr;
    std::string out;
    for (int i = 0; i < g_rowCount; ++i) {
        const Row& r = g_rows[i];
        if (r.eid != eid || (!r.sent && !r.held)) continue;
        out += (out.empty() ? "" : ", ") + Described(lists, r.op, r.index, r.variant) + " x" + std::to_string(r.sent);
        if (r.kept) out += " (" + std::to_string(r.kept) + " kept for its birth)";
        if (r.held) out += " (" + std::to_string(r.held) + " held back from the striker)";
    }
    return out.empty() ? "nothing but looks" : out;
}

bool ListenPlayed() {
    // The component classes resolve here, so a hook's class test looks nothing up.
    CP::IsAudioComponent(nullptr);
    CP::IsParticleComponent(nullptr);
    bool all = true;
    for (int v = 0; v < kVerbs; ++v) {
        const ue_wrap::facts::Resolved fn = ue_wrap::facts::Resolve(*kNative[v].row);
        if (fn && kNative[v].owner) {
            g_ownerAt[v] = R::FindParamOffset(fn.Fn(), kNative[v].owner);
            g_assetAt[v] = R::FindParamOffset(fn.Fn(), kNative[v].asset);
            g_volumeAt[v] = R::FindParamOffset(fn.Fn(), L"VolumeMultiplier");
            g_pitchAt[v] = R::FindParamOffset(fn.Fn(), L"PitchMultiplier");
            all = g_ownerAt[v] >= 0 && g_assetAt[v] >= 0 && all;
        }
        all = Hook(*kNative[v].row, fn, kPre[v]) && all;
    }
    return all;
}

std::string Judge(uint32_t eid, const std::wstring& cls, const std::string& list) {
    if (g_full) return "INVALID the count table is full";
    if (g_noLists) return "INVALID a mirror played before its class's lists were built";
    void* const c = ue_wrap::object_index::ClassByName(cls.c_str());
    const T::Lists* const lists = c ? T::Of(c) : nullptr;
    if (!lists) return "INVALID this guest has no lists of the class";
    const bool octa = cls == kClass[kOcta].cls;

    struct Played {
        uint32_t sent = 0, held = 0, ours = 0, own = 0;
    };
    std::map<std::tuple<uint8_t, uint16_t, uint32_t>, Played> keys;
    for (size_t at = 0; at < list.size() && list != "-";) {
        unsigned op = 0, index = 0, variant = 0, n = 0, held = 0;
        if (std::sscanf(list.c_str() + at, "%u.%u.%u=%u/%u", &op, &index, &variant, &n, &held) != 5)
            return "INVALID the host's list does not parse";
        Played& k = keys[{static_cast<uint8_t>(op), static_cast<uint16_t>(index), variant}];
        k.sent += n;
        k.held += held;
        const size_t comma = list.find(',', at);
        at = comma == std::string::npos ? list.size() : comma + 1;
    }
    for (int i = 0; i < g_rowCount; ++i) {
        const Row& r = g_rows[i];
        if (r.eid != eid) continue;
        if (!r.ours && !r.own) continue;
        UE_LOGI("show: eid=%u played %hs: for the host %u, the copy itself %u", eid,
                Described(lists, r.op, r.index, r.variant).c_str(), r.ours, r.own);
        Played& k = keys[{r.op, r.index, octa ? r.variant : 0}];
        k.ours += r.ours;
        k.own += r.own;
    }
    for (const auto& [key, k] : keys) {
        // What was sent is played once for the host and not again by the copy; what was held back, the copy played.
        if (k.ours == k.sent && k.own >= k.held && (!k.sent || k.own <= k.held)) continue;
        char text[256];
        std::snprintf(text, sizeof(text), "FAIL %s %s: sent %u, played %u, held back %u, the copy itself %u",
                      Narrow(cls).c_str(),
                      Described(lists, std::get<0>(key), std::get<1>(key), std::get<2>(key)).c_str(), k.sent, k.ours,
                      k.held, k.own);
        return text;
    }
    return "ok";
}

bool ListenAlone(void* zombieClass) {
    g_zombieClass = zombieClass;
    CP::IsAudioComponent(nullptr);
    const bool play = Hook(kRowAudioPlay, ue_wrap::facts::Resolve(kRowAudioPlay), &Started<kAudioPlay>);
    const bool activate = Hook(kRowActivate, ue_wrap::facts::Resolve(kRowActivate), &Started<kActivate>);
    return play && activate;
}

Alone AloneCounts() { return g_alone; }

void* ComponentNamed(void* actor, const wchar_t* member) {
    const T::Lists* const lists = actor ? T::Of(R::ClassOf(actor)) : nullptr;
    if (!lists) return nullptr;
    for (const T::Component& c : lists->components) {
        if (c.name != member) continue;
        void* const component = *reinterpret_cast<void**>(static_cast<uint8_t*>(actor) + c.offset);
        return component && R::IsLive(component) ? component : nullptr;
    }
    return nullptr;
}

bool ReadMontage(void* mesh, int& section, float& position) {
    CP::PlayingMontage playing{};
    if (!mesh || !CP::ActiveMontage(mesh, playing)) return false;
    position = playing.position;
    section = CP::MontageSectionIndex(playing.montage, playing.section);
    return true;
}

bool ReadHidden(void* actor, bool& hidden) {
    int32_t byte = -1;
    uint8_t mask = 0;
    if (!actor || !R::FindBoolProperty(R::ClassOf(actor), L"bHidden", byte, mask) || byte < 0) return false;
    hidden = (static_cast<const uint8_t*>(actor)[byte] & mask) != 0;
    return true;
}

bool ReadArmour(void* actor, float& armour) {
    const int32_t off = actor ? R::FindPropertyOffset(R::ClassOf(actor), L"headArmor") : -1;
    if (off < 0) return false;
    std::memcpy(&armour, static_cast<const uint8_t*>(actor) + off, sizeof(armour));
    return true;
}

bool SetLooping(void* sound, bool looping, bool* was) {
    int32_t byte = -1;
    uint8_t mask = 0;
    if (!sound || !R::FindBoolProperty(R::ClassOf(sound), L"bLooping", byte, mask) || byte < 0) return false;
    if (was) *was = (static_cast<const uint8_t*>(sound)[byte] & mask) != 0;
    return ue_wrap::field_io::WriteBoolProperty(sound, L"bLooping", looping);
}

}  // namespace coop::dev::show_drill
