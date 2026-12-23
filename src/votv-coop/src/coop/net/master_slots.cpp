// coop/net/master_slots.cpp -- see coop/net/master_slots.h.

#include "coop/net/master_slots.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/endpoint_log.h"
#include "coop/net/protocol.h"   // kOfficialMaster, kSignalingPort
#include "ue_wrap/core/log.h"

#include <cstdlib>
#include <mutex>
#include <set>
#include <string_view>

namespace coop::net::master_slots {
namespace {

// The old list's entry that stood for the official masters.
constexpr const char* kOldDefaultToken = "default";

std::string Trim(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && (s[a] == ' ' || s[a] == '\t')) ++a;
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t')) --b;
    return s.substr(a, b - a);
}

bool EqualsNoCase(const std::string& a, const std::string& b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        char x = a[i], y = b[i];
        if (x >= 'A' && x <= 'Z') x = static_cast<char>(x - 'A' + 'a');
        if (y >= 'A' && y <= 'Z') y = static_cast<char>(y - 'A' + 'a');
        if (x != y) return false;
    }
    return true;
}

// The Public slot's address is the one every earlier release pins: old and new builds meet on it.
static_assert(std::string_view(kOfficialMaster) == "master.multivoid.dev:10443",
              "the Public slot must stay on the address every earlier release pins");

// An address without anything after its port, the way the HTTP client dials it (it drops a path).
std::string WithoutPath(const std::string& url) {
    const size_t scheme = url.find("://");
    const size_t from = scheme == std::string::npos ? 0 : scheme + 3;
    const size_t slash = url.find('/', from);
    return slash == std::string::npos ? url : url.substr(0, slash);
}

// Which slot produced `url`: the Custom slot's address wins when it is set and equal (case aside, a path
// dropped), then the Public slot's stored one, else the player typed it. Pure.
online_services::Origin OriginFor(const std::string& url, const std::string& publicUrl,
                                  const std::string& customUrl) {
    const std::string u = WithoutPath(Trim(url));
    if (u.empty()) return online_services::Origin::Typed;
    if (!customUrl.empty() && EqualsNoCase(u, WithoutPath(customUrl))) return online_services::Origin::Custom;
    if (!publicUrl.empty() && EqualsNoCase(u, WithoutPath(publicUrl))) return online_services::Origin::Public;
    return online_services::Origin::Typed;
}

// Whether a contact to `url` is a Public one while the switch is off, from the facts alone. Pure.
bool ServicesOffDecide(bool on, const std::string& url, OffReason chosenReason, online_services::Origin origin) {
    if (on) return false;
    if (url.empty()) return chosenReason == OffReason::OnlineServicesOff;
    return origin == online_services::Origin::Public;
}

// A master address's host: the scheme and any path dropped, then everything before the port.
std::string HostOf(const std::string& url) {
    std::string s = WithoutPath(url);
    const size_t scheme = s.find("://");
    if (scheme != std::string::npos) s = s.substr(scheme + 3);
    const size_t colon = s.rfind(':');
    if (colon != std::string::npos) s.resize(colon);
    return s;
}

// Empty when the address is one the HTTP client dials as meant; otherwise what is wrong. A stricter
// subset of http_client.cpp's grammar: an optional http:// or https://, a host, and the port a
// master always names. The client dials an unknown scheme as TLS with a warning, which for a
// configured address is a typo worth refusing, and it drops a path, which WithoutPath has already
// done here.
std::string AddressProblem(const std::string& url) {
    std::string s = url;
    const size_t scheme = s.find("://");
    if (scheme != std::string::npos) {
        std::string proto = s.substr(0, scheme);
        for (char& c : proto) if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
        if (proto != "http" && proto != "https") return "an unknown scheme";
        s = s.substr(scheme + 3);
    }
    for (char c : s)
        if (static_cast<unsigned char>(c) <= ' ' || c == 0x7F) return "a space in the address";
    const size_t colon = s.rfind(':');
    if (colon == std::string::npos || colon == 0) return "no host:port";
    const std::string port = s.substr(colon + 1);
    if (port.empty() || port.size() > 5 || port.find_first_not_of("0123456789") != std::string::npos)
        return "a bad port";
    const unsigned long n = std::strtoul(port.c_str(), nullptr, 10);
    if (n == 0 || n > 65535) return "a bad port";
    return {};
}

