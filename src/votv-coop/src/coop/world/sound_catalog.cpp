// coop/world/sound_catalog.cpp -- see coop/world/sound_catalog.h.

#include "coop/world/sound_catalog.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"  // the sound drill's red arm of the index check

#include "ue_wrap/core/log.h"
#include "ue_wrap/world/physsound_table.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <iterator>
#include <string>
#include <unordered_map>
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
// The cleaning sounds (grime_C's clean; prop_mop_C's, prop_sponge_C's and prop_bucket_C's PlaySound2D calls), with the
// volume and pitch ranges those calls pass. The bucket's fuel pour is `fuel1`, named by its full path like the rest, so the
// table is the same on every peer and builds without waiting for any of these sounds to be loaded.
constexpr const wchar_t* kWadePath = L"/Game/audio/effects/physics/footsteps/wade_Cue.wade_Cue";
constexpr const wchar_t* kSplashPath = L"/Game/audio/effects/physics/water/water_splash_Cue.water_splash_Cue";
constexpr const wchar_t* kPoopPath = L"/Game/audio/effects/poop_Cue.poop_Cue";
constexpr const wchar_t* kFuelPath = L"/Game/audio/effects/fuel1.fuel1";
// The effect items' fire sound (prop_zerogun_C: volume 1, pitch 1; prop_arirDisint_C: 1, 2; prop_inator_C, the cookinator's left use:
// 0.25, 2): one sound, three PlaySound2D calls, so one entry holding all three ranges.
constexpr const wchar_t* kArirFirePath = L"/Game/audio/effects/arirGunFire1.arirGunFire1";

// What every other tool or item plays to the player holding it, with the volume and pitch ranges its PlaySound2D calls pass:
// the welder, the hacksaw, the toolbox and the tape, the toolgun, the soft gravity gun, the comet rifle, the sonic gun, the
// garbage gun's eight, a grenade's pin, the yeeter, the Erie gun, the crank flashlight, batteries, a vaccine, coal, the car
// keys, the metal detector's two, a drink, a pour, a tin. The coin gun's coin is not here: a client's sale is the host's.
struct ToolSound {
    const wchar_t* path;
    float volumeMin, volumeMax;
    float pitchMin, pitchMax;
};
constexpr ToolSound kToolSounds[] = {
    {L"/Game/audio/effects/weld_A.weld_A", 1.f, 1.f, 1.f, 1.f},
    {L"/Game/audio/effects/weld_B.weld_B", 1.f, 1.f, 1.f, 1.f},
    {L"/Game/audio/effects/sawSaw_Cue.sawSaw_Cue", 1.f, 1.f, 1.f, 1.f},
    {L"/Game/audio/effects/toolboxFix_Cue.toolboxFix_Cue", 1.f, 1.f, 1.f, 1.f},
    {L"/Game/audio/newsounds/effects/ductTapeTear_Cue.ductTapeTear_Cue", 1.f, 1.f, 1.f, 1.f},
    {L"/Game/audio/effects/atvgunshoot-01.atvgunshoot-01", 1.f, 1.f, 1.f, 1.f},
    {L"/Game/audio/effects/atvgunshoot-02.atvgunshoot-02", 1.f, 1.f, 1.f, 1.f},
    {L"/Game/audio/effects/gravigun_object_grab.gravigun_object_grab", 1.f, 1.f, 1.25f, 1.25f},
    {L"/Game/audio/effects/gravigun_object_release.gravigun_object_release", 1.f, 1.f, 1.25f, 1.25f},
    {L"/Game/audio/effects/gravigun_object_throw_Cue.gravigun_object_throw_Cue", 1.f, 1.f, 1.9f, 2.f},
    {L"/Game/audio/effects/sonicGun.sonicGun", 10.f, 10.f, 0.1f, 4.f},
    {L"/Game/audio/effects/physics/break/break_metal_cue.break_metal_cue", 1.f, 1.f, 1.f, 1.f},
    {L"/Game/audio/effects/physics/break/break_paper_cue.break_paper_cue", 1.f, 1.f, 1.f, 1.f},
    {L"/Game/audio/effects/physics/break/break_plastic_Cue.break_plastic_Cue", 1.f, 1.f, 1.f, 1.f},
    {L"/Game/audio/effects/physics/break/break_wood_Cue.break_wood_Cue", 1.f, 1.f, 1.f, 1.f},
    {L"/Game/audio/effects/physics/break/break_drive_cue.break_drive_cue", 1.f, 1.f, 1.f, 1.f},
    {L"/Game/audio/effects/break_flesh_Cue.break_flesh_Cue", 1.f, 1.f, 1.f, 1.f},
    {L"/Game/audio/effects/physics/impact/impact_bodyH_slap_Cue.impact_bodyH_slap_Cue", 1.f, 1.f, 1.f, 1.f},
    {L"/Game/audio/effects/physics/impact/impact_rubber_Cue.impact_rubber_Cue", 1.f, 1.f, 1.f, 1.f},
    {L"/Game/audio/effects/tick1.tick1", 0.5f, 1.f, 0.5f, 2.f},
    {L"/Game/audio/effects/SUPERBOOM.SUPERBOOM", 1.f, 1.f, 0.95f, 2.f},
    {L"/Game/audio/effects/qwak.qwak", 1.f, 1.f, 2.f, 2.f},
    {L"/Game/audio/ui/crankFlashlight.crankFlashlight", 0.5f, 0.5f, 1.f, 1.5f},
    {L"/Game/audio/effects/fleshlightReload.fleshlightReload", 1.f, 1.f, 1.f, 1.f},
    {L"/Game/audio/effects/physics/impact/flesh_impact_Cue.flesh_impact_Cue", 0.5f, 0.5f, 2.f, 2.f},
    {L"/Game/audio/effects/physics/impact/impact_concrete_Cue.impact_concrete_Cue", 0.5f, 0.5f, 1.25f, 1.25f},
    {L"/Game/audio/sort/buttonshort12.buttonshort12", 1.f, 1.f, 1.f, 1.f},
    {L"/Game/audio/sort/buttonlong6.buttonlong6", 1.f, 1.f, 1.f, 1.f},
    {L"/Game/audio/sort/buttonlong7.buttonlong7", 1.f, 1.f, 1.f, 1.f},
    {L"/Game/audio/ui/eat_drink_Cue.eat_drink_Cue", 1.f, 1.f, 1.f, 1.f},
    {L"/Game/audio/effects/fuel1.fuel1", 0.5f, 1.f, 0.5f, 1.f},
    {L"/Game/audio/effects/eat.eat", 0.5f, 1.f, 1.f, 1.1f},
    {L"/Game/audio/effects/physics/damage/damage_metal_0.damage_metal_0", 0.2f, 0.2f, 2.f, 2.f},
};

