// harness/autotest/autotest_damage.cpp -- the damage hurt-flash end-to-end autotest
// (VOTVCOOP_RUN_DAMAGE_TEST): the client drives its own health down, the host watches its puppet.
//
// The client lowers its own saveSlot.health in steps, the vitals stream carries the fraction, and
// the host confirms its slot-1 puppet's nameplate flashes red (RemotePlayer::IsHurtFlashing), with
// no new wire. Both peers; the host observes, the client drives. What the body shows meanwhile is
// coop/dev/hurt_tint_drill's to judge.

#include "harness/autotest.h"

#include "coop/config/config.h"
#include "coop/player/puppet_drive.h"
#include "coop/player/remote_player.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/actors/vitals.h"

#include <atomic>
#include <memory>

namespace harness::autotest {
namespace {

namespace GT = ue_wrap::game_thread;
namespace cfg = coop::config;

// Bounded spin-wait on a game-thread task's completion flag. Returns true if the task signalled,
// false if it never completed within timeoutMs -- which means the task faulted and the SEH firewall
// ate the access violation before the flag was set. The bound is mandatory: these tasks touch the
// save and the puppet, so an unbounded wait on a faulted one would hang the whole run.
bool WaitDone(const std::shared_ptr<std::atomic<int>>& d, int timeoutMs) {
    for (int i = 0; i < timeoutMs / 5 && d->load() == 0; ++i) ::Sleep(5);
    return d->load() != 0;
}

// The mechanism under test: the client's saveSlot.health drops, the pose stream carries the lower
// fraction, the host puppet's SetVitals edge-detects the drop and arms the flash, and its Tick
// paints the nameplate red -- read back cross-peer through IsHurtFlashing(). No new wire: the
// vitals ride PoseSnapshot.

// HOST: poll the slot-1 puppet's hurt-flash state until it goes true (the wire-
// driven health drop flashed it) then false (the flash window expired).
void ObserveDamageOnHost() {
    UE_LOGI("damage_test[host]: observer armed -- polling slot-1 puppet hurt-flash (up to 120 s)");
    int phase = 0;  // 0 wait puppet, 1 wait flash ON, 2 wait flash OFF
    bool sawPuppet = false;
    for (int attempt = 0; attempt < 600 && phase < 3; ++attempt) {  // 600 * 200ms = 120 s
        auto done = std::make_shared<std::atomic<int>>(0);
        auto state = std::make_shared<int>(-1);  // -1 no puppet, 0 not flashing, 1 flashing
        GT::Post([done, state] {
            coop::RemotePlayer& rp = coop::puppet_drive::Puppet(1);
            if (!rp.valid()) { *state = -1; done->store(1); return; }
            *state = rp.IsHurtFlashing() ? 1 : 0;
            done->store(1);
        });
        WaitDone(done, 8000);
        const int s = *state;
        if (phase == 0 && s >= 0) {
            if (!sawPuppet) { sawPuppet = true;
                UE_LOGI("damage_test[host]: slot-1 puppet resolved (flashing=%d) -- waiting for a wire-driven hurt flash", s); }
            phase = 1;
        }
        if (phase == 1 && s == 1) {
            UE_LOGI("damage_test[host]: observed HURT FLASH ON -- puppet nameplate red, driven by the wire-streamed health drop (the flash lane works)");
            phase = 2;
        }
        if (phase == 2 && s == 0) {
            UE_LOGI("damage_test[host]: observed HURT FLASH OFF -- nameplate restored");
            phase = 3;
        }
        ::Sleep(200);
    }
    if (phase >= 3)
        UE_LOGI("damage_test[host]: VERDICT damage-flash e2e PASS -- a client's health drop flashed its host puppet's nameplate red then restored (no new wire)");
    else if (!sawPuppet)
        UE_LOGW("damage_test[host]: VERDICT INCONCLUSIVE -- slot-1 puppet never resolved");
    else if (phase == 1)
        UE_LOGW("damage_test[host]: VERDICT FAIL -- puppet resolved but never saw a hurt flash (health-drop detect or flash broken)");
    else
        UE_LOGW("damage_test[host]: VERDICT PARTIAL -- saw flash ON but not the restore (flash timer never cleared)");
    UE_LOGI("damage_test[host]: DONE");
}

// CLIENT: lower the LOCAL player's saveSlot.health in steps (each a fresh DROP edge -> sustained
// flashing) so the host has an ample window to observe. Writes the SAME saveSlot vitals the pose
// stream carries; values stay well above 0 (no death).
void DriveDamageOnClient() {
    UE_LOGI("damage_test[client]: driver armed -- waiting for the local player + save");
    namespace V = ue_wrap::vitals;
    // Wait until the save (saveSlot) resolves so the writes land.
    auto ready = std::make_shared<std::atomic<int>>(0);
    auto maxH = std::make_shared<float>(100.f);
    for (int attempt = 0; attempt < 60 && ready->load() == 0; ++attempt) {
        auto done = std::make_shared<std::atomic<int>>(0);
        GT::Post([ready, maxH, done] {
            float h = 0.f;
            if (V::Read(V::Field::Health, &h)) {
                V::Read(V::Field::MaxHealth, maxH.get());
                if (*maxH <= 0.f) *maxH = 100.f;
                ready->store(1);
            }
            done->store(1);
        });
        WaitDone(done, 8000);
        if (ready->load() == 0) ::Sleep(1000);
    }
    if (ready->load() == 0) {
        UE_LOGW("damage_test[client]: VERDICT INCONCLUSIVE -- saveSlot health never resolved; cannot drive");
        return;
    }
    UE_LOGI("damage_test[client]: save resolved (maxHealth=%.1f) -- waiting 6 s for the host puppet to spawn", *maxH);
    ::Sleep(6000);  // the host puppet spawns on our first pose (~immediately after connect)

    // SUSTAINED drop: twelve small monotonic writes (0.92 -> 0.48 of max) 300 ms apart. Each is a
    // fresh drop edge that re-arms the 500 ms flash, so the puppet flashes CONTINUOUSLY for about
    // four seconds -- ample for the host to observe it. Stays well above 0 (no death).
    for (int i = 0; i < 12; ++i) {
        auto done = std::make_shared<std::atomic<int>>(0);
        const float target = *maxH * (0.92f - 0.04f * i);
        GT::Post([target, done] {
            const bool ok = V::Write(V::Field::Health, target);
            UE_LOGI("damage_test[client]: wrote local health=%.1f -> ok=%d (the pose stream carries it; host puppet should flash)", target, ok ? 1 : 0);
            done->store(1);
        });
        WaitDone(done, 8000);
        ::Sleep(300);
    }
    ::Sleep(1500);
    UE_LOGI("damage_test[client]: drive sequence DONE");
}

}  // namespace

void RunAutonomousDamageTest() {
    const bool isHost = !IsClientRole();
    if (isHost) {
        ObserveDamageOnHost();
    } else {
        DriveDamageOnClient();
    }
}

DWORD WINAPI DamageTestThread(LPVOID) {
    RunAutonomousDamageTest();
    return 0;
}

}  // namespace harness::autotest
