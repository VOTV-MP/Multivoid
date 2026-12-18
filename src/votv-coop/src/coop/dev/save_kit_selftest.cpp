// coop/dev/save_kit_selftest.cpp -- [dev] the save kit's pieces, called against a save the game itself just wrote.
// See the header. Two phases on the game thread, once per process: ARM (the game's own save is triggered with
// its screenshot setting on) and, on the event that the engine wrote the world save, RUN (every piece of the kit
// called and checked). The file reads are one 20 MB save; nothing here runs per frame but a counter compare.
#include "coop/dev/save_kit_selftest.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/save/save_notice.h"
#include "coop/session/rig_verdict.h"
#include "ue_wrap/actors/inventory.h"
#include "ue_wrap/actors/whiteboard.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/field_io.h"
#include "ue_wrap/core/gc_pin.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/gvas_meta.h"
#include "ue_wrap/engine/image_header.h"
#include "ue_wrap/engine/object_spawn.h"
#include "ue_wrap/engine/save_browser.h"
#include "ue_wrap/engine/save_to_slot_hook.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_state.h"
#include "ue_wrap/world/game_rules.h"
#include "ue_wrap/world/profile.h"
#include "ue_wrap/world/world_singleton.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <vector>

namespace coop::dev::save_kit_selftest {
namespace {

namespace R  = ue_wrap::reflection;
namespace GM = ue_wrap::gvas_meta;
namespace GR = ue_wrap::game_rules;
namespace U  = ue_wrap::umg;
namespace RV = coop::rig_verdict;

constexpr const char* kTag = "save-kit";
// The game's own save runs across a latent delay and may refuse (mid-air, an event, a dream): the bound only says INVALID.
constexpr uint64_t kBoundMs = 60000;
// The game allows a save only while its own tests pass (a fresh game's player is not walking yet, an event may run): the
// selftest waits for them to pass, polled a few times a second, and only a bound that never sees them pass says INVALID.
constexpr uint64_t kAllowBoundMs = 120000;
constexpr uint64_t kAllowPollMs = 250;
// The world, profile and live save come up with the session; a bound that never sees them only says INVALID.
constexpr uint64_t kReadyBoundMs = 180000;
uint64_t g_startedAt = 0, g_readySince = 0, g_nextPollAt = 0;
std::string g_lastWhy;

enum class Phase { Idle, Waiting, Done };
Phase g_phase = Phase::Idle;
uint64_t g_since = 0;
bool g_restoreShot = false;   // the autoscreenshot setting was off and this run turned it on

void RestoreShot() {
    if (!g_restoreShot) return;
    g_restoreShot = false;
    if (!ue_wrap::profile::SetSettingsAutoscreenshot(false)) UE_LOGW("save-kit: the autoscreenshot setting could not be put back");
}

// The slots the game's own save writes, captured at Arm from the game instance's slotName as saveSlot_C::saveToSlot reads it:
// a save is written to that slot, or to the main slot a backup ("<main>_SUB_<n>") belongs to (the part before "_SUB_").
std::wstring g_ownSlot, g_ownMainSlot;
uint32_t g_ignored = 0;   // world saves told to the seam while armed that were not the game's own
std::wstring g_lastIgnored;

// The engine's own report that a world save was written (ue_wrap/engine/save_to_slot_hook), the event the armed save waits
// on. Only the game's own write is the armed save's: the LIVE save object, to the slot the game's save writes. A save-slot
// menu's copy, a backup, and the join capture (which writes the live object to the scratch slot zcoop_hostxfer) are
// ignored, counted, and said once; the restore below is not touched by them and the wait goes on. It fires on the game
// thread inside saveSlot_C::save, BEFORE the game's save_main_C::save writes the profile, so the setting is put back here
// and the profile is written without it.
uint32_t g_writes = 0;
std::wstring g_lastSlot;
void OnWritten(void* saveObject, const wchar_t* slotName) {
    if (g_phase != Phase::Waiting || g_writes != 0) return;
    const std::wstring slot = slotName ? slotName : L"";
    const bool ours = saveObject && saveObject == ue_wrap::inventory::ResolveSaveSlot() &&
                      (slot == g_ownSlot || slot == g_ownMainSlot);
    if (!ours) {
        ++g_ignored;
        g_lastIgnored = slot;
        static bool said = false;
        if (!said) {
            said = true;
            UE_LOGI("save-kit: a world save of slot '%ls' (live object: %d) is not the game's own save of '%ls'; ignored, "
                    "counted, still waiting", slot.c_str(), saveObject && saveObject == ue_wrap::inventory::ResolveSaveSlot() ? 1 : 0,
                    g_ownSlot.c_str());
        }
        return;
    }
    ++g_writes;
    g_lastSlot = slot;
    RestoreShot();
}

// The written-seam table has four places; this run's is given back the moment it is done with, whatever its ending.
bool g_subscribed = false;
void Release() {
    if (!g_subscribed) return;
    g_subscribed = false;
    ue_wrap::save_to_slot_hook::RemoveWritten(&OnWritten);
}

bool ReadWhole(const std::wstring& path, std::vector<uint8_t>& out) {
    std::ifstream f(std::filesystem::path(path), std::ios::binary | std::ios::ate);
    if (!f.is_open()) return false;
    const std::streamoff n = f.tellg();
    if (n <= 0) return false;
    out.resize(static_cast<size_t>(n));
    f.seekg(0);
    f.read(reinterpret_cast<char*>(out.data()), n);
    return f.gcount() == n;
}

// CreateTextureFromImageBytes bounds the DECODED cost from the image's own header, before the engine is asked, and counts the
// refusal: a PNG header naming 9000x9000 (past the side bound) and one naming 5000x5000 (inside the side bound, past the area).
bool CheckImportBound() {
    static const uint8_t kHuge[24] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A, 0, 0, 0, 13, 'I', 'H', 'D', 'R',
                                      0, 0, 0x23, 0x28, 0, 0, 0x23, 0x28};   // 9000 x 9000
    static const uint8_t kWide[24] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A, 0, 0, 0, 13, 'I', 'H', 'D', 'R',
                                      0, 0, 0x13, 0x88, 0, 0, 0x13, 0x88};   // 5000 x 5000
    for (const uint8_t* header : {kHuge, kWide}) {
        const uint32_t before = U::ImportRefusals();
        void* tex = U::CreateTextureFromImageBytes(header, 24);
        if (tex || U::ImportRefusals() != before + 1) {
            RV::Say(kTag, RV::Outcome::Fail, "an image header naming %s was %s and counted %u refusal(s), expected refused and 1",
                    header == kHuge ? "9000x9000" : "5000x5000", tex ? "imported" : "refused", U::ImportRefusals() - before);
            return false;
        }
    }
    return true;
}