// What mainPlayer_C plays of its own body, to its player alone, with the volume and pitch its PlaySound2D calls pass: a fall
// that hurts, one that kills, a knock-down, a drowning breath, a burn, a blow the armour took. Its other 2D sounds are the
// player's own controls and its steps, which every puppet makes itself (coop/player/puppet_footsteps); the snowball's is
// left out, being the snow's step sound.
struct BodySound {
    const wchar_t* path;
    float pitch;
};
constexpr BodySound kBodySounds[] = {
    {L"/Game/audio/falldamage.falldamage", 1.f},
    {L"/Game/audio/effects/pl_fallDeath.pl_fallDeath", 1.f},
    {L"/Game/audio/effects/player_hurt_Cue.player_hurt_Cue", 1.f},
    {L"/Game/audio/effects/player_drowning_Cue.player_drowning_Cue", 1.f},
    {L"/Game/audio/ui/pain_fire_Cue.pain_fire_Cue", 1.f},
    {L"/Game/audio/effects/physics/impact/impact_plastic_Cue.impact_plastic_Cue", 1.25f},
};

// What a thing in the world plays to the player working on it alone, with the volume and pitch its PlaySound2D calls pass:
// prop_coalVein_C's damageByPlayer (a pick's blow, a piece broken off, the vein spent), prop_radCrystal_C's and
// prop_radCrystal_quartz_C's (a blow, the crystal spent) and prop_safeDoor_C's dial (its two ticks, a number kept, a code
// right and wrong). Each runs on the machine of the player who did it and no lane runs it again on another.
struct DeviceSound {
    const wchar_t* path;
    float volumeMin, volumeMax;
    float pitchMin, pitchMax;
};
constexpr DeviceSound kDeviceSounds[] = {
    {L"/Game/audio/effects/physics/impact/concrete_damage_Cue.concrete_damage_Cue", 0.8f, 0.8f, 1.2f, 1.2f},
    {L"/Game/audio/effects/concrete_break_Cue.concrete_break_Cue", 1.f, 1.f, 0.8f, 0.8f},
    {L"/Game/audio/effects/concrete_break2.concrete_break2", 1.f, 1.f, 1.2f, 1.2f},
    {L"/Game/audio/effects/physics/impact/glass_impact_Cue.glass_impact_Cue", 1.f, 1.f, 2.f, 2.f},
    {L"/Game/audio/effects/physics/break/break_glass_Cue.break_glass_Cue", 1.f, 1.f, 2.f, 2.f},
    {L"/Game/audio/effects/tick1.tick1", 0.4f, 0.6f, 1.7f, 2.f},
    {L"/Game/audio/sort/mechanicalssmaller1.mechanicalssmaller1", 0.3f, 0.3f, 2.f, 2.f},
    {L"/Game/audio/sort/mechanicalssmaller2.mechanicalssmaller2", 0.5f, 0.5f, 1.5f, 1.5f},
    {L"/Game/audio/sort/mechanicalssmaller4.mechanicalssmaller4", 0.5f, 0.5f, 1.5f, 1.5f},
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

// FNV-1a over the sorted paths, ASCII, joined by newlines.
uint32_t DigestOf(const std::vector<Entry>& entries) {
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < entries.size(); ++i) {
        if (i) h = (h ^ static_cast<uint8_t>('\n')) * 16777619u;
        for (const wchar_t c : entries[i].path) h = (h ^ static_cast<uint8_t>(c)) * 16777619u;
    }
    return h;
}