struct State {
    std::vector<Slot> slots;
    int selected = kOfficialIndex;
    bool fromEnv = false;   // the Custom address is the environment's (a test's), not the player's
    bool rejected[2] = {false, false};   // the slot's address was set but not one the client can dial
};
std::once_flag g_once;
std::mutex g_mu;
State g_state;

// Un-gated and pure, at Init: a wrong verdict here does not crash, it silently drops a player's
// master or shows one that cannot be dialled, which reads as a network fault.
void RunSelftest() {
    struct Case {
        const char* text; const char* url; size_t rejected; const char* what;
    };
    static const Case kCases[] = {
        {"", "", 0, "no Custom address: the slot is empty and nothing is wrong"},
        {"  ", "", 0, "blanks are no address"},
        {"my.host:10443", "my.host:10443", 0, "host:port is a Custom master (TLS)"},
        {"http://127.0.0.1:5555", "http://127.0.0.1:5555", 0, "an http:// opt-down"},
        {"http://127.0.0.1:5555/v1", "http://127.0.0.1:5555", 0, "a path is dropped"},
        {" my.host:1 ", "my.host:1", 0, "blanks around the address are dropped"},
        {"my.host", "", 1, "an address without a port"},
        {"ftp://h:1", "", 1, "an unknown scheme"},
        {"h:99999", "", 1, "a port out of range"},
        {"my host:1", "", 1, "a space in the address"},
    };
    int bad = 0;
    for (const Case& c : kCases) {
        std::string rej;
        const std::vector<Slot> got = Compose(c.text, &rej);
        const bool ok = got.size() == 2 && got[0].label == kOfficialLabel &&
                        got[0].url == kOfficialMaster && got[1].label == kCustomLabel &&
                        got[1].url == c.url && rej.empty() == (c.rejected == 0);
        if (!ok) {
            UE_LOGE("master_slots selftest FAIL: %s -- '%s' gave Custom '%s'%s", c.what, c.text,
                    got.size() == 2 ? got[1].url.c_str() : "(no slots)", rej.empty() ? "" : " (rejected)");
            ++bad;
        }
    }
    struct OldCase { const char* list; const char* first; const char* what; const char* label = ""; };
    static const OldCase kOld[] = {
        {"default", "", "the token alone names no custom master"},
        {"USA=master.multivoid.dev:10443,EU=master2.multivoid.dev:10443", "", "the old official list"},
        {"default,Home=my.host:10443", "my.host:10443", "a master of one's own after the token", "Home"},
        {"Home=my.host:10443,Other=o.host:1", "my.host:10443", "the first of two", "Home"},
        {"http://127.0.0.1:5555", "http://127.0.0.1:5555", "a bare address"},
        {"A=h:1/v1", "h:1", "a path is dropped", "A"},
        {"A=h,B=h2:2", "h2:2", "an entry that is no address is skipped", "B"},
        {"", "", "an empty list"},
    };
    for (const OldCase& c : kOld) {
        std::string gotLabel;
        const std::string got = FirstCustomOfOldList(c.list, &gotLabel);
        if (got != c.first || gotLabel != c.label) {
            UE_LOGE("master_slots selftest FAIL: %s -- '%s' gave '%s' labelled '%s'", c.what, c.list,
                    got.c_str(), gotLabel.c_str());
            ++bad;
        }
    }
    using online_services::Origin;
    struct OriginCase { const char* url; const char* pub; const char* custom; Origin want; const char* what; };
    static const OriginCase kOrigin[] = {
        {"master.multivoid.dev:10443", "master.multivoid.dev:10443", "", Origin::Public, "our address"},
        {"master.multivoid.dev:10443", "master.multivoid.dev:10443", "master.multivoid.dev:10443", Origin::Custom,
         "a Custom address equal to ours stays the player's"},
        {"my.host:1", "master.multivoid.dev:10443", "my.host:1", Origin::Custom, "the Custom address"},
        {"other.host:1", "master.multivoid.dev:10443", "my.host:1", Origin::Typed, "an address neither slot made"},
        {"", "master.multivoid.dev:10443", "my.host:1", Origin::Typed, "an empty address"},
        {"", "", "", Origin::Typed, "nothing set anywhere"},
        {"MASTER.Multivoid.DEV:10443", "master.multivoid.dev:10443", "", Origin::Public, "case differs"},
        {"master.multivoid.dev:10443/v1/x", "master.multivoid.dev:10443", "", Origin::Public, "a path differs"},
        {"http://my.host:1/p", "master.multivoid.dev:10443", "http://my.host:1", Origin::Custom, "scheme and path"},
        {"my.host:1", "", "my.host:1", Origin::Custom, "a Public slot with no address"},
    };
    for (const OriginCase& c : kOrigin) {
        if (OriginFor(c.url, c.pub, c.custom) != c.want) {
            UE_LOGE("master_slots selftest FAIL: %s -- '%s' gave origin %d", c.what, c.url,
                    static_cast<int>(OriginFor(c.url, c.pub, c.custom)));
            ++bad;
        }
    }
    struct OffCase { bool on; const char* url; OffReason chosen; Origin origin; bool want; const char* what; };
    static const OffCase kOff[] = {
        {false, "", OffReason::OnlineServicesOff, Origin::Typed, true, "no address, the chosen slot is Public and off"},
        {false, "", OffReason::Empty, Origin::Typed, false, "no address, the chosen slot is a Custom one with none set"},
        {false, "master.multivoid.dev:10443", OffReason::None, Origin::Public, true, "a Public address, off"},
        {true, "master.multivoid.dev:10443", OffReason::None, Origin::Public, false, "a Public address, on"},
        {false, "my.host:1", OffReason::None, Origin::Custom, false, "a Custom address, off"},
        {false, "other.host:1", OffReason::None, Origin::Typed, false, "a typed address, off"},
        {true, "", OffReason::None, Origin::Typed, false, "no address, on"},
        {true, "", OffReason::OnlineServicesOff, Origin::Typed, false, "no address, on, a stale chosen reason"},
        {false, "", OffReason::Rejected, Origin::Typed, false, "no address, the chosen slot's text was rejected"},
        {false, "", OffReason::None, Origin::Typed, false, "no address, the chosen slot has none to say"},
    };
    for (const OffCase& c : kOff) {
        if (ServicesOffDecide(c.on, c.url, c.chosen, c.origin) != c.want) {
            UE_LOGE("master_slots selftest FAIL: %s -- gave %d", c.what, c.want ? 0 : 1);
            ++bad;
        }
    }
    // The shipped composition (ServicesOffFor): the origin comes from OriginFor, not from a literal.
    struct ComposedCase {
        bool on; const char* url; const char* pub; const char* custom; OffReason chosen; bool want; const char* what;
    };
    static const ComposedCase kComposed[] = {
        {false, "master.multivoid.dev:10443", "master.multivoid.dev:10443", "", OffReason::OnlineServicesOff, true,
         "our address, off"},
        {false, "master.multivoid.dev:10443", "master.multivoid.dev:10443", "master.multivoid.dev:10443",
         OffReason::None, false, "a Custom address equal to ours, off: the player's own"},
        {false, "my.host:1", "master.multivoid.dev:10443", "my.host:1", OffReason::None, false, "the Custom address, off"},
        {true, "master.multivoid.dev:10443", "master.multivoid.dev:10443", "", OffReason::None, false, "our address, on"},
        {false, "", "master.multivoid.dev:10443", "", OffReason::OnlineServicesOff, true, "no address, Public chosen, off"},
        {false, "", "master.multivoid.dev:10443", "", OffReason::Empty, false, "no address, Custom chosen and empty"},
    };
    for (const ComposedCase& c : kComposed) {
        if (ServicesOffDecide(c.on, c.url, c.chosen, OriginFor(c.url, c.pub, c.custom)) != c.want) {
            UE_LOGE("master_slots selftest FAIL: composed, %s -- gave %d", c.what, c.want ? 0 : 1);
            ++bad;
        }
    }
    if (bad == 0)
        UE_LOGI("master_slots selftest: ALL PASS (%zu cases)",
                sizeof(kCases) / sizeof(kCases[0]) + sizeof(kOld) / sizeof(kOld[0]) +
                sizeof(kOrigin) / sizeof(kOrigin[0]) + sizeof(kOff) / sizeof(kOff[0]) +
                sizeof(kComposed) / sizeof(kComposed[0]));
}