// The image header reader on the shapes a preview can take: a PNG, a BMP, and a JPEG whose start-of-frame comes after other
// segments (the game's preview is a JPEG with a JFIF APP0 first), baseline (SOF0) and progressive (SOF2), and bytes that are
// no image. Pure bytes: the same answers on any thread.
bool CheckImageHeader() {
    namespace IH = ue_wrap::image_header;
    static const uint8_t kPng[24] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A, 0, 0, 0, 13, 'I', 'H', 'D', 'R',
                                     0, 0, 1, 0x40, 0, 0, 0, 0xF0};                          // 320 x 240
    uint8_t bmp[26] = {'B', 'M'};
    bmp[14] = 40; bmp[18] = 0x40; bmp[19] = 0x01; bmp[22] = 0x10; bmp[23] = 0xFF; bmp[24] = 0xFF; bmp[25] = 0xFF;   // 40-byte header: 320 x -240 (top-down)
    uint8_t core[22] = {'B', 'M'};
    core[14] = 12; core[18] = 0x40; core[19] = 0x01; core[20] = 0xF0;                                  // 12-byte core header: 320 x 240
    uint8_t odd[26];
    std::memcpy(odd, bmp, sizeof(odd));
    odd[14] = 16;                                                                                     // a header of a length we do not read
    uint8_t notIhdr[24];
    std::memcpy(notIhdr, kPng, sizeof(notIhdr));
    notIhdr[12] = 'X';                                                                                // a PNG whose first chunk is not IHDR
    // SOI, APP0 "JFIF" (length 16), DQT (length 5), then the frame: marker, length 17, precision 8, height 540, width 960.
    const auto jpeg = [](uint8_t sof) {
        return std::vector<uint8_t>{0xFF, 0xD8, 0xFF, 0xE0, 0x00, 0x10, 'J', 'F', 'I', 'F', 0, 1, 1, 0, 0, 1, 0, 1, 0, 0,
                                    0xFF, 0xDB, 0x00, 0x05, 0, 0, 0, 0xFF, sof, 0x00, 0x11, 8, 0x02, 0x1C, 0x03, 0xC0, 3};
    };
    const std::vector<uint8_t> j0 = jpeg(0xC0), j2 = jpeg(0xC2), notImage = {0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09};
    int32_t w = 0, h = 0;
    const bool ok = IH::PixelSize(kPng, sizeof(kPng), w, h) && w == 320 && h == 240 &&
                    IH::PixelSize(bmp, sizeof(bmp), w, h) && w == 320 && h == 240 &&
                    IH::PixelSize(core, sizeof(core), w, h) && w == 320 && h == 240 &&
                    !IH::PixelSize(odd, sizeof(odd), w, h) && !IH::PixelSize(notIhdr, sizeof(notIhdr), w, h) &&
                    IH::PixelSize(j0.data(), j0.size(), w, h) && w == 960 && h == 540 &&
                    IH::PixelSize(j2.data(), j2.size(), w, h) && w == 960 && h == 540 &&
                    !IH::PixelSize(notImage.data(), notImage.size(), w, h) && !IH::PixelSize(j0.data(), 12, w, h);
    if (!ok) RV::Say(kTag, RV::Outcome::Fail, "ImageHeader::PixelSize misread a PNG, BMP or JPEG (SOF0/SOF2 after APP0 and DQT) of known size");
    return ok;
}

