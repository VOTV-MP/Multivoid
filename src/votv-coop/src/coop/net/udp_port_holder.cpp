// coop/net/udp_port_holder.cpp -- see coop/net/udp_port_holder.h.

#include <winsock2.h>   // before windows.h
#include <ws2tcpip.h>
#include <iphlpapi.h>

#include "coop/net/udp_port_holder.h"

#include "coop/text/utf8_codec.h"
#include "ue_wrap/core/log.h"

#include <cstring>

namespace coop::net::udp_port_holder {
namespace {

// The table of one address family. It can grow between the size query and the read, so the read is asked again with the size
// the refusal gave.
bool ReadTable(ULONG family, std::vector<unsigned char>& buf, DWORD& error) {
    DWORD size = 0;
    error = ::GetExtendedUdpTable(nullptr, &size, FALSE, family, UDP_TABLE_OWNER_PID, 0);
    for (int i = 0; i < 4 && error == ERROR_INSUFFICIENT_BUFFER; ++i) {
        buf.resize(size);
        error = ::GetExtendedUdpTable(buf.data(), &size, FALSE, family, UDP_TABLE_OWNER_PID, 0);
    }
    return error == NO_ERROR && !buf.empty();
}

// 127.x (the address is in network order), ::1, and 127.x written as an IPv6 address (::ffff:127.x).
bool LoopbackV4(DWORD addr) { return (addr & 0xFF) == 127; }

bool LoopbackV6(const unsigned char* a) {
    static const unsigned char kOne[16] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1};
    static const unsigned char kMapped[12] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xFF, 0xFF};
    return std::memcmp(a, kOne, sizeof(kOne)) == 0 || (std::memcmp(a, kMapped, sizeof(kMapped)) == 0 && a[12] == 127);
}

bool ReadRows(std::vector<Row>& rows) {
    std::vector<unsigned char> buf;
    DWORD error = NO_ERROR;
    if (!ReadTable(AF_INET, buf, error)) {
        UE_LOGW("udp_port_holder: the system's IPv4 UDP table could not be read (%lu)", error);
        return false;
    }
    const auto* v4 = reinterpret_cast<const MIB_UDPTABLE_OWNER_PID*>(buf.data());
    for (DWORD i = 0; i < v4->dwNumEntries; ++i) {
        const auto& r = v4->table[i];
        rows.push_back({ntohs(static_cast<u_short>(r.dwLocalPort)), LoopbackV4(r.dwLocalAddr), r.dwOwningPid});
    }
    buf.clear();
    if (!ReadTable(AF_INET6, buf, error)) {
        UE_LOGW("udp_port_holder: the system's IPv6 UDP table could not be read (%lu)", error);
        return false;
    }
    const auto* v6 = reinterpret_cast<const MIB_UDP6TABLE_OWNER_PID*>(buf.data());
    for (DWORD i = 0; i < v6->dwNumEntries; ++i) {
        const auto& r = v6->table[i];
        rows.push_back({ntohs(static_cast<u_short>(r.dwLocalPort)), LoopbackV6(r.ucLocalAddr), r.dwOwningPid});
    }
    return true;
}

std::wstring FileNameOf(const wchar_t* path) {
    const wchar_t* const slash = std::wcsrchr(path, L'\\');
    return slash ? slash + 1 : path;
}

// The program file of `pid`, or empty when it cannot be opened (another account's, a protected one, or gone).
std::wstring ProgramOf(uint32_t pid) {
    const HANDLE process = ::OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!process) return {};
    wchar_t path[1024];
    DWORD len = static_cast<DWORD>(sizeof(path) / sizeof(path[0]));
    const BOOL ok = ::QueryFullProcessImageNameW(process, 0, path, &len);
    ::CloseHandle(process);
    return ok ? FileNameOf(path) : std::wstring();
}

}  // namespace

std::optional<uint32_t> Find(const std::vector<Row>& rows, uint16_t port, uint32_t ownPid) {
    for (const Row& r : rows)
        if (r.port == port && !r.loopback && r.pid != ownPid) return r.pid;
    return std::nullopt;
}

std::optional<Held> Query(uint16_t port, bool countOwn) {
    std::vector<Row> rows;
    if (!ReadRows(rows)) return std::nullopt;
    // Pid 0 owns no socket, so it excludes nothing.
    const std::optional<uint32_t> pid = Find(rows, port, countOwn ? 0u : static_cast<uint32_t>(::GetCurrentProcessId()));
    if (!pid) return std::nullopt;
    Held held;
    held.pid = *pid;
    const std::wstring program = ProgramOf(*pid);
    held.program = coop::text::ToUtf8(program);
    const std::wstring own = ProgramOf(::GetCurrentProcessId());   // asked the same way as the holder's
    held.sameProgram = !program.empty() && ::_wcsicmp(program.c_str(), own.c_str()) == 0;
    return held;
}

bool RunSelftest() {
    static const bool s_result = [] {
        int pass = 0, total = 0;
        const auto check = [&](bool ok, const char* what) {
            ++total;
            if (ok) { ++pass; return; }
            UE_LOGE("udp_port_holder selftest FAIL: %s", what);
        };
        constexpr uint16_t kPort = 47621;
        constexpr uint32_t kOwn = 100, kOther = 200;
        check(!Find({}, kPort, kOwn), "an empty table leaves the port free");
        check(Find({{kPort, false, kOther}}, kPort, kOwn) == kOther, "another process's socket holds the port");
        check(!Find({{kPort, false, kOwn}}, kPort, kOwn), "our own socket does not hold it");
        check(Find({{kPort, false, kOwn}}, kPort, 0) == kOwn, "our own socket holds it when nobody is excluded");
        check(!Find({{kPort, true, kOther}}, kPort, kOwn), "a loopback socket does not hold it");
        check(!Find({{kPort + 1, false, kOther}}, kPort, kOwn), "another port's socket does not hold it");
        check(Find({{kPort, false, kOwn}, {kPort, true, 300}, {kPort, false, kOther}}, kPort, kOwn) == kOther,
              "the holder is found behind our own socket and a loopback one");
        if (pass == total) UE_LOGI("udp_port_holder selftest: PASS %d/%d", pass, total);
        else UE_LOGE("udp_port_holder selftest: %d/%d", pass, total);
        return pass == total;
    }();
    return s_result;
}

}  // namespace coop::net::udp_port_holder
