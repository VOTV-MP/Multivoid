// coop/dev/own_skin_drill.cpp -- the own skin drill's plumbing (coop/dev/own_skin_drill.h): its fixtures, the checks its
// arms share, the two-launch arm, and the thread that runs one arm.

#include "coop/dev/own_skin_drill.h"

#include "own_skin_drill_detail.h"
#include "drill_creature_stage.h"  // the peers stood ready, frames waited (src-local)
#include "drill_turns.h"           // the verdict and the two-peer turns (src-local)

#include "harness/autotest.h"  // IsClientRole
#include "harness/screenshot.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/frame_gaps.h"
#include "coop/dev/presented_frame.h"
#include "coop/mod_data/data_place.h"
#include "coop/net/sha256.h"
#include "coop/player/file_skin_source.h"
#include "coop/player/local_body.h"
#include "coop/player/players_registry.h"
#include "coop/player/skin_registry.h"
#include "coop/skin_file/skin_library.h"
#include "coop/text/utf8_codec.h"
#include "ue_wrap/actors/puppet.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/paths.h"
#include "ue_wrap/core/reflection.h"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <vector>

namespace coop::dev::own_skin_drill {
namespace {

namespace CF  = coop::config;
namespace CR  = coop::config_registry;
namespace fs  = std::filesystem;
namespace LB  = coop::local_body;
namespace LIB = coop::skin_file::library;
namespace Pup = ue_wrap::puppet;
namespace R   = ue_wrap::reflection;
namespace ST  = coop::dev::drill_stage;
namespace TU  = coop::dev::drill_turns;

constexpr const wchar_t* kPrefix = L"mvdrill_";  // the drill's file names in the skins folder

std::string g_pick, g_backup;  // the settings at boot, set back at an arm's end

std::string Arm() { return CF::ResolveEnum(CR::rows::own_skin_drill); }

std::wstring Wide(const std::string& s) { return coop::text::FromUtf8Lossy(s.data(), s.size()); }

fs::path SkinsDir() {  // the personal folder's skins
    const std::wstring& own = coop::data_place::PersonalDir();
    return own.empty() ? fs::path() : fs::path(own) / L"skins";
}

fs::path ThumbsDir() {  // the skin pictures, made again, in the package's folder
    const std::wstring data = ue_wrap::paths::ModDataDir();
    return data.empty() ? fs::path() : fs::path(data) / L"skin_thumbs";
}

fs::path SourceDir() { return fs::path(Wide(CF::ResolveString(CR::rows::own_skin_dir))); }

// The path of a mesh component's mesh, "package.object"; empty when it cannot be read. Game thread.
std::wstring PathOfComponent(void* comp) {
    void* const mesh = comp ? Pup::GetComponentSkeletalMeshAsset(comp) : nullptr;
    if (!mesh) return {};
    void* const package = R::OuterOf(mesh);
    return (package ? R::ToString(R::NameOf(package)) + L"." : std::wstring()) + R::ToString(R::NameOf(mesh));
}

std::wstring MeshPath(void* body, bool native) {
    return PathOfComponent(!body ? nullptr
                           : native ? Pup::GetNativeBodyMeshComponent(body) : Pup::GetMeshPlayerVisibleComponent(body));
}

// ---- the two-launch arm ----

// The first life picks the file; the second, on the ini the first left, wears it with no pick.
bool Restart(bool second) {
    std::string name;
    TU::StepIs(second ? "second-life" : "first-life");
    if (second) {
        const std::string pick = CF::ReadPlayerSkin();
        if (!coop::skins::IsFileSkin(pick) || pick != NameOf("real_sci")) {
            TU::Invalid("the ini holds no pick of the drill's file -- run restart first, then this with VOTVCOOP_RIG_NO_SEED=1");
            return false;
        }
        if (!Listed("real_sci", name) || !WaitWorn(name)) return false;
    } else {
        if (!Put("real_sci.mvskin", "real_sci")) {
            TU::Invalid("own_skin_dir gave no real_sci.mvskin");
            return false;
        }
        if (!Listed("real_sci", name)) return false;
        TU::OnGT([&] { LB::RequestSkin(name); });
        if (!WaitWorn(name)) return false;
        if (CF::ReadPlayerSkin() != name) {
            TU::Fail("the ini does not hold the file picked");
            return false;
        }
    }
    TU::StepPassed();
    return true;
}

}  // namespace

std::string Leaf(const std::string& as) { return "mvdrill_" + as + ".mvskin"; }

bool Put(const std::string& from, const std::string& as) {
    const fs::path to = SkinsDir();
    std::error_code ec;
    if (to.empty()) return false;
    fs::create_directories(to, ec);
    const bool done = fs::copy_file(SourceDir() / Wide(from), to / Wide(Leaf(as)), fs::copy_options::overwrite_existing, ec);
    if (!done) UE_LOGW("own_skin_drill: %hs could not be copied into the skins folder (%hs)", from.c_str(),
                       ec.message().c_str());
    return done;
}

bool PutFolder(const std::string& from) {
    std::error_code ec;
    int put = 0;
    for (fs::directory_iterator it(SourceDir() / Wide(from), ec), end; !ec && it != end; it.increment(ec)) {
        if (it->path().extension() != L".mvskin") continue;
        const std::string as = coop::text::ToUtf8(it->path().stem().wstring());
        if (!Put(from + "/" + as + ".mvskin", as)) return false;
        ++put;
    }
    UE_LOGI("own_skin_drill: %d file(s) of %hs put into the skins folder", put, from.c_str());
    return put > 0;
}

void Delete(const std::string& as) {
    std::error_code ec;
    const fs::path to = SkinsDir();
    if (!to.empty()) fs::remove(to / Wide(Leaf(as)), ec);
}

void TakeOut() {
    std::error_code ec;
    std::vector<fs::path> mine;
    const fs::path dir = SkinsDir();
    if (dir.empty()) return;
    for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec))
        if (it->path().filename().wstring().rfind(kPrefix, 0) == 0) mine.push_back(it->path());
    for (const fs::path& p : mine) fs::remove(p, ec);
    if (!mine.empty()) UE_LOGI("own_skin_drill: %zu file(s) of the drill's taken out of the skins folder", mine.size());
}

