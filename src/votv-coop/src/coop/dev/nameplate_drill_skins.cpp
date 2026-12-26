// coop/dev/nameplate_drill_skins.cpp -- see coop/dev/nameplate_drill_skins.h.

#include "coop/dev/nameplate_drill_skins.h"

#include "coop/comms/chat_feed.h"
#include "coop/comms/chat_sync.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/command_drill.h"
#include "coop/dev/director/director.h"
#include "nameplate_drill_detail.h"
#include "coop/net/session.h"
#include "coop/player/client_model.h"
#include "coop/player/plate_lift.h"
#include "coop/player/plate_style.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/player/roster_ledger.h"
#include "coop/player/skin_registry.h"
#include "ui/nameplate_compose.h"
#include "ui/nameplate_widget.h"

#include "ue_wrap/actors/puppet.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_bones.h"
#include "ue_wrap/engine/engine_component.h"
#include "ue_wrap/engine/engine_pawn.h"
#include "ue_wrap/engine/widget_pixels.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>
#include <vector>

namespace coop::dev::nameplate_drill_skins {
namespace {

namespace CF = coop::config;
namespace CR = coop::config_registry;
namespace PS = coop::plate_style;
namespace E  = ue_wrap::engine;
namespace U  = ue_wrap::umg;
namespace W  = ui::nameplate_widget;
namespace D  = coop::dev::nameplate_drill::detail;
namespace Pup = ue_wrap::puppet;
using ue_wrap::FRotator;
using ue_wrap::FVector;
using ue_wrap::FVector2D;

constexpr int kSlot = D::kSlot;                  // the client the host reads
// Dr. Kel first: the others are counted from his pair. Two kerfur bodies with meshes of their own, Krampus for its horns, then
// the four converted scientists.
constexpr const char* kSkins[] = {"dr_kel",      "kerfur_omega", "kerfur_krampus",     //
                                  "walter_v1sc", "sci_v1sc",     "rvi_scientist_v1sc", "luther_v1sc"};
constexpr float kSameTopCm = 0.05f;              // two mesh tops nearer than this are one
constexpr float kLiftSlackCm = 0.5f, kBoneSlackCm = 0.5f;
constexpr float kTallerCm = 1.f;                 // a lift this far over the base makes a skin a proof
constexpr float kBottomSlackPx = 1.f;
constexpr float kPosesDeg = 10.f;                // how far the head must turn for the two reads to be of two poses
constexpr float kFaceCos = 0.97f;                // the puppet looks and stands this straight at the host
constexpr float kAwayCos = -0.9f;                // and looks this far from it before it turns back
constexpr float kLevelSin = 0.2f, kDownSin = -0.5f, kDownPitch = -50.f;
constexpr float kViewUnderCm = 15.f, kViewOverCm = 15.f;   // the close view's reach under the head bone and over the plate's point
constexpr int kViewTicks = 30;                   // for the narrowed view to be drawn before stillness counts
constexpr int kStill = 10;
constexpr float kStillPx = 3.f;                  // an idle body breathes
constexpr uint64_t kBoundMs = 60000;             // no phase waits longer: past it the run is INVALID

enum class Ph { Start, Away, Face, Wear, Stand, Down, Back };

Ph g_ph = Ph::Start;
uint64_t g_phMs = 0;
int g_ticks = 0, g_still = 0;
size_t g_skin = 0;
FVector2D g_bodyAt{};
float g_kelAbove = 0.f, g_kelBone = 0.f;
FRotator g_kelHead{};
bool g_taller = false;
std::string g_skipped;
std::vector<float> g_tops;        // the distinct mesh tops measured
coop::net::SkinRecord g_record;   // the puppet's own, put back on every ending
bool g_saved = false;

uint64_t g_clientPollMs = 0;
bool g_done[4] = {};              // the client has turned for this cue

void Go(Ph ph, uint64_t now) {
    g_ph = ph;
    g_phMs = now;
    g_ticks = 0;
    g_still = 0;
}

coop::RemotePlayer* Guest() {
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(kSlot);
    return rp && rp->valid() && rp->GetActor() ? rp : nullptr;
}

void* Controller() {
    void* const local = coop::players::Registry::Get().Local();
    return local ? E::GetController(local) : nullptr;
}

Run Invalid(std::string& why, std::string text) {
    why = "skins: " + std::move(text);
    return Run::Invalid;
}

Run Bound(uint64_t now, const char* what, std::string& why) {
    if (now - g_phMs <= kBoundMs) return Run::Going;
    return Invalid(why, std::string(what) + " within " + std::to_string(kBoundMs / 1000) + " s at skin " + kSkins[g_skin]);
}

// The puppet's look: level and at the host, its body too (`down` false), or pitched at the floor (`down` true).
bool Looks(coop::RemotePlayer& rp, bool down) {
    const FVector aim = rp.GetSyncedAimDirection();
    if (down) return aim.Z < kDownSin;
    FVector head{};
    if (!rp.TryGetHeadAnchor(head) || std::fabs(aim.Z) > kLevelSin) return false;
    const FVector eye = E::GetCameraLocation(), fwd = E::GetActorForwardVector(rp.GetActor());
    const float tx = eye.X - head.X, ty = eye.Y - head.Y;
    const float to = std::hypot(tx, ty), a = std::hypot(aim.X, aim.Y), f = std::hypot(fwd.X, fwd.Y);
    return to > 1.f && a > 0.f && f > 0.f && (aim.X * tx + aim.Y * ty) / (a * to) > kFaceCos &&
           (fwd.X * tx + fwd.Y * ty) / (f * to) > kFaceCos;
}

// The puppet looks away from the host.
bool LooksAway(coop::RemotePlayer& rp) {
    FVector head{};
    if (!rp.TryGetHeadAnchor(head)) return false;
    const FVector aim = rp.GetSyncedAimDirection(), eye = E::GetCameraLocation();
    const float tx = eye.X - head.X, ty = eye.Y - head.Y;
    const float to = std::hypot(tx, ty), a = std::hypot(aim.X, aim.Y);
    return to > 1.f && a > 0.f && (aim.X * tx + aim.Y * ty) / (a * to) < kAwayCos;
}

struct Numbers {
    float top = 0.f, bone = 0.f, scale = 0.f;
};

// The drill's own reading of the mesh the puppet wears, for the formula it holds the plate to.
bool Read(coop::RemotePlayer& rp, void*& comp, Numbers& n) {
    comp = Pup::GetSkeletalMeshComponent(rp.GetActor());
    FVector scale{};
    if (!comp || !E::ReadMeshBoundsTop(Pup::GetComponentSkeletalMeshAsset(comp), n.top) || !E::ReadBoneRefHeight(comp, L"head", n.bone) ||
        !E::TryGetComponentWorldScale(comp, scale))
        return false;
    n.scale = scale.Z;
    return true;
}

// The skin on the puppet and in its roster row, which the converge puts back on.
bool PutOn(coop::RemotePlayer& rp, const std::string& skin) {
    coop::roster_ledger::SetRecord(kSlot, coop::skins::RecordOf(skin, {}));
    rp.ApplySkin(skin);
    return rp.AppliedSkin() == skin;
}

// Closes the host's view on the head and the plate over it: from 15 cm under the head bone to 15 cm over the plate's point.
bool Frame(coop::RemotePlayer& rp) {
    FVector anchor{}, plate{};
    FVector2D viewport{};
    void* const pc = Controller();
    if (!pc || !rp.TryGetHeadAnchor(anchor) || !rp.TryGetPlateAnchor(plate) || !E::GetViewportSize(viewport) || viewport.Y <= 0.f)
        return false;
    const float headZ = anchor.Z - coop::plate_lift::kBaseCm;
    const float span = plate.Z - headZ + kViewUnderCm + kViewOverCm;
    const FVector eye = E::GetCameraLocation();
    const FVector at{anchor.X, anchor.Y, headZ - kViewUnderCm + span * 0.5f};
    const float away = std::hypot(at.X - eye.X, at.Y - eye.Y, at.Z - eye.Z);
    if (away < 1.f) return false;
    const float fov = 2.f * std::atan(span * viewport.X / viewport.Y / (2.f * away)) * 57.29577951f;
    E::SetControlRotation(pc, coop::director::LookAt(eye, at));
    return E::SetLockedFov(pc, std::clamp(fov, 15.f, 90.f));
}

// The plate's body stands where it did a tick before, in a view that is already drawn.
bool Still(const W::Parts& parts) {
    FVector2D tl{}, size{};
    const bool read = parts.spec == PS::Preset(PS::PresetId::Minimal) && parts.shownTicks >= D::kPresentedTicks &&
                      U::PixelRect(parts.body, E::GetWorldContext(), tl, size) && size.X > 0.f;
    g_still = read && g_ticks > kViewTicks && std::fabs(tl.X - g_bodyAt.X) < kStillPx && std::fabs(tl.Y - g_bodyAt.Y) < kStillPx
                  ? g_still + 1
                  : 0;
    if (read) g_bodyAt = tl;
    return g_still >= kStill;
}

// One skin's picture and its two checks: the lift against the formula, and the plate's bottom against the mesh's top.
Run Judge(coop::RemotePlayer& rp, const W::Parts& parts, std::string& why) {
    const char* const skin = kSkins[g_skin];
    void* comp = nullptr;
    Numbers n;
    FVector anchor{}, plate{}, at{};
    FVector2D topScreen{}, tl{}, size{};
    if (!Read(rp, comp, n) || !rp.TryGetHeadAnchor(anchor) || !rp.TryGetPlateAnchor(plate) ||
        !E::TryGetComponentLocation(comp, at) || !U::PixelRect(parts.body, E::GetWorldContext(), tl, size) ||
        !E::ProjectWorldToScreen(Controller(), FVector{anchor.X, anchor.Y, at.Z + n.top * n.scale}, topScreen))
        return Invalid(why, std::string("the mesh or the plate of ") + skin + " could not be read");
    if (g_skin == 0) {
        g_kelAbove = n.top - n.bone;
        g_kelBone = n.bone;
        if (!E::GetBoneWorldRotationByName(comp, L"head", g_kelHead)) return Invalid(why, "Dr. Kel's head could not be read");
    }
    const float base = coop::plate_lift::kBaseCm;
    float want = base + (n.top - n.bone - g_kelAbove) * n.scale;
    want = std::clamp(want, base, coop::plate_lift::kMaxCm);
    const float got = plate.Z - anchor.Z + base, bottom = tl.Y + size.Y;
    D::ShootNamed(std::string("nameplate_hold_") + skin);
    char line[256];
    std::snprintf(line, sizeof(line),
                  "%s: top %.1f bone %.1f scale %.2f, lift %.1f cm, formula %.1f; plate bottom %.0f px, mesh top %.0f px", skin, n.top,
                  n.bone, n.scale, got, want, bottom, topScreen.Y);
    UE_LOGI("[NAMEPLATE-DRILL] skin %s", line);
    if (std::fabs(got - want) > kLiftSlackCm || bottom > topScreen.Y + kBottomSlackPx) {
        why = std::string("skins: the plate does not stand above the worn skin -- ") + line;
        return Run::Fail;
    }
    g_taller = g_taller || want > base + kTallerCm;
    if (std::none_of(g_tops.begin(), g_tops.end(), [&n](float top) { return std::fabs(top - n.top) < kSameTopCm; }))
        g_tops.push_back(n.top);
    return Run::Going;
}

// The next skin, or the leg's verdict after the last.
Run Next(uint64_t now, std::string& why) {
    if (++g_skin < std::size(kSkins)) {
        Go(Ph::Wear, now);
        return Run::Going;
    }
    if (!g_taller) return Invalid(why, "no skin stands taller than Dr. Kel over its head bone, so the leg proves nothing");
    why = "every skin's plate stood above its mesh at the formula's lift, over " + std::to_string(g_tops.size()) +
          " distinct mesh tops; the converted scientists carry Dr. Kel's bounds, so they are judged by their pictures" +
          (g_skipped.empty() ? "" : "; skipped:" + g_skipped);
    return Run::Pass;
}

Run Start(uint64_t now, std::string& why) {
    W::DevSetHead(nullptr);
    ui::nameplate_compose::DevNeverCollapse(false);
    if (CF::SetValue(CR::rows::ui_plate_preset, PS::PresetToken(PS::PresetId::Minimal)) == CF::SetResult::Refused)
        return Invalid(why, "the style row refused the Minimal style");
    g_record = coop::roster_ledger::Get(kSlot).record;
    g_saved = true;
    coop::chat_sync::QueueSend(std::string(kAwayCue));
    Go(Ph::Away, now);
    return Run::Going;
}

}  // namespace

Run SkinsTick(uint64_t now, std::string& why) {
    if (g_ph == Ph::Start) return Start(now, why);
    coop::RemotePlayer* const rp = Guest();
    if (!rp) return Invalid(why, "client 1's puppet is gone");
    ++g_ticks;
    switch (g_ph) {
    case Ph::Start: break;
    case Ph::Away:
        if (!LooksAway(*rp)) return Bound(now, "client 1 did not look away from the host", why);
        coop::chat_sync::QueueSend(std::string(kFaceCue));
        Go(Ph::Face, now);
        break;
    case Ph::Face:
        if (!Looks(*rp, false)) return Bound(now, "client 1 did not turn to the host", why);
        Go(Ph::Wear, now);
        break;
    case Ph::Wear:
        if (!coop::client_model::IsNativeSkin(kSkins[g_skin]) && !coop::client_model::CanWearSkin(kSkins[g_skin])) {
            g_skipped += std::string(" ") + kSkins[g_skin];
            UE_LOGW("[NAMEPLATE-DRILL] skin %s cannot be worn here -- skipped", kSkins[g_skin]);
            return Next(now, why);
        }
        if (!PutOn(*rp, kSkins[g_skin])) return Invalid(why, std::string(kSkins[g_skin]) + " did not go on the puppet");
        Go(Ph::Stand, now);
        break;
    case Ph::Stand: {
        if (g_ticks == 1 && !Frame(*rp)) return Invalid(why, std::string("the view could not be closed on ") + kSkins[g_skin]);
        W::Parts parts;
        if (!W::PartsOf(kSlot, parts) || !Still(parts)) return Bound(now, "the plate did not stand still", why);
        const Run judged = Judge(*rp, parts, why);
        if (judged != Run::Going) return judged;
        if (g_skin != 0) return Next(now, why);
        coop::chat_sync::QueueSend(std::string(kDownCue));
        Go(Ph::Down, now);
        break;
    }
    case Ph::Down: {
        void* comp = nullptr;
        Numbers n;
        FRotator head{};
        if (!Looks(*rp, true) || !Read(*rp, comp, n) || !E::GetBoneWorldRotationByName(comp, L"head", head) ||
            E::RotatorAngleDeg(head, g_kelHead) < kPosesDeg)
            return Bound(now, "Dr. Kel's head did not turn with client 1's look", why);
        UE_LOGI("[NAMEPLATE-DRILL] Dr. Kel's head bone in the reference pose: %.2f level, %.2f looking down, the head %.0f deg apart",
                g_kelBone, n.bone, E::RotatorAngleDeg(head, g_kelHead));
        if (std::fabs(n.bone - g_kelBone) > kBoneSlackCm) {
            why = "skins: one mesh read in two poses gave two heights of its head bone in the reference pose, " +
                  std::to_string(g_kelBone) + " and " + std::to_string(n.bone);
            return Run::Fail;
        }
        coop::chat_sync::QueueSend(std::string(kBackCue));
        Go(Ph::Back, now);
        break;
    }
    case Ph::Back:
        if (!Looks(*rp, false)) return Bound(now, "client 1 did not look level again", why);
        return Next(now, why);
    }
    return Run::Going;
}

void SkinsEnd() {
    if (!g_saved) return;
    g_saved = false;
    if (void* const pc = Controller()) E::SetLockedFov(pc, 0.f);
    coop::roster_ledger::SetRecord(kSlot, g_record);
    if (coop::RemotePlayer* const rp = Guest()) {
        const std::string own = coop::net::WornName(g_record, &coop::skins::BackupName, &coop::skins::HostSkinName);
        rp->ApplySkin(own.empty() ? std::string(coop::skins::kNativeSkinName) : own);
    }
}

void TickClient(coop::net::Session& session) {
    constexpr std::string_view kCues[] = {kAwayCue, kFaceCue, kDownCue, kBackCue};
    static_assert(std::size(kCues) == std::size(g_done));
    if (std::all_of(std::begin(g_done), std::end(g_done), [](bool done) { return done; })) return;
    const uint64_t now = ::GetTickCount64();
    if (now - g_clientPollMs < 100) return;
    g_clientPollMs = now;
    if (!coop::dev::command_drill::ClientReady(&session) ||
        static_cast<int>(coop::players::Registry::Get().LocalPeerId()) != kSlot)
        return;
    bool seen[std::size(kCues)] = {};
    const std::function<void(const coop::chat_feed::RowView&)> scan = [&](const coop::chat_feed::RowView& r) {
        for (size_t i = 0; i < std::size(kCues); ++i)
            if (r.line.starts_with(kCues[i])) seen[i] = true;
    };
    coop::chat_feed::ForEachRow(scan);
    for (size_t i = 0; i < std::size(kCues); ++i) {
        if (!seen[i] || g_done[i]) continue;
        coop::RemotePlayer* const host = coop::players::Registry::Get().Puppet(0);
        void* const pc = Controller();
        FVector head{};
        if (!pc || !host || !host->valid() || !host->TryGetHeadAnchor(head)) return;   // the next poll asks again
        FRotator look = coop::director::LookAt(E::GetCameraLocation(), head);
        look.Pitch = kCues[i] == kDownCue ? kDownPitch : 0.f;
        if (kCues[i] == kAwayCue) look.Yaw += 180.f;
        E::SetControlRotation(pc, look);
        g_done[i] = true;
        UE_LOGI("[NAMEPLATE-DRILL] client looks at yaw %.0f pitch %.0f", look.Yaw, look.Pitch);
    }
}

}  // namespace coop::dev::nameplate_drill_skins
