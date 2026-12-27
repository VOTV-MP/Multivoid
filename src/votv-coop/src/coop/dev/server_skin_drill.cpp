// coop/dev/server_skin_drill.cpp -- the server skin drill's plumbing (coop/dev/server_skin_drill.h): the arm and its red,
// the files made at boot, and the thread that runs one arm.

#include "coop/dev/server_skin_drill.h"

#include "own_skin_drill_detail.h"  // the fixtures: a file put under the drill's name, and taken out
#include "server_skin_drill_detail.h"
#include "drill_turns.h"  // the verdict (src-local)

#include "harness/autotest.h"  // IsClientRole

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/frame_gaps.h"
#include "coop/dev/presented_frame.h"
#include "coop/dev/server_skin_red.h"
#include "coop/mod_data/data_place.h"
#include "coop/net/sha256.h"
#include "coop/player/local_body.h"
#include "coop/player/skin_registry.h"
#include "coop/text/utf8_codec.h"
#include "ue_wrap/core/log.h"

#include <filesystem>
#include <fstream>
#include <iterator>
#include <vector>

namespace coop::dev::server_skin_drill {
namespace {

namespace CF  = coop::config;
namespace CR  = coop::config_registry;
namespace fs  = std::filesystem;
namespace LB  = coop::local_body;
namespace OS  = coop::dev::own_skin_drill;
namespace Red = coop::dev::server_skin_red;
namespace TU  = coop::dev::drill_turns;

std::string g_pick, g_backup;  // the settings at boot, set back at an arm's end

std::string Row() { return CF::ResolveEnum(CR::rows::server_skin_drill); }
std::string RedRow() { return CF::ResolveEnum(CR::rows::server_skin_drill_red); }

// The red of each arm, the one rule it breaks.
const char* RedOf(Arm arm) {
    switch (arm) {
    case Arm::Yes: return "unnamed";
    case Arm::No:
    case Arm::Folder: return "own";
    case Arm::Adult: return "mark";
    case Arm::Private: return "library";
    case Arm::Join: return "walk";
    case Arm::Off: break;
    }
    return "";
}

fs::path FileOf(const std::string& as) {
    const std::wstring& data = coop::data_place::PersonalDir();
    const std::string leaf = OS::Leaf(as);
    return data.empty() ? fs::path() : fs::path(data) / L"skins" / coop::text::FromUtf8Lossy(leaf.data(), leaf.size());
}

std::vector<uint8_t> Read(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    return std::vector<uint8_t>((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

// The file's title rewritten, so that two copies of one body are two skins. A `.mvskin` holds the title's length at byte
// 7 and the title behind it (coop/skin_file/skin_file.h).
bool Retitle(const std::string& as, const std::string& title) {
    std::vector<uint8_t> data = Read(FileOf(as));
    if (data.size() < 8 || data.size() < 8u + data[7]) return false;
    std::vector<uint8_t> out(data.begin(), data.begin() + 7);
    out.push_back(static_cast<uint8_t>(title.size()));
    out.insert(out.end(), title.begin(), title.end());
    out.insert(out.end(), data.begin() + 8 + data[7], data.end());
    std::ofstream file(FileOf(as), std::ios::binary | std::ios::trunc);
    file.write(reinterpret_cast<const char*>(out.data()), static_cast<std::streamsize>(out.size()));
    return file.good();
}

bool Make(const std::string& as, const char* title, bool adult = false) {
    const bool put = adult ? OS::PutAdult("real_sci.mvskin", as) : OS::Put("real_sci.mvskin", as);
    const bool made = put && Retitle(as, title);
    if (!made) UE_LOGW("server_skin_drill: %hs could not be made from own_skin_dir's real_sci.mvskin", as.c_str());
    return made;
}

// The file worn from the start.
void PickAtBoot(const std::string& as) {
    CF::WriteIniValue(CR::rows::player_skin, OS::NameOf(as).c_str());
    CF::SetValue(CR::rows::player_backup_skin, OS::kBackup);
}

}  // namespace

Arm ArmNow() {
    const std::string v = Row();
    if (v == "yes") return Arm::Yes;
    if (v == "no") return Arm::No;
    if (v == "folder") return Arm::Folder;
    if (v == "adult") return Arm::Adult;
    if (v == "private") return Arm::Private;
    if (v == "join") return Arm::Join;
    return Arm::Off;
}

bool IdOfFile(const std::string& as, std::array<uint8_t, 32>& id, uint32_t& bytes) {
    const std::vector<uint8_t> data = Read(FileOf(as));
    bytes = static_cast<uint32_t>(data.size());
    return !data.empty() && coop::net::Sha256(data.data(), data.size(), id.data());
}

void Restore() {
    const std::string pick = g_pick.empty() || coop::skins::IsFileSkin(g_pick) ? coop::skins::kNativeSkinName : g_pick;
    TU::OnGT([&] {
        LB::RequestSkin(pick);
        if (!g_backup.empty()) LB::RequestBackupSkin(g_backup);
    });
    OS::TakeOut();
}

void StageAtBoot() {
    const Arm arm = ArmNow();
    if (arm == Arm::Off) return;
    if (CF::ReadEnv("VOTVCOOP_CAN_EPOCH").empty()) {
        UE_LOGW("server_skin_drill: server_skin_drill=%hs is ignored outside a process the test rig started", Row().c_str());
        return;
    }
    coop::dev::presented_frame::Need("frame_gaps/server_skin_drill");
    g_pick = CF::ReadPlayerSkin();
    g_backup = CF::ReadBackupSkin(g_pick);
    OS::TakeOut();
    const bool guest = harness::autotest::IsClientRole();
    const bool red = RedRow() == RedOf(arm);
    if (red) UE_LOGW("server_skin_drill: red %hs is on -- a rule of the server's skin is broken on purpose", RedRow().c_str());
    if (guest) {
        if (red && arm == Arm::Yes) Red::Set(Red::Arm::UnnamedRow, true);
        if (red && (arm == Arm::No || arm == Arm::Folder)) Red::Set(Red::Arm::AskOwnFolder, true);
        if (red && arm == Arm::Adult) Red::Set(Red::Arm::SkipMark, true);
        if ((arm == Arm::No || arm == Arm::Folder) && Make("sv_a", kTitleA) && arm == Arm::No) PickAtBoot("sv_a");
        return;
    }
    if (red && arm == Arm::Private) Red::Set(Red::Arm::ServeLibrary, true);
    if (red && arm == Arm::Join) Red::Set(Red::Arm::IgnoreWalk, true);
    if (arm == Arm::Folder) Red::Set(Red::Arm::HoldServe, true);
    if (arm == Arm::Join) Red::Set(Red::Arm::HoldWalk, true);
    if (!Make("sv_a", kTitleA, arm == Arm::Adult)) return;  // the thread says INVALID: the file is not listed
    if (arm == Arm::Yes || arm == Arm::Private) Make("sv_b", kTitleB);
    PickAtBoot("sv_a");
}

DWORD WINAPI Thread(LPVOID) {
    const Arm arm = ArmNow();
    if (arm == Arm::Off || CF::ReadEnv("VOTVCOOP_CAN_EPOCH").empty()) return 0;
    TU::Open(kTag, "server_skin");
    coop::dev::frame_gaps::Start();
    if (harness::autotest::IsClientRole()) {
        RunGuest();
    } else if (RedRow() != "off" && RedRow() != RedOf(arm)) {
        TU::Invalid("server_skin_drill_red=%hs is not the red of the arm %hs", RedRow().c_str(), Row().c_str());
    } else {
        RunHost();
    }
    return 0;
}

}  // namespace coop::dev::server_skin_drill
