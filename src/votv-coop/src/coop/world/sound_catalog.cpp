// coop/world/sound_catalog.cpp -- see coop/world/sound_catalog.h.

#include "coop/world/sound_catalog.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"  // the sound drill's red arm of the index check

#include "ue_wrap/core/log.h"
#include "ue_wrap/world/physsound_table.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <iterator>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace coop::sound_catalog {
namespace {

// The paths of the two sounds that are not in the physics table, and the attenuations the callers pass, as the three
// Blueprint calls name them (mainPlayer_C::attack, kocker_C::knock, church_C's ubergraph).
constexpr const wchar_t* kKnockPath = L"/Game/audio/effects/metalDoorKnock_Cue.metalDoorKnock_Cue";
constexpr const wchar_t* kBellPath = L"/Game/audio/effects/churchbell.churchbell";
constexpr const wchar_t* kAttDefault = L"/Game/audio/misc/att_default.att_default";
constexpr const wchar_t* kAttDefaultNoAo = L"/Game/audio/misc/att_default_noAO.att_default_noAO";
// The lightning analyzer's spark, with what lightningHeightAnalyzer_C's call passes: volume 1, pitch 0.75.
constexpr const wchar_t* kSparkPath = L"/Game/audio/newsounds/effects/sparksZaps/spark_shortArc_Cue.spark_shortArc_Cue";
constexpr const wchar_t* kAttFarNoAo = L"/Game/audio/misc/att_far_noAO.att_far_noAO";
// The small fireball's burst, with what fireball_mini_C's call passes: volume 1, pitch 1.
constexpr const wchar_t* kIgnitePath = L"/Game/audio/effects/ignite.ignite";
// The players' own sounds: what the game plays 2D to one player alone, and a scrubbed decal's squelch, with the callers
// that play each and the volume and pitch ranges their calls pass. One row a path; a path two callers play holds both.
// kHand: a held item's (a mop's or a sponge's dip, a bucket's scoop, water and fuel, the effect items' fire, the welder,
// the saw, the toolbox and tape, the guns, a grenade's pin, a drink, a tin and the rest). kBody: the player's own body's
// (a fall, a knock-down, a drowning breath, a burn, a blow the armour took); its controls and steps stay its own. kDevice:
// a mined vein's or crystal's blows, a safe's dial, a salt lamp's lick and a trampoline's spring. The coin gun's coin is not here: a client's sale is the host's. No
// volume is above 1, whatever its own player hears, so none reaches others louder than the game's normal loudness.
// nearOnly: a small sound, played with the near falloff, since att_default carries past the building.
struct PlayerSound {
    const wchar_t* path;
    uint16_t callers;
    float volumeMin, volumeMax;
    float pitchMin, pitchMax;
    bool nearOnly;
};
constexpr PlayerSound kPlayerSounds[] = {
    {L"/Game/audio/effects/poop_Cue.poop_Cue", kGrime | kHand, 0.1f, 1.f, 0.75f, 1.5f, false},
    {L"/Game/audio/effects/physics/footsteps/wade_Cue.wade_Cue", kHand, 0.5f, 1.f, 1.f, 1.5f, false},
    {L"/Game/audio/effects/physics/water/water_splash_Cue.water_splash_Cue", kHand, 0.5f, 0.5f, 1.f, 1.f, false},
    {L"/Game/audio/effects/fuel1.fuel1", kHand, 0.5f, 1.f, 0.5f, 1.f, false},
    {L"/Game/audio/effects/arirGunFire1.arirGunFire1", kHand, 0.25f, 1.f, 1.f, 2.f, false},
    {L"/Game/audio/effects/weld_A.weld_A", kHand, 1.f, 1.f, 1.f, 1.f, false},
    {L"/Game/audio/effects/weld_B.weld_B", kHand, 1.f, 1.f, 1.f, 1.f, false},
    {L"/Game/audio/effects/sawSaw_Cue.sawSaw_Cue", kHand, 1.f, 1.f, 1.f, 1.f, false},
    {L"/Game/audio/effects/toolboxFix_Cue.toolboxFix_Cue", kHand, 1.f, 1.f, 1.f, 1.f, false},
    {L"/Game/audio/newsounds/effects/ductTapeTear_Cue.ductTapeTear_Cue", kHand, 1.f, 1.f, 1.f, 1.f, false},
    {L"/Game/audio/effects/atvgunshoot-01.atvgunshoot-01", kHand, 1.f, 1.f, 1.f, 1.f, false},
    {L"/Game/audio/effects/atvgunshoot-02.atvgunshoot-02", kHand, 1.f, 1.f, 1.f, 1.f, false},
    {L"/Game/audio/effects/gravigun_object_grab.gravigun_object_grab", kHand, 1.f, 1.f, 1.25f, 1.25f, false},
    {L"/Game/audio/effects/gravigun_object_release.gravigun_object_release", kHand, 1.f, 1.f, 1.25f, 1.25f, false},
    {L"/Game/audio/effects/gravigun_object_throw_Cue.gravigun_object_throw_Cue", kHand, 1.f, 1.f, 1.9f, 2.f, false},
    {L"/Game/audio/effects/sonicGun.sonicGun", kHand, 1.f, 1.f, 0.8f, 0.8f, false},
    {L"/Game/audio/effects/physics/break/break_metal_cue.break_metal_cue", kHand, 1.f, 1.f, 1.f, 1.f, false},
    {L"/Game/audio/effects/physics/break/break_paper_cue.break_paper_cue", kHand, 1.f, 1.f, 1.f, 1.f, false},
    {L"/Game/audio/effects/physics/break/break_plastic_Cue.break_plastic_Cue", kHand, 1.f, 1.f, 1.f, 1.f, false},
    {L"/Game/audio/effects/physics/break/break_wood_Cue.break_wood_Cue", kHand, 1.f, 1.f, 1.f, 1.f, false},
    {L"/Game/audio/effects/physics/break/break_drive_cue.break_drive_cue", kHand, 1.f, 1.f, 1.f, 1.f, false},
    {L"/Game/audio/effects/break_flesh_Cue.break_flesh_Cue", kHand, 1.f, 1.f, 1.f, 1.f, false},
    {L"/Game/audio/effects/physics/impact/impact_bodyH_slap_Cue.impact_bodyH_slap_Cue", kHand, 1.f, 1.f, 0.7f, 1.f, false},
    {L"/Game/audio/effects/physics/impact/impact_rubber_Cue.impact_rubber_Cue", kHand, 1.f, 1.f, 1.f, 1.f, false},
    {L"/Game/audio/effects/tick1.tick1", kHand | kDevice, 0.4f, 1.f, 0.5f, 2.f, true},
    {L"/Game/audio/effects/SUPERBOOM.SUPERBOOM", kHand, 1.f, 1.f, 0.95f, 2.f, false},
    {L"/Game/audio/effects/qwak.qwak", kHand, 1.f, 1.f, 2.f, 2.f, false},
    {L"/Game/audio/ui/crankFlashlight.crankFlashlight", kHand, 0.5f, 0.5f, 1.f, 1.5f, true},
    {L"/Game/audio/effects/fleshlightReload.fleshlightReload", kHand, 1.f, 1.f, 1.f, 1.f, true},
    {L"/Game/audio/effects/physics/impact/flesh_impact_Cue.flesh_impact_Cue", kHand, 0.5f, 1.f, 1.f, 2.f, false},
    {L"/Game/audio/effects/physics/impact/impact_concrete_Cue.impact_concrete_Cue", kHand, 0.5f, 1.f, 0.5f, 1.25f, false},
    {L"/Game/audio/sort/buttonshort12.buttonshort12", kHand, 1.f, 1.f, 1.f, 1.f, true},
    {L"/Game/audio/sort/buttonlong6.buttonlong6", kHand, 1.f, 1.f, 1.f, 1.f, true},
    {L"/Game/audio/sort/buttonlong7.buttonlong7", kHand, 1.f, 1.f, 1.f, 1.f, true},
    {L"/Game/audio/ui/eat_drink_Cue.eat_drink_Cue", kHand, 1.f, 1.f, 1.f, 1.f, true},
    {L"/Game/audio/effects/eat.eat", kHand, 0.5f, 1.f, 1.f, 1.1f, true},
    {L"/Game/audio/effects/rpgMode.rpgMode", kHand, 1.f, 1.f, 1.f, 1.f, true},
    {L"/Game/audio/effects/physics/damage/damage_metal_0.damage_metal_0", kHand, 0.2f, 0.2f, 2.f, 2.f, false},
    {L"/Game/audio/falldamage.falldamage", kBody, 1.f, 1.f, 1.f, 1.f, false},
    {L"/Game/audio/effects/pl_fallDeath.pl_fallDeath", kBody, 1.f, 1.f, 1.f, 1.f, false},
    {L"/Game/audio/effects/player_hurt_Cue.player_hurt_Cue", kBody, 1.f, 1.f, 1.f, 1.f, false},
    {L"/Game/audio/effects/player_drowning_Cue.player_drowning_Cue", kBody, 1.f, 1.f, 1.f, 1.f, false},
    {L"/Game/audio/ui/pain_fire_Cue.pain_fire_Cue", kBody, 1.f, 1.f, 1.f, 1.f, false},
    {L"/Game/audio/effects/physics/impact/impact_plastic_Cue.impact_plastic_Cue", kBody, 1.f, 1.f, 1.25f, 1.25f, false},
    {L"/Game/audio/effects/physics/impact/concrete_damage_Cue.concrete_damage_Cue", kDevice, 0.8f, 0.8f, 1.2f, 1.2f, false},
    {L"/Game/audio/effects/concrete_break_Cue.concrete_break_Cue", kDevice, 1.f, 1.f, 0.8f, 0.8f, false},
    {L"/Game/audio/effects/concrete_break2.concrete_break2", kDevice, 1.f, 1.f, 1.2f, 1.2f, false},
    {L"/Game/audio/effects/physics/impact/glass_impact_Cue.glass_impact_Cue", kDevice, 1.f, 1.f, 2.f, 2.f, false},
    {L"/Game/audio/effects/physics/break/break_glass_Cue.break_glass_Cue", kDevice, 1.f, 1.f, 2.f, 2.f, false},
    {L"/Game/audio/sort/mechanicalssmaller1.mechanicalssmaller1", kHand | kDevice, 0.3f, 1.f, 1.f, 2.f, true},
    {L"/Game/audio/sort/mechanicalssmaller2.mechanicalssmaller2", kDevice, 0.5f, 0.5f, 1.5f, 1.5f, true},
    {L"/Game/audio/sort/mechanicalssmaller4.mechanicalssmaller4", kDevice, 0.5f, 0.5f, 1.5f, 1.5f, true},
    {L"/Game/audio/effects/eat.eat", kDevice, 0.5f, 0.5f, 1.1f, 1.1f, false},
    {kSpringPath, kDevice, 1.f, 1.f, 1.f, 1.f, false},
};

constexpr uint64_t kRetryMs = 3000;

std::vector<Entry> g_entries;
std::unordered_map<std::wstring, uint16_t> g_index;
uint32_t g_digest = 0;
bool g_built = false;
bool g_mismatch = false;   // the table's layout or data is not what the reader expects: not tried again
uint64_t g_lastTryMs = 0;
std::string g_lastWhy;

uint64_t NowMs() {
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count());
}