// SetImageTexture on a scratch UImage that is created, read back and released here: the brush must show the texture.
// The image is pinned while it is judged and unrooted on return, so the collector frees it; it is never attached.
bool CheckSetImageTexture(void* texture) {
    ue_wrap::GcPin image(ue_wrap::object_spawn::SpawnObject(R::FindClass(L"Image"), ue_wrap::world_singleton::GameInstance()));
    if (!image.Held()) {
        RV::Say(kTag, RV::Outcome::Invalid, "no scratch UImage could be made to call SetImageTexture on");
        return false;
    }
    if (U::ImageBrushTexture(image.Raw()) == texture) {
        RV::Say(kTag, RV::Outcome::Invalid, "a fresh UImage already shows the texture, so SetImageTexture proves nothing");
        return false;
    }
    // WidgetIsEnabled reads: a reading, and a fresh image is enabled.
    const std::optional<bool> enabled = U::WidgetIsEnabled(image.Raw());
    if (!enabled.has_value() || !*enabled) {
        RV::Say(kTag, RV::Outcome::Fail, "WidgetIsEnabled on a fresh scratch image gave %s, expected a reading of true",
                enabled.has_value() ? "false" : "no reading");
        return false;
    }
    if (U::SetImageTexture(nullptr, texture)) {
        RV::Say(kTag, RV::Outcome::Fail, "SetImageTexture accepted a null image");
        return false;
    }
    if (!U::SetImageTexture(image.Raw(), texture, false)) {
        RV::Say(kTag, RV::Outcome::Fail, "SetImageTexture refused the scratch image");
        return false;
    }
    void* shown = U::ImageBrushTexture(image.Raw());
    if (shown != texture) {
        RV::Say(kTag, RV::Outcome::Fail, "the image's brush shows %p after SetImageTexture, not the texture %p", shown, texture);
        return false;
    }
    return true;
}

