#pragma once

#include <functional>
#include <map>
#include <nlohmann/json.hpp>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>

namespace classcaption {

// One JSON-RPC method. It gets the request's params (an empty object when there are none) and
// returns the result. Throwing InvalidParams answers with that error code; any other exception
// becomes a server error carrying its message.
using RpcMethod = std::function<nlohmann::json(const nlohmann::json& params)>;
using RpcMethods = std::map<std::string, RpcMethod, std::less<>>;

class InvalidParams : public std::runtime_error {
  public:
    using std::runtime_error::runtime_error;
};

// The standard JSON-RPC 2.0 error codes, plus one server error for methods that fail.
inline constexpr int kRpcParseError = -32700;
inline constexpr int kRpcInvalidRequest = -32600;
inline constexpr int kRpcMethodNotFound = -32601;
inline constexpr int kRpcInvalidParams = -32602;
inline constexpr int kRpcServerError = -32000;

// Answers one JSON-RPC 2.0 request. Returns the response, or nothing for a notification (a
// request without an id), which gets no reply.
std::optional<std::string> handle_rpc(std::string_view request, const RpcMethods& methods);

} // namespace classcaption
