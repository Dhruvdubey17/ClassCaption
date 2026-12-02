#pragma once

#include "classcaption/rpc.h"

#include <atomic>
#include <filesystem>

namespace classcaption {

// Serves JSON-RPC 2.0 on a Unix domain socket: one request per line, one reply per line. The
// socket file has mode 0600, so only this user can connect.
class ControlServer {
  public:
    // Listens at `path`, replacing a socket an earlier run left behind. Throws if it can't.
    ControlServer(std::filesystem::path path, RpcMethods methods);
    // Stops listening and removes the socket file.
    ~ControlServer();
    ControlServer(const ControlServer&) = delete;
    ControlServer& operator=(const ControlServer&) = delete;
    ControlServer(ControlServer&&) = delete;
    ControlServer& operator=(ControlServer&&) = delete;

    // Answers clients on the calling thread until `stop` is set.
    void serve(const std::atomic<bool>& stop);

  private:
    void serve_client(int client, const std::atomic<bool>& stop);

    std::filesystem::path path_;
    RpcMethods methods_;
    int listener_ = -1;
};

} // namespace classcaption
