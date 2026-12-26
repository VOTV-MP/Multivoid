// coop/dev/backup_skin_drill_judge.cpp -- see backup_skin_drill_detail.h. Every wait ends on an event; its bound only
// says INVALID.

#include "backup_skin_drill_detail.h"

#include "drill_creature_stage.h"  // Frames (src-local)
#include "drill_turns.h"           // the two-peer turns (src-local)
#include "mod_settings_drill_detail.h"  // the player's Escape and the game's resume (src-local)

#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/player/skin_label.h"
#include "coop/player/skin_registry.h"
#include "coop/player/skin_shown.h"
#include "coop/text/utf8_codec.h"
#include "harness/screenshot.h"
#include "ui/pause_menu_state.h"
#include "ui/pause_players/pause_players_dev.h"
#include "ui/pause_players/pause_players_model.h"
#include "ui/skin_thumbs.h"
#include "ue_wrap/actors/puppet.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"

#include <cwchar>

namespace coop::dev::backup_skin_drill {
namespace {

namespace R   = ue_wrap::reflection;
namespace Pup = ue_wrap::puppet;
namespace PL  = coop::players;
namespace TU  = coop::dev::drill_turns;
namespace ST  = coop::dev::drill_stage;
namespace PM  = coop::dev::mod_settings_drill::detail::pause;
namespace Dev = ui::pause_players::dev;
namespace M   = ui::pause_players::model;

std::wstring Wide(const std::string& ascii) { return std::wstring(ascii.begin(), ascii.end()); }

std::string Who(int slot) { return slot < 0 ? std::string("my own body") : TU::Text("slot %d's body", slot); }

// Game thread.
void* BodyOf(int slot) {
    if (slot < 0) return PL::Registry::Get().Local();
    coop::RemotePlayer* const rp = PL::Registry::Get().Puppet(static_cast<uint8_t>(slot));
    return rp && rp->valid() ? rp->GetActor() : nullptr;
}

// The path of the mesh on the body, "package.object"; empty when it cannot be read. Game thread.
std::wstring MeshPath(void* body) {
    void* const comp = body ? Pup::GetMeshPlayerVisibleComponent(body) : nullptr;
    void* const mesh = comp ? Pup::GetComponentSkeletalMeshAsset(comp) : nullptr;
    if (!mesh) return {};
    void* const package = R::OuterOf(mesh);
    return (package ? R::ToString(R::NameOf(package)) + L"." : std::wstring()) + R::ToString(R::NameOf(mesh));
}

// The path `skin`'s mesh has: a shipped skin's own, else the pak's, spelled here and not asked of the code under test.
std::wstring WantedPath(const std::string& skin) {
    if (const wchar_t* const shipped = coop::skins::BuiltinSkinPath(skin)) return shipped;
    return L"/Game/Mods/VOTVCoop/" + Wide(skin) + L".kerfurOmega_KelSkin";
}

// The card of `slot` with the page up: picked, read, and its picture held to the shown skin's.
std::string CardSays(int slot, const Card& want, const wchar_t* shot) {
    int rank = -1;
    if (!TU::Poll("the player's card on the page", 60, [&] {
            rank = M::RankOfSlot(slot);
            return Dev::PageShownNow() && rank >= 0 && Dev::CardButton(rank);
        }))
        return TU::Text("INVALID no card of slot %d stood on the page", slot);
    TU::OnGT([&] { Dev::PickCard(rank); });
    if (!ST::Frames(10)) return "INVALID no frames were presented with the card picked";
    std::wstring line;
    bool notHere = false;
    std::string shown;
    TU::OnGT([&] {
        line = Dev::SkinLine();
        notHere = Dev::NotHereShown();
        if (const M::Entry* e = M::At(rank)) shown = e->shown;
    });
    const std::wstring worn = coop::text::FromUtf8Lossy(coop::skin_label::Of(want.worn).c_str());   // the card names it for a player
    if (line != worn || notHere != want.notHere || shown != want.shown)
        return TU::Text("FAIL the card of slot %d says skin '%ls', the line that it is not here %d, shown '%s' -- not "
                        "'%ls', %d, '%s'", slot, line.c_str(), notHere ? 1 : 0, shown.c_str(), worn.c_str(),
                        want.notHere ? 1 : 0, want.shown.c_str());
    // The pictures are baked while the page is shown.
    constexpr auto kHead = ui::skin_thumbs::Framing::Head;
    if (!TU::Poll("the shown skin's picture", 120, [&] { return ui::skin_thumbs::TextureFor(want.shown, kHead) != nullptr; }))
        return TU::Text("INVALID no picture of '%s' was baked", want.shown.c_str());
    if (!ST::Frames(10)) return "INVALID no frames were presented with the picture baked";
    bool same = false;
    TU::OnGT([&] { same = Dev::CardPicture(rank) == ui::skin_thumbs::TextureFor(want.shown, kHead); });
    if (!same) return TU::Text("FAIL the card of slot %d does not show the picture of '%s'", slot, want.shown.c_str());
    UE_LOGI("%hs: the card of slot %d says '%ls', not here %d, with the picture of '%hs'", TU::Tag(), slot, line.c_str(),
            notHere ? 1 : 0, want.shown.c_str());
    if (shot) {
        bool taken = false;
        TU::OnGT([&] { taken = harness::screenshot::CaptureNamed(shot); });
        ST::Frames(10);
        UE_LOGI("%hs: shot coop-screenshots/%ls %hs", TU::Tag(), shot, taken ? "written" : "NOT written");
    }
    return {};
}

}  // namespace

coop::net::SkinRecord RecordOf(const std::string& pick, const char* backup) {
    if (const uint8_t number = coop::skins::ShippedNumber(pick)) return {number, 0, {}};
    return {coop::skins::ShippedNumber(backup), 1, pick};
}

std::string Arrives(int slot, const coop::net::SkinRecord& was, const coop::net::SkinRecord& want) {
    coop::net::SkinRecord have;
    if (!TU::Poll("a record to arrive", 120, [&] {
            have = coop::skin_shown::Of(slot).record;
            return !(have == was);
        }))
        return TU::Text("INVALID no new record of slot %d arrived", slot);
    if (!(have == want))
        return TU::Text("FAIL the record of slot %d is (%u, %u, '%s'), not (%u, %u, '%s')", slot,
                        static_cast<unsigned>(have.backup), static_cast<unsigned>(have.tag), have.value.c_str(),
                        static_cast<unsigned>(want.backup), static_cast<unsigned>(want.tag), want.value.c_str());
    return {};
}

std::string Wears(int slot, const std::string& skin) {
    if (!TU::Poll("the body to stand", 120, [&] { return BodyOf(slot) != nullptr; }))
        return TU::Text("INVALID %s never stood", Who(slot).c_str());
    if (!ST::Frames(30)) return "INVALID no frames were presented before a body was read";
    std::wstring have;
    TU::OnGT([&] { have = MeshPath(BodyOf(slot)); });
    if (have.empty()) return TU::Text("INVALID the mesh on %s could not be read", Who(slot).c_str());
    const std::wstring want = WantedPath(skin);
    if (::_wcsicmp(have.c_str(), want.c_str()) != 0)
        return TU::Text("FAIL %s wears %ls, not %ls", Who(slot).c_str(), have.c_str(), want.c_str());
    UE_LOGI("%hs: %hs wears %ls", TU::Tag(), Who(slot).c_str(), have.c_str());
    return {};
}

std::string PageSays(int slot, const Card& want, const wchar_t* shot) {
    unsigned enter0 = 0;
    bool sent = false;
    TU::OnGT([&] {
        if (slot < 0) slot = PL::Registry::Get().LocalPeerId();
        enter0 = Dev::Seen().enter;
        sent = PM::SendEscape();
    });
    if (!sent) return "INVALID the Escape event was not found on the local player";
    if (!TU::Poll("the pause menu with the Players button", 60, [&] {
            return ui::pause_menu_state::IsPauseMenuOpen() && Dev::Seen().enter != enter0 && Dev::PlayersButton();
        }))
        return "INVALID the pause menu did not open";
    TU::OnGT([] { Dev::OpenPage(); });
    std::string result = CardSays(slot, want, shot);
    TU::OnGT([] { PM::Resume(); });
    if (!TU::Poll("the pause menu to close", 60, [] { return !ui::pause_menu_state::IsPauseMenuOpen(); }) &&
        result.empty())
        result = "INVALID the pause menu did not close";
    return result;
}

}  // namespace coop::dev::backup_skin_drill
