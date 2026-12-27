// coop/mod_data/data_place.cpp -- the live environment of places.h and its one object. See data_place.h.

#include "coop/mod_data/data_place.h"

#include "places.h"

#include "coop/atomic_file/private_acl.h"
#include "coop/mod_data/place_mark.h"
#include "coop/mod_data/place_record.h"
#include "coop/mod_data/place_rules.h"
#include "ue_wrap/core/paths.h"

#include <cwchar>

namespace coop::data_place {
namespace {

Env LiveEnv() {
    Env env;
    env.modDir = ue_wrap::paths::ModDataDir();
    env.at.file = coop::place_record::FilePath();
    env.at.mod = coop::place_rules::Canonical(env.modDir);
    env.at.pc = coop::place_record::PcBinding();
    env.around = coop::place_rules::Here();
    env.user = coop::private_acl::KeyFileAcl().userSid;
    return env;
}

// Lives as long as the process: it holds the mark of the folder in force.
Places& Live() {
    static Places places(LiveEnv());
    return places;
}

}  // namespace

const State& Now() {
    static const State& state = Live().Start();
    return state;
}

const std::wstring& PersonalDir() { return Now().personal; }

const std::wstring& DownloadedDir() { return Now().downloaded; }

std::wstring LeavingDownloaded() {
    Now();
    return Live().LeavingDownloaded();
}

void LeftDownloaded() {
    Now();
    Live().LeftDownloaded();
}

coop::place_move::Look LookAt(const std::wstring& folder) {
    Now();
    return Live().LookAt(folder);
}

Answer ChangePersonal(const std::wstring& to, coop::place_record::How how) {
    Now();
    return Live().ChangePersonal(to, how);
}

Answer ChangeDownloaded(const std::wstring& to) {
    Now();
    return Live().ChangeDownloaded(to);
}

Answer CancelChange(Group group) {
    Now();
    return Live().CancelChange(group);
}

Ordered Pending() {
    Now();
    return Live().Pending();
}

const std::wstring& ModFolder() { return Live().ModDir(); }

bool IsModFolder(const std::wstring& folder) {
    const std::wstring form = coop::place_rules::Canonical(folder);
    return !form.empty() && form == coop::place_rules::Canonical(ModFolder());
}

std::wstring BesideSaves() {
    const std::wstring& saves = Live().Around().saves;
    return saves.empty() ? std::wstring() : saves + L"\\multivoid";
}

coop::place_rules::Refusal TypedRefusal(const std::wstring& folder) {
    namespace pr = coop::place_rules;
    // Settled once a process, like the folder in force: asked at the first letter, not at every one.
    static const pr::Surroundings forms = pr::Forms(Live().Around());
    static const std::wstring present = pr::Canonical(PersonalDir());
    const pr::Refusal refusal = pr::CheckText(folder, forms);
    if (refusal != pr::Refusal::None) return refusal;
    const std::wstring form = pr::LowerForm(folder);
    if (form != present && (coop::place_move::InTreeForms(form, present) || coop::place_move::InTreeForms(present, form)))
        return pr::Refusal::InsideFiles;
    return pr::Refusal::None;
}

std::wstring FolderFor(const std::wstring& chosen, bool readMark) {
    std::wstring folder = chosen;
    for (wchar_t& c : folder)
        if (c == L'/') c = L'\\';
    while (folder.size() > 3 && folder.back() == L'\\') folder.pop_back();
    if (folder.empty() || coop::place_rules::LowerForm(folder) == coop::place_rules::LowerForm(ModFolder())) return folder;
    const size_t sep = folder.find_last_of(L'\\');
    if (sep != std::wstring::npos && ::_wcsicmp(folder.c_str() + sep + 1, L"multivoid") == 0) return folder;
    coop::place_mark::Mark mark;
    // A network path is refused later and never asked: a server that is away would hold the game.
    if (readMark && coop::place_rules::CheckForm(folder) == coop::place_rules::Refusal::None &&
        coop::place_mark::Peek(folder, mark) && mark.says != coop::place_mark::Says::Nothing) return folder;
    if (folder.back() != L'\\') folder += L'\\';
    return folder + L"multivoid";
}

coop::place_move::Listing FilesIn(const std::wstring& folder) {
    return coop::place_move::List(folder, coop::private_acl::KeyFileAcl().userSid, {});
}

}  // namespace coop::data_place