// `e` into the table: a sound the table holds already takes the new callers, and its ranges widen to hold both.
void Add(std::vector<Entry>& entries, const Entry& e) {
    for (Entry& have : entries) {
        if (have.path != e.path) continue;
        have.callers |= e.callers;
        if (!have.attenuation) have.attenuation = e.attenuation;
        have.volumeMin = std::min(have.volumeMin, e.volumeMin);
        have.volumeMax = std::max(have.volumeMax, e.volumeMax);
        have.pitchMin = std::min(have.pitchMin, e.pitchMin);
        have.pitchMax = std::max(have.pitchMax, e.pitchMax);
        return;
    }
    entries.push_back(e);
}

// An object's name keeps the spelling the engine met first, whatever case the asset's own path is written in, so a sound
// is looked up without case.
std::wstring Folded(std::wstring path) {
    for (wchar_t& c : path)
        if (c >= L'A' && c <= L'Z') c = static_cast<wchar_t>(c + (L'a' - L'A'));
    return path;
}

// The drill's red arm: the tools' sounds are left out of the table.
bool ToolsOff() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::sound_tools_off);
    return s;
}

// The drill's red arm: the body's sounds are left out of the table.
bool BodyOff() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::sound_body_off);
    return s;
}

// The drill's red arm: the devices' sounds are left out of the table.
bool DevicesOff() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::sound_devices_off);
    return s;
}

bool IndexCheckOff() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::sound_index_check_off);
    return s;
}

}  // namespace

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
    std::vector<Entry> entries;
    entries.reserve(cues.size() + 8 + std::size(kToolSounds) + std::size(kDeviceSounds));
    for (const std::wstring& c : cues) entries.push_back({c, kAttack, kAttDefault, 1.f, 1.f, 1.f, 1.f});
    entries.push_back({kKnockPath, kKnock, kAttDefaultNoAo, 1.f, 1.f, 0.5f, 0.5f});
    entries.push_back({kBellPath, kBell, nullptr, 1.f, 1.f, 0.8f, 1.f});
    Add(entries, {kSparkPath, kSpark, kAttFarNoAo, 1.f, 1.f, 0.75f, 0.75f});
    // A path the impact column names already takes the cleaning callers on its one entry.
    Add(entries, {kPoopPath, static_cast<uint8_t>(kGrime | kHand), kAttDefault, 0.1f, 1.f, 0.75f, 1.5f});
    Add(entries, {kWadePath, kHand, kAttDefault, 0.5f, 1.f, 1.f, 1.5f});
    Add(entries, {kSplashPath, kHand, kAttDefault, 0.5f, 0.5f, 1.f, 1.f});
    Add(entries, {kFuelPath, kHand, kAttDefault, 0.5f, 0.5f, 1.f, 1.f});
    Add(entries, {kArirFirePath, kHand, kAttDefault, 0.25f, 1.f, 1.f, 2.f});
    if (!ToolsOff())
        for (const ToolSound& t : kToolSounds)
            Add(entries, {t.path, kHand, kAttDefault, t.volumeMin, t.volumeMax, t.pitchMin, t.pitchMax});
    if (!BodyOff())
        for (const BodySound& b : kBodySounds) Add(entries, {b.path, kBody, kAttDefault, 1.f, 1.f, b.pitch, b.pitch});
    if (!DevicesOff())
        for (const DeviceSound& d : kDeviceSounds)
            Add(entries, {d.path, kDevice, kAttDefault, d.volumeMin, d.volumeMax, d.pitchMin, d.pitchMax});
    std::sort(entries.begin(), entries.end(), [](const Entry& a, const Entry& b) { return a.path < b.path; });
    // A path named twice would give one sound two indexes: not a table to speak by.
    if (std::adjacent_find(entries.begin(), entries.end(), [](const Entry& a, const Entry& b) { return a.path == b.path; }) !=
        entries.end()) {
        g_mismatch = true;
        UE_LOGE("sound_catalog: a sound is named twice in the game's table; no sound is relayed by this peer");
        return false;
    }
    g_entries = std::move(entries);
    g_index.clear();
    for (size_t i = 0; i < g_entries.size(); ++i) g_index.emplace(Folded(g_entries[i].path), static_cast<uint16_t>(i + 1));
    g_digest = DigestOf(g_entries);
    g_built = true;
    UE_LOGI("sound_catalog: n=%zu digest=0x%08X (%zu impact sounds, the knock, the bell, the spark, the held items' sounds, the body's sounds and the devices' sounds)",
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

uint16_t FirstFor(uint8_t caller) {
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