std::mutex g_sayMu;
std::set<std::string> g_said;   // the tags said since the switch last changed

void ClearSaid() {
    std::lock_guard<std::mutex> lk(g_sayMu);
    g_said.clear();
}

void InitOnce() {
    online_services::Init();
    online_services::OnChange(&ClearSaid);   // a tag says its line again after the switch next changes
    RunSelftest();
    const auto& customRow = ::coop::config_registry::rows::net_master_custom;
    const bool fromEnv = !::coop::config::ReadEnv(customRow.row->envVar).empty();
    std::string rejected;
    std::vector<Slot> slots = Compose(::coop::config::ResolveString(customRow), &rejected);
    bool slotRejected[2] = {false, !rejected.empty()};
    if (!rejected.empty())
        UE_LOGW("master_slots: net.master_custom was skipped -- %s", rejected.c_str());
    // A lab's Public master: a test run never reaches production. Read only under the dev switch,
    // [dev] devkeys with the master switch on (what coop/dev/dev_gate::ReadDevKeys latches), which a
    // player's ini does not hold, so the label "Public" cannot be pointed elsewhere by an env
    // variable alone. An address the client cannot dial leaves the Public slot with none, so
    // nothing is contacted and each contact fails where it is made.
    const auto& overrideRow = ::coop::config_registry::rows::public_master_override;
    const bool devSwitch = ::coop::config::MasterEnabled() &&
                           ::coop::config::ResolveFlag(::coop::config_registry::rows::devkeys);
    const std::string publicOverride =
        devSwitch ? Trim(::coop::config::ResolveString(overrideRow)) : std::string();
    if (!publicOverride.empty()) {
        std::string overrideRejected;
        slots[kOfficialIndex].url = Compose(publicOverride, &overrideRejected)[kCustomIndex].url;
        if (slots[kOfficialIndex].url.empty()) {
            slotRejected[kOfficialIndex] = true;
            UE_LOGE("master_slots: %s names no usable master (%s) -- the Public slot has none this run",
                    overrideRow.row->envVar, overrideRejected.c_str());
        }
    }
    int selected = kOfficialIndex;
    if (fromEnv) {
        // A test's address is the slot shown, usable or not: a lab client must never talk to
        // production without anyone having asked. An unusable one dials nothing and fails every
        // contact where it is made, loudly.
        selected = kCustomIndex;
        if (slots[kCustomIndex].url.empty())
            UE_LOGE("master_slots: %s names no usable master -- no master is contacted this run",
                    customRow.row->envVar);
    } else {
        // An unknown label is not an error: the choice may name a slot that is gone (an ini from
        // before there were two slots, a Custom address the player has since cleared), and the
        // official one is the answer.
        const std::string want =
            Trim(::coop::config::ResolveString(::coop::config_registry::rows::net_master));
        if (!want.empty()) {
            int found = -1;
            for (size_t i = 0; i < slots.size(); ++i)
                if (EqualsNoCase(slots[i].label, want)) found = static_cast<int>(i);
            if (found == kCustomIndex && slots[kCustomIndex].url.empty())
                UE_LOGI("master_slots: net.master='%s' but net.master_custom is empty -- showing %s",
                        want.c_str(), kOfficialLabel);
            else if (found >= 0)
                selected = found;
            else
                UE_LOGI("master_slots: net.master='%s' is not a slot -- showing %s",
                        ::coop::config_registry::ValueForLog(
                            ::coop::config_registry::FindRow("net.master"), want).c_str(),
                        kOfficialLabel);
        }
    }
    // A configured address is its owner's: marked, so a report replaces it.
    UE_LOGI("master_slots: %s%s, %s (%s)%s -- showing %s", kOfficialLabel,
            publicOverride.empty() ? "" : " (the dev override)", kCustomLabel,
            slots[kCustomIndex].url.empty()
                ? "no address"
                : endpoint_log::LogEndpoint(slots[kCustomIndex].url).c_str(),
            fromEnv ? " from the environment" : "",
            slots[static_cast<size_t>(selected)].label.c_str());
    std::lock_guard<std::mutex> lk(g_mu);
    g_state.slots = std::move(slots);
    g_state.selected = selected;
    g_state.fromEnv = fromEnv;
    g_state.rejected[0] = slotRejected[0];
    g_state.rejected[1] = slotRejected[1];
}

