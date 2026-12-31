// coop/dev/skin_muffle_drill.cpp -- see coop/dev/skin_muffle_drill.h.

#include "coop/dev/skin_muffle_drill.h"

#include "atv_seat.h"  // co-located private header: the game's own seat verb

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_marker.h"
#include "coop/interactables/atv_sync.h"
#include "coop/net/session.h"
#include "coop/player/local_body.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"

#include "ue_wrap/actors/puppet.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/class_resolve.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/trace.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/devices/atv.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_component.h"
#include "ue_wrap/engine/engine_pawn.h"
#include "ue_wrap/engine/engine_skel_physics.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>

namespace coop::dev::skin_muffle_drill {
namespace {

namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace DM = coop::dev::drill_marker;
namespace CR = ue_wrap::class_resolve;
namespace RV = coop::rig_verdict;

constexpr const char* kTag = "skin-muffle";
constexpr const char* kSkin = "kerfur_omega";
constexpr const wchar_t* kAtv = L"ATV_C";
constexpr uint8_t kSlot = 1;
constexpr uint8_t kOcclusionChannel = 14;  // the ATV sounds' OcclusionTraceChannel (att_default)
constexpr uint8_t kQueries = 6;            // the trace queries a line is asked over: any of them finds a body
constexpr int kBlock = 2;                  // ECollisionResponse
constexpr uint64_t kDressMs = 60000;       // the skin on the body and the ATV there
constexpr uint64_t kAwaitMs = 180000;      // the host's seat
constexpr uint64_t kLookMs = 10000;        // the view turned to a look and standing
constexpr uint64_t kWordMs = 60000;        // slot 1's word, after the last look
constexpr float kTurnedDeg = 40.f;         // the looks' pitch must differ by at least this
constexpr float kMovedDeg = 1.f;           // the camera has left the view it had before a look was written
constexpr float kStillDeg = 0.5f;          // and stands, but for the shake of an ATV whose engine runs
constexpr DM::Tag kWordTag = DM::Tag::kSkinMuffle;
constexpr uint32_t kWord = 0x100;          // slot 1's word: this bit, then its two responses, each plus one, in a nibble

struct Look {
    const char* name;
    float pitch, yaw;
};
constexpr Look kLooks[] = {{"down", -80.f, 0.f}, {"ahead", 0.f, 0.f}, {"up", 60.f, 0.f}, {"side", 0.f, 90.f}, {"back", 0.f, 180.f}};
constexpr int kLookCount = static_cast<int>(sizeof(kLooks) / sizeof(kLooks[0]));

enum class Step : uint8_t { Await, Dress, Sit, Looks, Word, Over };
struct State {
    Step step = Step::Await;
    uint64_t since = 0;
    bool started = false;                // the marker door is open and its base taken
    uint32_t wordBase = 0;               // markers of the tag from earlier sessions of this process
    uint32_t word = 0;                   // slot 1's word on the host, 0 until it is in
    std::string ownSkin;                 // the player's own choice, empty while it is worn
    std::string ownBackup;               // and its backup skin, which a shipped pick writes over
    ue_wrap::CachedObjRef meshBefore;    // the mesh the host's body showed before the skin was asked for
    bool wore = false;                   // the host wore the skin already
    ue_wrap::CachedObjRef atv;
    coop::dev::atv_seat::SitTry sit;
    int look = 0, onLine = 0;
    bool turning = false;                // `before` holds the view the current look started from
    ue_wrap::FRotator before, last;      // the camera then, and on the tick before
    float pitchMin = 0.f, pitchMax = 0.f;
    const char* blockedAt = nullptr;     // the look at which the host's body blocked
};
State g;

void* ObjectOf(void* o, const wchar_t* name) {
    const int32_t off = o ? R::FindPropertyOffset(R::ClassOf(o), name) : -1;
    void* const v = off >= 0 ? *reinterpret_cast<void* const*>(static_cast<const char*>(o) + off) : nullptr;
    return v && R::IsLive(v) ? v : nullptr;
}

void* AnyAtv() {
    for (void* atv : R::FindObjectsByClass(kAtv))
        if (atv && R::IsLive(atv) && !R::NameStartsWith(R::NameOf(atv), L"Default__")) return atv;
    return nullptr;
}

// The mesh this body shows.
void* ShownMesh(void* me) { return ObjectOf(ue_wrap::puppet::GetMeshPlayerVisibleComponent(me), L"SkeletalMesh"); }

// The largest angle between two rotations on one axis, in degrees.
float Apart(const ue_wrap::FRotator& a, const ue_wrap::FRotator& b) {
    return (std::max)({std::fabs(ue_wrap::NormalizeAxis(a.Pitch - b.Pitch)), std::fabs(ue_wrap::NormalizeAxis(a.Yaw - b.Yaw)),
                       std::fabs(ue_wrap::NormalizeAxis(a.Roll - b.Roll))});
}

void Go(Step step, uint64_t now) {
    g.step = step;
    g.since = now;
}

// The player's own two choices put back, in this order: a shipped pick is written as the backup too.
void TakeOwnSkinBack() {
    if (g.ownSkin.empty()) return;
    coop::local_body::RequestSkin(g.ownSkin);
    if (!g.ownBackup.empty()) coop::local_body::RequestBackupSkin(g.ownBackup);
    g.ownSkin.clear();
}

// The host's one verdict, at every ending: it gets off and takes its own skin back first.
void Over(RV::Outcome outcome, const std::string& why) {
    if (void* const seat = coop::atv_sync::ActorSeatedBy(0)) ue_wrap::atv::Dismount(seat);
    TakeOwnSkinBack();
    RV::Say(kTag, outcome, "%s", why.c_str());
    g.step = Step::Over;
}

// What stands between the camera and the engine sound. The ATV is skipped, as the engine skips a sound's own actor. True
// when this player's body stands there and blocks the channel.
bool JudgeLook(void* me, void* atv, void* loop, const char* name) {
    const ue_wrap::FVector eye = E::GetCameraLocation(), at = E::GetComponentLocation(loop);
    const float pitch = E::GetCameraRotation().Pitch;
    g.pitchMin = g.look ? (std::min)(g.pitchMin, pitch) : pitch;
    g.pitchMax = g.look ? (std::max)(g.pitchMax, pitch) : pitch;
    bool mine = false, blocked = false;
    for (uint8_t q = 0; q < kQueries; ++q) {
        void* ignore[6] = {atv};
        int n = 1;
        ue_wrap::trace::Hit h;
        while (n < 6 && ue_wrap::trace::LineHitChannel(atv, eye, at, q, ignore, n, &h) && h.blocked && h.actor) {
            const int resp = h.component ? E::GetCollisionResponseToChannel(h.component, kOcclusionChannel) : -1;
            if (h.actor == me) mine = true;
            if (h.actor == me && resp == kBlock) blocked = true;
            UE_LOGI("[SKIN-MUFFLE]   query %u: '%ls' of '%ls'%s, occlusion response %d", q,
                    h.component ? R::ToString(R::NameOf(h.component)).c_str() : L"-", R::ToString(R::NameOf(h.actor)).c_str(),
                    h.actor == me ? " (this player)" : "", resp);
            ignore[n++] = h.actor;
            h = {};
        }
    }
    if (mine) ++g.onLine;
    UE_LOGI("[SKIN-MUFFLE] look '%s', camera pitch %.0f: this body on the line=%d, blocks sound=%d", name, pitch, mine ? 1 : 0,
            blocked ? 1 : 0);
    return blocked;
}

// One response out of slot 1's word: -1 when the component did not read.
int ResponseIn(uint32_t nibble) { return static_cast<int>(nibble & 0xF) - 1; }

std::string SlotsAnswer() {
    return "the host's body answers the channel " + std::to_string(ResponseIn(g.word >> 4)) + " and " +
           std::to_string(ResponseIn(g.word)) + " on slot 1";
}

// Slot 1's word, taken once, on the tick it is in; a word that decides the verdict says it here. A red run needs it to
// block, a green run fails on it.
void TakeWord(bool red) {
    if (g.word || DM::Count(kWordTag) == g.wordBase) return;
    g.word = DM::TokenAt(kWordTag, g.wordBase);
    const int a = ResponseIn(g.word >> 4), b = ResponseIn(g.word);
    const bool blocks = a == kBlock || b == kBlock;
    UE_LOGI("[SKIN-MUFFLE] slot 1's word is in: %s", SlotsAnswer().c_str());
    if (red && !blocks) Over(RV::Outcome::Invalid, "the red was not seen on the guest: " + SlotsAnswer());
    else if (!red && blocks) Over(RV::Outcome::Fail, SlotsAnswer());
    else if (!red && a < 0 && b < 0) Over(RV::Outcome::Invalid, "the host's body did not read on slot 1");
}

void HostTick(coop::net::Session& session, void* me, uint64_t now) {
    static const bool red = coop::config::ResolveFlag(::coop::config_registry::rows::skin_muffle_red);
    if (g.step == Step::Await) {
        if (!session.IsSlotWorldReady(kSlot)) return;
        void* const mesh = ShownMesh(me);
        if (!mesh) return;  // the game has not dressed this body yet
        g.meshBefore.Set(mesh);
        g.wore = coop::local_body::BodySkin() == kSkin;
        g.ownSkin = coop::local_body::LocalSkinName();
        g.ownBackup = coop::local_body::LocalBackupSkinCopy();
        coop::local_body::RequestSkin(kSkin);
        if (!AnyAtv()) {
            ue_wrap::FVector at{};
            const CR::Resolved rc = CR::ResolveClass(kAtv, CR::AnyFamily(), CR::Load::Immediate);
            const bool made = rc.cls && E::TryGetActorLocation(me, at) &&
                              E::SpawnActor(rc.cls, ue_wrap::FVector{at.X + 400.f, at.Y, at.Z});
            UE_LOGI("[SKIN-MUFFLE] the world held no ATV; one made=%d", made ? 1 : 0);
        }
        Go(Step::Dress, now);
        return;
    }
    TakeWord(red);
    if (g.step == Step::Over) return;
    if (g.step == Step::Word) {
        // TakeWord has ended every run its word alone decides: what is left is a green PASS, or a red seen on both.
        if (g.word && red)
            Over(RV::Outcome::Fail, std::string("both bodies block the channel: the host's own at look '") + g.blockedAt +
                                        "', and " + SlotsAnswer());
        else if (g.word)
            Over(RV::Outcome::Pass, "0 of " + std::to_string(kLookCount) + " looks muffled by this body, " +
                                        std::to_string(g.onLine) + " with it on the line; " + SlotsAnswer());
        else if (now - g.since > kWordMs)
            Over(RV::Outcome::Invalid,
                 red ? "the red was not seen on the guest: its word never came" : "slot 1's word never came");
        return;
    }
    if (!g.atv.Get()) g.atv.Set(AnyAtv());
    void* const atv = g.atv.Get();
    void* const loop = ObjectOf(atv, L"audio_car_drive_loop");
    if (g.step == Step::Dress) {
        // The choice alone does not say the mesh is on the body.
        void* const mesh = ShownMesh(me);
        const bool dressed = coop::local_body::BodySkin() == kSkin && mesh && (g.wore || mesh != g.meshBefore.Raw());
        if (loop && dressed) Go(Step::Sit, now);
        else if (now - g.since > kDressMs)
            Over(RV::Outcome::Invalid, loop ? "the kerfur skin was not put on" : "no ATV with an engine sound stands here");
        return;
    }
    if (!loop) {
        Over(RV::Outcome::Invalid, "the ATV went");
        return;
    }
    if (g.step == Step::Sit) {
        if (coop::dev::atv_seat::TrySit(me, atv, g.sit)) {
            if (coop::atv_sync::ActorSeatedBy(0) == atv) Go(Step::Looks, now);
            else Over(RV::Outcome::Invalid, "the seat was not taken");
        } else if (now - g.since > kAwaitMs) {
            Over(RV::Outcome::Invalid, "the seat was not taken in time");
        }
        return;
    }
    // The view turned as the seat turns it: the ATV's own camera arm, written each tick. A look is judged once the camera
    // has left the view it had before the first write and stands.
    const ue_wrap::FRotator cam = E::GetCameraRotation();
    const bool settled = g.turning && Apart(cam, g.before) > kMovedDeg && Apart(cam, g.last) <= kStillDeg;
    if (!g.turning) g.before = cam;
    g.turning = true;
    g.last = cam;
    E::SetComponentRelativeRotation(ObjectOf(atv, L"lagrot"), ue_wrap::FRotator{kLooks[g.look].pitch, kLooks[g.look].yaw, 0.f});
    if (!settled) {
        if (now - g.since > kLookMs)
            Over(RV::Outcome::Invalid, std::string("the view never turned and stood at look '") + kLooks[g.look].name + "'");
        return;
    }
    if (JudgeLook(me, atv, loop, kLooks[g.look].name)) {
        if (!red) {
            Over(RV::Outcome::Fail, std::string("this body blocks the channel at look '") + kLooks[g.look].name + "'");
            return;
        }
        g.blockedAt = kLooks[g.look].name;
        Go(Step::Word, now);
        return;
    }
    g.turning = false;
    g.since = now;
    if (++g.look < kLookCount) return;
    const std::string counts = "0 of " + std::to_string(kLookCount) + " looks muffled by this body, " + std::to_string(g.onLine) +
                               " with it on the line";
    if (g.pitchMax - g.pitchMin < kTurnedDeg) Over(RV::Outcome::Invalid, "the view did not turn; " + counts);
    else if (!g.onLine) Over(RV::Outcome::Invalid, "this body never stood on the line, so nothing was tested");
    else if (red) Over(RV::Outcome::Invalid, "the red was not seen on the host: " + counts);
    else Go(Step::Word, now);
}

// The host's body as this peer sees it, once the host is seated and its puppet wears the skin: a driver's body stands
// between a passenger and the engine too. Its two responses go to the host, which alone says the verdict.
void ClientTick(coop::net::Session& session) {
    if (!coop::atv_sync::ActorSeatedBy(0)) return;
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(0);
    if (!rp || rp->AppliedSkin() != kSkin) return;
    void* const body = rp->GetActor();
    void* const comps[2] = {body ? ue_wrap::puppet::GetMeshPlayerVisibleComponent(body) : nullptr,
                            body ? ue_wrap::puppet::GetNativeBodyMeshComponent(body) : nullptr};
    int resp[2] = {-1, -1};
    for (int i = 0; i < 2; ++i)
        if (comps[i]) resp[i] = E::GetCollisionResponseToChannel(comps[i], kOcclusionChannel);
    const uint32_t word = kWord | static_cast<uint32_t>(resp[0] + 1) << 4 | static_cast<uint32_t>(resp[1] + 1);
    const bool sent = DM::Send(session, kWordTag, word);
    UE_LOGI("[SKIN-MUFFLE] the host's body answers the channel %d and %d; word 0x%x sent=%d", resp[0], resp[1], word,
            sent ? 1 : 0);
    if (!sent) UE_LOGW("[SKIN-MUFFLE] the session refused the word -- the host's bound ends its wait");
    g.step = Step::Over;
}

}  // namespace

void Tick(coop::net::Session* session) {
    static const bool on = coop::config::ResolveFlag(::coop::config_registry::rows::skin_muffle_drill);
    if (!on || !session || g.step == Step::Over || !session->running()) return;
    if (!g.started) {
        DM::Enable();
        g.wordBase = DM::Count(kWordTag);
        g.started = true;
    }
    auto& reg = coop::players::Registry::Get();
    void* const me = reg.Local();
    if (!me) return;
    if (session->role() == coop::net::Role::Host) HostTick(*session, me, ::GetTickCount64());
    else if (reg.LocalPeerId() == kSlot && coop::net_pump::IsWorldSettled()) ClientTick(*session);
}

void OnDisconnect() {
    TakeOwnSkinBack();
    g = {};
}

}  // namespace coop::dev::skin_muffle_drill
