// coop/dev/lightning_verdict_drill.cpp -- see coop/dev/lightning_verdict_drill.h.

#include "coop/dev/lightning_verdict_drill.h"

#include "drill_creature_stage.h"  // the players stood ready and guarded (src-local)
#include "drill_turns.h"           // the turns and the verdict (src-local)
#include "mod_settings_drill_detail.h"  // SendEscape (src-local)

#include "harness/autotest.h"  // IsClientRole
#include "harness/screenshot.h"

#include "coop/cheats/world_cheats.h"
#include "coop/commands/command_sync.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/director/director.h"  // LookAt
#include "coop/dev/drill_hand.h"
#include "coop/moderation/feather_watch.h"
#include "coop/moderation/lightning_list.h"
#include "coop/moderation/lightning_verdict.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/session/player_handshake.h"
#include "coop/session/teleport_client.h"
#include "coop/text/utf8_codec.h"
#include "ui/pause_players/pause_players_dev.h"

#include "ue_wrap/actors/vitals.h"
#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/trace.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/engine/engine_player_verbs.h"
#include "ue_wrap/engine/ui_menu.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/world/lightning_strike.h"
#include "ue_wrap/world/world_singleton.h"

#include <cmath>
#include <cwctype>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

namespace coop::dev::lightning_verdict_drill {
namespace {

namespace DS = coop::dev::drill_stage;
namespace E  = ue_wrap::engine;
namespace LL = coop::lightning_list;
namespace LV = coop::lightning_verdict;
namespace PS = harness::autotest::peer_signal;
namespace R  = ue_wrap::reflection;
namespace SG = ue_wrap::script_gate;
constexpr float kBodyRadius = 36.f, kBodyHalf = 92.f;   // the player's standing capsule
namespace TU = coop::dev::drill_turns;
using ue_wrap::FVector;

UE_FACT_FN(kRowStrikeBeginPlay, "dev.lightning_verdict_drill", L"lightningStrike_C", L"ReceiveBeginPlay", Declared);
constexpr int kWatchTag = 0x4C564452;  // 'LVDR'

constexpr FVector kInside{-535.f, 310.f, 6665.f};        // the bedroom's door
constexpr FVector kOutside{38400.f, 21500.f, 18500.f};   // over open ground by a transformer
constexpr FVector kLookOut{38400.f, 19000.f, 18500.f};   // the host's place, clear of the blast
constexpr float kDropCm = 4000.f;
constexpr float kAtCm = 1000.f;   // a strike this near the guest is one at them
constexpr int kGuest = 1;

// Game thread, all of these.
int g_struck = 0;     // the strikes at the guest in this world
int g_struckMe = 0;   // and at this machine's player
int g_told = 0;       // the lines that said what the lightning is for

void* Me() { return coop::players::Registry::Get().Local(); }

bool GuestAt(FVector& at) {
    if (harness::autotest::IsClientRole()) return Me() && E::TryGetActorLocation(Me(), at);
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(kGuest);
    return rp && rp->TryGetLocation(at);
}

void OnStrikePost(const SG::Call& c) {
    FVector at{}, guest{}, me{};
    if (!ue_wrap::lightning_strike::ReadLocation(c.object, at)) return;
    const auto beside = [&](const FVector& p) { return std::hypot(at.X - p.X, at.Y - p.Y, at.Z - p.Z) <= kAtCm; };
    if (GuestAt(guest) && beside(guest)) ++g_struck;
    if (Me() && E::TryGetActorLocation(Me(), me) && beside(me)) ++g_struckMe;
}

void OnReplyLine(std::string_view line) {
    if (line == coop::feather_watch::kWhy) ++g_told;
}

bool Watch() {
    bool on = false;
    TU::OnGT([&] {
        on = SG::WatchName(kRowStrikeBeginPlay, kWatchTag, nullptr, &OnStrikePost) && coop::command_sync::AddReplyObserver(&OnReplyLine);
    });
    return on;
}

int Struck() {
    int n = 0;
    TU::OnGT([&] { n = g_struck; });
    return n;
}

void WriteBool(void* obj, const wchar_t* name, bool to) {
    int32_t off = -1;
    uint8_t mask = 0;
    if (!obj || !R::FindBoolProperty(R::ClassOf(obj), name, off, mask)) return;
    uint8_t& byte = *(static_cast<uint8_t*>(obj) + off);
    byte = static_cast<uint8_t>(to ? byte | mask : byte & ~mask);
}

// A blast knocks a player down, and one who lies there is not moved by a teleport: they stand up where they lay.
void StayUp(bool on) {
    TU::OnGT([&] { WriteBool(Me(), L"canRagdoll", !on); });
}

bool OnTheirFeet() {
    return TU::Poll("this player on their feet", 30, [] {
        bool down = true, dead = false;
        return E::ReadMainPlayerRagdollState(Me(), down, dead) && !down;
    });
}

// By the game's own teleport, which a plain move of the body would be undone by; `over` a place outdoors, onto the ground there.
bool PutAt(FVector at, bool toGround) {
    StayUp(true);
    if (!OnTheirFeet()) return false;
    bool done = false;
    TU::OnGT([&] {
        if (toGround) {
            ue_wrap::trace::Hit ground;
            if (!ue_wrap::trace::CapsuleDrop(Me(), at, kBodyRadius, kBodyHalf, kDropCm, nullptr, 0, &ground) || !ground.blocked ||
                ground.startInside)
                return;
            at.Z -= ground.distance - 4.f;
        }
        coop::teleport_client::ApplyArgs to{};
        to.locX = at.X, to.locY = at.Y, to.locZ = at.Z;
        done = coop::teleport_client::ApplyLocally(to);
    });
    ::Sleep(500);
    TU::OnGT([&] {
        FVector now{};
        done = done && E::TryGetActorLocation(Me(), now) && std::hypot(now.X - at.X, now.Y - at.Y) < 300.f;
    });
    return done;
}

// The game's white flash, which would be all a picture shows.
void Flash(bool on) {
    TU::OnGT([&] { WriteBool(ue_wrap::world_singleton::Gamemode(), L"debugLight_noFlash", !on); });
}

void LookAt(const FVector& at) {
    TU::OnGT([&] {
        FVector eye{};
        void* const control = Me() ? E::GetController(Me()) : nullptr;
        if (control && E::ReadMainPlayerCameraLocation(Me(), eye)) E::SetControlRotation(control, coop::director::LookAt(eye, at));
    });
}

// The bolt stands for a third of a second. A rig whose window gives no pixels to a capture takes the screen itself, on the line said here.
void Picture(const wchar_t* file) {
    ::Sleep(70);
    bool saved = false;
    TU::OnGT([&] { saved = harness::screenshot::CaptureNamed(file); });
    UE_LOGI("lightning-verdict: picture %ls %s", file, saved ? "written" : "NOT written");
}

int Told() {
    int n = 0;
    TU::OnGT([&] { n = g_told; });
    return n;
}

// Lays out `n` nests here, one after another, by the game's own drop of what the hand holds. False when a hand took none.
bool LayNests(int n) {
    static int s_laid = 0;
    if (!OnTheirFeet()) return false;
    for (int i = 0; i < n; ++i) {
        const std::wstring key = (harness::autotest::IsClientRole() ? L"drillNestG" : L"drillNestH") + std::to_wstring(++s_laid);
        bool ok = false;
        TU::OnGT([&] {
            ok = Me() && ue_wrap::asset_load::LoadObjectByPath(L"/Game/objects/prop_birdnest.prop_birdnest_C") &&
                 coop::dev::drill_hand::TakeIntoHandNow(L"birdnest", L"prop_birdnest_C", nullptr, key.c_str());
        });
        ::Sleep(600);
        TU::OnGT([&] { ok = ok && E::InvokeMainPlayerSimulateDrop(Me(), false, false, true); });
        if (!ok) return false;
        ::Sleep(600);
    }
    ::Sleep(1500);   // the last one's way to the host
    return true;
}

float Health() {
    float now = -1.f;
    TU::OnGT([&] { ue_wrap::vitals::Read(ue_wrap::vitals::Field::Health, &now); });
    return now;
}

// ---- the guest ----

std::string Shoot() {
    StayUp(false);
    FVector at{};
    TU::OnGT([&] {
        TU::Heal();
        GuestAt(at);
    });
    LookAt({at.X + 300.f, at.Y, at.Z + 500.f});
    Flash(false);
    const float before = Health();
    const int had = Struck();
    for (int i = 0; i < 2000 && Struck() == had; ++i) ::Sleep(10);
    if (Struck() == had) return "FAIL the guest saw no strike at a press";
    Picture(L"lightning-guest.png");
    float now = before;
    for (int i = 0; i < 50 && now >= before; ++i) {
        ::Sleep(100);
        now = Health();
    }
    const int saw = Struck() - had;
    Flash(true);
    TU::OnGT([] { TU::Heal(); });
    if (saw != 1) return TU::Text("FAIL the guest saw %d strikes of one press", saw);
    if (now >= before) return TU::Text("FAIL the guest's health stayed at %.1f", before);
    return TU::Text("ok health %.1f to %.1f", before, now);
}

std::string GuestRun(int, const std::string& command) {
    if (command == "in") return PutAt(kInside, false) ? "ok" : "INVALID the guest was not put in the bedroom";
    if (command == "out") return PutAt(kOutside, true) ? "ok" : "INVALID the guest found no ground outside";
    if (command == "strikes") return "ok " + std::to_string(Struck());
    if (command == "shoot") return Shoot();
    if (command == "nests5" || command == "nests1" || command == "nests6")
        return LayNests(command.back() - '0') ? "ok " + std::to_string(Told()) : "INVALID the guest could not lay a nest out";
    const std::string staged = DS::GuestCommand(command);
    return staged.empty() ? "INVALID an unknown command" : staged;
}

// ---- the host ----

int Left() {
    int n = 0;
    TU::OnGT([&] { n = LV::OwedTo(kGuest); });
    return n;
}

bool Sky(bool open) {
    if (TU::Poll(open ? "the open sky over the guest" : "a roof over the guest", 40, [&] { return LV::dev::UnderOpenSky(kGuest) == open; }))
        return true;
    TU::Invalid("the host finds %s over the guest", open ? "something" : "nothing");
    return false;
}

std::string FileText() {
    std::ifstream in(std::filesystem::path(LL::FilePath()), std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

bool LinesRead() {
    const auto l = LL::Parse("\xEF\xBB\xBF# x 3\r\na b 3\r\n\r\nx 0\nY\ny 99\nz 2\nZ 4");
    return l.size() == 3 && l[0].nick == L"a b" && l[0].left == 3 && l[1].left == LL::kMost && l[2].left == 4 &&
           LL::Parse(LL::Serialize(l)).size() == 3;
}

bool StepFile() {
    TU::StepIs("file");
    if (!LinesRead()) return TU::Fail("the lines of a list do not read"), false;
    std::wstring nick;
    TU::OnGT([&] { nick = coop::player_handshake::NicknameForSlot(kGuest); });
    if (nick.empty()) return TU::Invalid("the guest has no name"), false;
    for (wchar_t& c : nick) c = static_cast<wchar_t>(std::towupper(c));
    {
        std::ofstream out(std::filesystem::path(LL::FilePath()), std::ios::binary | std::ios::trunc);
        out << coop::text::ToUtf8(nick) << "\r\n";
    }
    LL::Load();
    if (Left() != LL::kMost) return TU::Fail("a hand-written nick is owed %d strikes, not %d", Left(), LL::kMost), false;
    TU::StepPassed();
    return true;
}

bool StepRoof() {
    TU::StepIs("roof");
    if (!TU::Asked("guard", 30) || !TU::Asked("in", 30) || !Sky(false)) return false;
    ::Sleep(75'000);   // past the minute, which would be over by now outside
    if (Struck() || Left() != LL::kMost) return TU::Fail("%d strikes under a roof, %d left", Struck(), Left()), false;
    TU::StepPassed();
    return true;
}

bool StepOut() {
    TU::StepIs("out");
    if (!PutAt(kLookOut, true)) return TU::Invalid("the host found no ground outside"), false;
    if (!TU::Asked("out", 30) || !Sky(true)) return false;
    ::Sleep(30'000);
    if (!TU::Asked("in", 30) || !Sky(false)) return false;
    ::Sleep(5000);
    if (!TU::Asked("out", 30) || !Sky(true)) return false;
    const ULONGLONG out = ::GetTickCount64();
    if (!TU::Poll("the first strike", 90, [] { return g_struck > 0; })) return TU::Fail("no strike in 90 s under the open sky"), false;
    const double waited = static_cast<double>(::GetTickCount64() - out) / 1000.0;
    if (waited < 55.0) return TU::Fail("the first strike came %.0f s after they went out again", waited), false;
    if (!TU::Poll("four strikes", 20, [] { return g_struck >= 4; }))
        return TU::Fail("%d strikes in 20 s after the first", Struck()), false;
    if (!TU::Asked("in", 30) || !Sky(false)) return false;
    ::Sleep(3000);
    const int had = Struck();
    if (Left() != LL::kMost - had) return TU::Fail("after %d strikes %d are left", had, Left()), false;
    LL::Load();
    if (Left() != LL::kMost - had) return TU::Fail("the file owes %d after %d strikes", Left(), had), false;
    ::Sleep(8000);
    if (Struck() != had) return TU::Fail("%d strikes under the roof they went back to", Struck() - had), false;
    UE_LOGI("lightning-verdict: the first strike after %.0f s, %d strikes, then a roof, %d left in the file", waited, had, Left());
    TU::StepPassed();
    return true;
}

bool StepRest() {
    TU::StepIs("rest");
    if (!TU::Asked("out", 30) || !Sky(true)) return false;
    if (!TU::Poll("the last strike", 40, [] { return LV::OwedTo(kGuest) == 0; }))   // with no second minute
        return TU::Fail("%d are still left", Left()), false;
    ::Sleep(8000);
    std::string saw;
    if (TU::Ask("strikes", 30, saw) != TU::Answer::Ok) return false;
    if (Struck() != LL::kMost || saw != std::to_string(LL::kMost))
        return TU::Fail("%d strikes in the host's world and %s in the guest's, not %d", Struck(), saw.c_str(), LL::kMost), false;
    if (!LL::Parse(FileText()).empty()) return TU::Fail("the file still names somebody"), false;
    TU::StepPassed();
    return true;
}

bool StepPress() {
    TU::StepIs("press");
    if (!TU::Asked("unguard", 30)) return false;
    ::Sleep(5000);   // the last blast's fling is over
    FVector at{};
    TU::OnGT([&] { GuestAt(at); });
    LookAt(at);
    Flash(false);
    const int shoot = TU::Send("shoot");
    ::Sleep(2500);
    const int had = Struck();
    LV::Answer answer{};
    TU::OnGT([&] { answer = LV::StrikeNow(kGuest); });
    if (answer != LV::Answer::Struck) return TU::Fail("a press made no strike (answer %d)", static_cast<int>(answer)), false;
    Picture(L"lightning-host.png");
    std::string text;
    const TU::Answer said = TU::Await(shoot, 60, text, [] { return false; }, [] {});
    Flash(true);
    if (said != TU::Answer::Ok) return false;
    if (Struck() != had + 1) return TU::Fail("a press made %d strikes", Struck() - had), false;
    UE_LOGI("lightning-verdict: the guest: %s", text.c_str());
    TU::StepPassed();
    return true;
}

int OwedMe() {
    int n = 0;
    TU::OnGT([&] { n = LV::OwedTo(0); });
    return n;
}

void Rule(bool on) {
    TU::OnGT([&] {
        if (on) coop::config::ResetValue(::coop::config_registry::rows::world_feather_lightning);
        else coop::config::SetValue(::coop::config_registry::rows::world_feather_lightning, "0");
    });
}

bool StepFeathers() {
    TU::StepIs("feathers");
    std::string told;
    if (TU::Ask("nests5", 60, told) != TU::Answer::Ok) return false;
    if (Left() || told != "0") return TU::Fail("five nests: %d owed, the guest was told %s time(s)", Left(), told.c_str()), false;
    if (TU::Ask("nests1", 30, told) != TU::Answer::Ok) return false;
    if (Left() != LL::kMost || told != "1")
        return TU::Fail("the sixth nest: %d owed, the guest was told %s time(s)", Left(), told.c_str()), false;
    TU::OnGT([] { LV::Owe(kGuest, 0); });
    Rule(false);
    const TU::Answer off = TU::Ask("nests6", 60, told);
    const int owedOff = Left();
    Rule(true);
    if (off != TU::Answer::Ok) return false;
    if (owedOff || told != "1") return TU::Fail("with the rule off six nests owe %d", owedOff), false;
    TU::StepPassed();
    return true;
}

// The host is a player like the others: owed by the same count, sheltered by a roof, struck after a minute outside.
bool StepHost() {
    TU::StepIs("host");
    if (!LayNests(5)) return TU::Invalid("the host could not lay a nest out"), false;
    if (OwedMe()) return TU::Fail("the host's five nests owe %d", OwedMe()), false;
    if (!LayNests(1)) return TU::Invalid("the host could not lay a nest out"), false;
    if (OwedMe() != LL::kMost || Told() != 1) return TU::Fail("the host's sixth nest owes %d, told %d time(s)", OwedMe(), Told()), false;
    bool open = false;
    TU::OnGT([&] { open = LV::dev::UnderOpenSky(0); });
    if (!open) return TU::Fail("no open sky is found over the host, who stands outside"), false;
    const ULONGLONG from = ::GetTickCount64();
    if (!TU::Poll("a strike at the host", 80, [] { return g_struckMe > 0; })) return TU::Fail("the host is not struck"), false;
    const double waited = static_cast<double>(::GetTickCount64() - from) / 1000.0;
    if (!PutAt(kInside, false)) return TU::Invalid("the host was not put in the bedroom"), false;
    ::Sleep(3000);
    int struck = 0;
    TU::OnGT([&] {
        struck = g_struckMe;
        open = LV::dev::UnderOpenSky(0);
    });
    const int left = OwedMe();
    TU::OnGT([] { LV::Owe(0, 0); });
    if (open || waited < 50.0 || left != LL::kMost - struck)
        return TU::Fail("the host: first strike after %.0f s, %d struck, %d left, %s indoors", waited, struck, left,
                        open ? "open sky" : "a roof"), false;
    UE_LOGI("lightning-verdict: the host is struck %.0f s after the sixth nest", waited);
    TU::StepPassed();
    return true;
}

// The host's page, the guest picked: the second button owes ten and calls them off, and its label says which. The picture is with
// cheats on, when every row of buttons stands.
bool StepPage() {
    namespace Page = ui::pause_players::dev;
    constexpr int kBolt = 7, kBoltOwed = 8;
    TU::StepIs("page");
    bool sent = false;
    TU::OnGT([&] { sent = coop::dev::mod_settings_drill::detail::pause::SendEscape(); });
    if (!sent || !TU::Poll("the pause menu", 20, [] { return ue_wrap::ui_menu::PauseMenuUp() && Page::PlayersButton(); }))
        return TU::Invalid("the pause menu did not open"), false;
    TU::OnGT([] { Page::OpenPage(); });
    ::Sleep(500);
    TU::OnGT([] { Page::PickCard(1); });
    if (!TU::Poll("the lightning buttons", 10, [] { return Page::BandShown(kBolt) && Page::BandShown(kBoltOwed); }))
        return TU::Fail("the picked guest's row offers no lightning"), false;
    const auto press = [](std::wstring& label) {
        TU::OnGT([&] {
            Page::PressBand(kBoltOwed);
            label = Page::BandLabel(kBoltOwed);
        });
        return Left();
    };
    std::wstring built, owed, off;
    TU::OnGT([&] { built = Page::BandLabel(kBoltOwed); });
    const int first = press(owed), second = press(off);
    if (first != LL::kMost || second != 0 || owed == built || owed.find(L"10") == std::wstring::npos || off != built)
        return TU::Fail("a press owed %d and the next left %d; the label read '%ls', '%ls', '%ls'", first, second, built.c_str(),
                        owed.c_str(), off.c_str()), false;
    bool cheats = false;
    TU::OnGT([&] {
        cheats = coop::cheats::world_cheats::On();
        if (!cheats) coop::command_sync::Submit("set net.cheats yes");
        Page::PressBand(kBoltOwed);
    });
    ::Sleep(1500);
    Picture(L"lightning-page.png");
    ::Sleep(1500);
    TU::OnGT([&] {
        Page::PressBand(kBoltOwed);
        if (!cheats) coop::command_sync::Submit("set net.cheats no");
    });
    ::Sleep(500);
    TU::StepPassed();
    return true;
}

void Lead() {
    if (!PS::Begin(TU::Tag()) || !DS::HostUp() || !DS::GuestAlive()) return;
    if (!Watch()) return TU::Invalid("the host's strikes cannot be watched");
    TU::OnGT([] { DS::GuardSelf(true); });
    if (StepFile() && StepRoof() && StepOut() && StepRest() && StepPress() && StepFeathers() && StepHost() && StepPage()) TU::PassAll();
    TU::OnGT([] { DS::GuardSelf(false); });
    StayUp(false);
}

}  // namespace

DWORD WINAPI Thread(LPVOID) {
    TU::Open("lightning-verdict", "lightv");
    if (!harness::autotest::IsClientRole()) Lead();
    else if (Watch()) TU::RunGuest(&DS::GuestReady, "", [] {}, &GuestRun);
    else UE_LOGE("lightning-verdict: the guest's strikes cannot be watched -- it does not answer");
    return 0;
}

}  // namespace coop::dev::lightning_verdict_drill