void EnsureInit() { std::call_once(g_once, InitOnce); }

}  // namespace

std::vector<Slot> Compose(const std::string& customText, std::string* rejected) {
    std::vector<Slot> out;
    out.push_back(Slot{kOfficialLabel, kOfficialMaster, online_services::Origin::Public});
    Slot custom{kCustomLabel, std::string(), online_services::Origin::Custom};
    const std::string text = Trim(customText);
    if (!text.empty()) {
        const std::string url = WithoutPath(text);
        const std::string why = AddressProblem(url);
        if (why.empty()) custom.url = url;
        else if (rejected) *rejected = "'" + endpoint_log::LogEndpoint(text) + "': " + why;
    }
    out.push_back(std::move(custom));
    return out;
}

std::string FirstCustomOfOldList(const std::string& oldList, std::string* label) {
    if (label) label->clear();
    size_t pos = 0;
    while (pos <= oldList.size()) {
        size_t comma = oldList.find(',', pos);
        if (comma == std::string::npos) comma = oldList.size();
        std::string entry = Trim(oldList.substr(pos, comma - pos));
        pos = comma + 1;
        if (entry.empty() || EqualsNoCase(entry, kOldDefaultToken)) continue;
        const size_t eq = entry.find('=');
        const std::string url = WithoutPath(Trim(eq == std::string::npos ? entry : entry.substr(eq + 1)));
        if (!AddressProblem(url).empty()) continue;
        if (endpoint_log::IsOfficialHost(HostOf(url))) continue;
        if (label && eq != std::string::npos) *label = Trim(entry.substr(0, eq));
        return url;
    }
    return {};
}