// FNV-1a over the sorted keys, ASCII, joined by newlines.
uint32_t DigestOf(const std::vector<Entry>& entries) {
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < entries.size(); ++i) {
        if (i) h = (h ^ static_cast<uint8_t>('\n')) * 16777619u;
        for (const wchar_t c : entries[i].key) h = (h ^ static_cast<uint8_t>(c)) * 16777619u;
    }
    return h;
}

// An object's name keeps the spelling the engine met first, whatever case the asset's own path is written in, and that
// differs between machines: a sound's name is compared without case everywhere, by this key.
std::wstring Folded(std::wstring path) {
    for (wchar_t& c : path)
        if (c >= L'A' && c <= L'Z') c = static_cast<wchar_t>(c + (L'a' - L'A'));
    return path;
}

// The drill's red arm: another machine's spelling of a name.
std::wstring Capitals(std::wstring path) {
    for (wchar_t& c : path)
        if (c >= L'a' && c <= L'z') c = static_cast<wchar_t>(c - (L'a' - L'A'));
    return path;
}

Entry Keyed(Entry e) {
    e.key = Folded(e.path);
    return e;
}

// `e` into the table: a sound the table holds already takes the new callers, and its ranges widen to hold both. A small
// sound that another caller plays too is not small for it.
void Add(std::vector<Entry>& entries, Entry e) {
    e = Keyed(std::move(e));
    for (Entry& have : entries) {
        if (have.key != e.key) continue;
        have.callers |= e.callers;
        if (!have.attenuation) have.attenuation = e.attenuation;
        have.nearOnly = have.nearOnly && e.nearOnly;
        have.volumeMin = std::min(have.volumeMin, e.volumeMin);
        have.volumeMax = std::max(have.volumeMax, e.volumeMax);
        have.pitchMin = std::min(have.pitchMin, e.pitchMin);
        have.pitchMax = std::max(have.pitchMax, e.pitchMax);
        return;
    }
    entries.push_back(std::move(e));
}

