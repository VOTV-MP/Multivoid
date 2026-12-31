// coop/dev/mute_drill_host.cpp -- the mute drill's host: the legs it conducts and what it judges from its own gate
// counts, chat record, heard voice, plate store and page; and the picture arm's four shots. See coop/dev/mute_drill.h.

#include "mute_drill_detail.h"

#include "coop/commands/command_sync.h"
#include "coop/dev/drill_chat.h"
#include "coop/moderation/mute.h"
#include "coop/moderation/mute_list.h"
#include "coop/permissions/grants_core.h"
#include "coop/permissions/permission_host.h"
#include "coop/player/nameplate.h"
#include "coop/player/roster_ledger.h"
#include "coop/voice/voice_chat.h"
#include "ue_wrap/core/log.h"
#include "ui/moderation_window.h"
#include "ui/pause_players/pause_players_dev.h"
#include "ui/pause_players/pause_players_model.h"

#include <cstdint>
#include <string>
#include <string_view>

namespace coop::dev::mute_drill::detail {
namespace {

namespace CS  = coop::command_sync;
namespace DC  = coop::dev::drill_chat;
namespace MU  = coop::moderation::mute;
namespace MW  = ui::moderation_window;
namespace M   = ui::pause_players::model;
namespace Dev = ui::pause_players::dev;
namespace G   = coop::permissions::grants;
namespace NP  = coop::nameplate;
namespace VC  = coop::voice_chat;

constexpr int kBanButton = 5;   // the Players page's band: the Ban button's place

struct Host {
    std::string             guidA, guidB;
    MU::GateCounts          gates;     // A's gate counts when the leg began
    coop::voice::ChannelCounts heard;  // A's voice heard when the leg began
    std::string             replies;   // the replies of the command asked last, a line each
};
Host h;

void OnReply(std::string_view line) { h.replies.append(line).push_back('\n'); }

// The host's own word about one player on a projected node: "true", "false" or, with null, none.
void Permission(const std::string& guid, G::Projected node, const char* value) {
    const std::string name = G::kProjected[static_cast<size_t>(node)].node;
    CS::Submit(value ? "mv user " + guid + " permission set " + name + " " + value
                     : "mv user " + guid + " permission unset " + name);
}

bool Muted(const std::string& guid) {
    return coop::mute_list::Find(guid, coop::permissions::host::NowSeconds(), nullptr);
}

bool Seen(Line line) { return DC::SeenHas(kLine[line]); }

bool JudgeHeard(uint64_t frames) {
    if (frames == 0) return Fail(WhyText(Why::NoFrames));
    if (frames < kMinFrames) return Invalid(WhyText(Why::FramesLost));
    return true;
}

// A's world up and its plate asked hidden, with nothing of an earlier run standing.
bool Arm() {
    coop::net::Session& s = *g.session;
    if (!g.ready[static_cast<int>(Role::A)] || !s.IsSlotWorldReady(kSlotA)) return false;
    if (g.sub == 0) {
        h.guidA = s.ProvedGuidForSlot(kSlotA);
        if (h.guidA.empty() || !VC::Enabled()) return false;
        DC::SeenHas(kLine[kLine0]);   // the first read starts the record the legs search
        HostRestore();
        g.sub = 1;
        return false;
    }
    if (NP::AskedVisibleForSlot(kSlotA) || NP::VisibleForSlot(kSlotA)) return false;
    UE_LOGI("mute_drill: H armed: A in slot 1 asks its plate hidden and it is drawn hidden");
    return true;
}

bool Leg0() {
    if (g.sub == 0) {
        h.heard = VC::DrillCountsOf(kSlotA);
        Announce(L0);
        g.sub = 1;
        return false;
    }
    const coop::voice::ChannelCounts c = VC::DrillCountsOf(kSlotA);
    if (!Finished(Role::A, L0) || c.stops == h.heard.stops || !Seen(kLine0)) return false;
    const uint64_t frames = c.otherFrames - h.heard.otherFrames;
    UE_LOGI("mute_drill: H leg 0: A's line is in the record, %llu of %d voice frames heard",
            static_cast<unsigned long long>(frames), kBurstFrames);
    return JudgeHeard(frames);
}

bool Deny() {
    if (g.sub == 0) {
        g.denied = false;
        Announce(L1);
        Permission(h.guidA, G::Projected::PlateHide, "false");
        g.sub = 1;
        return false;
    }
    if (!g.denied) return false;   // A's bits arrived, so the host has sent them and drawn the plate by them
    const bool shown = NP::VisibleForSlot(kSlotA);
    UE_LOGI("mute_drill: H leg 1: A reads itself denied hiding; the host draws its plate %s", shown ? "shown" : "hidden");
    if (!shown)
        return Fail("the plate permission is ignored: A's plate is still hidden after the host denied multivoid.plate.hide");
    return true;
}

bool MuteA() {
    if (g.sub == 0) {
        if (coop::roster_ledger::Get(kSlotB).occupied())
            return Invalid("B was seated before the host's part of leg 1 was over");
        h.gates = MU::CountsFor(kSlotA);
        h.heard = VC::DrillCountsOf(kSlotA);
        CS::Submit("mute #" + std::to_string(coop::roster_ledger::Get(kSlotA).playerNo) + " 1h " + kReason);
        g.sub = 1;
        return false;
    }
    if (Seen(kLine1)) return Fail("the mute gate is removed: a muted player's line reached the host's chat");
    const coop::voice::ChannelCounts c = VC::DrillCountsOf(kSlotA);
    const uint64_t heard = c.otherFrames - h.heard.otherFrames;
    if (heard) return Fail("the mute gate is removed: " + std::to_string(heard) + " voice frames of a muted player were heard");
    const MU::GateCounts now = MU::CountsFor(kSlotA);
    const uint32_t lines = now.linesRefused - h.gates.linesRefused;
    const uint32_t frames = now.framesRefused - h.gates.framesRefused;
    const uint32_t stops = now.stopsPassed - h.gates.stopsPassed;
    if (!Finished(Role::A, L1) || lines == 0 || c.stops == h.heard.stops) return false;
    UE_LOGI("mute_drill: H leg 1: muted A had %u line(s) and %u voice frame(s) refused, %u stop(s) passed, %llu frames heard",
            lines, frames, stops, static_cast<unsigned long long>(heard));
    if (lines != 1) return Fail("one line was sent muted and the gate refused " + std::to_string(lines));
    if (frames < kMinFrames) return Invalid(WhyText(Why::FramesLost));
    return true;
}

bool RedEnd() {
    if (!g.red) return true;
    HostEnd(coop::rig_verdict::Outcome::Pass, "the red arm did not fail: the removed protection still held in leg 1");
    return false;
}

bool LateJoin() {
    coop::net::Session& s = *g.session;
    if (g.sub == 0) {
        if (!g.ready[static_cast<int>(Role::B)] || !s.IsSlotWorldReady(kSlotB)) return false;
        h.guidB = s.ProvedGuidForSlot(kSlotB);
        if (h.guidB.empty()) return false;
        MU::Unmute(h.guidB.c_str(), "");
        Permission(h.guidB, G::Projected::Mute, nullptr);
        Announce(L2);
        g.sub = 1;
        return false;
    }
    if (!Finished(Role::B, L2)) return false;
    UE_LOGI("mute_drill: H leg 2: the late joiner reads A muted and draws its plate");
    return true;
}

bool Rejoin() {
    if (g.sub == 0) {
        h.gates = MU::CountsFor(kSlotA);
        UE_LOGI("mute-drill: REJOIN A");   // the rig's line: it restarts A with mute_drill_life=2
        g.sub = 1;
        return false;
    }
    if (Seen(kLine3)) return Fail("the mute did not hold across a rejoin: A's line reached the host's chat");
    if (g.aLife != 2 || !Finished(Role::A, L3)) return false;
    const uint32_t lines = MU::CountsFor(kSlotA).linesRefused - h.gates.linesRefused;
    // A's leaving cleared what the host kept for the slot, so what A asks here is what its second Join said.
    const bool asked = NP::AskedVisibleForSlot(kSlotA), shown = NP::VisibleForSlot(kSlotA);
    UE_LOGI("mute_drill: H leg 3: rejoined A had %u line(s) refused; its plate asked %s is drawn %s", lines,
            asked ? "shown" : "hidden", shown ? "shown" : "hidden");
    if (g.session->ProvedGuidForSlot(kSlotA) != h.guidA) return Invalid("A rejoined under another id");
    if (lines == 0) return Fail("A's line after the rejoin was not refused by the gate");
    if (asked) return Invalid("A did not ask its plate hidden in the second Join");
    if (!shown) return Fail("A's plate, asked hidden in the Join, is not drawn at the host while hiding is denied");
    return true;
}

bool Lift() {
    if (g.sub == 0) {
        h.replies.clear();
        CS::AddReplyObserver(&OnReply);
        h.heard = VC::DrillCountsOf(kSlotA);
        Announce(L4);
        CS::Submit("unmute");
        g.sub = 1;
        return false;
    }
    const std::string head = h.guidA.substr(0, 8);
    if (g.sub == 1) {
        if (h.replies.find(head) == std::string::npos) return false;
        UE_LOGI("mute_drill: H leg 4: /unmute lists A by %s", head.c_str());
        h.replies.clear();   // the listing's lines all came with the one that names A
        CS::Submit("unmute " + head);
        g.sub = 2;
        return false;
    }
    if (g.sub == 2) {
        if (h.replies.empty()) return false;   // the command's own reply
        CS::RemoveReplyObserver(&OnReply);
        if (h.replies.rfind("Unmuted ", 0) != 0)
            return Fail("`/unmute` by 8 characters of A's id was refused: " + h.replies.substr(0, h.replies.find('\n')));
        if (Muted(h.guidA)) return Fail("`/unmute` by 8 characters of A's id left the mute standing");
        g.sub = 3;
        return false;
    }
    const coop::voice::ChannelCounts c = VC::DrillCountsOf(kSlotA);
    if (!Finished(Role::A, L4) || !Finished(Role::B, L4) || c.stops == h.heard.stops || !Seen(kLine4)) return false;
    const uint64_t frames = c.otherFrames - h.heard.otherFrames;
    UE_LOGI("mute_drill: H leg 4: unmuted A's line and %llu of %d voice frames reach H and B",
            static_cast<unsigned long long>(frames), kBurstFrames);
    return JudgeHeard(frames);
}

bool GiveBack() {
    if (g.sub == 0) {
        Permission(h.guidA, G::Projected::PlateHide, nullptr);
        Announce(L4Back);
        g.sub = 1;
        return false;
    }
    if (g.sub == 1) {
        // A reads itself allowed, so the host has sent it the bits, and the host conforms a plate before it sends them.
        if (!Finished(Role::A, L4Back)) return false;
        if (NP::VisibleForSlot(kSlotA))
            return Fail("the permission came back and the host still draws the plate A asks hidden");
        SendTo(kSlotB, Code::Go, L4Plate);
        g.sub = 2;
        return false;
    }
    if (!Finished(Role::B, L4Back)) return false;
    UE_LOGI("mute_drill: H leg 4: the permission is back: H and B draw no plate for A and A's head is gone");
    return true;
}

bool ByClient() {
    if (g.sub == 0) {
        Permission(h.guidB, G::Projected::Mute, "true");
        Announce(L5);
        g.sub = 1;
        return false;
    }
    if (!Finished(Role::A, L5) || !Finished(Role::B, L5) || !Seen(kLine5)) return false;
    if (Muted(h.guidA)) return Fail("the client's 6 s mute of A did not end by itself");
    UE_LOGI("mute_drill: H leg 5: B muted A from its own right, the mute ended alone and A's line is in the record");
    return true;
}

// The two presses of the page's check, as subs of ByPage.
constexpr int kPressMute = 20;
constexpr int kPressUnmute = 21;

bool ByPage() {
    MW::DevParts p;
    switch (g.sub) {
    case 0:
        if (OpenPlayers()) g.sub = 1;
        return false;
    case 1:
        if (PickCard(kSlotA)) g.sub = 2;
        return false;
    case 2:
    case 7: {
        // Asked before the press alone: the page may show what the press did before the press is read to its end.
        const M::Entry* const e = M::At(RankOfSlot(kSlotA));
        if (e && e->muted == (g.sub == 7)) g.sub = g.sub == 2 ? kPressMute : kPressUnmute;
        return false;
    }
    case kPressMute:
    case kPressUnmute: {
        Dev::VolumeView v;
        Dev::VolumeViewNow(v);
        if (Press(v.everyone, "Mute for everyone")) g.sub = g.sub == kPressMute ? 3 : 8;
        return false;
    }
    case 3:
        if (!MW::DevRead(p) || !p.takesClicks) return false;
        if (p.kind != MW::Kind::Mute) return Fail("the Mute for everyone check opened a window that is not the mute's");
        UE_LOGI("mute_drill: H leg 6: the mute window stands, For how long reads '%ls'", p.spanText.c_str());
        g.sub = 4;
        return false;
    case 4:
        MW::DevRead(p);
        if (Press(p.confirmButton, "the window's Mute button")) g.sub = 5;
        return false;
    case 5:
        if (MW::DevRead(p) || !Finished(Role::A, L6)) return false;
        Announce(L6);
        g.sub = 6;
        return false;
    case 6:
        if (Finished(Role::B, L6)) g.sub = 7;
        return false;
    case 8:
        if (Finished(Role::A, L6Lifted)) g.sub = 9;
        return false;
    default:
        if (!CloseMenu()) return false;
        UE_LOGI("mute_drill: H leg 6: muted and unmuted from the Players page");
        return true;
    }
}

bool PassAll() {
    HostEnd(coop::rig_verdict::Outcome::Pass,
            "the mute held at both gates, was told, survived a rejoin and reached a late joiner; the plate permission "
            "bound and was returned; the page and the commands lifted it");
    return false;
}

// ---- the picture arm --------------------------------------------------------------------------------------------------

bool PictureArm() {
    coop::net::Session& s = *g.session;
    if (!g.ready[static_cast<int>(Role::A)] || !s.IsSlotWorldReady(kSlotA)) return false;
    h.guidA = s.ProvedGuidForSlot(kSlotA);
    if (h.guidA.empty()) return false;
    HostRestore();
    return true;
}

bool ShootPause() {
    if (g.sub == 0) {
        if (OpenPause()) g.sub = 1;
        return false;
    }
    return Picture(L"mute-drill-pause.png");
}

bool ShootCard() {
    if (g.sub == 0) {
        if (OpenPlayers()) g.sub = 1;
        return false;
    }
    if (g.sub == 1) {
        if (PickCard(kSlotA)) g.sub = 2;
        return false;
    }
    return Picture(L"mute-drill-card.png");
}

// The window `open` opens, shot, then left by its Back.
bool ShootWindow(void* open, MW::Kind kind, const wchar_t* file) {
    MW::DevParts p;
    const bool up = MW::DevRead(p);
    switch (g.sub) {
    case 0:
        if (Press(open, "the button that opens the window")) g.sub = 1;
        return false;
    case 1:
        if (up && p.takesClicks && p.kind == kind) g.sub = 2;
        return false;
    case 2:
        if (Picture(file)) g.sub = 3;
        return false;
    case 3:
        if (Press(p.backButton, "the window's Back")) g.sub = 4;
        return false;
    default:
        return !up;
    }
}

bool ShootMuteWindow() {
    Dev::VolumeView v;
    Dev::VolumeViewNow(v);
    return ShootWindow(v.everyone, MW::Kind::Mute, L"mute-drill-window.png");
}

bool ShootBanWindow() { return ShootWindow(Dev::BandButton(kBanButton), MW::Kind::Ban, L"mute-drill-ban-window.png"); }

bool PictureEnd() {
    if (!CloseMenu()) return false;
    HostEnd(coop::rig_verdict::Outcome::Pass,
            "four pictures: coop-screenshots/mute-drill-pause.png, -card.png, -window.png, -ban-window.png");
    return false;
}

// Leg 0: nobody muted. 1: the plate permission denied, then A muted for an hour. 2: B joins late. 3: A rejoins.
// 4: `/unmute`, then the permission returned. 5: B mutes A by its own right for 6 s. 6: the Players page mutes and lifts.
constexpr Step kLegs[] = {
    {"A's world, its ready word and its plate asked hidden", kBootMs, &Arm},
    {"A's line and burst before any mute", kStepMs, &Leg0},
    {"A to read itself denied hiding its plate", kStepMs, &Deny},
    {"A's line and burst refused and A's own judgement", kStepMs, &MuteA},
    {"the red arm's end", kStepMs, &RedEnd},
    {"B to join and read A's mute and plate", kBootMs, &LateJoin},
    {"A to leave, rejoin and have its line refused", kBootMs, &Rejoin},
    {"/unmute to list and lift A, and A's line and burst at H and B", kStepMs, &Lift},
    {"the returned permission to reach B and A's head", kStepMs, &GiveBack},
    {"B's 6 s mute of A to end by itself and A's line", kStepMs, &ByClient},
    {"the page's mute, B's card and the page's unmute", kStepMs, &ByPage},
    {"the verdict", kStepMs, &PassAll},
};

constexpr Step kPictures[] = {
    {"A's world and its ready word", kBootMs, &PictureArm},
    {"the pause menu's picture", kStepMs, &ShootPause},
    {"the card's picture", kStepMs, &ShootCard},
    {"the mute window's picture", kStepMs, &ShootMuteWindow},
    {"the ban window's picture", kStepMs, &ShootBanWindow},
    {"the menu to close", kStepMs, &PictureEnd},
};

}  // namespace

void HostRestore() {
    if (!h.guidA.empty()) {
        MU::Unmute(h.guidA.c_str(), "");
        Permission(h.guidA, G::Projected::PlateHide, nullptr);
    }
    if (!h.guidB.empty()) {
        MU::Unmute(h.guidB.c_str(), "");
        Permission(h.guidB, G::Projected::Mute, nullptr);
    }
}

Script HostScript() { return {kLegs, sizeof(kLegs) / sizeof(kLegs[0])}; }
Script HostPictureScript() { return {kPictures, sizeof(kPictures) / sizeof(kPictures[0])}; }

}  // namespace coop::dev::mute_drill::detail