// The rule readers and the unlock reader, each against the live save the game just wrote, with its plausibility check.
// Returns false after saying the verdict.
bool CheckRules() {
    void* save = ue_wrap::inventory::ResolveSaveSlot();
    std::vector<GR::RuleField> live, none, defaults;
    // ReadFromSaveObject: the live save's rules read non-empty with unique keys, and a null object reads as none.
    if (!GR::ReadFromSaveObject(save, live) || live.empty()) {
        RV::Say(kTag, RV::Outcome::Fail, "ReadFromSaveObject read no rules off the live save %p", save);
        return false;
    }
    for (size_t i = 0; i < live.size(); ++i)
        for (size_t j = i + 1; j < live.size(); ++j)
            if (live[i].key.empty() || live[i].key == live[j].key) {
                RV::Say(kTag, RV::Outcome::Fail, "ReadFromSaveObject gave an empty or repeated rule key at %zu/%zu", i, j);
                return false;
            }
    if (GR::ReadFromSaveObject(nullptr, none) || !none.empty()) {
        RV::Say(kTag, RV::Outcome::Fail, "ReadFromSaveObject read rules off a null save");
        return false;
    }
    // ReadDefaultSavedRules: the class default holds the same members, in the same order and kinds, as the live save.
    if (!GR::ReadDefaultSavedRules(defaults) || defaults.size() != live.size()) {
        RV::Say(kTag, RV::Outcome::Fail, "ReadDefaultSavedRules read %zu rules, the live save holds %zu", defaults.size(),
                live.size());
        return false;
    }
    for (size_t i = 0; i < live.size(); ++i)
        if (defaults[i].key != live[i].key || defaults[i].kind != live[i].kind) {
            RV::Say(kTag, RV::Outcome::Fail, "ReadDefaultSavedRules' member %zu is %s, the live save's is %s", i,
                    defaults[i].key.c_str(), live[i].key.c_str());
            return false;
        }
    // SerializeRuleValue: every live rule's text parses back to the value it came from.
    // EnumChoicesForRule: every enum rule's choices count from 0, hold its current value and name it as the rule does.
    int enums = 0;
    for (const GR::RuleField& rf : live) {
        const std::string text = GR::SerializeRuleValue(rf);
        bool back = false;
        if (rf.kind == GR::Kind::Bool) back = (text == "0" || text == "1") && (text == "1") == rf.bval;
        else if (rf.kind == GR::Kind::Enum) back = !text.empty() && std::atoi(text.c_str()) == rf.ival;
        else back = !text.empty() && std::fabs(std::strtof(text.c_str(), nullptr) - rf.fval) <= 0.0006f;
        if (!back) {
            RV::Say(kTag, RV::Outcome::Fail, "SerializeRuleValue gave '%s' for rule %s, which does not read back to its value",
                    text.c_str(), rf.key.c_str());
            return false;
        }
        if (rf.kind != GR::Kind::Enum) continue;
        ++enums;
        const std::vector<GR::EnumChoice> choices = GR::EnumChoicesForRule(rf.key);
        bool holds = false;
        for (size_t i = 0; i < choices.size(); ++i) {
            if (choices[i].value != static_cast<int>(i) || choices[i].name.empty()) { holds = false; break; }
            if (choices[i].value == rf.ival && (rf.valueName.empty() || choices[i].name == rf.valueName)) holds = true;
        }
        if (!holds) {
            RV::Say(kTag, RV::Outcome::Fail, "EnumChoicesForRule(%s) gave %zu choices that do not count from 0 or do not hold the "
                    "rule's value %d (%s)", rf.key.c_str(), choices.size(), rf.ival, rf.valueName.c_str());
            return false;
        }
    }
    if (enums == 0) {
        RV::Say(kTag, RV::Outcome::Invalid, "the live save's rules hold no enum rule to call EnumChoicesForRule on");
        return false;
    }
    // ReadUnlockProgress: the days are a plausible count, and a second read agrees with the first.
    GR::UnlockProgress a, b;
    GR::ReadUnlockProgress(a);
    GR::ReadUnlockProgress(b);
    if (a.maxDays < 0 || a.maxDays > 100000 || a.maxDays != b.maxDays || a.alphaFinish != b.alphaFinish) {
        RV::Say(kTag, RV::Outcome::Fail, "ReadUnlockProgress read maxDays %d/%d, alphaFinish %d/%d on two reads", a.maxDays,
                b.maxDays, a.alphaFinish ? 1 : 0, b.alphaFinish ? 1 : 0);
        return false;
    }
    return true;
}

