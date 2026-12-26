// coop/dev/own_skin_drill_peers.cpp -- the own skin drill's two-peer arms, wear and join (coop/dev/own_skin_drill.h): the
// host wears a file skin marked adult, so it is given out to nobody; the guest sees its backup through a fall and a hurt,
// is never sent the name, and refuses a record that names it.

#include "own_skin_drill_detail.h"
#include "drill_creature_stage.h"  // the peers stood ready, frames waited (src-local)
#include "drill_turns.h"           // the two-peer turns (src-local)

#include "harness/autotest/peer_signal.h"
#include "harness/session_runtime.h"

#include "coop/net/session.h"
#include "coop/player/file_skin_source.h"
#include "coop/player/local_body.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/player/skin_registry.h"
#include "coop/player/skin_shown.h"
#include "coop/server_skins/server_skins.h"
#include "coop/session/player_handshake.h"
#include "coop/session/player_prefs_wire.h"
#include "ue_wrap/actors/puppet.h"
#include "ue_wrap/actors/vitals.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/pak_mount.h"
#include "ue_wrap/core/paths.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine_hurt_flash.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/engine/engine_pawn.h"

#include <windows.h>  // GetCurrentProcessId

#include <cstdlib>
#include <filesystem>
#include <vector>

namespace coop::dev::own_skin_drill {
namespace {

namespace E   = ue_wrap::engine;
namespace LB  = coop::local_body;
namespace PL  = coop::players;
namespace PM  = ue_wrap::pak_mount;
namespace PS  = harness::autotest::peer_signal;
namespace PW  = coop::player_prefs_wire;
namespace R   = ue_wrap::reflection;
namespace ST  = coop::dev::drill_stage;
namespace TU  = coop::dev::drill_turns;
namespace V   = ue_wrap::vitals;

constexpr float kHit = 3.f;       // health taken a hit, over the stream's quantisation step
constexpr float kFloor = 30.f;    // the host is never hit below this

uint8_t BackupNumber() { return coop::skins::ShippedNumber(kBackup); }

bool OwnWears(const std::string& name, const char* when) {
    bool wears = false;
    std::string on;
    TU::OnGT([&] {
        wears = WearsFile(MyBody(), name);
        on = MeshOn(MyBody());
    });
    if (!wears) TU::Fail("the host's own body wears %hs, not the file skin, %hs", on.c_str(), when);
    return wears;
}

// Slot 0 of both meshes holds the picture the maker made of the file.
bool TexIsTheMakers(const std::string& name) {
    bool read = false;
    int held = 0, slots0 = 0;
    void* texture = nullptr;
    TU::OnGT([&] {
        texture = coop::file_skins::Ask(name).texture;
        std::vector<E::HurtSlot> slots;
        read = E::ReadHurtSlots(MyBody(), slots);
        for (const E::HurtSlot& s : slots)
            if (s.slot == 0) {
                ++slots0;
                if (texture && s.picture == texture) ++held;
            }
    });
    if (!read || !texture) {
        TU::Invalid("the body's materials could not be read");
        return false;
    }
    if (held < 2) {
        TU::Fail("slot 0 holds the maker's picture on %d of %d meshes", held, slots0);
        return false;
    }
    return true;
}

// Whether either of the body's meshes was rendered just now: 1 yes, 0 no, -1 unreadable. Game thread.
int Drawn(void* body) {
    void* comps[2] = {ue_wrap::puppet::GetMeshPlayerVisibleComponent(body),
                      ue_wrap::puppet::GetNativeBodyMeshComponent(body)};
    int any = -1;
    for (void* comp : comps) {
        void* const fn = comp ? R::FindDispatchFunctionCached(R::ClassOf(comp), L"WasRecentlyRendered") : nullptr;
        if (!fn) continue;
        ue_wrap::ParamFrame f(fn);
        f.Set<float>(L"Tolerance", 0.2f);
        if (!ue_wrap::Call(comp, f)) continue;
        if (f.Get<bool>(L"ReturnValue")) return 1;
        any = 0;
    }
    return any;
}

// The player looks down at the body, and the engine renders it.
bool BodyDrawn() {
    TU::OnGT([] {
        void* const controller = E::GetController(MyBody());
        if (controller) E::SetControlRotation(controller, {-75.f, 0.f, 0.f});
    });
    if (!TU::Poll("the body to be drawn", 30, [] { return Drawn(MyBody()) == 1; })) {
        TU::Invalid("the body was never drawn (is the window covered?)");
        return false;
    }
    return true;
}

// The pak the maker built is deleted and out of the mounted list.
bool PakGone(const std::string& name) {
    namespace fs = std::filesystem;
    std::error_code ec;
    const fs::path built = fs::path(ue_wrap::paths::ModDataDir()) / L"skins" / L"built" / std::to_wstring(::GetCurrentProcessId());
    int left = 0;
    for (fs::directory_iterator it(built, ec), end; !ec && it != end; it.increment(ec)) ++left;
    if (left) {
        TU::Fail("%d file(s) stay in the built folder: a pak was not deleted", left);
        return false;
    }
    bool read = false;
    int ours = 0;
    TU::OnGT([&] {
        std::vector<std::wstring> mounted;
        read = PM::Mounted(mounted);
        const std::wstring hex(name.begin() + 5, name.end());  // the pak is named by the id
        for (const std::wstring& pak : mounted)
            if (pak.find(hex) != std::wstring::npos) ++ours;
    });
    if (!read) {
        TU::Invalid("the mounted pak list could not be read");
        return false;
    }
    if (ours) {
        TU::Fail("the mounted list still names the pak built of the file");
        return false;
    }
    return true;
}

bool Ragdoll(bool down) {
    bool ran = !down;
    TU::OnGT([&] {
        if (down) ran = E::SetMainPlayerRagdollMode(MyBody(), true, false, false);
        else E::ForceMainPlayerGetUp(MyBody());
    });
    if (!ran || !TU::Poll(down ? "the host to fall" : "the host to get up", 60, [down] {
            bool ragdoll = false, dead = false;
            return E::ReadMainPlayerRagdollState(MyBody(), ragdoll, dead) && ragdoll == down;
        })) {
        TU::Invalid("the host's player did not %hs", down ? "fall" : "get up");
        return false;
    }
    if (!ST::Frames(30)) {
        TU::Invalid("no frames were presented");
        return false;
    }
    return true;
}

bool Fall(const std::string& name) {
    const std::string fallen = TU::Text("fallen %u", BackupNumber()), up = TU::Text("up %u", BackupNumber());
    TU::StepIs("fall");
    if (!Ragdoll(true) || !OwnWears(name, "fallen") || !TU::Asked(fallen, 90)) return false;
    if (!Ragdoll(false) || !OwnWears(name, "after getting up") || !TU::Asked(up, 90)) return false;
    TU::StepPassed();
    return true;
}

// The host loses health a hit at a time until the guest has seen its copy of the host flash red. Once that flash is over,
// the host's own body still holds the file's mesh and the maker's picture.
bool Hurt(const std::string& name) {
    TU::StepIs("hurt");
    const int n = TU::Send(TU::Text("flash %u", BackupNumber()));
    std::string answer;
    int tick = 0;
    const TU::Answer got = TU::Await(n, 120, answer, [] { return false; }, [&] {
        if (++tick % 10) return;
        TU::OnGT([] {
            float health = 0.f;
            if (V::Read(V::Field::Health, &health) && health > kFloor) V::Write(V::Field::Health, health - kHit);
        });
    });
    TU::OnGT([] { TU::Heal(); });
    if (got != TU::Answer::Ok || !TU::Asked(TU::Text("calm %u", BackupNumber()), 90) ||
        !OwnWears(name, "after the hits") || !TexIsTheMakers(name))
        return false;
    TU::StepPassed();
    return true;
}

// The guest makes the same file itself, then the host sends a record that names it.
bool Forged(const std::string& name) {
    TU::StepIs("forged");
    if (!TU::Asked("wear-file", 300)) return false;
    const coop::net::SkinRecord forged{BackupNumber(), 1, name};
    TU::OnGT([&] { coop::player_handshake::AnnounceLocalSkin(harness::session_runtime::Session(), forged); });
    if (!TU::Asked(TU::Text("forged %u", BackupNumber()), 200)) return false;
    TU::StepPassed();
    return true;
}

bool HostSteps(bool join) {
    std::string name;
    TU::StepIs("stage");
    if (!join && !PutAdult("real_sci.mvskin", "real_sci")) {
        TU::Invalid("own_skin_dir gave no real_sci.mvskin");
        return false;
    }
    if (!ST::GuestAlive() || !Listed("real_sci", name)) return false;
    if (join) {
        std::string pick;
        TU::OnGT([&] { pick = LB::LocalSkinName(); });
        if (pick != name) {
            TU::Invalid("the host did not start with the drill's file picked");
            return false;
        }
    } else {
        if (!TU::Asked("base", 60)) return false;
        TU::StepIs("pick");
        TU::OnGT([] { LB::RequestBackupSkin(kBackup); });
        if (!TU::Poll("the backup", 60, [] { return LB::LocalBackupSkinCopy() == kBackup; })) {
            TU::Invalid("the backup was not taken");
            return false;
        }
        TU::OnGT([&] { LB::RequestSkin(name); });
    }
    TU::StepIs("host-wears");
    if (!WaitWorn(name) || !TexIsTheMakers(name) || !BodyDrawn() || !PakGone(name) || !Shot("wear")) return false;
    TU::StepPassed();

    TU::StepIs("guest-sees");
    if (!TU::Asked(TU::Text("seen %u", BackupNumber()), 200)) return false;
    if (!ST::Frames(30)) {
        TU::Invalid("no frames were presented");
        return false;
    }
    uint32_t said = 0, adult = 0;
    TU::OnGT([&] {
        said = LB::SaidOnlyYou();
        adult = coop::server_skins::dev::SaidAdult();
    });
    if (adult != 1 || said != 0) {
        TU::Fail("'adult skins are not shared yet' was said %u times, not once, and 'Only you see this skin' %u times", adult,
                 said);
        return false;
    }
    TU::StepPassed();

    if (!Fall(name) || !Hurt(name)) return false;
    if (!join && !Forged(name)) return false;
    return TU::Asked("restore", 60);
}

// ---- the guest ----

uint32_t g_refused = 0;     // the judge's count the guest's checks start from
std::string g_guestFile;    // the file skin the guest made itself, for the forged record

void* HostPuppet() {
    coop::RemotePlayer* const rp = PL::Registry::Get().Puppet(0);
    return rp && rp->valid() ? rp->GetActor() : nullptr;
}

// The guest's copy of the host wears the backup. Its answer, "ok" when it does.
std::string SeesBackup() {
    bool stands = false, wears = false;
    std::string on;
    TU::OnGT([&] {
        void* const body = HostPuppet();
        stands = body != nullptr;
        wears = WearsShipped(body, kBackup);
        on = MeshOn(body);
    });
    if (!stands) return "INVALID the guest has no copy of the host";
    return wears ? "ok" : "FAIL the guest's copy of the host wears " + on + ", not the backup";
}

// The record the guest holds of the host.
coop::net::SkinRecord HostRecord() { return coop::skin_shown::Of(0).record; }

std::string Seen(uint8_t number) {
    const coop::net::SkinRecord want{number, coop::net::kSkinTagOwn, {}};
    bool refused = false;
    if (!TU::Poll("the host's record", 180, [&] {
            refused = PW::RefusedSkinRecords() > g_refused;
            return refused || HostRecord() == want;
        }))
        return "INVALID no record of the host's new skin arrived";
    if (!ST::Frames(30)) return "INVALID no frames were presented";
    TU::OnGT([&] { refused = PW::RefusedSkinRecords() > g_refused; });
    if (refused) return "FAIL the guest's judge refused a skin record of the host's";
    const std::string r = SeesBackup();
    if (r != "ok") return r;
    return LogNamesNoFile() ? "ok" : "FAIL the guest's log holds a skin file's name";
}

// The guest's copy of the host has fallen, or stood up again, and wears the backup.
std::string SeesFall(bool down) {
    if (!TU::Poll(down ? "the host's copy to fall" : "the host's copy to get up", 60, [down] {
            coop::RemotePlayer* const rp = PL::Registry::Get().Puppet(0);
            return rp && rp->valid() && rp->IsRagdollDisplayed() == down;
        }))
        return down ? "INVALID the guest's copy of the host never fell" : "INVALID the guest's copy of the host never got up";
    return SeesBackup();
}

// The guest's copy of the host has stopped flashing.
std::string Calm() {
    if (!TU::Poll("the host's copy to stop flashing", 60, [] {
            coop::RemotePlayer* const rp = PL::Registry::Get().Puppet(0);
            return rp && rp->valid() && !rp->IsHurtFlashing();
        }))
        return "INVALID the guest's copy of the host never stopped flashing";
    return SeesBackup();
}

std::string Flash() {
    bool flashing = false;
    if (!TU::Poll("the host's copy to flash", 100, [&] {
            coop::RemotePlayer* const rp = PL::Registry::Get().Puppet(0);
            flashing = rp && rp->valid() && rp->IsHurtFlashing();
            return flashing;
        }))
        return "INVALID the guest's copy of the host never flashed";
    return SeesBackup();
}

std::string WearFile() {
    // The host's very file, so the forged record names one the guest holds.
    if (!PutAdult("real_sci.mvskin", "real_sci")) return "INVALID the guest's own_skin_dir gave no real_sci.mvskin";
    g_guestFile = NameOf("real_sci");
    TU::OnGT([] { coop::file_skins::Refresh(); });
    if (!TU::Poll("the guest's skin folder", 180, [] { return AllRead(); })) return "INVALID the folder was never read";
    TU::OnGT([] { LB::RequestSkin(g_guestFile); });
    if (!TU::Poll("the guest to wear the file", 180, [] { return WearsFile(MyBody(), g_guestFile); }))
        return "INVALID the guest never wore the file itself";
    TU::OnGT([] { g_refused = PW::RefusedSkinRecords(); });
    return "ok";
}

std::string Forgery(uint8_t number) {
    const coop::net::SkinRecord honest{number, coop::net::kSkinTagOwn, {}};
    bool refused = false;
    if (!TU::Poll("the forged record", 120, [&] {
            refused = PW::RefusedSkinRecords() > g_refused;
            return refused || !(HostRecord() == honest);
        }))
        return "INVALID the forged record never arrived";
    if (refused) return SeesBackup();
    if (TU::Poll("the host's copy to take the forged record", 60, [] { return WearsFile(HostPuppet(), g_guestFile); }))
        return "FAIL the forged record dressed the guest's copy of the host in the file";
    return "INVALID the judge took the forged record but the copy never wore it";
}

std::string RunCommand(int, const std::string& command) {
    const size_t space = command.find(' ');
    const std::string verb = command.substr(0, space);
    const uint8_t number =
        space == std::string::npos ? 0 : static_cast<uint8_t>(std::strtoul(command.c_str() + space + 1, nullptr, 10));
    std::string answer = "INVALID unknown command";
    if (verb == "base") {
        TU::OnGT([] { g_refused = PW::RefusedSkinRecords(); });
        answer = "ok";
    }
    else if (verb == "seen") answer = Seen(number);
    else if (verb == "fallen") answer = SeesFall(true);
    else if (verb == "up") answer = SeesFall(false);
    else if (verb == "flash") answer = Flash();
    else if (verb == "calm") answer = Calm();
    else if (verb == "wear-file") answer = WearFile();
    else if (verb == "forged") answer = Forgery(number);
    else if (verb == "restore") answer = "ok";
    // The forged record is the last thing the guest's own file is needed for.
    if (verb == "restore" || verb == "forged" || answer.compare(0, 2, "ok") != 0) Restore();
    return answer;
}

}  // namespace

void RunWear(bool join) {
    const bool met = PS::Begin(kTag);
    const bool passed = met && ST::HostUp() && HostSteps(join);
    if (met && !passed) TU::Send("restore");  // a guest that still holds the drill's file lets it go
    Restore();
    if (passed) TU::PassAll();
}

void RunGuest() {
    TU::RunGuest(&ST::GuestReady, "", [] {}, &RunCommand);
}

}  // namespace coop::dev::own_skin_drill