void Init() { EnsureInit(); }

namespace {
// The slot as a contact sees it: a Public slot has no address while the switch is off. The switch is read
// per call, outside g_mu, so the slots the player set stay untouched.
Slot Visible(Slot s, bool servicesOn) {
    if (s.origin == online_services::Origin::Public && !servicesOn) s.url.clear();
    return s;
}
}  // namespace

std::vector<Slot> List() {
    EnsureInit();
    const bool on = online_services::On();
    std::lock_guard<std::mutex> lk(g_mu);
    std::vector<Slot> out = g_state.slots;
    for (Slot& s : out) s = Visible(std::move(s), on);
    return out;
}

int SelectedIndex() {
    EnsureInit();
    std::lock_guard<std::mutex> lk(g_mu);
    return g_state.selected;
}

Slot Selected() {
    EnsureInit();
    const bool on = online_services::On();
    std::lock_guard<std::mutex> lk(g_mu);
    return Visible(g_state.slots[static_cast<size_t>(g_state.selected)], on);
}

bool Select(int index) {
    EnsureInit();
    Slot chosen;
    bool fromEnv = false;
    {
        std::lock_guard<std::mutex> lk(g_mu);
        if (index < 0 || index >= static_cast<int>(g_state.slots.size())) return false;
        if (index == g_state.selected) return true;   // the slot already shown: nothing to write
        g_state.selected = index;
        chosen = g_state.slots[static_cast<size_t>(index)];
        fromEnv = g_state.fromEnv;
    }
    // A test's Custom address is not the player's: a choice made on it lasts the run, or a lab
    // click would overwrite the slot the player picked.
    if (fromEnv) {
        UE_LOGI("master_slots: showing %s for this run (the Custom address is the environment's, "
                "so net.master is left as it was)", chosen.label.c_str());
        return true;
    }
    // Outside the lock: the ini write is file I/O under the config layer's own mutex.
    if (::coop::config::SetValue(::coop::config_registry::rows::net_master, chosen.label.c_str()) ==
        ::coop::config::SetResult::Saved)
        UE_LOGI("master_slots: showing %s (remembered in net.master)", chosen.label.c_str());
    else
        UE_LOGW("master_slots: showing %s, but multivoid.ini could not remember it -- the next "
                "launch opens on the slot it had", chosen.label.c_str());
    return true;
}