bool IndexCheckOff() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::sound_index_check_off);
    return s;
}

}  // namespace

const TableRed& DevRed() {
    static const TableRed s = [] {
        std::string words = ",";
        for (const char c : coop::config::ResolveString(coop::config_registry::rows::sound_table_red))
            if (!std::isspace(static_cast<unsigned char>(c)))
                words += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        words += ',';
        const auto has = [&words](const char* w) { return words.find(',' + std::string(w) + ',') != std::string::npos; };
        TableRed red;
        if (has("tools")) red.callersOff |= kHand;
        if (has("body")) red.callersOff |= kBody;
        if (has("devices")) red.callersOff |= kDevice;
        red.nearOff = has("near");
        red.spelling = has("spelling");
        red.digest = has("digest");
        return red;
    }();
    return s;
}

bool Ready() {
    if (g_built || g_mismatch) return g_built;
    const uint64_t now = NowMs();
    if (g_lastTryMs && now - g_lastTryMs < kRetryMs) return false;
    g_lastTryMs = now;

    std::vector<std::wstring> cues;
    std::string why;
    const ue_wrap::physsound_table::Read read = ue_wrap::physsound_table::ReadImpactSounds(cues, why);
    if (read == ue_wrap::physsound_table::Read::Mismatch || (read == ue_wrap::physsound_table::Read::Ok && cues.empty())) {
        // A verdict about the table's layout or data: no retry changes it, so this peer sends and plays nothing, said once.
        g_mismatch = true;
        UE_LOGE("sound_catalog: the game's table does not read as expected -- %s; no sound is relayed by this peer",
                why.empty() ? "it names no impact sound" : why.c_str());
        return false;
    }
    if (read == ue_wrap::physsound_table::Read::NotYet) {
        if (why != g_lastWhy) {
            g_lastWhy = why;
            UE_LOGW("sound_catalog: not built yet -- %s (tried again when a sound needs it)", why.c_str());
        }
        return false;
    }
    const TableRed& red = DevRed();
    std::vector<Entry> entries;
    entries.reserve(cues.size() + 4 + std::size(kPlayerSounds));
    for (const std::wstring& c : cues)   // a melee hit passes volume 1 and pitch 1, a thrown thing's 2 and 0.75
        entries.push_back(Keyed({red.spelling || red.digest ? Capitals(c) : c, static_cast<uint16_t>(kAttack | kThrown), kAttDefault, 1.f,
                                 2.f, 0.75f, 1.f}));
    entries.push_back(Keyed({kKnockPath, kKnock, kAttDefaultNoAo, 1.f, 1.f, 0.5f, 0.5f}));
    entries.push_back(Keyed({kBellPath, kBell, nullptr, 1.f, 1.f, 0.8f, 1.f}));
    Add(entries, {kSparkPath, kSpark, kAttFarNoAo, 1.f, 1.f, 0.75f, 0.75f});
    Add(entries, {kIgnitePath, kIgnite, kAttDefault, 1.f, 1.f, 1.f, 1.f});
    // A path the impact column names too takes the players' callers on its one entry.
    for (const PlayerSound& p : kPlayerSounds) {
        const uint16_t callers = static_cast<uint16_t>(p.callers & ~red.callersOff);
        if (!callers) continue;
        const bool nearOnly = p.nearOnly && !red.nearOff;
        Add(entries, {p.path, callers, nearOnly ? nullptr : kAttDefault, p.volumeMin, p.volumeMax, p.pitchMin, p.pitchMax,
                      nearOnly});
    }
    if (red.digest)
        for (Entry& e : entries)
            if (e.callers & kAttack) e.key = Capitals(e.path);
    std::sort(entries.begin(), entries.end(), [](const Entry& a, const Entry& b) { return a.key < b.key; });
    // A path named twice would give one sound two indexes: not a table to speak by.
    if (std::adjacent_find(entries.begin(), entries.end(), [](const Entry& a, const Entry& b) { return a.key == b.key; }) !=
        entries.end()) {
        g_mismatch = true;
        UE_LOGE("sound_catalog: a sound is named twice in the game's table; no sound is relayed by this peer");
        return false;
    }
    g_entries = std::move(entries);
    g_index.clear();
    for (size_t i = 0; i < g_entries.size(); ++i) g_index.emplace(g_entries[i].key, static_cast<uint16_t>(i + 1));
    g_digest = DigestOf(g_entries);
    g_built = true;
    UE_LOGI("sound_catalog: n=%zu digest=0x%08X (%zu impact sounds, the knock, the bell, the spark and the players' own sounds)",
            g_entries.size(), g_digest, cues.size());
    return true;
}

