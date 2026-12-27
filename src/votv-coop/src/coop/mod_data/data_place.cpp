// coop/mod_data/data_place.cpp -- the live environment of places.h and its one object. See data_place.h.

#include "coop/mod_data/data_place.h"

#include "places.h"

#include "coop/atomic_file/private_acl.h"
#include "coop/mod_data/place_record.h"
#include "coop/mod_data/place_rules.h"
#include "ue_wrap/core/paths.h"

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

}  // namespace coop::data_place
