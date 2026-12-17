// coop/world/holiday_sync.cpp -- see coop/world/holiday_sync.h.

#include "coop/world/holiday_sync.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/session.h"
#include "coop/session/world_load_episode.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/devices/atv.h"
#include "ue_wrap/engine/world_identity.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/world/game_mode.h"
#include "ue_wrap/world/world_singleton.h"

#include <atomic>
#include <cctype>
#include <string>
#include <utility>

namespace coop::holiday_sync {
namespace {

namespace sg = ue_wrap::script_gate;
namespace GM = ue_wrap::game_mode;
namespace cfg = coop::config;
namespace CR = coop::config_registry;
using coop::net::Role;
using coop::net::Session;

// The gamemode's own date logic (no parameters; its only caller is the begin-play chain), and the ATV's begin play, whose body
// writes the ATV's april1st from its own clock. Both are Blueprint bodies, seen by the script gate.
UE_FACT_FN(kRowHolidaySetJolly, "holiday_sync", L"mainGamemode_C", L"setJolly", Declared);
UE_FACT_FN(kRowHolidayAtvBegin, "holiday_sync", L"ATV_C", L"ReceiveBeginPlay", Declared);
constexpr int kTagSetJolly = 0x484F4C31;  // 'HOL1'
constexpr int kTagAtvBegin = 0x484F4C32;  // 'HOL2'

std::atomic<Session*> g_session{nullptr};
bool g_watching = false;
bool g_settledSaid = false;
// HOST: the row went back to `auto` mid-session. A subscriber never sets a row, so the next host tick resolves it again.
std::atomic<bool> g_resolveAgain{false};
// HOST: this process wrote an explicit set into the host's gamemode, so its flags may not be the date's any more.
std::atomic<bool> g_wroteExplicit{false};
// Each defect said once per process: a row's text cannot change what a load does twice.
bool g_saidAuto = false, g_saidUnknown = false, g_saidNoFields = false;

// holiday_sync_off and holiday_atv_off, the drill's red arms (coop/dev/holiday_drill): never set. The client keeps its own
// setJolly body, or the ATV its own april1st.
bool SyncOff() {
    static const bool off = cfg::ResolveFlag(CR::rows::holiday_sync_off);
    return off;
}
bool AtvOff() {
    static const bool off = cfg::ResolveFlag(CR::rows::holiday_atv_off);
    return off;
}

bool IsClientSession() {
    Session* const s = g_session.load(std::memory_order_acquire);
    return s && s->running() && s->role() == Role::Client;
}

bool IsHostSession() {
    Session* const s = g_session.load(std::memory_order_acquire);
    return s && s->running() && s->role() == Role::Host;
}

std::string Lower(std::string_view v) {
    std::string out;
    for (const char c : v) out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    return out;
}

std::string_view Trim(std::string_view v) {
    while (!v.empty() && std::isspace(static_cast<unsigned char>(v.front()))) v.remove_prefix(1);
    while (!v.empty() && std::isspace(static_cast<unsigned char>(v.back()))) v.remove_suffix(1);
    return v;
}

// CLIENT: the set the HOST sent, and only that: the session layer's value of the row. This install's own runtime, environment or
// ini value never stands in for it. Auto when the layer holds no row yet, or holds `auto`: no host set.
Parsed HostSentSet(GM::Holidays& out, std::string& text) {
    text.clear();
    if (!cfg::SessionLayerValue(CR::rows::world_holidays, text)) return Parsed::Auto;
    return ParseText(text, out);
}

// HOST: the row as the host's own session holds it.
Parsed HostRowSet(GM::Holidays& out, std::string& text) {
    text = cfg::ResolveString(CR::rows::world_holidays);
    return ParseText(text, out);
}

void SayUnknown(const std::string& text) {
    if (g_saidUnknown) return;
    g_saidUnknown = true;
    UE_LOGW("holiday_sync: world.holidays '%s' names no holiday set (none, or halloween, christmas, easter, april1st "
            "separated by commas) -- it is treated as auto (said once)",
            CR::ValueForLog(CR::FindRow("world.holidays"), text).c_str());
}

// CLIENT, PRE of the gamemode's setJolly: the host's set replaces the body. This body runs inside the gamemode's begin play,
// before the game mode has said anything: its pin is pushed after the pin that holds the level-name switch and loadObjects,
// so it runs first (ExecuteUbergraph_mainGamemode, setJolly at 28137 after the pin of 26624), and the world's kind is
// Unknown whatever the world is, the menu's and preLoad's included, and `editor` is not set yet. So the kind cannot say
// whose world this is; the session's own fact does: the join's world load is pending (the request that awaits this world's
// loadObjects, coop/session/world_load_episode), or the world already reads Gameplay. A world the game says is not
// gameplay, or an undecided one no join is loading (the menu, preLoad), is nobody's world and does not take the set.
sg::Verdict OnSetJollyPre(const sg::Call& call) {
    if (SyncOff() || !call.object || !IsClientSession()) return sg::Verdict::Run;
    const ue_wrap::world_identity::WorldKind kind = ue_wrap::world_identity::KindOfWorldOf(call.object);
    if (kind == ue_wrap::world_identity::WorldKind::Other) return sg::Verdict::Run;
    if (kind != ue_wrap::world_identity::WorldKind::Gameplay && !coop::world_load_episode::AwaitingSaveReplay())
        return sg::Verdict::Run;
    GM::Holidays set;
    std::string text;
    const Parsed p = HostSentSet(set, text);
    if (p == Parsed::Auto) {
        if (!g_saidAuto) {
            g_saidAuto = true;
            UE_LOGE("holiday_sync: this client holds no host set at its setJolly (the host's row did not arrive before the world "
                    "loaded, or arrived as `auto`); the game's own date logic runs (said once)");
        }
        return sg::Verdict::Run;
    }
    if (p == Parsed::Unknown) {
        SayUnknown(text);
        return sg::Verdict::Run;
    }
    if (!GM::WriteHolidays(call.object, set)) {
        if (!g_saidNoFields) {
            g_saidNoFields = true;
            UE_LOGE("holiday_sync: the gamemode's holiday flags do not resolve -- the game's own date logic runs (said once)");
        }
        return sg::Verdict::Run;
    }
    UE_LOGI("holiday_sync: this client's setJolly replaced by the host's set '%s'", FormatSet(set).c_str());
    return sg::Verdict::Cancel;
}

// CLIENT, POST of the ATV's begin play: the body wrote its own april1st from this machine's clock; the world's replaces it.
void OnAtvBeginPost(const sg::Call& call) {
    if (AtvOff() || !call.object || !IsClientSession()) return;
    GM::Holidays set;
    std::string text;
    if (HostSentSet(set, text) != Parsed::Set) return;  // the PRE said why, once
    if (!ue_wrap::atv::SetApril1st(call.object, set.april1st))
        UE_LOGW("holiday_sync: an ATV declares no april1st -- its own date's stands");
}

// HOST, game thread: write `set` into the host's own gamemode when it differs from what the gamemode holds, and remember that
// the flags are no longer the date's, so a later `auto` runs the date logic again before it publishes them.
void WriteExplicit(void* gm, const GM::Holidays& set) {
    GM::Holidays has;
    if (GM::ReadHolidays(gm, has) && has == set) return;
    if (!GM::WriteHolidays(gm, set)) return;
    g_wroteExplicit.store(true, std::memory_order_release);
    UE_LOGI("holiday_sync: the host's gamemode now holds '%s'", FormatSet(set).c_str());
}

// HOST, game thread: the row changed (a `/set`, or the resolved set going into the session layer). An explicit set is written
// into the host's own gamemode at once; `auto`, and a text that is no set, are resolved again on the next host tick.
void OnRowChanged() {
    if (!IsHostSession()) return;
    GM::Holidays set;
    std::string text;
    const Parsed p = HostRowSet(set, text);
    if (p != Parsed::Set) {
        if (p == Parsed::Unknown) SayUnknown(text);
        g_resolveAgain.store(true, std::memory_order_release);
        return;
    }
    void* const gm = ue_wrap::world_singleton::Gamemode();
    if (gm && ue_wrap::world_identity::KindOfWorldOf(gm) == ue_wrap::world_identity::WorldKind::Gameplay) WriteExplicit(gm, set);
}

// HOST, game thread, once per session life and again when the row returns to `auto` (or holds a text that is no set): `auto`
// becomes the set the host's own date gives, an explicit set goes into the host's gamemode. The world is loaded before its
// session starts (harness/world_boot.cpp). False while no gameplay gamemode is up: asked again.
bool ResolveHostRow(bool dateAgain) {
    void* const gm = ue_wrap::world_singleton::Gamemode();
    if (!gm || ue_wrap::world_identity::KindOfWorldOf(gm) != ue_wrap::world_identity::WorldKind::Gameplay) {
        static bool s_said = false;
        if (!std::exchange(s_said, true))
            UE_LOGW("holiday_sync: no gameplay gamemode yet at the host's session start -- world.holidays is resolved when one is up (said once)");
        return false;
    }
    GM::Holidays set;
    std::string text;
    const Parsed p = HostRowSet(set, text);
    if (p == Parsed::Set) {
        WriteExplicit(gm, set);
        return true;
    }
    if (p == Parsed::Unknown) SayUnknown(text);
    // `auto` means the host's date. When the flags may hold an explicit set (written now or earlier in this process), the game's
    // own date logic runs again first: the Blueprint's setJolly, called by us (our watch lets the host's call run), whose "Holidays
    // DISABLED" hint shows on the host when the game rules turn holidays off, as in single player. It then leaves the flags at
    // their defaults, so they are cleared first.
    if (dateAgain || g_wroteExplicit.load(std::memory_order_acquire)) {
        if (!GM::WriteHolidays(gm, GM::Holidays{}) || !GM::CallSetJolly(gm)) {
            UE_LOGE("holiday_sync: the host's setJolly did not dispatch -- world.holidays stays as it is");
            return true;
        }
        g_wroteExplicit.store(false, std::memory_order_release);
    }
    if (!GM::ReadHolidays(gm, set)) {
        UE_LOGE("holiday_sync: the host's holiday flags do not read -- world.holidays stays `auto` and a joiner runs its own date");
        return true;
    }
    const std::string resolved = FormatSet(set);
    if (cfg::SetForSession(CR::rows::world_holidays, resolved.c_str()) == cfg::SetResult::Refused)
        UE_LOGE("holiday_sync: the session layer refused the resolved set '%s'", resolved.c_str());
    else
        UE_LOGI("holiday_sync: world.holidays=auto resolved to the host's own '%s'", resolved.c_str());
    return true;
}

}  // namespace

Parsed ParseText(std::string_view text, GM::Holidays& out) {
    const std::string whole = Lower(Trim(text));
    if (whole == "auto") return Parsed::Auto;
    if (whole == "none") {
        out = GM::Holidays{};
        return Parsed::Set;
    }
    GM::Holidays h;
    size_t from = 0;
    while (true) {
        const size_t comma = whole.find(',', from);
        const std::string_view name = Trim(std::string_view(whole).substr(from, comma == std::string::npos ? comma : comma - from));
        if (name == "halloween") h.halloween = true;
        else if (name == "christmas") h.christmas = true;
        else if (name == "easter") h.easter = true;
        else if (name == "april1st") h.april1st = true;
        else return Parsed::Unknown;
        if (comma == std::string::npos) break;
        from = comma + 1;
    }
    out = h;
    return Parsed::Set;
}

std::string FormatSet(const GM::Holidays& h) {
    std::string out;
    const auto add = [&out](bool on, const char* name) {
        if (!on) return;
        if (!out.empty()) out.push_back(',');
        out += name;
    };
    add(h.halloween, "halloween");
    add(h.christmas, "christmas");
    add(h.easter, "easter");
    add(h.april1st, "april1st");
    return out.empty() ? "none" : out;
}

void Install(Session* session) {
    g_session.store(session, std::memory_order_release);
    if (!g_watching && sg::IsInstalled() && sg::WatchName(kRowHolidaySetJolly, kTagSetJolly, &OnSetJollyPre, nullptr) &&
        sg::WatchName(kRowHolidayAtvBegin, kTagAtvBegin, nullptr, &OnAtvBeginPost)) {
        g_watching = true;
        UE_LOGI("holiday_sync: watching setJolly and the ATV's begin play -- a client's world takes the host's holidays");
    }
    // Registered is not live: the names resolve on this tick until both have, and a watch that settled dead leaves the client
    // on its own date, which is said once.
    if (g_watching && !g_settledSaid) sg::ResolvePendingNames();
    if (g_watching && !g_settledSaid && sg::NameWatchSettled(kRowHolidaySetJolly, kTagSetJolly) &&
        sg::NameWatchSettled(kRowHolidayAtvBegin, kTagAtvBegin)) {
        g_settledSaid = true;
        if (!sg::NameWatchLive(kRowHolidaySetJolly, kTagSetJolly) || !sg::NameWatchLive(kRowHolidayAtvBegin, kTagAtvBegin))
            UE_LOGE("holiday_sync: a watch is dead (setJolly or the ATV's begin play) -- a client's world keeps its own date's holidays");
    }
}

void HostTick(Session& session) {
    if (!session.running() || session.role() != Role::Host) return;
    // One resolve per session life: the stop count moves with each end, so a later session resolves again.
    static uint64_t s_resolvedLife = ~uint64_t{0};
    const uint64_t life = session.StopCount();
    // A `/set world.holidays auto` (or a text that is no set) is resolved here, one tick later: its delta may cross to the clients as
    // `auto` for that tick, and a client treats `auto` as no host set (HostSentSet), so it never stands in for one. A later joiner's
    // snapshot is sent after this line in the same tick, so it carries the resolved set.
    if (g_resolveAgain.exchange(false, std::memory_order_acq_rel)) ResolveHostRow(true);
    if (s_resolvedLife == life) return;
    g_session.store(&session, std::memory_order_release);
    cfg::Subscribe(CR::rows::world_holidays, &OnRowChanged);  // idempotent
    if (ResolveHostRow(false)) s_resolvedLife = life;
}

}  // namespace coop::holiday_sync