uint32_t Digest() { return g_built ? g_digest : 0; }
size_t Size() { return g_built ? g_entries.size() : 0; }

uint16_t IndexOf(const std::wstring& path) {
    if (!g_built) return 0;
    const auto it = g_index.find(Folded(path));
    return it == g_index.end() ? 0 : it->second;
}

const Entry* Find(uint16_t index) {
    if (!g_built || index == 0 || index > g_entries.size()) return nullptr;
    return &g_entries[index - 1];
}

uint16_t FirstFor(uint16_t caller) {
    if (!g_built) return 0;
    for (size_t i = 0; i < g_entries.size(); ++i)
        if (g_entries[i].callers & caller) return static_cast<uint16_t>(i + 1);
    return 0;
}

Resolve Lookup(uint32_t senderDigest, uint16_t index, const Entry*& entry) {
    entry = nullptr;
    if (!Ready()) return Resolve::NotReady;
    if (senderDigest != g_digest) return Resolve::Digest;
    entry = Find(index);
    // The drill's red arm: an index past the table is taken modulo its size, so the entry played is a wrong one.
    if (!entry && index > 0 && IndexCheckOff())
        entry = &g_entries[static_cast<size_t>(index - 1) % g_entries.size()];
    return entry ? Resolve::Ok : Resolve::Index;
}

void Clamp(const Entry& e, float& volume, float& pitch) {
    if (!(volume >= e.volumeMin)) volume = e.volumeMin;
    if (volume > e.volumeMax) volume = e.volumeMax;
    if (!(pitch >= e.pitchMin)) pitch = e.pitchMin;
    if (pitch > e.pitchMax) pitch = e.pitchMax;
}

}  // namespace coop::sound_catalog