// RUN: the slot the game just wrote, every piece of the kit called against it.
void Run(const std::wstring& slot) {
    const std::wstring dir = ue_wrap::save_browser::SaveGamesDir();
    if (dir.empty()) {
        RV::Say(kTag, RV::Outcome::Invalid, "the engine did not name the SaveGames directory");
        return;
    }
    const std::wstring path = dir + slot + L".sav";
    std::vector<uint8_t> raw;
    if (!ReadWhole(path, raw)) {
        RV::Say(kTag, RV::Outcome::Invalid, "the slot the engine reported written, %ls, did not read", path.c_str());
        return;
    }
    // ReadSlotPreview is the one parser that decides whether the save holds a preview: the path read and the in-memory read of
    // the whole file give the same bytes. Both reads finding none, with no refusal counted, is a save that stores no preview
    // (INVALID); a refusal the reader counts on the game's own whole file (cut, oversized, malformed) is its defect (FAIL);
    // one read taking what the other refuses, or two different byte runs, is its defect too.
    std::vector<uint8_t> preview, fromMemory;
    uint32_t refusedBefore = 0;
    for (GM::PreviewRefusal r : {GM::PreviewRefusal::Truncated, GM::PreviewRefusal::Oversized, GM::PreviewRefusal::Malformed})
        refusedBefore += GM::PreviewRefusals(r);
    const bool pathOk = GM::ReadSlotPreview(path, preview);
    const bool memOk = GM::ReadSlotPreview(raw.data(), raw.size(), fromMemory);
    uint32_t refusedAfter = 0;
    for (GM::PreviewRefusal r : {GM::PreviewRefusal::Truncated, GM::PreviewRefusal::Oversized, GM::PreviewRefusal::Malformed})
        refusedAfter += GM::PreviewRefusals(r);
    if (!pathOk && !memOk) {
        if (refusedAfter != refusedBefore)
            RV::Say(kTag, RV::Outcome::Fail, "ReadSlotPreview refused the preview block of %ls, the game's own whole save (%u refusal(s) "
                    "counted: truncated %u, oversized %u, malformed %u)", path.c_str(), refusedAfter - refusedBefore,
                    GM::PreviewRefusals(GM::PreviewRefusal::Truncated), GM::PreviewRefusals(GM::PreviewRefusal::Oversized),
                    GM::PreviewRefusals(GM::PreviewRefusal::Malformed));
        else
            RV::Say(kTag, RV::Outcome::Invalid, "the game's own save of %ls stores no preview property (autoscreenshot was on)",
                    path.c_str());
        return;
    }
    if (pathOk != memOk || fromMemory != preview) {
        RV::Say(kTag, RV::Outcome::Fail, "the path read of %ls (%d, %zu bytes) and its in-memory read (%d, %zu bytes) differ",
                path.c_str(), pathOk ? 1 : 0, preview.size(), memOk ? 1 : 0, fromMemory.size());
        return;
    }
    int32_t wantW = 0, wantH = 0;
    if (!ue_wrap::image_header::PixelSize(preview.data(), preview.size(), wantW, wantH)) {
        const auto at = [&](size_t i) -> unsigned { return i < preview.size() ? preview[i] : 0u; };
        RV::Say(kTag, RV::Outcome::Invalid, "the %zu byte preview of %ls starts %02X %02X %02X %02X, no PNG, BMP or JPEG size "
                "to compare the texture with", preview.size(), path.c_str(), at(0), at(1), at(2), at(3));
        return;
    }

    // CreateTextureFromImageBytes and whiteboard_draw::TextureSize: the texture, held while it is judged.
    ue_wrap::GcPin pin(U::CreateTextureFromImageBytes(preview.data(), preview.size()));
    if (!pin.Held()) {
        RV::Say(kTag, RV::Outcome::Fail, "the engine's import made no texture of the %zu byte preview (%dx%d by its header)",
                preview.size(), wantW, wantH);
        return;
    }
    int32_t gotW = 0, gotH = 0;
    if (!ue_wrap::whiteboard_draw::TextureSize(pin.Raw(), gotW, gotH)) {
        RV::Say(kTag, RV::Outcome::Fail, "TextureSize read no size of the imported texture (neither Blueprint_GetSizeX/Y nor "
                "GetSurfaceWidth/Height resolved and ran)");
        return;
    }
    if (gotW != wantW || gotH != wantH) {
        RV::Say(kTag, RV::Outcome::Fail, "the texture is %dx%d, its image header names %dx%d", gotW, gotH, wantW, wantH);
        return;
    }
    if (!CheckImageHeader() || !CheckImportBound() || !CheckSetImageTexture(pin.Raw()) || !CheckRules()) return;

    // The same file cut short inside the preview block: refused, and counted. The red arm skips the read and claims
    // the refusal all the same, so the count is what tells them apart.
    static const bool truncateOff =
        coop::config::ResolveFlag(coop::config_registry::rows::save_kit_selftest_truncate_off);
    const uint32_t before = GM::PreviewRefusals(GM::PreviewRefusal::Truncated);
    bool refused = true;
    if (!truncateOff) {
        const size_t probe = std::min<size_t>(preview.size(), 64);
        const auto at = std::search(raw.begin(), raw.end(), preview.begin(), preview.begin() + probe);
        if (at == raw.end()) {
            RV::Say(kTag, RV::Outcome::Invalid, "the preview's bytes were not found in the file to cut inside them");
            return;
        }
        const size_t cut = static_cast<size_t>(at - raw.begin()) + preview.size() / 2;
        std::vector<uint8_t> shortOut;
        refused = !GM::ReadSlotPreview(raw.data(), cut, shortOut);
    }
    const uint32_t counted = GM::PreviewRefusals(GM::PreviewRefusal::Truncated) - before;
    if (!refused || counted != 1) {
        RV::Say(kTag, RV::Outcome::Fail, "the cut-short copy was %s and counted %u truncated refusal(s), expected refused "
                "and 1", refused ? "refused" : "read", counted);
        return;
    }
    RV::Say(kTag, RV::Outcome::Pass, "%ls: a %zu byte preview, a %dx%d texture shown by an image, the rule and unlock readers "
            "agreeing, and the cut copy refused and counted", slot.c_str(), preview.size(), gotW, gotH);
}

