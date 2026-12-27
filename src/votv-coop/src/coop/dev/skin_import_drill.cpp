// coop/dev/skin_import_drill.cpp -- see coop/dev/skin_import_drill.h. Every step ends on an event: the answer of an order
// or the library's news; a bound only says INVALID.

#include "coop/dev/skin_import_drill.h"

#include "drill_turns.h"  // the verdict and the game-thread waits (src-local)

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/mod_data/data_place.h"
#include "coop/net/sha256.h"
#include "coop/player/file_skin_source.h"
#include "coop/player/local_body.h"
#include "coop/player/skin_preview.h"
#include "coop/player/skin_registry.h"
#include "coop/skin_convert/formula_model.h"
#include "coop/skin_file/skin_library.h"
#include "coop/skin_import/skin_import.h"
#include "coop/text/utf8_codec.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/paths.h"
#include "ue_wrap/engine/ui_menu.h"
#include "ue_wrap/engine/world_identity.h"
#include "ui/native_surface.h"
#include "ui/skin_thumbs.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <memory>
#include <string>
#include <vector>

namespace coop::dev::skin_import_drill {
namespace {

namespace CF  = coop::config;
namespace CR  = coop::config_registry;
namespace fs  = std::filesystem;
namespace LB  = coop::local_body;
namespace LIB = coop::skin_file::library;
namespace SI  = coop::skin_import;
namespace SP  = coop::skin_preview;
namespace ST  = ui::skin_thumbs;
namespace TU  = coop::dev::drill_turns;
namespace WI  = ue_wrap::world_identity;

constexpr const char* kTag = "skin-import";
constexpr const char* kBackup = "kerfur_maid";   // a shipped skin that is not the pick the drill starts with
constexpr const wchar_t* kPrefix = L"mvdrill_";  // the drill's file names in the skins folder

std::string g_pick, g_backup;  // the settings at boot, set back at the end
std::atomic<int> g_views{0}, g_walkEnds{0};

void OnNews(LIB::News news) { (news == LIB::News::View ? g_views : g_walkEnds).fetch_add(1); }

std::string Arm() { return CF::ResolveEnum(CR::rows::skin_import_drill); }

std::wstring Wide(const std::string& s) { return coop::text::FromUtf8Lossy(s.data(), s.size()); }

fs::path SkinsDir() {  // the personal folder's skins
    const std::wstring& own = coop::data_place::PersonalDir();
    return own.empty() ? fs::path() : fs::path(own) / L"skins";
}

fs::path ThumbsDir() {  // the skin pictures, made again, in the package's folder
    const std::wstring data = ue_wrap::paths::ModDataDir();
    return data.empty() ? fs::path() : fs::path(data) / L"skin_thumbs";
}

std::string Bytes(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

bool Write(const fs::path& p, const void* data, size_t size) {
    std::ofstream out(p, std::ios::binary | std::ios::trunc);
    out.write(static_cast<const char*>(data), static_cast<std::streamsize>(size));
    out.flush();
    return out.good();
}

std::vector<fs::path> MyFiles() {
    std::vector<fs::path> mine;
    const fs::path dir = SkinsDir();
    if (dir.empty()) return mine;
    std::error_code ec;
    for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec))
        if (it->path().filename().wstring().rfind(kPrefix, 0) == 0) mine.push_back(it->path());
    return mine;
}

void TakeOut() {
    const std::vector<fs::path> mine = MyFiles();
    std::error_code ec;
    for (const fs::path& p : mine) fs::remove(p, ec);
    if (!mine.empty()) UE_LOGI("skin_import_drill: %zu file(s) of the drill's taken out of the skins folder", mine.size());
}

// How many of the drill's files hold the skin `name`.
int FilesHolding(const std::string& name) {
    int n = 0;
    for (const fs::path& p : MyFiles()) {
        const std::string data = Bytes(p);
        std::array<uint8_t, 32> id{};
        if (coop::net::Sha256(reinterpret_cast<const uint8_t*>(data.data()), data.size(), id.data()) &&
            coop::skins::FileSkinName(id) == name)
            ++n;
    }
    return n;
}

bool Read(const std::string& leaf, LIB::Entry& out) {
    bool found = false;
    TU::OnGT([&] {
        for (const LIB::Entry& e : LIB::Entries())
            if (e.file == leaf) {
                out = e;
                found = true;
            }
    });
    return found;
}

bool AllRead() {
    if (LIB::Walking()) return false;
    for (const LIB::Entry& e : LIB::Entries())
        if (e.state == LIB::State::Checking) return false;
    return true;
}

// The folder read again, and every subscriber told of it.
bool Walk() {
    int before = 0;
    TU::OnGT([&] {
        before = g_walkEnds.load();
        coop::file_skins::Refresh();
    });
    if (TU::Poll("the skin folder to be read", 180, [&] { return g_walkEnds.load() > before && AllRead(); })) return true;
    TU::Invalid("the skin folder was never read");
    return false;
}

// One order of coop/skin_import, given on the game thread, and its answer.
bool Give(const char* what, const std::function<void(SI::DoneFn)>& order, SI::Outcome& out) {
    struct Told {
        bool told = false;
        SI::Outcome out;
    };
    auto answer = std::make_shared<Told>();  // game thread only; an answer that comes late keeps it
    TU::OnGT([&] {
        order([answer](const SI::Outcome& o) {
            answer->out = o;
            answer->told = true;
        });
    });
    if (!TU::Poll(what, 240, [&] { return answer->told; })) {
        TU::Invalid("no answer came to %hs", what);
        return false;
    }
    TU::OnGT([&] { out = answer->out; });
    return true;
}

bool Expect(const char* what, const SI::Outcome& out, SI::End want) {
    if (out.end == want) return true;
    TU::Fail("%hs answered %d, not %d", what, static_cast<int>(out.end), static_cast<int>(want));
    return false;
}

// The model imported under `title`, and the skin made of it listed and good.
bool Import(const fs::path& model, const char* title, SI::Outcome& out) {
    if (!Give("an import", [&](SI::DoneFn done) { SI::Import({model, title, false}, std::move(done)); }, out)) return false;
    if (!Expect("an import", out, SI::End::Made)) return false;
    LIB::Entry entry;
    if (!Read(out.file, entry) || entry.state != LIB::State::Ready || entry.name != out.skin || entry.title != title) {
        TU::Fail("the imported %hs is not listed as a good skin of its title", title);
        return false;
    }
    return true;
}

bool Wear(const std::string& skin) {
    TU::OnGT([&] { LB::RequestSkin(skin); });
    if (TU::Poll("the pick to move to the imported skin", 30, [&] { return LB::LocalSkinName() == skin; })) return true;
    TU::Invalid("the pick never moved to the imported skin");
    return false;
}

// Two renames given in one go, by which the skins `a` and `b` of the titles `left` and `right` trade titles: both are
// made, and at least one file of the pair stands.
bool Trade(const std::string& a, const std::string& b) {
    struct Seen {
        int answers = 0, made = 0;
    };
    auto seen = std::make_shared<Seen>();  // game thread only; an answer that comes late keeps it
    TU::OnGT([&] {
        const auto told = [seen](const SI::Outcome& out) {
            ++seen->answers;
            seen->made += out.end == SI::End::Made;
        };
        SI::Rename(a, "mvdrill_right", told);
        SI::Rename(b, "mvdrill_left", told);
    });
    if (!TU::Poll("both renames to be answered", 120, [&] { return seen->answers == 2; })) {
        TU::Invalid("the two renames were not both answered");
        return false;
    }
    if (FilesHolding(a) + FilesHolding(b) == 0) {
        TU::Fail("two renames that trade titles left no file of either skin");
        return false;
    }
    if (seen->made != 2) {
        TU::Fail("two renames that trade titles were both answered, and %d of them made", seen->made);
        return false;
    }
    return true;
}

// The mannequin wears `skin` and its figure picture is made, 320x400.
bool Figure(const std::string& skin) {
    // A picture of an earlier run goes, so that what is judged was made in this one.
    std::error_code ec;
    std::vector<fs::path> old;
    const std::wstring prefix = Wide(skin) + L".f";
    for (fs::directory_iterator it(ThumbsDir(), ec), end; !ec && it != end; it.increment(ec))
        if (it->path().filename().wstring().rfind(prefix, 0) == 0) old.push_back(it->path());
    for (const fs::path& p : old) fs::remove(p, ec);
    TU::OnGT([&] { ST::Request({skin}, ST::Framing::Figure); });
    bool worn = false;
    ST::State state = ST::State::Unknown;
    std::wstring path;
    std::string why;
    if (!TU::Poll("the figure picture", 240, [&] {
            ST::Tick(true);  // no screen at the main menu asks for pictures, so the drill runs the bake
            if (SP::WearOf(skin) == SP::Wear::Worn) worn = true;
            state = ST::StateOf(skin, ST::Framing::Figure);
            why = ST::WhyOf(skin, ST::Framing::Figure);
            path = ST::PathOf(skin, ST::Framing::Figure);
            return state == ST::State::Ready || state == ST::State::Failed;
        })) {
        TU::Invalid("the figure picture was never made nor refused");
        return false;
    }
    if (state == ST::State::Failed) {
        TU::Fail("the figure picture failed: %hs", why.c_str());
        return false;
    }
    const std::string png = Bytes(path);
    const auto side = [&png](size_t at) {
        uint32_t v = 0;
        for (size_t i = at; i < at + 4; ++i) v = (v << 8) | static_cast<uint8_t>(png[i]);
        return v;
    };
    if (!worn || png.size() < 24 || side(16) != 320 || side(20) != 400) {
        TU::Fail("the figure picture is not a 320x400 picture of the worn mannequin");
        return false;
    }
    return true;
}

bool Steps(const fs::path& model) {
    SI::Outcome first, again, renamed, same, removed;
    TU::StepIs("import");
    const int views = g_views.load();
    if (!Import(model, "mvdrill_one", first)) return false;
    if (g_views.load() == views) {
        TU::Fail("the library never said its list changed");
        return false;
    }
    TU::StepPassed();

    TU::StepIs("import-again");
    if (!Give("a second import", [&](SI::DoneFn done) { SI::Import({model, "mvdrill_one", false}, std::move(done)); }, again))
        return false;
    if (!Expect("a second import", again, SI::End::Held)) return false;
    if (FilesHolding(first.skin) != 1) {
        TU::Fail("the folder holds %d files of one import", FilesHolding(first.skin));
        return false;
    }
    TU::StepPassed();

    TU::StepIs("figure");
    if (!Wear(first.skin) || !Figure(first.skin)) return false;
    TU::StepPassed();

    TU::StepIs("rename-worn");
    if (!Give("a rename", [&](SI::DoneFn done) { SI::Rename(first.skin, "mvdrill_two", std::move(done)); }, renamed))
        return false;
    if (!Expect("a rename", renamed, SI::End::Made)) return false;
    std::string pick;
    TU::OnGT([&] { pick = LB::LocalSkinName(); });
    if (renamed.skin == first.skin || pick != renamed.skin || FilesHolding(renamed.skin) != 1 || FilesHolding(first.skin) != 0) {
        TU::Fail("after the rename of the worn skin: %d new and %d old file(s), the new name %hs worn", FilesHolding(renamed.skin),
                 FilesHolding(first.skin), pick == renamed.skin ? "is" : "is not");
        return false;
    }
    TU::StepPassed();

    TU::StepIs("rename-same");
    const fs::path kept = SkinsDir() / Wide(renamed.file);
    std::error_code ec;
    const fs::file_time_type written = fs::last_write_time(kept, ec);
    if (ec) {
        TU::Invalid("the renamed file's write time cannot be read");
        return false;
    }
    if (!Give("a rename to the same name",
               [&](SI::DoneFn done) { SI::Rename(renamed.skin, "mvdrill_two", std::move(done)); }, same))
        return false;
    if (!Expect("a rename to the same name", same, SI::End::Held)) return false;
    if (fs::last_write_time(kept, ec) != written || ec || FilesHolding(renamed.skin) != 1) {
        TU::Fail("the rename to the same name touched the file");
        return false;
    }
    TU::StepPassed();

    TU::StepIs("broken-file");
    const std::string leaf = "mvdrill_broken.mvskin", junk = "not a skin file";
    const fs::path broken = SkinsDir() / Wide(leaf);
    if (!Write(broken, junk.data(), junk.size())) {
        TU::Invalid("the broken file could not be written");
        return false;
    }
    if (!Walk()) return false;
    LIB::Entry entry;
    if (!Read(leaf, entry) || entry.state != LIB::State::Refused ||
        (entry.why == coop::skin_file::Refusal::None && entry.unread == LIB::Unread::No)) {
        TU::Fail("the broken file is not listed as refused with a reason");
        return false;
    }
    if (!Give("the removal of a refused file", [&](SI::DoneFn done) { SI::RemoveFile(leaf, std::move(done)); }, removed))
        return false;
    if (!Expect("the removal of a refused file", removed, SI::End::Made)) return false;
    if (fs::exists(broken, ec)) {
        TU::Fail("the refused file is still there");
        return false;
    }
    TU::StepPassed();

    TU::StepIs("swapped-file");
    SI::Outcome swapped;
    if (!Import(model, "mvdrill_swap", swapped)) return false;
    const fs::path target = SkinsDir() / Wide(swapped.file);
    const std::string other = "other bytes put there by hand";
    if (!Write(target, other.data(), other.size())) {
        TU::Invalid("the file could not be swapped");
        return false;
    }
    if (!Give("the removal of a swapped skin", [&](SI::DoneFn done) { SI::Remove(swapped.skin, std::move(done)); }, removed))
        return false;
    if (Bytes(target) != other) {
        TU::Fail("a file whose bytes had changed was removed");
        return false;
    }
    TU::StepPassed();

    TU::StepIs("delete-worn");
    if (!Give("the removal of the worn skin", [&](SI::DoneFn done) { SI::Remove(renamed.skin, std::move(done)); }, removed))
        return false;
    if (!Expect("the removal of the worn skin", removed, SI::End::Made)) return false;
    TU::OnGT([&] { pick = LB::LocalSkinName(); });
    if (pick != kBackup || FilesHolding(renamed.skin) != 0) {
        TU::Fail("after the removal of the worn skin: %d file(s) of it, the backup %hs picked", FilesHolding(renamed.skin),
                 pick == kBackup ? "is" : "is not");
        return false;
    }
    TU::StepPassed();

    TU::StepIs("worn-file-gone");
    SI::Outcome gone;
    if (!Import(model, "mvdrill_gone", gone) || !Wear(gone.skin)) return false;
    uint32_t said = 0, after = 0;
    TU::OnGT([&] { said = LB::SaidPickGone(); });
    if (!fs::remove(SkinsDir() / Wide(gone.file), ec)) {
        TU::Invalid("the worn file could not be removed by hand");
        return false;
    }
    for (int walk = 1; walk <= 2; ++walk) {
        if (!Walk()) return false;
        TU::OnGT([&] { after = LB::SaidPickGone(); });
        if (after != said + 1) {
            TU::Fail("after walk %d the line of a gone skin was said %u time(s), not once", walk, after - said);
            return false;
        }
    }
    TU::StepPassed();

    TU::StepIs("swap");
    SI::Outcome left, right;
    if (!Import(model, "mvdrill_left", left) || !Import(model, "mvdrill_right", right) || !Trade(left.skin, right.skin))
        return false;
    TU::StepPassed();
    return true;
}

// The formula model in two files, as a model with its pictures beside it, in a folder of this run's own.
bool WriteModel(fs::path& dir, fs::path& model) {
    std::error_code ec;
    dir = fs::temp_directory_path(ec) / (L"mv_skin_import_drill_" + std::to_wstring(::GetCurrentProcessId()));
    if (ec) return false;
    fs::create_directories(dir, ec);
    const coop::skin_convert::FormulaModel formula = coop::skin_convert::MakeFormulaModel(true);
    model = dir / L"mvdrill.mdl";
    return !ec && Write(model, formula.model.data(), formula.model.size()) &&
           Write(dir / L"mvdrillT.mdl", formula.textures.data(), formula.textures.size());
}

void Restore() {
    const std::string pick = g_pick.empty() || coop::skins::IsFileSkin(g_pick) ? coop::skins::kNativeSkinName : g_pick;
    TU::OnGT([&] {
        LB::RequestSkin(pick);
        if (!g_backup.empty()) LB::RequestBackupSkin(g_backup);
    });
    TakeOut();
}

}  // namespace

