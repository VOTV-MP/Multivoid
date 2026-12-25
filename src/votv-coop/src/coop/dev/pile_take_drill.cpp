// coop/dev/pile_take_drill.cpp -- see coop/dev/pile_take_drill.h. The row, the tick, the verdict and the words the peers
// say to each other.

#include "coop/dev/pile_take_drill.h"

#include "pile_take_drill_detail.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_marker.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"

#include "ue_wrap/core/log.h"

#include <chrono>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <string>

namespace coop::dev::pile_take_drill {
namespace {

namespace DM = coop::dev::drill_marker;

const char* const kArmNames[] = {"off", "alone", "hand", "vacuum", "last", "away", "join", "broom", "brick", "plate", "plate_alone"};

bool g_stopped = false;

// A token is the sender's slot (4 bits), the word (4 bits) and a value (24 bits). A word's first token carries its count.
constexpr uint32_t kValueMask = 0xFFFFFF;

struct Partial {
    uint8_t word = 0;
    uint32_t left = 0;
    std::vector<uint32_t> args;
};
struct Stored {
    detail::Word word;
    detail::Msg msg;
};
Partial g_part[coop::net::kMaxPeers];
std::vector<Stored> g_inbox;
uint32_t g_read = 0;

void Pump() {
    while (g_read < DM::Count(DM::Tag::kPileTake)) {
        const uint32_t t = DM::TokenAt(DM::Tag::kPileTake, g_read++);
        const int slot = static_cast<int>(t >> 28);
        const uint8_t word = static_cast<uint8_t>((t >> 24) & 0xF);
        const uint32_t value = t & kValueMask;
        if (slot >= coop::net::kMaxPeers) continue;
        Partial& p = g_part[slot];
        if (p.left == 0) {
            p.word = word;
            p.left = value;
            p.args.clear();
        } else {
            p.args.push_back(value);
            --p.left;
        }
        if (p.left == 0) g_inbox.push_back({static_cast<detail::Word>(p.word), {slot, p.args}});
    }
}

std::vector<uint32_t> Tokens(int slot, detail::Word w, const std::vector<uint32_t>& args) {
    const uint32_t head = (static_cast<uint32_t>(slot) << 28) | (static_cast<uint32_t>(w) << 24);
    std::vector<uint32_t> out;
    out.push_back(head | static_cast<uint32_t>(args.size()));
    for (uint32_t a : args) out.push_back(head | (a & kValueMask));
    return out;
}

}  // namespace

namespace detail {

Arm TheArm() {
    static const Arm arm = [] {
        const std::string v = coop::config::ResolveEnum(::coop::config_registry::rows::pile_take_drill);
        for (int i = 1; i < static_cast<int>(sizeof(kArmNames) / sizeof(kArmNames[0])); ++i)
            if (v == kArmNames[i]) return static_cast<Arm>(i);
        return Arm::Off;
    }();
    return arm;
}

void Say(const char* fmt, ...) {
    char buf[600];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    UE_LOGI("pile_take: %s %s", kArmNames[static_cast<int>(TheArm())], buf);
}

void Verdict(Outcome o, const char* fmt, ...) {
    if (g_stopped) return;
    char why[320];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(why, sizeof(why), fmt, ap);
    va_end(ap);
    g_stopped = true;
    const char* const arm = kArmNames[static_cast<int>(TheArm())];
    if (o == Outcome::Pass) UE_LOGI("pile_take: %s PASS: %s", arm, why);
    else UE_LOGW("pile_take: %s %s: %s", arm, o == Outcome::Fail ? "FAIL" : "INVALID", why);
    coop::rig_verdict::Say("pile_take", o, "%s: %s", arm, why);
}

bool Stopped() { return g_stopped; }

uint64_t NowMs() {
    using namespace std::chrono;
    return static_cast<uint64_t>(duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
}

void SendToHost(coop::net::Session& s, Word w, const std::vector<uint32_t>& args) {
    const int slot = coop::players::Registry::Get().LocalPeerId();
    for (uint32_t t : Tokens(slot, w, args)) DM::Send(s, DM::Tag::kPileTake, t);
}

void SendToGuest(coop::net::Session& s, int slot, Word w, const std::vector<uint32_t>& args) {
    for (uint32_t t : Tokens(0, w, args)) DM::SendToSlot(s, slot, DM::Tag::kPileTake, t);
}

bool TakeMsg(Word w, Msg& out, int slot) {
    Pump();
    for (auto it = g_inbox.begin(); it != g_inbox.end(); ++it) {
        if (it->word != w || (slot >= 0 && it->msg.slot != slot)) continue;
        out = it->msg;
        g_inbox.erase(it);
        return true;
    }
    return false;
}

uint32_t Cm(float v) { return static_cast<uint32_t>(static_cast<int32_t>(std::lround(v))) & kValueMask; }

float FromCm(uint32_t v) {
    const int32_t n = (v & 0x800000u) ? static_cast<int32_t>(v) - 0x1000000 : static_cast<int32_t>(v);
    return static_cast<float>(n);
}

}  // namespace detail

void Tick(coop::net::Session* session) {
    const detail::Arm arm = detail::TheArm();
    if (arm == detail::Arm::Off || !session || g_stopped) return;
    const bool host = session->role() == coop::net::Role::Host;
    // A host alone has no peer connected; every other arm is between connected peers.
    const bool alone = arm == detail::Arm::Alone || arm == detail::Arm::PlateAlone;
    if (alone ? !(host && session->running()) : !session->connected()) return;
    static const bool s_open = [] {
        coop::dev::drill_marker::Enable();
        return true;
    }();
    (void)s_open;
    if (arm == detail::Arm::PlateAlone) detail::PlateAloneTick();
    else if (host) detail::HostTick(*session);
    else detail::GuestTick(*session);
}

void OnDisconnect() {
    if (detail::TheArm() == detail::Arm::Off) return;
    g_stopped = false;
    g_inbox.clear();
    for (Partial& p : g_part) p = Partial{};
    g_read = DM::Count(DM::Tag::kPileTake);
    detail::HostReset();
    detail::GuestReset();
    detail::PlateAloneReset();
}

void NoteWireSpawn(const coop::net::PropSpawnPayload& p, int senderSlot) {
    if (detail::TheArm() == detail::Arm::Off || senderSlot != 0) return;
    detail::GuestNoteSpawn(p);
}

}  // namespace coop::dev::pile_take_drill
