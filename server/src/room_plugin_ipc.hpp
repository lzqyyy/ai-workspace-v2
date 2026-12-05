#pragma once

#include "common.hpp"
#include <filesystem>
#include <fstream>

#ifndef _WIN32
#include <arpa/inet.h>
#include <cerrno>
#include <fcntl.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#endif

namespace ws {

inline std::optional<std::string> read_room_plugin_file(const std::filesystem::path& path, std::size_t limit)
{
    std::error_code error;
    if (!std::filesystem::is_regular_file(std::filesystem::symlink_status(path, error))) return {};
    std::ifstream stream(path, std::ios::binary);
    std::string bytes(limit + 1, '\0');
    stream.read(bytes.data(), bytes.size());
    if (!stream.eof() || stream.bad() || stream.gcount() == 0) return {};
    bytes.resize(stream.gcount());
    return bytes;
}

inline Json invoke_deployed_room_plugin(const Json& request)
{
    const auto unavailable = [] {
        return ServiceError(500, "INTERNAL", "deployment plugin is unavailable", true);
    };
#ifdef _WIN32
    (void)request;
    throw unavailable();
#else
    static constexpr char path[] = "/run/room-plugin-ipc/runner.sock";
    struct Socket {
        int fd = socket(AF_UNIX, SOCK_STREAM, 0);
        ~Socket() { if (fd >= 0) close(fd); }
    } channel;
    if (channel.fd < 0 || fcntl(channel.fd, F_SETFD, FD_CLOEXEC) < 0 ||
        fcntl(channel.fd, F_SETFL, O_NONBLOCK) < 0) throw unavailable();
    sockaddr_un address{};
    address.sun_family = AF_UNIX;
    std::copy_n(path, sizeof(path), address.sun_path);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    const auto await = [&](short events) {
        for (;;) {
            const auto remaining = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - std::chrono::steady_clock::now());
            if (remaining.count() <= 0) throw unavailable();
            pollfd item{channel.fd, events, 0};
            const auto ready = poll(&item, 1, static_cast<int>(remaining.count()));
            if (ready > 0) return;
            if (ready == 0 || errno != EINTR) throw unavailable();
        }
    };
    if (connect(channel.fd, reinterpret_cast<sockaddr*>(&address), sizeof(address)) < 0) {
        if (errno != EINPROGRESS) throw unavailable();
        await(POLLOUT);
        int error = 0;
        socklen_t size = sizeof(error);
        if (getsockopt(channel.fd, SOL_SOCKET, SO_ERROR, &error, &size) < 0 || error != 0) throw unavailable();
    }
    const auto transfer = [&](char* bytes, std::size_t size, bool sending) {
        while (size > 0) {
            await(sending ? POLLOUT : POLLIN);
            const auto count = sending ? send(channel.fd, bytes, size, MSG_NOSIGNAL) : recv(channel.fd, bytes, size, 0);
            if (count < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)) continue;
            if (count <= 0) throw unavailable();
            bytes += count;
            size -= count;
        }
    };
    auto payload = request.dump();
    if (payload.size() > 128 * 1024) throw unavailable();
    std::uint32_t size = htonl(static_cast<std::uint32_t>(payload.size()));
    transfer(reinterpret_cast<char*>(&size), sizeof(size), true);
    transfer(payload.data(), payload.size(), true);
    transfer(reinterpret_cast<char*>(&size), sizeof(size), false);
    size = ntohl(size);
    if (size == 0 || size > 16 * 1024) throw unavailable();
    payload.resize(size);
    transfer(payload.data(), payload.size(), false);
    auto response = Json::parse(payload, nullptr, false);
    if (!response.is_object() || !response.contains("result") || !response["result"].is_object()) throw unavailable();
    return std::move(response["result"]);
#endif
}

} // namespace ws
