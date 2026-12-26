// coop/skin_file/skin_source.cpp -- see coop/skin_file/skin_source.h.

#include "coop/skin_file/skin_source.h"

#include "coop/player/file_skin_source.h"
#include "coop/player/local_body.h"
#include "coop/player/skin_registry.h"
#include "coop/skin_file/skin_library.h"
#include "coop/skin_file/skin_maker.h"
#include "coop/skin_file/skin_worker.h"

namespace coop::skin_file {
namespace {

std::string Title(const std::string& name) { return library::TitleOf(name); }
bool Held(const std::string& name) {
    library::State state{};
    return library::Find(name, state) && state == library::State::Ready;
}
coop::file_skins::Answer Ask(const std::string& name) { return maker::Ask(name); }
void Refresh() {
    maker::ForgetFailures();  // a failed skin is tried again after the folder is read
    library::Refresh(coop::local_body::LocalSkinName());
}
void Stop() { worker::Stop(); }

// The body's pick against the walk that just ended: a skin file the folder holds no good file of is gone. A walk asked
// for another pick may not have read this one's file past the cap, so it says nothing.
void OnNews(library::News news) {
    if (news != library::News::WalkEnd) return;
    const std::string& pick = coop::local_body::LocalSkinName();
    if (!coop::skins::IsFileSkin(pick) || library::WalkedFor() != pick) return;
    library::State state{};
    if (!library::Find(pick, state) || state == library::State::Refused) coop::local_body::SayPickGone();
}

}  // namespace

void InstallSkinSource() {
    coop::file_skins::Install({&Title, &Held, &Ask, &Refresh, &Stop});
    library::Subscribe(&OnNews);
}

}  // namespace coop::skin_file
