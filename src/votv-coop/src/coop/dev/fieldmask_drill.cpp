// coop/dev/fieldmask_drill.cpp -- the record field-mask drill's arm, log, chat, verdict and land log; see
// coop/dev/fieldmask_drill.h. The owned fields are fieldmask_drill_fields.cpp, the steps _host and _peers.
//
// The three peers order their steps with drill_chat lines, each led by the "fmk " tag. The host judges every arm and says the
// verdict (rig: VERDICT fieldmask-<arm>); a client reports what it read in a chat line, the observer says the moment it reads a
// forged value. Every step waits on an event it reads (a land of a record, a line), and a bound only says INVALID.

#include "coop/dev/fieldmask_drill.h"
#include "fieldmask_drill_detail.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_chat.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/roster.h"
#include "coop/props/prop_save_data.h"

#include "ue_wrap/core/log.h"

#include <cstdarg>
#include <cstdio>
#include <string>
#include <vector>

namespace coop::dev::fieldmask_drill::detail {

namespace DC = coop::dev::drill_chat;

namespace {

constexpr const char* kPrefix = "fmk ";
constexpr size_t kMaxLine = 90;     // a chat line's text is cut past this, so a reason is kept short
constexpr size_t kMaxLands = 128;   // the land log's ceiling: a drill's lands are a handful

bool g_done = false, g_chatArmed = false, g_observing = false;
std::vector<Land> g_lands;

char Mark() {
    switch (WhoAmI()) {
    case Who::Host:   return 'H';
    case Who::Client: return 'C';
    default:          return 'O';
    }
}

// Called inside prop_save_data's apply, after a record has been written onto `actor`: the land is the event the verdicts wait on.
void OnLand(void* actor, const std::wstring& key) {
    if (!IsSubject(actor) || g_lands.size() >= kMaxLands) return;
    Land l;
    l.key = key;
    Read(actor, l.o);
    g_lands.push_back(l);
    PeerOnLand(g_lands.back());
}

}  // namespace

int g_stepTicks = 0;

Arm ArmOf() {
    static const Arm a = [] {
        const std::string v = coop::config::ResolveEnum(::coop::config_registry::rows::fieldmask_drill);
        return v == "camera" ? Arm::Camera : v == "kerfus" ? Arm::Kerfus : v == "drop" ? Arm::Drop
               : v == "clientkeep" ? Arm::ClientKeep : Arm::Off;
    }();
    return a;
}

const char* TagOf(Arm arm) {
    switch (arm) {
    case Arm::Camera: return "fieldmask-camera";
    case Arm::Kerfus: return "fieldmask-kerfus";
    case Arm::Drop:   return "fieldmask-drop";
    case Arm::ClientKeep: return "fieldmask-clientkeep";
    default:          return "fieldmask-off";
    }
}

Who WhoAmI() {
    if (coop::roster::LocalIsHost()) return Who::Host;
    return coop::players::Registry::Get().LocalPeerId() == 2 ? Who::Observer : Who::Client;
}

void Fact(const char* fmt, ...) {
    char buf[700];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    UE_LOGI("[FIELDMASK] [%c] %s", Mark(), buf);
}

void Say(const std::string& line) { DC::Say(std::string(kPrefix) + line); }
bool Seen(const std::string& line) { return DC::SeenHas(std::string(kPrefix) + line); }
bool Rest(const std::string& prefix, std::string* out) { return DC::SeenRestOf(std::string(kPrefix) + prefix, out); }

void Go(int& step, int next) {
    step = next;
    g_stepTicks = 0;
}

bool Late(const char* why, int bound) {
    if (++g_stepTicks <= bound) return false;
    Invalid(why);
    return true;
}

void Invalid(const char* why) {
    if (g_done) return;
    if (WhoAmI() == Who::Host) {
        Verdict(coop::rig_verdict::Outcome::Invalid, "%s", why);
        return;
    }
    UE_LOGW("[FIELDMASK] [%c] INVALID %s", Mark(), why);
    std::string line = std::string(WhoAmI() == Who::Observer ? "o-invalid " : "c-invalid ") + why;
    if (line.size() > kMaxLine) line.resize(kMaxLine);
    Say(line);
    g_done = true;
}

void Verdict(coop::rig_verdict::Outcome outcome, const char* fmt, ...) {
    if (g_done) return;
    char reason[420];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(reason, sizeof(reason), fmt, ap);
    va_end(ap);
    coop::rig_verdict::Say(TagOf(ArmOf()), outcome, "%s", reason);
    Say("end");
    g_done = true;
}

int LandCount(const std::wstring& key) {
    int n = 0;
    for (const Land& l : g_lands)
        if (l.key == key) ++n;
    return n;
}

const Land* NthLand(const std::wstring& key, int n) {
    for (const Land& l : g_lands)
        if (l.key == key && --n == 0) return &l;
    return nullptr;
}

const Land* LastLand(const std::wstring& key) {
    for (size_t i = g_lands.size(); i-- > 0;)
        if (g_lands[i].key == key) return &g_lands[i];
    return nullptr;
}

namespace {

void TickImpl(coop::net::Session& session) {
    const Arm arm = ArmOf();
    if (arm == Arm::Off || g_done) return;
    if (!g_chatArmed) {
        DC::SeenHas(kPrefix);   // the first read starts the chat history
        coop::prop_save_data::dev::SetLandObserver(&OnLand);
        if (arm == Arm::ClientKeep) DeclareClaims();
        g_chatArmed = g_observing = true;
    }
    if (WhoAmI() == Who::Host) {
        std::string why;
        if (Rest("c-invalid ", &why)) {
            Verdict(coop::rig_verdict::Outcome::Invalid, "the client: %s", why.c_str());
            return;
        }
        if (Rest("o-invalid ", &why)) {
            Verdict(coop::rig_verdict::Outcome::Invalid, "the observer: %s", why.c_str());
            return;
        }
        HostStep(session);
        return;
    }
    if (Seen("end")) {
        Fact("the host ended the drill");
        g_done = true;
        return;
    }
    PeerStep(session);
}

void Reset() {
    g_done = g_chatArmed = false;
    if (g_observing) coop::prop_save_data::dev::SetLandObserver(nullptr);
    g_observing = false;
    g_stepTicks = 0;
    g_lands.clear();
    HostReset();
    PeerReset();
}

}  // namespace

}  // namespace coop::dev::fieldmask_drill::detail

namespace coop::dev::fieldmask_drill {

void Tick(coop::net::Session* session) {
    if (session) detail::TickImpl(*session);
}

void OnDisconnect() { detail::Reset(); }

}  // namespace coop::dev::fieldmask_drill