void StageAtBoot() {
    if (Arm() == "off") return;
    if (CF::ReadEnv("VOTVCOOP_CAN_EPOCH").empty()) {
        UE_LOGW("skin_import_drill: the row is ignored outside a process the test rig started");
        return;
    }
    g_pick = CF::ReadPlayerSkin();
    g_backup = CF::ReadBackupSkin(g_pick);
    TakeOut();
    CF::WriteIniValue(CR::rows::player_skin, coop::skins::kNativeSkinName);
    CF::SetValue(CR::rows::player_backup_skin, kBackup);
    LIB::Subscribe(&OnNews);
}

DWORD WINAPI Thread(LPVOID) {
    if (Arm() == "off" || CF::ReadEnv("VOTVCOOP_CAN_EPOCH").empty()) return 0;
    TU::Open(kTag, "skin_import");
    TU::StepIs("main-menu");
    fs::path dir, model;
    bool passed = false;
    if (!TU::Poll("the main menu world, ready", 180, [] {
            void* const menu = ue_wrap::ui_menu::GamemodeMenu();
            return WI::CurrentWorldKind() == WI::WorldKind::Other && ui::native_surface::ViewportReady() && menu &&
                   !ue_wrap::ui_menu::IsPauseInstance(menu);
        }))
        TU::Invalid("the main menu never stood");
    else if (!WriteModel(dir, model))
        TU::Invalid("the model could not be written to a temporary folder");
    else
        passed = Steps(model);
    Restore();  // however the run ended: the boot changed the pick and the backup
    if (passed) TU::PassAll();
    if (!dir.empty()) {
        std::error_code ec;
        for (const wchar_t* const name : {L"mvdrill.mdl", L"mvdrillT.mdl"}) fs::remove(dir / name, ec);
        fs::remove(dir, ec);
    }
    return 0;
}

}  // namespace coop::dev::skin_import_drill
