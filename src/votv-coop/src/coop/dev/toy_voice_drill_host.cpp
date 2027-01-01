// coop/dev/toy_voice_drill_host.cpp -- the toy voice drill's entry, the host's runner of its acts, what the peers said and
// the verdict. See coop/dev/toy_voice_drill.h.
//
// The steps are a list of acts, one at a time: an act does its thing once and ends on what is seen, a word received, a state
// told or a meter's result. A time bound only ever says INVALID.

#include "coop/dev/toy_voice_drill.h"

#include "toy_voice_drill_host.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_marker.h"
#include "coop/dev/drill_waits.h"
#include "coop/moderation/mute.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/roster_ledger.h"
#include "coop/props/mic_repeater_gate.h"
#include "coop/session/rig_verdict.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/script_gate.h"

#include <windows.h>

#include <cstdarg>
#include <cstdio>

namespace coop::dev::toy_voice_drill {
namespace host {

Peer g_peer[3];
uint32_t g_base = 0;
std::string g_guidA;

namespace {

namespace DM = coop::dev::drill_marker;
namespace RV = coop::rig_verdict;

constexpr DM::Tag kTag = DM::Tag::kToyVoice;

struct Act {
    const char* what;
    std::function<void()> go;
    std::function<bool()> done;
    uint64_t bound;
};

coop::net::Session* g_session = nullptr;
std::vector<Act> g_acts;
size_t g_at = 0;
bool g_went = false, g_over = false, g_built = false, g_red = false, g_redRefused = false, g_redHush = false;
uint64_t g_since = 0;
uint32_t g_read = 0, g_starts = 0;
std::string g_loadWhy;
coop::dev::DrillWaits g_waits{"TOY-VOICE-DRILL"};
const char* g_why = nullptr;  // what the running act lacks, when it can name it

// ---- the verdict ---------------------------------------------------------------------------------------------------

void Restore() {
    if (!g_guidA.empty() && g_session->IsSlotConnected(kSlotA) && coop::roster_ledger::Get(kSlotA).mutedOnServer)
        coop::moderation::mute::Unmute(g_guidA.c_str(), "");
    if (g_session->IsSlotConnected(kSlotA)) Send(kSlotA, Word::MuteSelf, 0);
    if (g_session->IsSlotConnected(kSlotB)) Send(kSlotB, Word::Volume, (kSlotA << 8) | 1u);
}

void End(RV::Outcome outcome, const std::string& why) {
    if (g_over) return;
    g_over = true;
    RV::Say("toy-voice", outcome, "%s", why.c_str());
    Restore();
}

// ---- the peers' words ----------------------------------------------------------------------------------------------

void Take(uint32_t token) {
    const uint32_t byte = token >> 24, v = token & 0xFFFFFFu;
    const int slot = (byte & 0x80u) != 0 ? kSlotB : kSlotA;
    Peer& p = g_peer[slot];
    switch (static_cast<Word>(byte & 0x7Fu)) {
    case Word::Hello:
        if (v != kSafeAll) return Invalid(Format("slot %d cannot be silent and shut (%u of %u)", slot, v, kSafeAll));
        p.hello = true;
        return;
    case Word::Length: p.lengths[(v >> 16) % kToys] = static_cast<int>(v & 0xFFFFu); return;
    case Word::State: {
        Seen seen;
        const int toy = UnpackState(v, seen);
        if (toy >= kToys) return;
        seen.length = p.lengths[toy];
        p.view[toy] = seen;
        if (seen.presser == slot) {
            ++p.answers[toy];
            p.reason[toy] = seen.reason;
        }
        return;
    }
    case Word::Refusal: ++p.words[v % kToys]; return;
    case Word::Talked: ++p.talked; return;
    case Word::There: p.there = static_cast<int>(v); ++p.theres; return;
    case Word::Pocketed: ++p.pocketed; return;
    case Word::Fenced: {
        Seen seen;
        const int toy = UnpackState(v, seen);
        if (toy >= kToys) return;
        p.fence[toy] = seen;
        ++p.fenced[toy];
        return;
    }
    case Word::MFrames: p.meter[(v >> 16) & 1].frames = static_cast<int>(v & 0xFFFFu); return;
    case Word::MLevel: p.meter[(v >> 16) & 1].levelDb = -static_cast<float>(v & 0xFFFFu) / 10.0f; return;
    case Word::MPlace: p.meter[(v >> 16) & 1].placeCm = static_cast<int>(v & 0xFFFFu); return;
    case Word::MGain: p.meter[(v >> 16) & 1].gainMilli = static_cast<int>(v & 0xFFFFu); return;
    case Word::MExtra: p.meter[(v >> 16) & 1].extra = static_cast<int>(v & 0xFFFFu); return;
    case Word::MDone:
        p.meter[(v >> 16) & 1].ok = (v & 0xFFFFu) != 0;
        p.got[(v >> 16) & 1] = true;
        return;
    case Word::Started: return CountStart();
    case Word::Stuck: return Invalid(Format("slot %d could not go on (its log says why)", slot));
    default: return;
    }
}

// ---- the runner ----------------------------------------------------------------------------------------------------

// What the drill reads, for a wait that has stood.
std::string Readings() {
    const Peer& o = Observer();
    std::string out = Format("slots %d%d; toys mode/speaker", g_session->IsSlotConnected(kSlotA) ? 1 : 0,
                             g_session->IsSlotConnected(kSlotB) ? 1 : 0);
    for (int toy = 0; toy < kToys; ++toy) out += Format(" %d/%d", o.view[toy].mode, o.view[toy].speaker);
    out += Format("; host meters %d and %d frames; results H %d%d A %d%d B %d%d", peer::Frames(kToyMeter),
                  peer::Frames(kMouthMeter), g_peer[0].got[0], g_peer[0].got[1], g_peer[kSlotA].got[0], g_peer[kSlotA].got[1],
                  g_peer[kSlotB].got[0], g_peer[kSlotB].got[1]);
    return out;
}

void Waiting(const char* why) {
    if (g_waits.For(why)) UE_LOGI("[TOY-VOICE-DRILL] host reads: %s", Readings().c_str());
}

void HostTick() {
    if (g_over) return;
    if (!coop::players::Registry::Get().Local()) return Waiting("the host has no player yet");
    if (!g_built) {
        g_built = true;
        if (!g_loadWhy.empty()) return Invalid(g_loadWhy);
        Build(g_red);
    }
    while (!g_over && g_read < DM::Count(kTag)) Take(DM::TokenAt(kTag, g_read++));
    if (g_starts != 0 && !g_over) Judge("no stream start", false, "a toy's stream start reached a capture's guard");
    if (g_over || g_at >= g_acts.size()) return;
    const uint64_t now = ::GetTickCount64();
    peer::TickMeters(&PlayingAtHost);
    for (int id = 0; id < 2; ++id) {
        MeterResult r;
        if (!peer::Take(id, r)) continue;
        g_peer[0].meter[id] = r;
        g_peer[0].got[id] = true;
    }
    Act& act = g_acts[g_at];
    if (!g_went) {
        g_went = true;
        g_since = now;
        act.go();
        if (g_over) return;
    }
    g_why = nullptr;
    if (act.done()) {
        ++g_at;
        g_went = false;
        g_waits.Over();
        return;
    }
    if (g_over) return;
    const char* const why = g_why ? g_why : act.what;
    Waiting(why);
    if (now - g_since > act.bound) Invalid(Format("a step never ended: %s, %s; %s", act.what, why, Readings().c_str()));
}

}  // namespace

coop::net::Session& Net() { return *g_session; }

void Send(int slot, Word word, uint32_t value) { DM::SendToSlot(*g_session, slot, kTag, Token(word, value)); }

std::string Format(const char* fmt, ...) {
    char buf[300];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, args);
    va_end(args);
    return buf;
}

void Add(const char* what, std::function<void()> go, std::function<bool()> done, uint64_t bound) {
    g_acts.push_back({what, std::move(go), std::move(done), bound});
}

bool Lack(const char* why) {
    g_why = why;
    return false;
}

void Invalid(const std::string& why) { End(RV::Outcome::Invalid, why); }
void Pass(const std::string& why) { End(RV::Outcome::Pass, why); }
void Fail(const std::string& why) { End(RV::Outcome::Fail, why); }

void Judge(const char* part, bool held, const std::string& numbers, Part kind) {
    UE_LOGI("[TOY-VOICE-DRILL] part %s %s -- %s", part, held ? "PASS" : "FAIL", numbers.c_str());
    if (held || g_over) return;
    if (!g_red) return Fail(std::string(part) + ": " + numbers);
    if (kind == Part::RedRefusal) g_redRefused = true;
    else if (kind == Part::RedHush) g_redHush = true;
    else if (kind == Part::Must) Invalid(std::string("the red's setup failed at part ") + part + ": " + numbers);
}

void RedVerdict() {
    if (g_redRefused && g_redHush) Fail("the red failed steps 3 and 4");
    else Invalid(std::string("the red did not fail step ") + (g_redRefused ? "4" : "3"));
}

uint32_t StartsStopped() { return g_starts; }
void CountStart() { ++g_starts; }

void Armed(bool red, const std::string& loadWhy) {
    g_red = red;
    g_loadWhy = loadWhy;
}

void Tick(coop::net::Session& s) {
    g_session = &s;
    HostTick();
}

}  // namespace host