// ARM: the game's own save with its screenshot setting on. mainGamemode::save(quicksave, bypassEvent, overwriteSubsave) is
// the call the game's autosave timer makes, and it takes the screenshot (mainGamemode::screenshot) and stores it as the
// slot's preview (saveSlot_C::save) when the setting is on; with bypassEvent off it keeps the game's own refusals.
void Arm() {
    namespace P = ue_wrap::profile;
    void* const gm = ue_wrap::world_singleton::Gamemode();
    void* const fn = gm ? R::FindFunction(R::ClassOf(gm), L"save") : nullptr;
    if (!fn) {
        RV::Say(kTag, RV::Outcome::Invalid, "mainGamemode_C::save did not resolve (gamemode %p)", gm);
        return;
    }
    if (!ue_wrap::save_to_slot_hook::Install()) {
        RV::Say(kTag, RV::Outcome::Invalid, "the world-save written seam is not installed");
        return;
    }
    // The slot the game's own save writes: the game instance's slotName, which mainGamemode::save refuses to run without.
    void* const gi = ue_wrap::world_singleton::GameInstance();
    const int32_t offSlot = gi ? R::FindPropertyOffset(R::ClassOf(gi), L"slotName") : -1;
    g_ownSlot = offSlot >= 0 ? ue_wrap::field_io::ReadFStringAt(gi, offSlot) : std::wstring();
    if (g_ownSlot.empty()) {
        RV::Say(kTag, RV::Outcome::Invalid, "the game instance holds no slot name to save to (slotName@%d)", offSlot);
        return;
    }
    const size_t sub = g_ownSlot.find(L"_SUB_");
    g_ownMainSlot = sub == std::wstring::npos ? g_ownSlot : g_ownSlot.substr(0, sub);
    bool shotOn = false;
    if (!P::ReadSettingsAutoscreenshot(shotOn)) {
        RV::Say(kTag, RV::Outcome::Invalid, "the autoscreenshot setting could not be read");
        return;
    }
    if (!shotOn) {
        if (!P::SetSettingsAutoscreenshot(true)) {
            RV::Say(kTag, RV::Outcome::Invalid, "the autoscreenshot setting could not be turned on");
            return;
        }
        g_restoreShot = true;
    }
    // The written seam is taken only now that the save is really about to run; the callback is inert outside Waiting.
    if (!ue_wrap::save_to_slot_hook::AddWritten(&OnWritten)) {
        RestoreShot();
        RV::Say(kTag, RV::Outcome::Invalid, "the world-save written seam's table is full");
        return;
    }
    g_subscribed = true;
    g_phase = Phase::Waiting;
    ue_wrap::ParamFrame f(fn);
    f.Set<bool>(L"quicksave", false);
    f.Set<bool>(L"bypassEvent", false);
    f.Set<bool>(L"overwriteSubsave", false);
    if (!f.valid() || !ue_wrap::Call(gm, f)) {
        g_phase = Phase::Done;
        Release();
        RestoreShot();
        RV::Say(kTag, RV::Outcome::Invalid, "mainGamemode_C::save did not run");
        return;
    }
    UE_LOGI("save-kit: the game's own save was called (autoscreenshot was %s); waiting for the engine to write the world save",
            g_restoreShot ? "off, now on" : "on");
    g_since = ::GetTickCount64();
}