bool PutAdult(const std::string& from, const std::string& as) {
    if (!Put(from, as)) return false;
    std::fstream file(SkinsDir() / Wide(Leaf(as)), std::ios::binary | std::ios::in | std::ios::out);
    file.seekp(6);  // the .mvskin's flags byte; bit 0 says adult
    file.put(1);
    file.flush();
    if (file.good()) return true;
    UE_LOGW("own_skin_drill: %hs could not be marked adult", as.c_str());
    return false;
}

std::string NameOf(const std::string& as) {
    std::ifstream in(SkinsDir() / Wide(Leaf(as)), std::ios::binary);
    const std::vector<uint8_t> data((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    uint8_t id[32];
    if (data.empty() || !coop::net::Sha256(data.data(), data.size(), id)) return {};
    return coop::skins::FileSkinName(id);
}

bool AllRead() {
    if (LIB::Walking()) return false;
    for (const LIB::Entry& e : LIB::Entries())
        if (e.state == LIB::State::Checking) return false;
    return true;
}

bool Listed(const std::string& as, std::string& name) {
    TU::OnGT([] { coop::file_skins::Refresh(); });
    const std::string leaf = Leaf(as);
    bool found = false;
    LIB::State state{};
    if (!TU::Poll("the skin folder to be read", 180, [&] {
            if (!AllRead()) return false;
            for (const LIB::Entry& e : LIB::Entries())
                if (e.file == leaf) {
                    name = e.name;
                    state = e.state;
                    found = true;
                }
            return true;
        })) {
        TU::Invalid("the skin folder was never read");
        return false;
    }
    if (!found) {
        TU::Invalid("%hs is not listed", leaf.c_str());
        return false;
    }
    if (state != LIB::State::Ready) {
        TU::Fail("the drill's good file %hs is refused", leaf.c_str());
        return false;
    }
    return true;
}

static bool ComponentWearsFile(void* component, const std::string& name) {
    if (name.size() < 6) return false;
    const std::wstring want = L"/Game/Mods/MVSkins/" + Wide(name.substr(5));  // the package: the id, past "file-"
    return PathOfComponent(component).rfind(want, 0) == 0;
}

bool WearsFile(void* body, const std::string& name) {
    return body && ComponentWearsFile(Pup::GetNativeBodyMeshComponent(body), name) &&
           ComponentWearsFile(Pup::GetMeshPlayerVisibleComponent(body), name);
}

bool WearsShipped(void* body, const std::string& skin) {
    const wchar_t* const want = coop::skins::BuiltinSkinPath(skin);
    return want && ::_wcsicmp(MeshPath(body, false).c_str(), want) == 0 && ::_wcsicmp(MeshPath(body, true).c_str(), want) == 0;
}

std::string MeshOn(void* body) { return coop::text::ToUtf8(MeshPath(body, false)); }

void* MyBody() { return coop::players::Registry::Get().Local(); }

bool WaitWorn(const std::string& name) {
    bool cannot = false;
    if (!TU::Poll("the body to wear the file skin", 180, [&] {
            void* const me = MyBody();
            if (me && WearsFile(me, name)) return true;
            cannot = coop::file_skins::Ask(name).state == coop::file_skins::Wearable::No;
            return cannot;
        })) {
        TU::Invalid("the file skin was never put on the body nor refused");
        return false;
    }
    if (cannot) TU::Fail("the maker cannot make the drill's skin");
    return !cannot;
}

bool Shot(const char* name) {
    if (!CF::ResolveFlag(CR::rows::own_skin_shots)) return true;
    const std::wstring file = L"own-skin-" + Wide(name) + L".png";
    bool saved = false;
    TU::OnGT([&] { saved = harness::screenshot::CaptureNamed(file.c_str()); });
    UE_LOGI("rig: SHOT-READY own_skin_%hs -> coop-screenshots/own-skin-%hs.png saved=%d", name, name, saved ? 1 : 0);
    ST::Frames(30);  // the rig's window capture reads this same view
    if (!saved) TU::Invalid("the window shot %hs could not be taken", name);
    return saved;
}

int Made(const std::string& name) {
    ue_wrap::log::Flush();
    std::ifstream in{fs::path(ue_wrap::log::CurrentPath())};
    const std::string want = "skin_maker: made " + (name.empty() ? std::string("file-") : name);
    int n = 0;
    for (std::string line; std::getline(in, line);)
        if (line.find(want) != std::string::npos) ++n;
    return n;
}

bool LogNamesNoFile() {
    ue_wrap::log::Flush();
    std::ifstream in{fs::path(ue_wrap::log::CurrentPath())};
    if (!in) return false;
    for (std::string line; std::getline(in, line);)
        for (size_t at = line.find("file-"); at != std::string::npos; at = line.find("file-", at + 1))
            if (coop::skins::IsFileSkin(line.substr(at, 45))) return false;
    return true;
}

void Restore() {
    const std::string pick = g_pick.empty() || coop::skins::IsFileSkin(g_pick) ? coop::skins::kNativeSkinName : g_pick;
    TU::OnGT([&] {
        LB::RequestSkin(pick);
        if (!g_backup.empty()) LB::RequestBackupSkin(g_backup);
    });
    TakeOut();
}

void StageAtBoot() {
    const std::string arm = Arm();
    if (arm == "off") return;
    if (CF::ReadEnv("VOTVCOOP_CAN_EPOCH").empty()) {
        UE_LOGW("own_skin_drill: own_skin_drill=%hs is ignored outside a process the test rig started", arm.c_str());
        return;
    }
    coop::dev::presented_frame::Need("frame_gaps/own_skin_drill");
    g_pick = CF::ReadPlayerSkin();
    g_backup = CF::ReadBackupSkin(g_pick);
    if (arm == "restart2") return;  // the first life's files are this one's
    TakeOut();
    if (arm == "join" && !harness::autotest::IsClientRole()) {  // the host wears it from the start
        if (!PutAdult("real_sci.mvskin", "real_sci")) return;  // the thread says INVALID: the file is not listed
        CF::WriteIniValue(CR::rows::player_skin, NameOf("real_sci").c_str());
        CF::SetValue(CR::rows::player_backup_skin, kBackup);
    }
    if (arm == "menu") {
        std::vector<std::string> mine = {"a_held", "b_real"};
        Put("held.mvskin", "a_held");    // titled to stand first among the files, the judged one next
        Put("judged.mvskin", "b_real");
        Put("files/e_broken.mvskin", "c_broken");
        for (int i = 0; i < kLoads; ++i) {
            char from[24], as[16];
            std::snprintf(from, sizeof from, "load%02d.mvskin", i);
            std::snprintf(as, sizeof as, "d_load%02d", i);
            Put(from, as);
            mine.push_back(as);
        }
        // Their pictures of an earlier run go, so that what the list shows was made in this one.
        std::error_code ec;
        std::vector<fs::path> old;
        for (const std::string& as : mine) {
            const std::wstring prefix = Wide(NameOf(as)) + L".v";
            for (fs::directory_iterator it(ThumbsDir(), ec), end; !ec && it != end; it.increment(ec))
                if (prefix.size() > 2 && it->path().filename().wstring().rfind(prefix, 0) == 0) old.push_back(it->path());
        }
        for (const fs::path& p : old) fs::remove(p, ec);
    }
}

DWORD WINAPI Thread(LPVOID) {
    const std::string arm = Arm();
    if (arm == "off" || CF::ReadEnv("VOTVCOOP_CAN_EPOCH").empty()) return 0;
    const bool client = harness::autotest::IsClientRole();
    TU::Open(kTag, "own_skin");
    coop::dev::frame_gaps::Start();
    if (arm == "wear" || arm == "join") {
        if (client) RunGuest();
        else RunWear(arm == "join");
    } else if (client) {
        return 0;
    } else if (arm == "files") {
        RunFiles();
    } else if (arm == "menu") {
        RunMenu();
    } else {
        const bool second = arm == "restart2";
        const bool passed = ST::HostUp() && Restart(second);
        if (second || !passed) Restore();  // a passing first life alone leaves the pick and the file, for the second
        if (passed) TU::PassAll();
    }
    return 0;
}

}  // namespace coop::dev::own_skin_drill
