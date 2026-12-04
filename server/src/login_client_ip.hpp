#pragma once

#include "common.hpp"

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#endif

namespace ws {

inline std::optional<std::string> canonical_login_ip(std::string value)
{
    value = trim(std::move(value));
    if (value.size() >= INET6_ADDRSTRLEN || value.find('\0') != std::string::npos) return std::nullopt;
    in_addr ipv4{};
    in6_addr ipv6{};
    char output[INET6_ADDRSTRLEN];
    if (inet_pton(AF_INET, value.c_str(), &ipv4) == 1 && inet_ntop(AF_INET, &ipv4, output, sizeof output))
        return output;
    if (inet_pton(AF_INET6, value.c_str(), &ipv6) != 1) return std::nullopt;
    if (IN6_IS_ADDR_V4MAPPED(&ipv6))
        return inet_ntop(AF_INET, ipv6.s6_addr + 12, output, sizeof output) ? std::optional<std::string>(output) : std::nullopt;
    return inet_ntop(AF_INET6, &ipv6, output, sizeof output) ? std::optional<std::string>(output) : std::nullopt;
}

inline std::vector<std::string> trusted_login_proxies(const std::string& config)
{
    std::vector<std::string> result;
    if (config.empty()) return result;
    for (const auto& address : split(config, ',')) {
        const auto ip = canonical_login_ip(address);
        if (!ip) throw std::runtime_error("TRUSTED_LOGIN_PROXIES must contain exact IP addresses");
        result.push_back(*ip);
    }
    return result;
}

inline std::string login_client_ip(const std::string& peer, const std::string& forwarded,
                                   const std::vector<std::string>& trusted)
{
    const auto address = canonical_login_ip(peer).value_or(peer);
    if (std::find(trusted.begin(), trusted.end(), address) == trusted.end()) return address;
    // The trusted hop sets X-Forwarded-For to its client or appends the socket peer as the last entry.
    const auto comma = forwarded.rfind(',');
    return canonical_login_ip(comma == std::string::npos ? forwarded : forwarded.substr(comma + 1)).value_or(address);
}

} // namespace ws