// What the arm still waits for: null when the host's world, profile and live save are all up, else the first missing one.
const char* NotReady(coop::net::Session* session) {
    if (session->role() != coop::net::Role::Host) return "a host session";
    if (!coop::players::Registry::Get().Local()) return "the local player";
    if (!ue_wrap::engine::GetWorldContext()) return "the world";
    if (!ue_wrap::inventory::ResolveSaveSlot()) return "the live save slot";
    if (!ue_wrap::world_singleton::Gamemode()) return "the gamemode";
    int32_t days = 0;
    if (!ue_wrap::profile::ReadDaysTotal(days)) return "the profile (save_main)";   // the setting can be read and written
    return nullptr;
}

}  // namespace

void Tick(coop::net::Session* session) {
    static const bool on = coop::config::ResolveFlag(coop::config_registry::rows::save_kit_selftest);
    if (!on || g_phase == Phase::Done) return;
    const uint64_t now = ::GetTickCount64();
    if (!g_startedAt) g_startedAt = now;
    if (!session || !session->running()) {
        // A session that ends while the save is armed gives the setting back first; one that never runs is a bound.
        if (g_phase == Phase::Waiting) {
            g_phase = Phase::Done;
            Release();
            RestoreShot();
            RV::Say(kTag, RV::Outcome::Invalid, "the session ended while the game's own save of '%ls' was awaited", g_ownSlot.c_str());
        } else if (now - g_startedAt > kReadyBoundMs) {
            g_phase = Phase::Done;
            RV::Say(kTag, RV::Outcome::Invalid, "no running host session in %llu ms", static_cast<unsigned long long>(kReadyBoundMs));
        }
        return;
    }
    if (g_phase == Phase::Idle) {
        if (const char* missing = NotReady(session)) {
            if (now - g_startedAt > kReadyBoundMs) {
                g_phase = Phase::Done;
                RV::Say(kTag, RV::Outcome::Invalid, "%s was not up in %llu ms", missing, static_cast<unsigned long long>(kReadyBoundMs));
            }
            return;
        }
        // The game's own save refuses, silently or with a hint, while any of its tests fails (coop::save_notice::RefusalNow,
        // which reads them in the game's order): the call is made on the tick they pass, never before. They are polled
        // because nothing announces them: a movement mode, a dream flag, the event flag and disableSave are written by the
        // game's own code with no seam to hear a change on.
        if (!g_readySince) g_readySince = now;
        if (now < g_nextPollAt) return;
        g_nextPollAt = now + kAllowPollMs;
        if (const char* why = coop::save_notice::RefusalNow()) {
            if (g_lastWhy != why) {
                g_lastWhy = why;
                UE_LOGI("save-kit: waiting for the game to allow a save: %s", why);
            }
            if (now - g_readySince > kAllowBoundMs) {
                g_phase = Phase::Done;
                RV::Say(kTag, RV::Outcome::Invalid, "the game's own save tests never passed in %llu ms: %s",
                        static_cast<unsigned long long>(kAllowBoundMs), why);
            }
            return;
        }
        Arm();
        if (g_phase == Phase::Idle) g_phase = Phase::Done;   // Arm said its verdict without arming
        return;
    }
    // Waiting: the engine's own write notice is the event; the bound only says INVALID.
    if (g_writes == 0) {
        if (::GetTickCount64() - g_since <= kBoundMs) return;
        g_phase = Phase::Done;
        Release();
        RestoreShot();
        const char* why = coop::save_notice::RefusalNow();
        RV::Say(kTag, RV::Outcome::Invalid, "the game's own save of '%ls' wrote no world save in %llu ms (its readable tests now: %s); "
                "%u other world save(s) were ignored, the last of '%ls'", g_ownSlot.c_str(),
                static_cast<unsigned long long>(kBoundMs), why ? why : "none refuses", g_ignored, g_lastIgnored.c_str());
        return;
    }
    g_phase = Phase::Done;
    Release();
    Run(g_lastSlot);
}

}  // namespace coop::dev::save_kit_selftest
