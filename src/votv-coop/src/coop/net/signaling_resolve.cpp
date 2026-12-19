// coop/net/signaling_resolve.cpp -- the signaling server's one DNS lookup; see signaling_client.h

// Winsock before any header that may pull in windows.h (steamnetworkingtypes.h does).
#include <winsock2.h>
#include <ws2tcpip.h>

#include "signaling_client.h"

#include "coop/net/endpoint_log.h"
#include "ue_wrap/core/log.h"

#include <cstring>

namespace coop::net {

// getaddrinfo once, on the constructing thread; the result is cached for reconnects.
void SignalingClient::ResolveServerAddr() {
    // The backstop, before the one DNS call: resolved_ stays false and Create returns null.
    if (!online_services::MayContact(origin_, {"signaling", sessionOwned_})) return;
    addrinfo hints{};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_protocol = IPPROTO_TCP;
    addrinfo* res = nullptr;
    const int gai = getaddrinfo(host_.c_str(), service_.c_str(), &hints, &res);
    if (gai != 0 || !res) {
        UE_LOGW("signaling: getaddrinfo('%s') failed (%d)",
                endpoint_log::LogEndpoint(endpoint_log::JoinHostPort(host_, service_)).c_str(),
                gai);
        if (res) freeaddrinfo(res);
        resolved_ = false;
        return;
    }
    resolvedFamily_ = res->ai_family;
    resolvedLen_ = static_cast<int>(res->ai_addrlen);
    const size_t n = res->ai_addrlen < sizeof(resolvedAddr_) ? res->ai_addrlen
                                                             : sizeof(resolvedAddr_);
    std::memcpy(resolvedAddr_, res->ai_addr, n);
    resolved_ = true;
    freeaddrinfo(res);
    UE_LOGI("signaling: resolved %s (family=%d)",
            endpoint_log::LogEndpoint(endpoint_log::JoinHostPort(host_, service_)).c_str(),
            resolvedFamily_);
}

}  // namespace coop::net
