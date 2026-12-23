// coop/dev/mods_drill.cpp -- see coop/dev/mods_drill.h.

#include "coop/dev/mods_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/mod_environment/mods_notice.h"
#include "coop/notice/hint_feed.h"
#include "coop/session/rig_ready.h"
#include "coop/session/rig_verdict.h"
#include "harness/screenshot.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/paths.h"

#include <windows.h>

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <string>
#include <vector>

namespace coop::dev::mods_drill {
namespace {

namespace fs = std::filesystem;
namespace ME = ::coop::mod_environment;
namespace MN = ::coop::mods_notice;
namespace HF = ::coop::hint_feed;
namespace RV = coop::rig_verdict;
namespace CR = ::coop::config_registry;

constexpr const char* kTag = "mods";
// A wait ends INVALID past this, naming what it waited on. It bounds a wait and decides no verdict.
constexpr uint64_t    kBoundMs = 60000;
constexpr int         kPictureTicks = 60;  // the row has slid in; the picture is for the eyes, no verdict rests on it
constexpr const char* kFirst = "DrillEnabled 1.0.0";
constexpr const char* kChanged = "DrillEnabled 1.0.1";

enum class Step { Off, Ready, Told, WaitFirstRow, Picture, WaitChangedRow, Done };

// Game thread.
Step        g_step = Step::Off;
uint64_t    g_stepMs = 0;
uint32_t    g_saidBefore = 0;
int         g_ticks = 0;
uint64_t    g_seq = 0;
std::string g_rowBefore;
bool        g_rowHeld = false;
ME::Roots   g_planted;

bool Armed() {
    static const bool on = coop::config::ResolveFlag(CR::rows::mods_drill);
    return on;
}

void Go(Step s) {
    g_step = s;
    g_stepMs = ::GetTickCount64();
}

void Finish(RV::Outcome o, const std::string& why) {
    if (g_rowHeld) coop::config::SetValue(CR::rows::mods_told, g_rowBefore.c_str());
    g_rowHeld = false;
    RV::Say(kTag, o, "%s", why.c_str());
    g_step = Step::Done;
}

bool Put(const fs::path& file, const std::string& bytes) {
    std::error_code ec;
    fs::create_directories(file.parent_path(), ec);
    std::ofstream out(file, std::ios::binary | std::ios::trunc);
    out << bytes;
    return out.good();
}

std::string Manifest(const std::string& name, const std::string& version) {
    return "{\"name\":\"" + name + "\",\"version_number\":\"" + version + "\"}";
}

// One planted folder: what it holds is what the census reads.
bool Mod(const fs::path& mods, const wchar_t* folder, bool enabledTxt, const wchar_t* runs, const std::string& manifest) {
    const fs::path dir = mods / folder;
    std::error_code ec;
    fs::create_directories(dir / runs, ec);
    bool ok = !ec;
    if (enabledTxt) ok = Put(dir / L"enabled.txt", "") && ok;
    if (!manifest.empty()) ok = Put(dir / L"manifest.json", manifest) && ok;
    return ok;
}

bool Plant(ME::Roots& roots) {
    wchar_t temp[MAX_PATH + 1] = {};
    const DWORD n = ::GetTempPathW(MAX_PATH, temp);
    if (n == 0 || n > MAX_PATH) return false;
    // Per install, so two peers on one machine plant apart; every run writes every file again.
    const fs::path base = fs::path(temp) /
        (L"multivoid_mods_drill_" + std::to_wstring(std::hash<std::wstring>{}(ue_wrap::paths::ModDataDir())));
    const fs::path mods = base / L"Mods";
    const fs::path paks = base / L"LogicMods";
    const std::string huge = "{\"name\":\"DrillNotThis\",\"version_number\":\"9.9.9\",\"pad\":\"" + std::string(200 * 1024, 'x') + "\"}";
    const std::string longName = "Dr\\u0007ill" + std::string(100, 'x');
    bool ok = Mod(mods, L"DrillEnabled-Pack", true, L"Scripts", Manifest("DrillEnabled", "1.0.0"));
    ok = Mod(mods, L"DrillListed", false, L"dlls", "") && ok;
    ok = Mod(mods, L"DrillBroken", true, L"Scripts", "{ not json") && ok;
    ok = Mod(mods, L"DrillBig", true, L"Scripts", huge) && ok;
    ok = Mod(mods, L"DrillLong", true, L"Scripts", Manifest(longName, "2.0")) && ok;
    ok = Mod(mods, L"DrillZeroOn", true, L"Scripts", "") && ok;  // a 0 in mods.txt, and enabled.txt over it
    ok = Mod(mods, L"DrillOff", false, L"Scripts", "") && ok;
    ok = Mod(mods, L"Keybinds", true, L"Scripts", "") && ok;       // ships with UE4SS
    ok = Mod(mods, L"multivoid", true, L"dlls", "") && ok;         // our own package's name
    ok = Mod(mods, L"DrillOwn", true, L"dlls", "") && ok;          // the folder our data lies in
    ok = Put(mods / L"DrillNothing" / L"enabled.txt", "") && ok;   // nothing to run, so no mod
    ok = Put(mods / L"mods.txt", "DrillListed : 1\r\nDrillZeroOn : 0\r\nDrillOff : 0\r\nDrillGone : 1\r\n; DrillOff : 1\r\n") && ok;
    ok = Put(paks / L"DrillPak.pak", "") && ok;
    ok = Put(paks / L"DrillEnabled-Pack" / L"a.pak", "") && ok;    // one mod with its folder above
    ok = Put(paks / L"multivoid" / L"b.pak", "") && ok;
    roots.mods = mods.wstring();
    roots.logicPaks = paks.wstring();
    roots.ownFolder = L"DrillOwn";
    return ok;
}

std::vector<ME::OtherMod> Expected() {
    return {{"DrillBig", ""},     {"DrillBroken", ""},  {"DrillEnabled", "1.0.0"},
            {"DrillListed", ""},  {"DrillPak.pak", ""}, {"Drill" + std::string(59, 'x'), "2.0"},
            {"DrillZeroOn", ""}};
}

// The entries of `from` that `in` does not hold.
std::string Lacking(const std::vector<ME::OtherMod>& from, const std::vector<ME::OtherMod>& in) {
    std::string out;
    for (const ME::OtherMod& m : from) {
        const bool held = std::any_of(in.begin(), in.end(), [&](const ME::OtherMod& o) {
            return o.name == m.name && o.version == m.version;
        });
        if (held) continue;
        if (!out.empty()) out += ", ";
        out += m.version.empty() ? m.name : m.name + " " + m.version;
    }
    return out;
}

void OnMilestone(const char* milestone) {
    if (g_step != Step::Ready || !milestone || std::strcmp(milestone, "hosting") != 0) return;
    // Read here, not at boot: the hint feed is wired by now, and its place for the line is what the notice's Say meets.
    if (HF::PlaceNow(HF::Kind::HostNotice) != HF::Place::Popup) {
        Finish(RV::Outcome::Invalid, "the mods line is not a popup here (ui.messages.answers), so no row is raised");
        return;
    }
    g_rowBefore = coop::config::ResolveString(CR::rows::mods_told);
    g_rowHeld = true;
    coop::config::SetValue(CR::rows::mods_told, "");
    g_saidBefore = MN::SaidCount();
    g_seq = HF::NewestSeq();
    Go(Step::Told);  // the notice's subscriber runs after this one, in the same call
}

}  // namespace

void TakeRoots(ME::Roots& roots, bool& readEnabledTxt) {
    if (!Armed()) return;
    if (!Plant(g_planted)) {
        Finish(RV::Outcome::Invalid, "the drill's mod folders could not be written under the TEMP folder");
        return;
    }
    const bool enabledTxt = coop::config::ResolveEnum(CR::rows::mods_drill_red) != "no_enabled";
    const std::vector<ME::OtherMod> got = ME::Census(g_planted, enabledTxt);
    const std::vector<ME::OtherMod> want = Expected();
    const std::string missed = Lacking(want, got);
    const std::string extra = Lacking(got, want);
    if (!missed.empty() || !extra.empty() || got.size() != want.size()) {
        Finish(RV::Outcome::Fail, "the census missed [" + missed + "] and counted [" + extra + "] beside the expected set");
        return;
    }
    // Only a run whose notice will be judged tells the planted set: a verdict here leaves the install's own.
    roots = g_planted;
    readEnabledTxt = enabledTxt;
    UE_LOGI("mods_drill: the census of the planted folders is the expected %zu mods", got.size());
    Go(Step::Ready);
}

void Install() {
    if (Armed()) coop::rig_ready::milestones.Add(&OnMilestone);
}

void Tick() {
    if (g_step == Step::Off || g_step == Step::Ready || g_step == Step::Done) return;
    const bool late = ::GetTickCount64() - g_stepMs > kBoundMs;
    switch (g_step) {
    case Step::Told: {
        if (MN::SaidCount() != g_saidBefore + 1) {
            Finish(RV::Outcome::Fail, "the hosting milestone did not tell the set once");
            return;
        }
        if (coop::config::ResolveString(CR::rows::mods_told) != MN::SetText(ME::Others())) {
            Finish(RV::Outcome::Fail, "the row mods_told does not hold the set that was told");
            return;
        }
        Go(Step::WaitFirstRow);
        return;
    }
    case Step::WaitFirstRow: {
        if (HF::CountEmitted(kFirst, g_seq) == 0) {
            if (late) Finish(RV::Outcome::Invalid, "no row of the hint feed named the mods (the game's popups off?)");
            return;
        }
        g_ticks = 0;
        Go(Step::Picture);
        return;
    }
    case Step::Picture: {
        if (++g_ticks < kPictureTicks) return;
        const bool shot = harness::screenshot::CaptureNamed(L"mods-popup.png");
        UE_LOGI("mods_drill: shot coop-screenshots/mods-popup.png %s", shot ? "written" : "NOT written");
        MN::OnMilestone("hosting");
        if (MN::SaidCount() != g_saidBefore + 1) {
            Finish(RV::Outcome::Fail, "a second milestone said the same set again");
            return;
        }
        if (!Put(fs::path(g_planted.mods) / L"DrillEnabled-Pack" / L"manifest.json", Manifest("DrillEnabled", "1.0.1"))) {
            Finish(RV::Outcome::Invalid, "the planted manifest could not be rewritten");
            return;
        }
        g_seq = HF::NewestSeq();
        if (!MN::TellIfChanged(ME::Census(g_planted)) || MN::SaidCount() != g_saidBefore + 2) {
            Finish(RV::Outcome::Fail, "a changed version did not say the set again");
            return;
        }
        Go(Step::WaitChangedRow);
        return;
    }
    case Step::WaitChangedRow: {
        if (HF::CountEmitted(kChanged, g_seq) == 0) {
            if (late) Finish(RV::Outcome::Invalid, "no row of the hint feed named the changed version");
            return;
        }
        if (MN::TellIfChanged({}) || !coop::config::ResolveString(CR::rows::mods_told).empty()) {
            Finish(RV::Outcome::Fail, "an emptied set was told, or left the row holding the last set");
            return;
        }
        Finish(RV::Outcome::Pass, "told once, silent at a second milestone, told again for a changed version, silent and "
                                  "emptied for no mods");
        return;
    }
    default: return;
    }
}

}  // namespace coop::dev::mods_drill
