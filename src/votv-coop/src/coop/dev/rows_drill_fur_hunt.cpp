// coop/dev/rows_drill_fur_hunt.cpp -- the murder kerfur's hunt steps of the creature rows' drill, the host's half: a
// grave the host stands is dug out by its own verb and bears the kerfur, and the host judges whom it hunts and hurts
// and what the guest's copy wears, from its own reading of each attack. `furalone` is the host with no guest. See
// coop/dev/rows_drill.h.

#include "rows_drill_fur_internal.h"  // what the murder kerfur's steps share (src-local)

#include "drill_creature_stage.h"  // the stage of the creature drills (src-local)

#include "coop/creatures/murderfur_hunt.h"
#include "coop/element/registry.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"
#include "coop/player/hit_intent.h"
#include "coop/player/player_damage.h"

#include "harness/session_runtime.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"

#include <windows.h>

#include <cmath>
#include <cstring>

namespace coop::dev::rows_drill::detail {
namespace {

namespace ST = coop::dev::drill_stage;
namespace MH = coop::murderfur_hunt;
namespace E  = ue_wrap::engine;
namespace R  = ue_wrap::reflection;
using fur::Attack;

constexpr float kPastSightCm = 5000.f;  // the sight of stage 0
constexpr float kApartCm = 5500.f;      // the host this far from the guest before the grave stands
constexpr float kOnGuestCm = 1000.f;    // an attack on the guest is this near them
constexpr uint32_t kLooks = 15;         // the looks within which the guest is attacked
constexpr float kSpikeTop = 5.f;        // the spike has run past this in an attack that shows it
constexpr float kSetBackCm = 500.f;     // outside its reach of 200, well inside its sight
constexpr float kOnHostCm = 400.f;      // an attack in the host's reach is this near them
constexpr float kAimDeg = 6.f;          // the copy's aim is within this of the host's
constexpr float kSwungHealth = 690.f;   // one axe blow of 100 takes it under the 666 of stage 1
constexpr float kLastHealth = 300.f;    // under the 333 of stage 2

struct Copy {
    uint32_t applied = 0, count = 0;  // the host's hits applied since the guest began to watch, and its kerfurs
    int events = -1, stage = -1, light = 0;
    std::string mesh;
    fur::Spike spike;  // over the window asked
};

bool ReadCopy(uint64_t from, uint64_t to, Copy& out) {
    std::string text;
    if (!fur::Ask(TU::Text("fur at %llu %llu", static_cast<unsigned long long>(from),
                           static_cast<unsigned long long>(to)),
                  90, text))
        return false;
    std::istringstream in(text);
    if (in >> out.applied >> out.count >> out.events >> out.stage >> out.mesh >> out.light >> out.spike.top >>
        out.spike.yaw >> out.spike.pitch)
        return true;
    TU::Invalid("the guest's reading did not parse: %hs", text.c_str());
    return false;
}

// The grave stood ahead of the actor `ahead` answers and dug through.
bool DigOut(void* (*ahead)(), int* lastStep) {
    ue_wrap::CachedObjRef grave;
    bool stood = false, taken = false;
    TU::OnGT([&] {
        fur::Forget();
        TU::Heal();
        taken = fur::One() != nullptr;
        if (taken) return;
        void* const g = fur::StandGrave(ahead());
        if (g) grave.Set(g);
        stood = g != nullptr;
    });
    if (taken || !stood) {
        TU::Invalid(taken ? "a murder kerfur stands already" : "no grave stood");
        return false;
    }
    return fur::DigThrough(grave, lastStep);
}

// The kerfur risen: the looks and the hits refused on puppets as they were then.
bool Woken(uint32_t& looks, uint32_t& refused) {
    return fur::Wait("the kerfur to wake", 180, [&] {
        if (!fur::Read().active) return false;
        looks = MH::Looks();
        refused = coop::player_damage::RefusedDamage();
        return true;
    });
}

// r3: its first attack on the guest comes while the host is past its sight, within fifteen looks.
bool Hunted(uint32_t looksAtWake) {
    Attack on;
    size_t number = 0;
    uint32_t looks = 0;
    if (!fur::Wait("the kerfur's first attack on the guest", 120, [&] {
            const std::vector<Attack>& all = fur::Attacks();
            for (size_t i = 0; i < all.size(); ++i) {
                const Attack& a = all[i];
                if (a.slot != 1 || a.hostCm <= kPastSightCm || a.guestCm < 0.f || a.guestCm > kOnGuestCm) continue;
                on = a;
                number = i + 1;
                return true;
            }
            looks = MH::Looks() - looksAtWake;
            return looks >= kLooks;
        }))
        return false;
    if (!number) {
        TU::Fail("r3: %u looks since it woke and no attack on the guest", looks);
        return false;
    }
    UE_LOGI("rows: r3 ok -- attack %zu on slot 1, %.0f cm from the guest, the host %.0f cm off", number, on.guestCm,
            on.hostCm);
    return true;
}

// r2: three hits the host sent are on the guest, asked at the attack after them. In its first shape the kerfur attacks
// when a player comes into its reach and not again while they stay in it, so after each attack it is set back outside.
bool FirstHits(uint32_t refusedAtWake) {
    uint32_t sent = 0;
    std::string text;
    for (int attempt = 0; attempt < 6; ++attempt) {
        // r1 is the guest's to say at any command, so it is asked once an attack.
        if (!fur::Ask("fur own", 90, text)) return false;
        size_t had = 0;
        if (!fur::Wait("the attack's end", 60, [&] {
                had = fur::Attacks().size();
                return !fur::Read().attacking;
            }) ||
            !fur::Move(&ST::Puppet, kSetBackCm))
            return false;
        Attack at;
        if (!fur::Wait("the kerfur's next attack", 120, [&] {
                if (fur::Attacks().size() <= had) return false;
                at = fur::Attacks()[had];
                return true;
            }))
            return false;
        sent = at.refused - refusedAtWake;
        if (sent < 3) continue;
        Copy c;
        if (!ReadCopy(at.at, at.at, c)) return false;
        if (!c.applied)
            TU::Fail("r2: the host sent %u hits and the guest applied none", sent);
        else if (c.applied < 3)
            TU::Fail("r2: the host sent %u hits, the guest applied %u", sent, c.applied);
        else if (c.applied > sent)
            TU::Fail("r2: the host sent %u hits and the guest applied more, %u", sent, c.applied);
        else
            UE_LOGI("rows: r2 ok -- the host's hits %u, applied on the guest %u", sent, c.applied);
        return !TU::Over();
    }
    if (!sent)
        TU::Fail("r2: seven attacks beside the guest and none struck them");
    else
        TU::Invalid("the spike struck the guest %u times in seven attacks, three are needed", sent);
    return false;
}

bool WriteHealth(void* kerfur, float value) {
    void* const body = Property(kerfur, L"physicsImpact");
    const int32_t off = body ? R::FindPropertyOffset(R::ClassOf(body), L"health") : -1;
    if (off < 0) return false;
    std::memcpy(static_cast<uint8_t*>(body) + off, &value, sizeof(value));
    UE_LOGI("rows: fur host: its health is written to %.0f", value);
    return true;
}

// What the host judged of the guest's swings at this kerfur. Game thread.
uint32_t g_swungEid = 0, g_served = 0, g_turnedDown = 0;
bool g_asProp = false;  // a swing was refused by the rule of a thing without a brain

void OnServed(uint32_t eid, bool served, const char* reason) {
    if (eid != g_swungEid) return;
    if (served) {
        ++g_served;
        return;
    }
    ++g_turnedDown;
    if (reason && std::strcmp(reason, "the swing's election did not run") == 0) g_asProp = true;
    UE_LOGI("rows: r5 the host turned a swing down: %hs", reason);
}

// The guest's swings until five have landed, or the stage is 1. False once a verdict is said.
bool Swings(int& landed, int& lowered, int& stage, float& health) {
    for (int attempt = 0; attempt < 30 && landed < 5 && stage != 1; ++attempt) {
        float before = -1.f;
        uint32_t served = 0, down = 0;
        TU::OnGT([&] {
            before = fur::Read().health;
            served = g_served;
            down = g_turnedDown;
        });
        std::string text;
        if (!fur::Ask("fur swing", 90, text)) return false;
        if (!TU::Poll("the host to judge the swing", 20, [&] {
                fur::Sample();
                return g_served > served || g_turnedDown > down;
            })) {
            TU::Invalid("r5: the host never judged a swing");
            return false;
        }
        bool turned = false, asProp = false;
        TU::OnGT([&] {
            turned = g_turnedDown > down;
            asProp = g_asProp;
            health = fur::Read().health;
        });
        if (asProp) {
            TU::Fail("r5: the host judged the guest's swing as one at a prop, not at a creature");
            return false;
        }
        if (turned) continue;  // the host's geometry refused it: not a landed swing
        ++landed;
        UE_LOGI("rows: r5 swing %d: its health %.0f -> %.0f", landed, before, health);
        if (health >= before - 0.5f) continue;
        ++lowered;
        if (!ST::Frames(60)) {
            TU::Invalid("no frames were counted after a swing");
            return false;
        }
        TU::OnGT([&] { stage = fur::Read().stage; });
    }
    return true;
}

// r5: the guest's axe lowers the host's kerfur until its stage moves. `stagedAt` is when the stage was seen moved.
bool Swung(uint64_t& stagedAt) {
    std::string text;
    if (!fur::Ask("axe", 90, text) ||
        !fur::Wait("the guest's axe seen in its hand", 60,
                   [] { return coop::hand_item::HeldItem(1) == ST::kAxeItem; }))
        return false;
    bool wrote = false;
    TU::OnGT([&] {
        void* const k = fur::One();
        g_swungEid = k ? static_cast<uint32_t>(coop::element::Registry::Get().EidForActor(k)) : 0;
        wrote = k && WriteHealth(k, kSwungHealth);
        coop::hit_intent::dev::SetServedObserver(&OnServed);
    });
    int landed = 0, lowered = 0, stage = -1;
    float health = kSwungHealth;
    const bool swung = wrote && Swings(landed, lowered, stage, health);
    stagedAt = ::GetTickCount64();
    TU::OnGT([] { coop::hit_intent::dev::SetServedObserver(nullptr); });
    if (!wrote) TU::Invalid("r5: its health was not written");
    if (!swung) return false;
    if (stage == 1 && lowered == landed) {
        UE_LOGI("rows: r5 ok -- %d swings landed, each lowered its health, now %.0f at stage 1", landed, health);
        return true;
    }
    if (stage == 1)
        TU::Fail("r5: %d swings landed and %d lowered its health", landed, lowered);
    else if (landed < 5)
        TU::Invalid("r5: only %d swings landed", landed);
    else if (!lowered)
        TU::Fail("r5: %d swings landed and its health stayed %.0f", landed, health);
    else
        TU::Fail("r5: %d swings landed, its health is %.0f and its stage did not move", landed, health);
    return false;
}

std::string MeshOfStage(int stage) { return "murderfur_st" + std::to_string(stage + 1); }

// r6 and r7: at the second attack after its stun the copy wears the stage's shape, and the spike of the attack before
// ran out and pointed as the host's did.
bool Shaped(int stage, uint64_t since) {
    Attack first, second;
    Copy c;
    if (!fur::TwoAttacks(since, first, second) || !ReadCopy(first.at, second.at, c)) return false;
    const std::string want = MeshOfStage(stage);
    if (c.mesh != want) {
        TU::Fail("r6: at stage %d the copy wears %hs, not %hs", stage, c.mesh.c_str(), want.c_str());
        return false;
    }
    UE_LOGI("rows: r6 ok -- stage %d, the copy wears %hs, light %d", stage, c.mesh.c_str(), c.light);
    if (first.spike.top <= kSpikeTop) {
        TU::Invalid("r7: the host's own spike reached %.1f", first.spike.top);
        return false;
    }
    const float yaw = std::fabs(std::remainder(c.spike.yaw - first.spike.yaw, 360.f));
    const float pitch = std::fabs(std::remainder(c.spike.pitch - first.spike.pitch, 360.f));
    if (c.spike.top <= kSpikeTop)
        TU::Fail("r7: the copy's spike reached %.1f, the host's %.1f", c.spike.top, first.spike.top);
    else if (yaw > kAimDeg || pitch > kAimDeg)
        TU::Fail("r7: the copy aimed %.0f / %.0f, the host %.0f / %.0f", c.spike.yaw, c.spike.pitch, first.spike.yaw,
                 first.spike.pitch);
    else
        UE_LOGI("rows: r7 ok -- the spike %.1f / %.1f, the aim apart %.1f yaw %.1f pitch", first.spike.top,
                c.spike.top, yaw, pitch);
    return !TU::Over();
}

// Its last shape: the health written under stage 2's bound. `stagedAt` is when the stage was seen moved.
bool Climb(uint64_t& stagedAt) {
    bool wrote = false;
    TU::OnGT([&] {
        void* const k = fur::One();
        wrote = k && WriteHealth(k, kLastHealth);
    });
    if (!wrote) {
        TU::Invalid("its health was not written for stage 2");
        return false;
    }
    return fur::Wait("stage 2", 60, [&] {
        if (fur::Read().stage != 2) return false;
        stagedAt = ::GetTickCount64();
        return true;
    });
}

// r6, the light: the game lights it at the first jump of the last shape, so the copy is asked once the host's own burns.
bool Lit() {
    if (!fur::Wait("the light of the host's kerfur", 180, [] {
            bool lit = false;
            void* const k = fur::One();
            void* const lamp = k ? Property(k, L"PointLight") : nullptr;
            return lamp && E::ReadComponentVisible(lamp, lit) && lit;
        }))
        return false;
    if (!ST::Frames(60)) {
        TU::Invalid("no frames were counted after the light");
        return false;
    }
    const uint64_t now = ::GetTickCount64();
    Copy c;
    if (!ReadCopy(now, now, c)) return false;
    if (!c.light)
        TU::Fail("r6: the host's kerfur is lit and the copy is dark");
    else
        UE_LOGI("rows: r6 ok -- the copy is lit as the host's is");
    return !TU::Over();
}

int g_eventsUp = 0;  // what both counted with the kerfur up

// r8 up: the guest counts the running events the host does, the kerfur's own among them.
bool EventsUp() {
    uint32_t looks = 0;
    TU::OnGT([&] { looks = MH::Looks(); });
    if (!fur::Wait("the kerfur's next two looks", 60, [&] { return MH::Looks() >= looks + 2; })) return false;
    for (int attempt = 0; attempt < 3; ++attempt) {
        int before = -1, after = -1;
        TU::OnGT([&] { before = Events(); });
        const uint64_t now = ::GetTickCount64();
        Copy c;
        if (!ReadCopy(now, now, c)) return false;
        TU::OnGT([&] { after = Events(); });
        if (before != after) continue;
        g_eventsUp = before;
        if (before < 1)
            TU::Invalid("r8: the host counts no running event with the kerfur up");
        else if (c.events != before)
            TU::Fail("r8: the guest counts %d running events, the host %d", c.events, before);
        else
            UE_LOGI("rows: r8 ok -- up: %d running events on both", before);
        return !TU::Over();
    }
    TU::Invalid("r8: the host's own event count kept changing");
    return false;
}

// Its next attacks from now are on the host, and one of six made in the host's reach hurts them. One made from afar (its
// path is cut short) strikes nobody and is not counted. `guestHere`: a guest is connected, so each must name the host's
// slot; with none it must only not name the guest's.
bool HurtsHost(const char* rule, bool guestHere) {
    size_t from = 0;
    TU::OnGT([&] { from = fur::Attacks().size(); });
    int inReach = 0;
    for (size_t n = from + 1; inReach < 6 && n <= from + 40; ++n) {
        Attack a;
        if (!fur::Wait("its next attack", 120, [&] {
                if (fur::Attacks().size() < n) return false;
                a = fur::Attacks()[n - 1];
                return true;
            }))
            return false;
        if (guestHere ? a.slot != 0 : a.slot == 1) {
            TU::Fail("%hs: its attack hunted slot %d", rule, a.slot);
            return false;
        }
        if (a.hostCm >= 0.f && a.hostCm < kOnHostCm) ++inReach;
        bool hurt = false, stands = false;
        const auto judged = [&] {
            hurt = fur::Attacks()[n - 1].hurtHost;
            return hurt || fur::Attacks().size() > n;
        };
        if (!fur::Wait("that attack's end", 60, [&] {
                const fur::Kerfur k = fur::Read();
                stands = !judged() && k.stage == 0 && !k.attacking;
                return stands || judged();
            }))
            return false;
        // In its first shape it does not attack again beside one who stays in its reach (see r2).
        if (stands && (!fur::Move(&Me, kSetBackCm) || !fur::Wait("the attack after it", 120, judged))) return false;
        if (hurt) {
            UE_LOGI("rows: %hs ok -- attack %zu, slot %d, hurt the host", rule, n, a.slot);
            return true;
        }
    }
    if (inReach < 6)
        TU::Invalid("%hs: only %d of 40 attacks were in the host's reach", rule, inReach);
    else
        TU::Fail("%hs: six attacks in the host's reach and the host was not hurt", rule);
    return false;
}

// r10: the guest gone (the rig's --rejoin), it hunts and hurts the host.
bool Left() {
    UE_LOGI("rows: the murder kerfur stands for the rejoin");
    if (!fur::Wait("the guest to leave", 300,
                   [] { return !harness::session_runtime::Session().IsSlotWorldReady(1); }) ||
        !fur::Move(&Me, 90.f) || !HurtsHost("r10", false))
        return false;
    bool back = false;
    TU::OnGT([&] { back = harness::session_runtime::Session().IsSlotWorldReady(1); });
    if (back) TU::Invalid("r10: the guest was back before the attack was judged");
    return !back;
}

// r9: the guest who joined again has the shape and the light and sees the spike.
bool Rejoined() {
    std::string text;
    if (!fur::Ask("fur again", 900, text) || !fur::Move(&ST::Puppet, kSetBackCm)) return false;
    const uint64_t since = ::GetTickCount64();
    Attack first, second;
    Copy c;
    if (!fur::TwoAttacks(since, first, second) || !ReadCopy(first.at, second.at, c)) return false;
    const std::string want = MeshOfStage(2);
    if (first.spike.top <= kSpikeTop)
        TU::Invalid("r9: the host's own spike reached %.1f", first.spike.top);
    else if (c.mesh != want)
        TU::Fail("r9: the joiner's copy wears %hs, not %hs", c.mesh.c_str(), want.c_str());
    else if (!c.light)
        TU::Fail("r9: the joiner's copy is dark, the host's kerfur is lit");
    else if (c.spike.top <= kSpikeTop)
        TU::Fail("r9: the joiner's copy's spike reached %.1f, the host's %.1f", c.spike.top, first.spike.top);
    else
        UE_LOGI("rows: r9 ok -- the joiner's copy wears %hs, lit, its spike %.1f", c.mesh.c_str(), c.spike.top);
    return !TU::Over();
}

// r8 down: the kerfur destroyed, the guest's count falls to the host's.
bool Gone() {
    TU::OnGT([] {
        for (void* const k : InstancesOf(fur::kFurCls)) E::DestroyActor(k);
        for (void* const g : InstancesOf(fur::kDigCls)) E::DestroyActor(g);
    });
    if (!ST::Frames(60)) {
        TU::Invalid("no frames were counted after its removal");
        return false;
    }
    int host = -1;
    TU::OnGT([&] { host = Events(); });
    std::string text;
    if (!fur::Ask("fur down", 120, text)) return false;
    std::istringstream in(text);
    int guest = -1;
    if (!(in >> guest)) {
        TU::Invalid("the guest's count did not parse: %hs", text.c_str());
        return false;
    }
    if (host >= g_eventsUp)
        TU::Invalid("r8: after its removal the host still counts %d running events", host);
    else if (guest != host)
        TU::Fail("r8: after its removal the guest counts %d running events, the host %d", guest, host);
    else
        UE_LOGI("rows: r8 ok -- down: %d running events on both", host);
    return !TU::Over();
}

bool Held() {
    bool held = false;
    TU::OnGT([&] { held = fur::HoldAchievements(); });
    if (!held) TU::Invalid("the achievement watch is not live, so no kerfur is raised");
    return held;
}

}  // namespace

bool FurHuntHost() {
    std::string text;
    TU::OnGT(fur::Forget);
    if (!Held() || !fur::Ask("fur ready", 90, text)) return false;
    float apart = -1.f;
    TU::OnGT([&] {
        ue_wrap::FVector host{}, guest{};
        void* const puppet = ST::Puppet();
        if (Me() && puppet && E::TryGetActorLocation(Me(), host) && E::TryGetActorLocation(puppet, guest))
            apart = Cm(host, guest);
    });
    if (apart <= kApartCm) {
        TU::Invalid("the host stands too near (%.0f cm)", apart);
        return false;
    }
    uint32_t looks = 0, refused = 0;
    if (!DigOut(&ST::Puppet, nullptr) || !Woken(looks, refused) || !fur::Ask("fur watch", 90, text)) return false;
    // Nobody heals until r2 is judged, so the hits land.
    if (!Hunted(looks) || !FirstHits(refused)) return false;
    TU::OnGT([] {
        fur::HealHost();
        TU::Heal();
    });
    uint64_t stagedAt = 0;
    if (!fur::Ask("fur heal", 90, text) || !Swung(stagedAt) || !Shaped(1, stagedAt) || !Climb(stagedAt) ||
        !Shaped(2, stagedAt) || !Lit() || !EventsUp())
        return false;
    // r4: beside the host it takes the host, by the touch of its own attack.
    if (!fur::Move(&Me, 90.f) || !HurtsHost("r4", true) || !fur::Move(&ST::Puppet, 300.f)) return false;
    if (!Left() || !Rejoined() || !Gone() || !fur::Ask("fur stop", 90, text)) return false;
    TU::OnGT(fur::ReleaseAchievements);
    return true;
}

// g10 first, so a kerfur that never comes is told at the digs; then r11.
bool FurAloneHost() {
    if (!Held()) return false;
    uint32_t holes = 0;
    TU::OnGT([&] { holes = fur::Holes(); });
    int step = -1;
    if (!DigOut(&Me, &step)) return false;
    if (step != fur::kDigSteps) {
        TU::Fail("g10: the seventh dig left the grave at step %d", step);
        return false;
    }
    if (!fur::Wait("the grave to end", 30, [] { return InstancesOf(fur::kDigCls).empty(); })) return false;
    int kerfurs = 0;
    uint32_t after = 0;
    TU::OnGT([&] {
        kerfurs = fur::Read().count;
        after = fur::Holes();
    });
    if (kerfurs != 1 || after != holes + 1) {
        TU::Fail("g10: %d murder kerfurs and %u holes after the grave, %u holes before", kerfurs, after, holes);
        return false;
    }
    UE_LOGI("rows: g10 ok -- step 7, one kerfur, one hole more (%u -> %u)", holes, after);
    uint32_t looks = 0, refused = 0;
    if (!Woken(looks, refused)) return false;
    TU::OnGT(fur::HealHost);
    if (!HurtsHost("r11", false)) return false;
    TU::OnGT([] {
        for (void* const k : InstancesOf(fur::kFurCls)) E::DestroyActor(k);
        fur::ReleaseAchievements();
    });
    return true;
}

}  // namespace coop::dev::rows_drill::detail