OffReason Reason(int index) {
    EnsureInit();
    if (index == kOfficialIndex && !online_services::On()) return OffReason::OnlineServicesOff;
    std::lock_guard<std::mutex> lk(g_mu);
    if (index < 0 || index >= 2) return OffReason::None;
    if (g_state.rejected[index]) return OffReason::Rejected;
    if (index == kCustomIndex && g_state.slots[kCustomIndex].url.empty()) return OffReason::Empty;
    return OffReason::None;
}

online_services::Origin OriginOf(const std::string& url) {
    EnsureInit();
    std::lock_guard<std::mutex> lk(g_mu);
    return OriginFor(url, g_state.slots[kOfficialIndex].url, g_state.slots[kCustomIndex].url);
}

bool ServicesOffFor(const std::string& url) {
    EnsureInit();
    const bool on = online_services::On();
    if (on) return false;
    const OffReason chosen = Reason(SelectedIndex());
    return ServicesOffDecide(on, url, chosen, OriginOf(url));
}

bool SayIfOff(const char* tag) {
    if (Reason(SelectedIndex()) != OffReason::OnlineServicesOff) return false;
    bool first = false;
    {
        std::lock_guard<std::mutex> lk(g_sayMu);
        first = g_said.insert(tag ? tag : "(untagged)").second;
    }
    if (first) UE_LOGI("online: %s not started: online services off", tag ? tag : "(untagged)");
    return true;
}

std::string StoredUrl(int index) {
    EnsureInit();
    std::lock_guard<std::mutex> lk(g_mu);
    if (index < 0 || index >= 2) return {};
    return g_state.slots[index].url;
}

bool ChoiceIsRemembered() {
    EnsureInit();
    std::lock_guard<std::mutex> lk(g_mu);
    return !g_state.fromEnv;
}


std::string LogName(const std::string& endpoint) {
    EnsureInit();
    const std::string host = HostOf(endpoint);
    {
        std::lock_guard<std::mutex> lk(g_mu);
        for (const Slot& s : g_state.slots) {
            if (s.url.empty()) continue;
            if (EqualsNoCase(endpoint, s.url) ||
                (!host.empty() && EqualsNoCase(host, HostOf(s.url))))
                return s.label;
        }
    }
    return endpoint_log::LogEndpoint(endpoint);
}

std::string DefaultSignalingUrl() {
    // Empty with no address to take a host from (a Custom slot with none): an address of ":10000"
    // would be dialled and fail somewhere less clear than the refusal an empty one gets.
    const std::string host = HostOf(Selected().url);
    return host.empty() ? std::string() : host + ":" + std::to_string(kSignalingPort);
}

}  // namespace coop::net::master_slots