bool IsEnabled() {
    static const bool on = coop::config::ResolveFlag(coop::config_registry::rows::toy_voice_drill);
    return on;
}

bool StopStart(void*) {
    host::CountStart();
    UE_LOGW("[TOY-VOICE-DRILL] a toy's stream start reached the drill's guard and was stopped");
    return true;
}

void Arm() {
    if (!IsEnabled()) return;
    coop::dev::drill_marker::Enable();
    const bool red = coop::config::ResolveFlag(coop::config_registry::rows::toy_voice_mute_off) ||
                     coop::config::ResolveFlag(coop::config_registry::rows::toy_voice_person_off);
    coop::mic_repeater_gate::Install();  // sets the guard, then registers the lane's watches
    ue_wrap::script_gate::Acquire("the toy voice drill");  // held for the process: an unheld gate asks no watch
    const bool watched = peer::Watch();
    std::string why;
    if (!peer::Load(why)) UE_LOGW("[TOY-VOICE-DRILL] %s", why.c_str());
    host::Armed(red, why);
    UE_LOGI("[TOY-VOICE-DRILL] armed: guard %s, the drill's watch %s%s",
            coop::mic_repeater_gate::dev::GuardLive() ? "live" : "NOT live", watched ? "registered" : "REFUSED",
            red ? ", red" : "");
}

void Tick(coop::net::Session* session) {
    if (!IsEnabled() || !session || !session->running()) return;
    if (session->role() == coop::net::Role::Host) host::Tick(*session);
    else if (session->connected()) GuestTick(*session);
}

void OnState(const coop::net::ToyVoiceStatePayload& state) {
    if (IsEnabled()) GuestState(state);
}

}  // namespace coop::dev::toy_voice_drill
