#include "classcaption/control_server.h"

#include <algorithm>
#include <array>
#include <cerrno>
#include <format>
#include <optional>
#include <poll.h>
#include <stdexcept>
#include <string>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <system_error>
#include <unistd.h>

using namespace std;

namespace classcaption {
namespace {

// How often a waiting server looks at `stop`.
constexpr int kPollMs = 100;
// No control command is anywhere near this long, so a longer line means a confused client.
constexpr size_t kMaxRequestBytes = size_t{64} * 1024;
constexpr int kListenBacklog = 4;

#ifdef MSG_NOSIGNAL
constexpr int kSendFlags = MSG_NOSIGNAL; // a client hanging up mid-reply must not kill the server
#else
constexpr int kSendFlags = 0; // macOS has no MSG_NOSIGNAL; SO_NOSIGPIPE is set per client instead
#endif

[[noreturn]] void fail(string_view step) {
    throw system_error(errno, generic_category(), format("control socket: {} failed", step));
}

// Closes a file descriptor when it goes out of scope.
class ClosesOnExit {
  public:
    explicit ClosesOnExit(int fd) : fd_(fd) {}
    ~ClosesOnExit() { close(fd_); }
    ClosesOnExit(const ClosesOnExit&) = delete;
    ClosesOnExit& operator=(const ClosesOnExit&) = delete;
    ClosesOnExit(ClosesOnExit&&) = delete;
    ClosesOnExit& operator=(ClosesOnExit&&) = delete;

  private:
    int fd_;
};

bool wait_readable(int fd) {
    pollfd waiting{.fd = fd, .events = POLLIN, .revents = 0};
    return poll(&waiting, 1, kPollMs) > 0;
}

bool send_line(int client, string line) {
    line += '\n';
    for (size_t sent = 0; sent < line.size();) {
        const ssize_t count = send(client, line.data() + sent, line.size() - sent, kSendFlags);
        if (count <= 0) {
            return false;
        }
        sent += static_cast<size_t>(count);
    }
    return true;
}

sockaddr_un socket_address(const filesystem::path& path) {
    sockaddr_un address{};
    address.sun_family = AF_UNIX;
    const string native = path.string();
    if (native.size() >= sizeof(address.sun_path)) {
        throw runtime_error(format("control socket path is too long: {}", native));
    }
    ranges::copy(native, begin(address.sun_path));
    return address;
}

} // namespace

ControlServer::ControlServer(filesystem::path path, RpcMethods methods)
    : path_(std::move(path)), methods_(std::move(methods)) {
    const sockaddr_un address = socket_address(path_);
    // A socket left by a run that crashed would make bind fail.
    if (filesystem::is_socket(path_)) {
        filesystem::remove(path_);
    }
    listener_ = socket(AF_UNIX, SOCK_STREAM, 0);
    if (listener_ < 0) {
        fail("socket");
    }
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): the sockets API takes sockaddr
    const auto* const generic = reinterpret_cast<const sockaddr*>(&address);
    // shortcut: the socket exists with default permissions until the chmod right after bind;
    // create it inside a 0700 directory if that moment ever matters.
    const bool listening = ::bind(listener_, generic, sizeof(address)) == 0 &&
                           chmod(path_.c_str(), S_IRUSR | S_IWUSR) == 0 &&
                           listen(listener_, kListenBacklog) == 0;
    if (!listening) {
        const int error = errno;
        close(listener_);
        errno = error;
        fail("listen");
    }
}

ControlServer::~ControlServer() {
    close(listener_);
    error_code ignored;
    filesystem::remove(path_, ignored);
}

void ControlServer::serve(const atomic<bool>& stop) {
    while (!stop) {
        if (!wait_readable(listener_)) {
            continue;
        }
        const int client = accept(listener_, nullptr, nullptr);
        if (client < 0) {
            continue;
        }
        const ClosesOnExit closes(client);
#ifdef SO_NOSIGPIPE
        const int on = 1;
        setsockopt(client, SOL_SOCKET, SO_NOSIGPIPE, &on, sizeof(on));
#endif
        serve_client(client, stop);
    }
}

// shortcut: one client at a time, so a client that stays connected holds up the next one. The
// status bridge connects once per request, which is all this needs; add a thread per client if
// several long-lived clients appear.
void ControlServer::serve_client(int client, const atomic<bool>& stop) {
    string pending;
    array<char, 4096> buffer{};
    while (!stop) {
        if (!wait_readable(client)) {
            continue;
        }
        const ssize_t received = recv(client, buffer.data(), buffer.size(), 0);
        if (received <= 0) {
            return; // the client hung up
        }
        pending.append(buffer.data(), static_cast<size_t>(received));
        for (size_t newline = pending.find('\n'); newline != string::npos;
             newline = pending.find('\n')) {
            const string request = pending.substr(0, newline);
            pending.erase(0, newline + 1);
            const optional<string> reply = handle_rpc(request, methods_);
            if (reply && !send_line(client, *reply)) {
                return;
            }
        }
        if (pending.size() > kMaxRequestBytes) {
            return;
        }
    }
}

} // namespace classcaption
