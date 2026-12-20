// coop/dev/bug_report_drill.cpp -- see coop/dev/bug_report_drill.h.

#include "coop/dev/bug_report_drill.h"

#include "coop/bug_report/report_bundle.h"
#include "coop/comms/chat_log.h"
#include "coop/comms/chat_sync.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/peer_identity.h"
#include "coop/net/session.h"
#include "coop/net/end_reason.h"
#include "coop/player/roster.h"
#include "coop/save/save_transfer.h"
#include "coop/session/rig_verdict.h"
#include "coop/text/utf8_codec.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"  // HasAnnouncedWorldReady

#include "ue_wrap/core/log.h"

#include "miniz.h"
#include <nlohmann/json.hpp>

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace coop::dev::bug_report_drill {
namespace {

namespace BR = coop::bug_report;

enum class Mode : uint8_t { Off, On, Red, Names, NamesRed };

Mode ModeNow() {
    static const Mode mode = [] {
        const std::string v =
            coop::config::ResolveEnum(::coop::config_registry::rows::bug_report_drill);
        return v == "on"         ? Mode::On
               : v == "red"      ? Mode::Red
               : v == "names"    ? Mode::Names
               : v == "namesred" ? Mode::NamesRed
                                 : Mode::Off;
    }();
    return mode;
}

// The values planted in the log and the form: one of every class the redactor rewrites.
constexpr const char* kAddr = "203.0.113.7";
constexpr const char* kId = "5eedf00d5eedf00d5eedf00d5eedf00d";
constexpr const char* kHappened = "[report-drill] the drill describes what happened here";
constexpr int kWaitS = 60;

enum class Phase : uint8_t { Plant, Ask, Wait, Done };

Phase g_phase = Phase::Plant;
bool g_wasPaired = false;
std::string g_profileForm;  // the planted folder, as the redactor knows it
std::string g_happened;     // the form's first field, as asked
std::chrono::steady_clock::time_point g_askedAt;

void Fail(const std::string& why) {
    UE_LOGE("[REPORT-DRILL] FAIL: %s", why.c_str());
    g_phase = Phase::Done;
}

// An abort is not a measurement: the drill could not reach its verdict.
void Abort(const char* why) {
    UE_LOGW("[REPORT-DRILL] ABORT: %s", why);
    g_phase = Phase::Done;
}

bool ClientReady(coop::net::Session& s) {
    return s.connected() && coop::net_pump::HasAnnouncedWorldReady() &&
           coop::join_progress::CurrentPhase() == coop::join_progress::Phase::Idle;
}

bool ReadWhole(const std::wstring& path, std::string& out) {
    FILE* f = nullptr;
    if (::_wfopen_s(&f, path.c_str(), L"rb") != 0 || !f) return false;
    bool ok = std::fseek(f, 0, SEEK_END) == 0;
    const long size = ok ? std::ftell(f) : -1;
    ok = ok && size >= 0 && std::fseek(f, 0, SEEK_SET) == 0;
    if (ok) {
        out.resize(static_cast<size_t>(size));
        ok = std::fread(out.data(), 1, out.size(), f) == out.size();
    }
    std::fclose(f);
    return ok;
}

struct Item {
    std::string name, body;
};

const Item* Find(const std::vector<Item>& items, const char* name) {
    for (const Item& i : items)
        if (i.name == name) return &i;
    return nullptr;
}

// Opens the finished zip and judges it: prints PASS or the first failing check.
void Judge(bool host) {
    const BR::Status st = BR::GetStatus();
    std::string zip;
    if (!ReadWhole(st.zipPath, zip)) return Fail("the zip cannot be read");
    mz_zip_archive z;
    mz_zip_zero_struct(&z);
    if (!mz_zip_reader_init_mem(&z, zip.data(), zip.size(), 0)) return Fail("the zip does not open");
    std::vector<Item> items;
    const mz_uint count = mz_zip_reader_get_num_files(&z);
    for (mz_uint k = 0; k < count; ++k) {
        char name[260] = {};
        mz_zip_reader_get_filename(&z, k, name, sizeof(name));
        size_t size = 0;
        void* data = mz_zip_reader_extract_to_heap(&z, k, &size, 0);
        if (!data) {
            mz_zip_reader_end(&z);
            return Fail(std::string(name) + " cannot be extracted");
        }
        items.push_back({name, std::string(static_cast<const char*>(data), size)});
        mz_free(data);
    }
    mz_zip_reader_end(&z);

    for (const char* need : {"report.txt", "meta.json", "multivoid.log"})
        if (!Find(items, need)) return Fail(std::string(need) + " is missing");
    const nlohmann::json meta = nlohmann::json::parse(Find(items, "meta.json")->body, nullptr, false);
    if (meta.is_discarded() || !meta.is_object()) return Fail("meta.json does not parse");
    // An install with no multivoid.ini leaves it out and says so; any other absence is a failure.
    if (!Find(items, "multivoid.ini")) {
        bool notPresent = false;
        const auto left = meta.find("left_out");
        if (left != meta.end() && left->is_object()) {
            const auto why = left->find("multivoid.ini");
            notPresent = why != left->end() && why->is_string() && why->get<std::string>() == "not present";
        }
        if (!notPresent) return Fail("multivoid.ini is missing");
    }
    if (Find(items, "report.txt")->body.find(g_happened) == std::string::npos)
        return Fail("report.txt lacks the form's text");
    const std::string role = meta.value("role", std::string());
    if (role != (host ? "host" : "client")) return Fail("meta.json names the role '" + role + "'");

    struct Needle {
        const char* what;
        std::string text;
    };
    const Needle needles[] = {{"address", kAddr},
                              {"id", kId},
                              {"key", std::string(64, 'a')},
                              {"path", g_profileForm},
                              {"own id", coop::net::peer_identity::LocalGuid()}};
    for (const Item& item : items)
        for (const Needle& n : needles)
            if (!n.text.empty() && item.body.find(n.text) != std::string::npos)
                return Fail(std::string("planted ") + n.what + " in " + item.name);
    const std::string& log = Find(items, "multivoid.log")->body;
    for (const char* token : {"addr#", "player#", "key#", "%USERPROFILE%"})
        if (log.find(token) == std::string::npos)
            return Fail(std::string("multivoid.log holds no ") + token);

    UE_LOGI("[REPORT-DRILL] PASS (%u entries, %zu bytes)", static_cast<unsigned>(count), zip.size());
    g_phase = Phase::Done;
}

// ---- The names arm. One launch, both peers. Each peer prints the values it holds that name a person (inside
// marks, so the raw log shows them only where the log's own sites marked them), the host kicks the client with a
// reason, and each peer then saves two reports: the normal one and a control with the name, text and path rules
// off. tools-side judge_zips.py reads both logs and the four zips; this code only plants, saves and says where.

constexpr const char* kKickReason = "Zq7f3a kick text";
constexpr size_t kMinNeedleBytes = 5;
// The client's word that it has joined to the end and said its needles, as a chat line: the host kicks on it. The kick then
// meets a joined client, whose nick the host holds, and never a join still under way.
constexpr const char* kReadyLine = "Vx5k the client may be kicked";

enum class NPhase : uint8_t { Plant, Kick, Gone, AskNormal, WaitNormal, AskControl, WaitControl, Done };

struct NeedleRow {
    std::string key, value;
};

NPhase g_n = NPhase::Plant;
bool g_nHost = false;
int g_kickSlot = -1;
std::vector<NeedleRow> g_needles;
std::chrono::steady_clock::time_point g_nAskedAt;

void NEnd(coop::rig_verdict::Outcome outcome, const char* why) {
    coop::rig_verdict::Say("names-drill", outcome, "%s", why);
    g_n = NPhase::Done;
}

std::string EnvText(const char* name) {
    char* v = nullptr;
    size_t n = 0;
    std::string out;
    if (::_dupenv_s(&v, &n, name) == 0 && v) out = v;
    std::free(v);
    return out;
}

void Need(const char* key, const std::string& value) { g_needles.push_back({key, value}); }

bool ClientSaidReady() {
    bool said = false;
    coop::chat_log::ForEach([&](const coop::chat_log::Row& r) { said = said || r.text == kReadyLine; });
    return said;
}

void SayZip(bool control, const std::wstring& path) {
    UE_LOGI("[NAMES-DRILL] ZIP role=%s kind=%s path=%s", g_nHost ? "host" : "client", control ? "control" : "normal",
            ue_wrap::log::Text(path).c_str());
}

void TickNames(coop::net::Session* s) {
    if (g_n == NPhase::Done) return;
    namespace RV = coop::rig_verdict;
    coop::roster::Snapshot roster;
    coop::roster::GetSnapshot(roster);
    switch (g_n) {
    case NPhase::Plant: {
        if (!s || !s->running()) return;
        g_nHost = s->role() == coop::net::Role::Host;
        int others = 0;
        const coop::roster::Row* self = nullptr;
        const coop::roster::Row* other = nullptr;
        for (int i = 0; i < roster.count; ++i) {
            const coop::roster::Row& r = roster.rows[i];
            if (r.isLocal) self = &r;
            else if (g_nHost ? !r.isHost : r.isHost) { other = &r; ++others; }
        }
        if (g_nHost ? (others < 1 || !other || !ClientSaidReady()) : !ClientReady(*s)) return;
        if (!self || !other) return;
        if (BR::GetStatus().phase == BR::Phase::Building) return;
        const BR::RedactContext machine = BR::ReadThisMachine(std::string(), std::string());
        if (machine.profileForms.empty() || machine.gameForms.empty()) return NEnd(RV::Outcome::Invalid, "no profile or game folder");
        const std::string account = EnvText("USERNAME");
        const std::string game = machine.gameForms[0];
        Need(g_nHost ? "host_nick" : "client_nick", self->nick);
        Need(g_nHost ? "client_nick" : "host_nick", other->nick);
        if (g_nHost) {
            Need("lobby", coop::config::ResolveString(::coop::config_registry::rows::net_lobby_name));
            Need("desc", coop::config::ResolveString(::coop::config_registry::rows::net_description));
            Need("slot", coop::text::ToUtf8(coop::save_transfer::HostSlot()));
            Need("kick", kKickReason);
            Need("server", coop::config::ResolveString(::coop::config_registry::rows::net_server));
        }
        for (const NeedleRow& n : g_needles) {
            if (n.value.size() < kMinNeedleBytes)
                return NEnd(RV::Outcome::Invalid, ("needle " + n.key + " is empty or too short: set it in the peer's ini").c_str());
        }
        if (g_nHost) g_kickSlot = other->slot;
        // The folders go in unmarked and path-shaped, as a path in the log is: the folder rules and the rule for
        // any account's folder are what must replace them. The judge takes the account's name from this machine itself: the log
        // never holds it outside a path.
        UE_LOGI("[NAMES-DRILL] plant account path C:\\Users\\%s\\AppData\\names-drill", account.c_str());
        UE_LOGI("[NAMES-DRILL] plant profile path %s\\names-drill", machine.profileForms[0].c_str());
        UE_LOGI("[NAMES-DRILL] plant game path %s\\names-drill", game.c_str());
        for (const NeedleRow& n : g_needles)
            UE_LOGI("[NAMES-DRILL] NEEDLES %s=%s", n.key.c_str(), ue_wrap::log::Text(n.value).c_str());
        if (!g_nHost) coop::chat_sync::QueueSend(kReadyLine);
        g_n = g_nHost ? NPhase::Kick : NPhase::Gone;
        return;
    }
    case NPhase::Kick:
        if (!s || !s->Kick(g_kickSlot, coop::net::EndReason::KickedByHost, kKickReason))
            return NEnd(RV::Outcome::Invalid, "the kick was not taken");
        g_n = NPhase::Gone;
        return;
    case NPhase::Gone:
        // The host waits for its roster to lose the client; the client for its link to the host to end.
        if (g_nHost ? roster.count >= 2 : (s && s->connected())) return;
        g_n = NPhase::AskNormal;
        return;
    case NPhase::AskNormal:
    case NPhase::AskControl: {
        if (BR::GetStatus().phase == BR::Phase::Building) return;
        const bool control = g_n == NPhase::AskControl;
        BR::Form form;
        // The red types the own name into the form, which is never marked: the normal zip then holds it.
        form.happened = ModeNow() == Mode::NamesRed ? "names drill, my name is " + g_needles[0].value : "names drill: the two reports of one run";
        form.expected = "nothing";
        form.contact = "drill";
        if (!BR::Request(std::move(form), control)) return NEnd(RV::Outcome::Invalid, "the report request was refused");
        g_nAskedAt = std::chrono::steady_clock::now();
        g_n = control ? NPhase::WaitControl : NPhase::WaitNormal;
        return;
    }
    case NPhase::WaitNormal:
    case NPhase::WaitControl: {
        const bool control = g_n == NPhase::WaitControl;
        const BR::Status st = BR::GetStatus();
        if (st.phase == BR::Phase::Failed) return NEnd(RV::Outcome::Invalid, "a report failed to build");
        if (st.phase != BR::Phase::Done) {
            // A bound only says INVALID: no verdict is taken from a clock.
            if (std::chrono::steady_clock::now() - g_nAskedAt > std::chrono::seconds(kWaitS))
                NEnd(RV::Outcome::Invalid, "a report was not done in 60 s");
            return;
        }
        SayZip(control, st.zipPath);
        if (!control) {
            g_n = NPhase::AskControl;
            return;
        }
        UE_LOGI("[NAMES-DRILL] DONE role=%s", g_nHost ? "host" : "client");
        // The zips are judged outside the game (judge_zips.py reads both logs): the host says the drill ran.
        if (g_nHost) NEnd(RV::Outcome::Pass, "both reports saved; judge_zips.py decides");
        else g_n = NPhase::Done;
        return;
    }
    case NPhase::Done:
        return;
    }
}

}  // namespace

void TickFrame(coop::net::Session* session) {
    if (ModeNow() == Mode::Names || ModeNow() == Mode::NamesRed) TickNames(session);
}

void Tick(coop::net::Session* session) {
    if (ModeNow() == Mode::Off) return;
    if (ModeNow() == Mode::Names || ModeNow() == Mode::NamesRed) return;   // TickFrame's
    if (!session || !session->running()) {
        // A session that ended re-arms the host's pairing edge for the next one.
        g_wasPaired = false;
        return;
    }
    const bool host = session->role() == coop::net::Role::Host;
    bool paired = true;
    if (host) {
        // A host judges after a client has joined, and again each time one joins anew: a joiner
        // the rig relaunched re-marks the host's log, and the verdict must come after the mark.
        coop::roster::Snapshot roster;
        coop::roster::GetSnapshot(roster);
        paired = roster.count >= 2;
        if (paired && !g_wasPaired && g_phase != Phase::Plant) g_phase = Phase::Plant;
        g_wasPaired = paired;
    }
    switch (g_phase) {
    case Phase::Plant: {
        if (host ? !paired : !ClientReady(*session)) return;
        // A request still running is not this drill's to refuse: the next one waits for it.
        if (BR::GetStatus().phase == BR::Phase::Building) return;
        UE_LOGI("[REPORT-DRILL] plant address %s", ue_wrap::log::Addr(kAddr).c_str());
        UE_LOGI("[REPORT-DRILL] plant id %s", kId);
        UE_LOGI("[REPORT-DRILL] plant key gen:%s", std::string(64, 'a').c_str());
        const BR::RedactContext machine = BR::ReadThisMachine(std::string(), std::string());
        if (machine.profileForms.empty()) return Fail("no profile folder");
        g_profileForm = machine.profileForms[0];
        UE_LOGI("[REPORT-DRILL] plant path %s\\report-drill", g_profileForm.c_str());
        g_phase = Phase::Ask;
        return;
    }
    case Phase::Ask: {
        // The red puts the address in the player's own words, which are never marked: the zip's
        // report.txt then holds it and the judge must fail.
        g_happened = ModeNow() == Mode::Red ? std::string(kHappened) + " at " + kAddr : kHappened;
        BR::Form form;
        form.happened = g_happened;
        form.expected = "nothing";
        form.contact = "drill";
        if (!BR::Request(std::move(form))) return Fail("request refused");
        g_askedAt = std::chrono::steady_clock::now();
        g_phase = Phase::Wait;
        return;
    }
    case Phase::Wait: {
        const BR::Status st = BR::GetStatus();
        if (st.phase == BR::Phase::Done) return Judge(host);
        if (st.phase == BR::Phase::Failed) return Fail("bundle failed: " + st.error);
        if (std::chrono::steady_clock::now() - g_askedAt > std::chrono::seconds(kWaitS))
            return Abort("the bundle not done in 60 s");
        return;
    }
    case Phase::Done:
        return;
    }
}

}  // namespace coop::dev::bug_report_drill
