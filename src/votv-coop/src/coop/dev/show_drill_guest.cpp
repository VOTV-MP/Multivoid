// coop/dev/show_drill_guest.cpp -- the guest's half of the creature shows' drill: the classes loaded before a creature
// acts, the judging of a creature's counts, the reads of its mirror, and, in the life after the rejoin, the looping
// sound set before the join, the states read on the mirrors and a class held while its creature's state comes.

#include "drill_creature_stage.h"  // the stage of the creature drills (src-local)
#include "drill_turns.h"           // the two-peer turns (src-local)
#include "show_drill_internal.h"

#include "coop/creatures/creature_show_copy.h"  // Received
#include "coop/creatures/creature_show_table.h"
#include "coop/creatures/npc_adoption.h"  // Awaits
#include "coop/dev/show_red.h"
#include "coop/element/mirror_defer.h"  // the join's curtain
#include "coop/element/mirror_managers.h"
#include "coop/element/npc.h"

#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/class_resolve.h"
#include "ue_wrap/core/gc_pin.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/creature_presenter.h"  // AudioPitch
#include "ue_wrap/engine/engine_component.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <unordered_set>

namespace coop::dev::show_drill {
namespace {

namespace TU = coop::dev::drill_turns;
namespace ST = coop::dev::drill_stage;
namespace PS = harness::autotest::peer_signal;
namespace T  = coop::creature_show_table;
namespace E  = ue_wrap::engine;
namespace CR = ue_wrap::class_resolve;

std::string g_wavePath;  // the host's signal, once it is there
ue_wrap::GcPin g_wave;           // the sound it names, pinned and set to loop
ue_wrap::GcPin g_classes[kClasses];  // no collection takes a class before its creature's spawn
bool g_waveWas = false;
std::unordered_set<uint32_t> g_shown;  // the copies a reveal of the curtain passed. Game thread

// The curtain waits for the hound the host hides. Its copy is made once the save's creatures are all in, which is after
// the last reveal, so without the wait no reveal ever passes a copy the host hides.
bool HoundAwaited() { return coop::npc_adoption::Awaits(kClass[kHound].cls); }

void OnShown(uint32_t eid) { g_shown.insert(eid); }

// Before this life joins, the sound the host set to loop loops here too, so that the joiner's state plays as sent. Game
// thread, at each ask whether the guest is ready.
bool Ready() {
    if (!g_wave.Held() && (!g_wavePath.empty() || PS::Peek(kWaveMark, g_wavePath))) {
        const std::wstring path(g_wavePath.begin(), g_wavePath.end());
        void* const sound = ue_wrap::asset_load::LoadObjectByPath(path.c_str());
        if (sound && SetLooping(sound, true, &g_waveWas) && g_wave.Pin(sound)) {
            UE_LOGI("show: the guest set %hs to loop before its join", g_wavePath.c_str());
        }
    }
    return (g_wavePath.empty() || g_wave.Held()) && ST::GuestReady();
}

void* Mirror(uint32_t eid) {
    coop::element::Npc* const el = coop::element::NpcMirrors().Get(static_cast<coop::element::ElementId>(eid));
    return el && el->IsMirror() ? el->LiveActor() : nullptr;
}

// Whether the hound's copy plays the loop as the host does. Game thread.
bool LoopsAsHost(uint32_t eid) {
    void* const scream = ComponentNamed(Mirror(eid), L"scr");
    if (!scream) return false;
    const bool playing = E::IsAudioComponentPlaying(scream);
    const float pitch = ue_wrap::creature_presenter::AudioPitch(scream);
    UE_LOGI("show: the loop on the copy of eid=%u plays %d at pitch %.2f (host %.2f)", eid, playing ? 1 : 0, pitch,
            kWavePitch);
    return playing && std::fabs(pitch - kWavePitch) < 0.001f;
}

}  // namespace

std::string GuestSeen(uint32_t eid) {
    if (!TU::Poll("the creature's mirror", 60, [&] { return Mirror(eid) != nullptr; }))
        return "INVALID no mirror of the creature";
    std::string mesh;
    TU::OnGT([&] { mesh = MeshName(Mirror(eid)); });
    UE_LOGI("show: the copy of eid=%u stands, mesh %s", eid, mesh.c_str());
    return "ok";
}

std::string GuestLoad() {
    bool listening = false;
    TU::OnGT([&] { listening = ListenPlayed(); });
    if (!listening) return "INVALID the guest's hooks are not all in";
    for (int i = 0; i < kClasses; ++i) {
        const ClassRow& row = kClass[i];
        if (!TU::Poll("a creature class and its lists", 60, [&] {
                void* const cls = ue_wrap::asset_load::LoadObjectByPath(row.path);
                return cls && T::Of(cls) && g_classes[i].Pin(cls);
            }))
            return "INVALID a creature class did not load here";
    }
    return "ok";
}

void GuestSayReady() { UE_LOGI("show: the guest is ready to rejoin"); }

namespace {

std::string Judged(uint32_t eid, const std::string& cls, const std::string& list) {
    // The destroy rides the lane of the shows, so with the mirror gone every show has come.
    if (!TU::Poll("the creature's mirror to leave", 60, [&] { return !Mirror(eid); }))
        return "INVALID the mirror never left";
    std::string answer;
    TU::OnGT([&] { answer = Judge(eid, std::wstring(cls.begin(), cls.end()), list); });
    return answer;
}

std::string Hidden(uint32_t eid, int want, uint32_t messages) {
    if (!TU::Poll("the hound's messages", 60,
                  [&] { return Mirror(eid) && coop::creature_show_copy::Received(eid) >= messages; }))
        return "INVALID the messages sent for the hound never came";
    bool read = false, hidden = false;
    TU::OnGT([&] { read = ReadHidden(Mirror(eid), hidden); });
    if (!read) return "INVALID the mirror's hidden flag could not be read";
    if (hidden != (want != 0)) return hidden ? "FAIL the hound's mirror stays hidden" : "FAIL the hound's mirror shows";
    return "ok";
}

// The copy's helmet once every message sent for it has come: out of sight, and its armour the host's none.
std::string Helmet(uint32_t eid, uint32_t messages) {
    if (!TU::Poll("the helmeted zombie's messages", 60,
                  [&] { return Mirror(eid) && coop::creature_show_copy::Received(eid) >= messages; }))
        return "INVALID the messages sent for the helmeted zombie never came";
    bool read = false, visible = false;
    float armour = -1.f;
    TU::OnGT([&] {
        void* const mirror = Mirror(eid);
        void* const helmet = ComponentNamed(mirror, L"mesh_helmet");
        read = helmet && E::ReadComponentVisible(helmet, visible) && ReadArmour(mirror, armour);
    });
    if (!read) return "INVALID the copy's helmet could not be read";
    if (visible) return "FAIL the copy still wears the helmet the host's zombie lost";
    if (armour != 0.f) return TU::Text("FAIL the copy holds %.0f of armour, the host's zombie none", armour);
    return "ok";
}

// The states a joiner was given, read on its mirrors.
std::string Check(uint32_t hound, uint32_t zombie, uint32_t houndSent, uint32_t zombieSent, int section,
                  float position) {
    if (!TU::Poll("the idle creatures' mirrors and their states", 120, [&] {
            return Mirror(hound) && Mirror(zombie) && coop::creature_show_copy::Received(hound) >= houndSent &&
                   coop::creature_show_copy::Received(zombie) >= zombieSent;
        }))
        return "INVALID the mirrors or their states never came";
    // The curtain's lift shows every held mirror in one pass, the hidden one included were it not the host's word.
    if (!TU::Poll("the curtain to show the zombie's mirror", 60, [&] {
            coop::mirror_defer::ResumeHeldLift();
            bool hidden = true;
            return ReadHidden(Mirror(zombie), hidden) && !hidden;
        }))
        return "INVALID the zombie's mirror was never shown";
    bool passed = false;
    TU::OnGT([&] { passed = g_shown.count(hound) != 0; });
    if (!passed) return "INVALID no reveal of the curtain passed the hidden hound's mirror";
    ST::Frames(10);
    bool playing = false, montage = false, read = false, hidden = false;
    int here = -1;
    float at = 0.f;
    TU::OnGT([&] {
        void* const h = Mirror(hound);
        playing = LoopsAsHost(hound);
        montage = ReadMontage(ComponentNamed(Mirror(zombie), L"Mesh"), here, at);
        read = ReadHidden(h, hidden);
    });
    UE_LOGI("show: on the mirrors the loop plays %d, the montage %d at section %d %.2f s (host %d %.2f s), hidden %d",
            playing ? 1 : 0, montage ? 1 : 0, here, at, section, position, hidden ? 1 : 0);
    if (!playing) return "FAIL the hound's loop does not play on its mirror as the host plays it";
    if (!montage) return "FAIL the zombie's mirror plays no montage";
    if (here != section) return TU::Text("FAIL the zombie's mirror is in section %d, the host's in %d", here, section);
    if (std::fabs(at - position) > kPositionSlack)
        return TU::Text("FAIL the zombie's mirror is at %.2f s of its montage, the host's at %.2f s", at, position);
    if (!read) return "INVALID the mirror's hidden flag could not be read";
    return hidden ? "ok" : "FAIL the hidden hound's mirror shows";
}

// The class is held, its creature's state has come, and the hold is let go.
std::string Release(uint32_t eid, uint32_t sent) {
    if (!TU::Poll("the state of the held creature", 60,
                  [&] { return coop::creature_show_copy::Received(eid) >= sent; }))
        return "INVALID the state never came";
    bool stood = false;
    TU::OnGT([&] {
        stood = Mirror(eid) != nullptr;
        CR::SetDevHold(nullptr);
    });
    if (stood) return "INVALID the mirror stood while its class was held";
    if (!TU::Poll("the held creature's mirror", 60, [&] { return Mirror(eid) != nullptr; }))
        return "INVALID the mirror never stood once its class was let go";
    ST::Frames(10);
    bool playing = false;
    TU::OnGT([&] { playing = LoopsAsHost(eid); });
    return playing ? "ok" : "FAIL the loop kept through the class wait does not play on the mirror as the host plays it";
}

// Two montages held behind the class: the long one goes on where the host's stands, the ended one does not play.
std::string Montages(uint32_t going, uint32_t goingSent, uint32_t over, uint32_t overSent, int section,
                     float position) {
    if (!TU::Poll("the states of the held zombies", 60, [&] {
            return coop::creature_show_copy::Received(going) >= goingSent &&
                   coop::creature_show_copy::Received(over) >= overSent;
        }))
        return "INVALID the states of the held zombies never came";
    bool stood = false;
    TU::OnGT([&] {
        stood = Mirror(going) != nullptr || Mirror(over) != nullptr;
        CR::SetDevHold(nullptr);
    });
    if (stood) return "INVALID a mirror stood while its class was held";
    if (!TU::Poll("the held zombies' mirrors", 60, [&] { return Mirror(going) && Mirror(over); }))
        return "INVALID a mirror never stood once its class was let go";
    ST::Frames(10);
    bool read = false, plays = false, replays = false;
    int here = -1, there = -1;
    float at = 0.f, thereAt = 0.f;
    TU::OnGT([&] {
        void* const longMesh = ComponentNamed(Mirror(going), L"Mesh");
        void* const shortMesh = ComponentNamed(Mirror(over), L"Mesh");
        read = longMesh && shortMesh;
        plays = read && ReadMontage(longMesh, here, at);
        replays = read && ReadMontage(shortMesh, there, thereAt);
    });
    if (!read) return "INVALID a mirror's mesh could not be read";
    UE_LOGI("show: on the mirrors the long montage %d at section %d %.2f s (host %d %.2f s), the ended one %d",
            plays ? 1 : 0, here, at, section, position, replays ? 1 : 0);
    if (!plays) return "FAIL the held montage does not play on its mirror";
    if (here != section) return TU::Text("FAIL the held montage is in section %d, the host's in %d", here, section);
    if (std::fabs(at - position) > kPositionSlack)
        return TU::Text("FAIL the held montage is at %.2f s on its mirror, the host's at %.2f s", at, position);
    return replays ? "FAIL the flinch that ended on the host plays on its mirror" : "ok";
}

std::string Run(int, const std::string& command) {
    std::string answer = ST::GuestCommand(command);
    if (!answer.empty()) return answer;
    unsigned a = 0, b = 0, c = 0, d = 0;
    int i = 0;
    float f = 0.f;
    if (command == "load") return GuestLoad();
    if (command == "rejoin") return "ok";
    if (std::sscanf(command.c_str(), "seen %u", &a) == 1) return GuestSeen(a);
    if (command.compare(0, 6, "judge ") == 0) {
        const size_t cls = command.find(' ', 6), list = cls == std::string::npos ? cls : command.find(' ', cls + 1);
        if (list == std::string::npos) return "INVALID a judge with no list";
        return Judged(static_cast<uint32_t>(std::strtoul(command.c_str() + 6, nullptr, 10)),
                      command.substr(cls + 1, list - cls - 1), command.substr(list + 1));
    }
    if (std::sscanf(command.c_str(), "hidden %u %d %u", &a, &i, &b) == 3) return Hidden(a, i, b);
    if (std::sscanf(command.c_str(), "helmet %u %u", &a, &b) == 2) return Helmet(a, b);
    if (std::sscanf(command.c_str(), "check %u %u %u %u %d %f", &a, &b, &c, &d, &i, &f) == 6)
        return Check(a, b, c, d, i, f);
    if (std::sscanf(command.c_str(), "hold %u", &a) == 1 && a < kClasses) {
        TU::OnGT([a] {
            CR::SetDevHold(kClass[a].cls);
            coop::dev::show_red::ArmHeld();  // the rejoin's join is over
        });
        return "ok";
    }
    unsigned e = 0;
    if (std::sscanf(command.c_str(), "montages %u %u %u %u %d %f", &a, &b, &c, &e, &i, &f) == 6)
        return Montages(a, b, c, e, i, f);
    if (std::sscanf(command.c_str(), "release %u %u", &a, &b) == 2) return Release(a, b);
    if (command == "restore") {
        TU::OnGT([] {
            if (!g_wave.Held()) return;
            SetLooping(g_wave.Raw(), g_waveWas, nullptr);
            g_wave.Release();
            g_wavePath.clear();
        });
        return "ok";
    }
    return "INVALID unknown command " + command;
}

}  // namespace

void RunGuestSide() {
    if (!PS::Begin(TU::Tag())) return;  // Ready reads a signal before the turns begin
    TU::OnGT([] {
        coop::mirror_defer::OnReveal(&OnShown);
        coop::mirror_defer::SetLiftHold(&HoundAwaited);
    });
    TU::RunGuest(&Ready, "rejoin", &GuestSayReady, &Run);
}

}  // namespace coop::dev::show_drill
