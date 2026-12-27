// coop/net/end_reason.cpp -- see coop/net/end_reason.h.
// The precedent for publishing a reason and a code at all (Relay's README) is named in the header.

#include "coop/net/end_reason.h"

#include "l10n/mark.h"
#include "ue_wrap/core/log.h"

#include <steam/steamnetworkingtypes.h>

#include <cstdio>
#include <cstring>

namespace coop::net {
namespace {

struct Row {
    EndReason     code;
    EndReasonInfo info;
};

// One row per enumerator, the id a literal. A code's meaning lives here and nowhere else.
// The sentence is marked for the template: the end-of-session dialog looks it up where it draws it,
// and every log line, the transport close text and the host status keep this English literal.
constexpr Row kRows[] = {
    // J -- the joiner decided
    {EndReason::MasterUnreachable,   {"MV-J01", L10N_MARK("Could not reach the server list.")}},
    {EndReason::BadAddress,          {"MV-J02", L10N_MARK("The server list gave a bad address for this host.")}},
    {EndReason::JoinError,           {"MV-J03", L10N_MARK("The join failed before it started. The log has the error.")}},
    {EndReason::CouldNotStart,       {"MV-J04", L10N_MARK("Could not start the connection.")}},
    {EndReason::RetiredJoinTimedOut, {"MV-J05", "(retired)"}},
    {EndReason::ShuttingDown,        {"MV-J06", L10N_MARK("The game is shutting down.")}},
    {EndReason::GameVersionMismatch, {"MV-J07", L10N_MARK("The host plays a different version of the game.")}},
    {EndReason::HostNewer,           {"MV-J08", L10N_MARK("The host runs a newer build of the mod. Update to join.")}},
    {EndReason::HostOlder,           {"MV-J09", L10N_MARK("The host runs an older build of the mod. They need to update.")}},
    {EndReason::IdentityExchange,    {"MV-J10", L10N_MARK("Could not start the identity exchange with this host.")}},
    {EndReason::BadChallenge,        {"MV-J11", L10N_MARK("The host sent an identity challenge this build cannot read.")}},
    {EndReason::HostNotProved,       {"MV-J12", L10N_MARK("The host could not prove its identity.")}},
    {EndReason::PasswordUnbound,     {"MV-J13", L10N_MARK("This server needs a password, and nothing told this machine which host it was dialling.")}},
    {EndReason::PasswordMissing,     {"MV-J14", L10N_MARK("This server needs a password.")}},
    {EndReason::PasswordProof,       {"MV-J15", L10N_MARK("Could not compute the password proof on this machine.")}},
    {EndReason::CouldNotSendProof,   {"MV-J16", L10N_MARK("Could not send the identity proof to the host.")}},
    {EndReason::ClientBacklogFatal,  {"MV-J17", L10N_MARK("The connection fell too far behind and was closed.")}},
    {EndReason::LeftSession,         {"MV-J18", L10N_MARK("Left the session.")}},
    {EndReason::RendezvousUnreachable, {"MV-J19", L10N_MARK("This machine has no working connection to the server list, so the host could not be dialled.")}},
    {EndReason::NoRendezvousAnswer,    {"MV-J20", L10N_MARK("The host did not answer through the server list. It may be offline, or reconnecting -- try again in a minute.")}},
    {EndReason::HostWorldNotPrepared,  {"MV-J21", L10N_MARK("The host never finished preparing its world for you.")}},
    {EndReason::WorldDownloadStalled,  {"MV-J22", L10N_MARK("The download of the host's world stopped part way through.")}},
    {EndReason::HostWorldNotSent,      {"MV-J23", L10N_MARK("The host stopped sending the world it owed, or the connection stopped delivering it.")}},
    {EndReason::WorldWouldNotLoad,     {"MV-J24", L10N_MARK("The host's world would not load on this machine.")}},
    {EndReason::WorldUnusable,         {"MV-J25", L10N_MARK("The host's world arrived damaged and could not be used.")}},
    {EndReason::ProfileNotSent,        {"MV-J26", L10N_MARK("The host never sent your inventory.")}},
    {EndReason::WorldNeverSettled,     {"MV-J27", L10N_MARK("Your game loaded the world but never finished settling into it.")}},
    {EndReason::IcePolicyUnreadable,   {"MV-J28",
        L10N_MARK("Route (ICE) in multivoid.ini (net.ice) is not all or relay, or the file cannot be read, so internet "
                  "sessions are refused until it is set in Settings > Multiplayer: Connection > Route (ICE).")}},
    {EndReason::RelayWithoutServer,    {"MV-J29", L10N_MARK("Route (ICE) is set to Relay only, and this session has no relay "
                                                  "server.")}},
    {EndReason::RelayRefusesDirect,    {"MV-J30",
        L10N_MARK("This is a port forwarding game: joining it shows the host your IP. Set Route (ICE) to Direct first "
                  "to join it.")}},
    {EndReason::WorldNotLeft,          {"MV-J31", L10N_MARK("Your game could not leave this world for the main menu.")}},
    {EndReason::ScriptHooksUnavailable, {"MV-J32", L10N_MARK("Multivoid could not hook this game version where its scripts run, so it cannot match objects between players and no session can start. Check for a Multivoid update made for your game version.")}},
    {EndReason::HostJoinUnreadable,    {"MV-J33", L10N_MARK("The host sent join data this game could not read. Make sure you both run the same Multivoid build.")}},
    {EndReason::OnlineServicesOff,     {"MV-J34",
        L10N_MARK("Master server and relay are off. Turn them on in Settings > Multiplayer: Connection > Master server and "
                  "relay. Join by IP still works, and so does hosting with Port forwarding (UDP) with Show in the server "
                  "browser unticked.")}},
    {EndReason::CodeUnknown,           {"MV-J35", L10N_MARK("No game with this code on the selected server list.")}},
    {EndReason::CodeBusy,              {"MV-J36", L10N_MARK("The server list is busy, try again shortly.")}},
    {EndReason::CodeTooMany,           {"MV-J37", L10N_MARK("Too many tries. Wait a minute, then try again.")}},
    {EndReason::CodeUnsupported,       {"MV-J38", L10N_MARK("This server list does not support game codes.")}},
    {EndReason::UdpPortInUse,          {"MV-J39", L10N_MARK("Another program is using the UDP port this game hosts on.")}},
    // H -- the host decided
    {EndReason::WrongPassword,          {"MV-H01", L10N_MARK("Wrong password.")}},
    {EndReason::PasswordRequired,        {"MV-H02", L10N_MARK("This server needs a password.")}},
    {EndReason::TooManyPasswordAttempts, {"MV-H03", L10N_MARK("Too many password attempts. Try again in ten minutes.")}},
    {EndReason::HostCannotCheckPassword, {"MV-H04", L10N_MARK("The host could not check the password.")}},
    {EndReason::IdentityNotProved,       {"MV-H05", L10N_MARK("Your identity proof did not verify.")}},
    {EndReason::NoKeyIdentity,           {"MV-H06", L10N_MARK("Your connection presented no key identity.")}},
    {EndReason::IdentityChanged,         {"MV-H07", L10N_MARK("Your identity changed during the exchange.")}},
    {EndReason::MalformedHello,          {"MV-H08", L10N_MARK("The host could not read your hello.")}},
    {EndReason::DuplicateHello,          {"MV-H09", L10N_MARK("A second hello arrived on one connection.")}},
    {EndReason::ProofBeforeHello,        {"MV-H10", L10N_MARK("A proof arrived before a hello.")}},
    {EndReason::MalformedProof,          {"MV-H11", L10N_MARK("The host could not read your proof.")}},
    {EndReason::SpokeBeforeProving,      {"MV-H12", L10N_MARK("Something was sent before the identity was proved.")}},
    {EndReason::MalformedPacket,         {"MV-H13", L10N_MARK("The host received a malformed packet.")}},
    {EndReason::HostNoRandomness,        {"MV-H14", L10N_MARK("The host has no randomness to challenge with.")}},
    {EndReason::CouldNotSendChallenge,   {"MV-H15", L10N_MARK("The host could not send its challenge.")}},
    {EndReason::IdentityProofTimedOut,   {"MV-H16", L10N_MARK("The identity proof did not arrive in time.")}},
    {EndReason::TooSlowToProve,          {"MV-H17", L10N_MARK("The host was busy, and this connection was the slowest to prove itself.")}},
    {EndReason::Banned,                  {"MV-H18", L10N_MARK("You are banned from this server.")}},
    // A guest may kick and ban too: these two name nobody, and the close's own text names the maker.
    {EndReason::BannedByHost,            {"MV-H19", L10N_MARK("You were banned.")}},
    {EndReason::KickedByHost,            {"MV-H20", L10N_MARK("You were kicked.")}},
    {EndReason::HostFull,                {"MV-H21", L10N_MARK("The server is full.")}},
    {EndReason::GameVersionRefused,      {"MV-H22", L10N_MARK("The host plays a different version of the game.")}},
    {EndReason::BuildMismatch,           {"MV-H23", L10N_MARK("Your mod build differs from the host's.")}},
    {EndReason::Superseded,              {"MV-H24", L10N_MARK("A newer connection with your identity replaced this one.")}},
    {EndReason::HostStopped,             {"MV-H25", L10N_MARK("The host ended the session.")}},
    {EndReason::HostBacklogFatal,        {"MV-H26", L10N_MARK("The host closed the connection: it fell too far behind.")}},
    {EndReason::AcceptFailed,            {"MV-H27", L10N_MARK("The host could not accept the connection.")}},
    {EndReason::HostClosed,              {"MV-H28", L10N_MARK("The host closed the connection.")}},
    {EndReason::ConnectFlood,            {"MV-H29", L10N_MARK("Too many connections from you in a short time. Try again shortly.")}},
    {EndReason::UnsignedClientRefused,   {"MV-H30", L10N_MARK("This server admits only the Multivoid release build. Install it from the releases page (the whole zip).")}},
    {EndReason::ReleaseClientRefused,    {"MV-H31", L10N_MARK("This server runs an unsigned Multivoid build and admits only unsigned builds.")}},
    {EndReason::ReliableFlood,           {"MV-H32", L10N_MARK("This machine sent the host more than a player can. Wait ten minutes before joining again.")}},
    {EndReason::RepeatedRequest,         {"MV-H33", L10N_MARK("This machine asked the host for its world a second time in one visit, which this game never does.")}},
    {EndReason::RepeatedWorldReady,      {"MV-H34", L10N_MARK("This machine told the host its world was ready far more often than a join does.")}},
    {EndReason::Cremated,                {"MV-H35", L10N_MARK("You were sent to the crematorium.")}},
    {EndReason::WorldTooLarge,           {"MV-H36", L10N_MARK("The host's world is too large to download.")}},
    {EndReason::MalformedTransfer,       {"MV-H37", L10N_MARK("This machine sent the host a malformed transfer.")}},
    {EndReason::WorldNotSent,            {"MV-H38", L10N_MARK("The host could not send its world to this machine.")}},
    {EndReason::MalformedPicture,        {"MV-H39", L10N_MARK("This machine sent the host pictures an honest sender never makes.")}},
    {EndReason::MalformedJoin,           {"MV-H40", L10N_MARK("Your game sent join data this server could not read. Make sure you both run the same Multivoid build.")}},
    {EndReason::HostsOwnIdentity,        {"MV-H41", L10N_MARK("You are joining as the same player as the host, so you cannot join. Both games use the same mod folder, so the mod takes them for one player. To play as two players on one PC, give the second game a mod folder of its own (in a mod manager, another profile).")}},
    {EndReason::WispThrewYouOut,         {"MV-H42", L10N_MARK("A wisp threw you out of the game. You can join again.")}},
    {EndReason::HostWispQuit,            {"MV-H43", L10N_MARK("A wisp closed the host's game.")}},
    // Said here and never sent: this game's own choice of folder (coop/mod_data/data_place), for a host start and a join alike.
    {EndReason::FilesAway,               {"MV-H44", L10N_MARK("Your Multivoid files are not here, so you cannot host or join.")}},
    // T -- the transport decided
    {EndReason::Timeout,            {"MV-T01", L10N_MARK("No answer from the host.")}},
    {EndReason::NoRoute,            {"MV-T02", L10N_MARK("No route to the host through its firewall or router.")}},
    {EndReason::Rendezvous,         {"MV-T03", L10N_MARK("The server list could not reach the host.")}},
    {EndReason::TransportHandshake, {"MV-T04", L10N_MARK("The connection to the host could not be set up.")}},
    {EndReason::LinkLost,           {"MV-T05", L10N_MARK("The connection was lost.")}},
};

constexpr int kRowCount = static_cast<int>(sizeof(kRows) / sizeof(kRows[0]));
constexpr EndReasonInfo kNone{"", ""};

constexpr int V(EndReason e) { return static_cast<int>(e); }

// The transport's application range has room for 1000 codes; the last row stays well inside it.
constexpr int kLast = 127;
static_assert(V(EndReason::kTransportLast) <= kLast, "the code range is 1..127");
static_assert(k_ESteamNetConnectionEnd_App_Min + kLast <= k_ESteamNetConnectionEnd_App_Max,
              "every code must fit the transport's application range");
// A family that grows past its range takes the next one's codes, and the first row found would then speak for both.
static_assert(V(EndReason::kJoinerLast) < V(EndReason::kHostFirst) && V(EndReason::kHostLast) < V(EndReason::kTransportFirst),
              "a family of codes runs into the next one");
// Every enumerator has a row: the families are contiguous, so the row count is the sum of the
// three spans (the self-test below rules out a duplicated code, which is the other way to reach
// this count).
static_assert(kRowCount == (V(EndReason::kJoinerLast) - V(EndReason::kJoinerFirst) + 1) +
                               (V(EndReason::kHostLast) - V(EndReason::kHostFirst) + 1) +
                               (V(EndReason::kTransportLast) - V(EndReason::kTransportFirst) + 1),
              "an enumerator without a row in the table");

char FamilyOf(EndReason code) {
    const int v = V(code);
    if (v >= V(EndReason::kTransportFirst) && v <= V(EndReason::kTransportLast)) return 'T';
    if (v >= V(EndReason::kHostFirst) && v <= V(EndReason::kHostLast)) return 'H';
    if (v >= V(EndReason::kJoinerFirst) && v <= V(EndReason::kJoinerLast)) return 'J';
    return '\0';
}

// The two digits an id must carry: its position inside its own family, counted from one. The ids
// are hand-written literals, so without this only the LETTER was ever checked and a typo in the
// digits would ship a code that names a site nobody can find twice.
int NumberOf(EndReason code) {
    switch (FamilyOf(code)) {
    case 'J': return V(code) - V(EndReason::kJoinerFirst) + 1;
    case 'H': return V(code) - V(EndReason::kHostFirst) + 1;
    case 'T': return V(code) - V(EndReason::kTransportFirst) + 1;
    default:  return 0;
    }
}

}  // namespace

const EndReasonInfo& Describe(EndReason code) {
    for (const Row& r : kRows)
        if (r.code == code) return r.info;
    return kNone;
}

namespace {
constexpr char kMaxPlayersKey[] = "max_players=";
constexpr char kUdpPortKey[] = "udp_port=";
constexpr char kUdpPortCopy[] = " copy";
constexpr char kUdpPortProgram[] = " program=";
}  // namespace

std::string MaxPlayersDetail(int n) { return kMaxPlayersKey + std::to_string(n); }

bool ReadMaxPlayersDetail(const std::string& detail, int& n) {
    constexpr size_t kKeyLen = sizeof(kMaxPlayersKey) - 1;
    if (detail.size() <= kKeyLen || detail.size() > kKeyLen + 3 ||
        detail.compare(0, kKeyLen, kMaxPlayersKey) != 0)
        return false;
    int v = 0;
    for (size_t i = kKeyLen; i < detail.size(); ++i) {
        if (detail[i] < '0' || detail[i] > '9') return false;
        v = v * 10 + (detail[i] - '0');
    }
    n = v;
    return true;
}

std::string UdpPortDetail(int port, bool sameProgram, const std::string& program) {
    std::string out = kUdpPortKey + std::to_string(port);
    if (sameProgram) out += kUdpPortCopy;
    else if (!program.empty()) out += kUdpPortProgram + program;
    return out;
}

bool ReadUdpPortDetail(const std::string& detail, int& port, bool& sameProgram, std::string& program) {
    constexpr size_t kKeyLen = sizeof(kUdpPortKey) - 1;
    constexpr size_t kProgramLen = sizeof(kUdpPortProgram) - 1;
    if (detail.compare(0, kKeyLen, kUdpPortKey) != 0) return false;
    size_t i = kKeyLen;
    int v = 0;
    while (i < detail.size() && i < kKeyLen + 5 && detail[i] >= '0' && detail[i] <= '9') v = v * 10 + (detail[i++] - '0');
    if (i == kKeyLen) return false;
    const std::string rest = detail.substr(i);
    const bool copy = rest == kUdpPortCopy;
    const bool named = rest.size() > kProgramLen && rest.compare(0, kProgramLen, kUdpPortProgram) == 0;
    if (!rest.empty() && !copy && !named) return false;
    port = v;
    sameProgram = copy;
    program = named ? rest.substr(kProgramLen) : std::string();
    return true;
}

int ToTransportEnd(EndReason code) {
    return k_ESteamNetConnectionEnd_App_Min + static_cast<int>(code);
}

EndReason FromTransportEnd(int transportEnd) {
    if (transportEnd > k_ESteamNetConnectionEnd_App_Min &&
        transportEnd <= k_ESteamNetConnectionEnd_App_Min + kLast) {
        const auto code = static_cast<EndReason>(transportEnd - k_ESteamNetConnectionEnd_App_Min);
        return Describe(code).id[0] ? code : EndReason::HostClosed;
    }
    // The rest of the two application ranges (the bare generic code, a value no row of ours
    // carries, the exceptional range): the peer's application decided, so a host close, not a
    // transport verdict.
    if (transportEnd >= k_ESteamNetConnectionEnd_App_Min &&
        transportEnd <= k_ESteamNetConnectionEnd_AppException_Max) {
        return EndReason::HostClosed;
    }
    switch (transportEnd) {
    case k_ESteamNetConnectionEnd_Misc_Timeout:
        return EndReason::Timeout;
    case k_ESteamNetConnectionEnd_Misc_P2P_NAT_Firewall:
    case k_ESteamNetConnectionEnd_Local_P2P_ICE_NoPublicAddresses:
    case k_ESteamNetConnectionEnd_Remote_P2P_ICE_NoPublicAddresses:
        return EndReason::NoRoute;
    case k_ESteamNetConnectionEnd_Misc_P2P_Rendezvous:
        return EndReason::Rendezvous;
    case k_ESteamNetConnectionEnd_Remote_BadCrypt:
    case k_ESteamNetConnectionEnd_Remote_BadCert:
    case k_ESteamNetConnectionEnd_Remote_BadProtocolVersion:
        return EndReason::TransportHandshake;
    default:
        return EndReason::LinkLost;
    }
}

namespace end_reason {

bool RunSelftest() {
    int total = 0, pass = 0;
    auto check = [&](bool ok, const char* what, const char* id) {
        ++total;
        if (ok) { ++pass; return; }
        UE_LOGE("end_reason selftest: FAIL %s (%s)", what, id);
    };
    for (int i = 0; i < kRowCount; ++i) {
        const Row& r = kRows[i];
        check(r.info.id[0] != '\0' && r.info.text[0] != '\0', "row has an id and a sentence",
              r.info.id);
        // "MV-" then the family letter then two digits: the letter must match the value range.
        check(std::strlen(r.info.id) == 6 && std::strncmp(r.info.id, "MV-", 3) == 0 &&
                  r.info.id[3] == FamilyOf(r.code),
              "id names the family its value sits in", r.info.id);
        char want[8];
        std::snprintf(want, sizeof(want), "MV-%c%02d", FamilyOf(r.code), NumberOf(r.code));
        check(std::strcmp(r.info.id, want) == 0, "id's digits are its place in its family",
              r.info.id);
        for (int j = 0; j < i; ++j) {
            check(std::strcmp(kRows[j].info.id, r.info.id) != 0, "id is unique", r.info.id);
            check(kRows[j].code != r.code, "code has one row", r.info.id);
        }
        check(FromTransportEnd(ToTransportEnd(r.code)) == r.code,
              "code survives the transport end reason", r.info.id);
    }
    check(Describe(EndReason::None).id[0] == '\0', "None describes as empty", "MV-");
    {
        int n = 0;
        check(ReadMaxPlayersDetail(MaxPlayersDetail(16), n) && n == 16,
              "the limit's detail reads back", "MV-H21");
        n = 7;
        check(!ReadMaxPlayersDetail("max_players=", n) && !ReadMaxPlayersDetail("max_players=2x", n) &&
                  !ReadMaxPlayersDetail("no seat is free yet", n) && n == 7,
              "another cause's detail is not read as a limit", "MV-H21");
    }
    {
        int port = 0;
        bool copy = false;
        std::string program;
        check(ReadUdpPortDetail(UdpPortDetail(47621, true, ""), port, copy, program) && port == 47621 && copy && program.empty(),
              "another copy's port reads back", "MV-J39");
        check(ReadUdpPortDetail(UdpPortDetail(65535, false, "a b.exe"), port, copy, program) && port == 65535 && !copy &&
                  program == "a b.exe",
              "a program's port reads back", "MV-J39");
        check(ReadUdpPortDetail(UdpPortDetail(1, false, ""), port, copy, program) && port == 1 && !copy && program.empty(),
              "a nameless holder's port reads back", "MV-J39");
        check(!ReadUdpPortDetail("udp_port=", port, copy, program) && !ReadUdpPortDetail("udp_port=5x", port, copy, program) &&
                  !ReadUdpPortDetail(std::string(kUdpPortShutDetail) + "5", port, copy, program) && port == 1,
              "another cause's detail is not read as a held port", "MV-J39");
    }
    check(FromTransportEnd(k_ESteamNetConnectionEnd_App_Generic) == EndReason::HostClosed,
          "the bare application code reads as a host close", "MV-H28");
    check(FromTransportEnd(0) == EndReason::LinkLost, "an unknown end reads as a lost link",
          "MV-T05");
    check(FromTransportEnd(k_ESteamNetConnectionEnd_AppException_Generic) == EndReason::HostClosed,
          "an application end outside the table reads as a host close", "MV-H28");
    if (pass == total) {
        UE_LOGI("end_reason selftest: ALL PASS (%d checks, %d codes)", total, kRowCount);
        return true;
    }
    UE_LOGE("end_reason selftest: %d/%d checks passed", pass, total);
    return false;
}

}  // namespace end_reason
}  // namespace coop::net
