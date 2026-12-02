#include "classcaption/rpc.h"

#include <exception>

using namespace std;
using json = nlohmann::json;

namespace classcaption {
namespace {

bool is_valid_id(const json& id) {
    return id.is_string() || id.is_number() || id.is_null();
}

// shortcut: batch requests (a JSON array of calls) are rejected as invalid, add them if a client
// ever needs more than one call per line.
bool is_request(const json& message) {
    if (!message.is_object()) {
        return false;
    }
    const bool version_ok = message.contains("jsonrpc") && message.at("jsonrpc") == "2.0";
    const bool method_ok = message.contains("method") && message.at("method").is_string();
    const bool id_ok = !message.contains("id") || is_valid_id(message.at("id"));
    const bool params_ok = !message.contains("params") || message.at("params").is_object() ||
                           message.at("params").is_array();
    return version_ok && method_ok && id_ok && params_ok;
}

json error_response(const json& id, int code, string_view message) {
    return {{"jsonrpc", "2.0"}, {"id", id}, {"error", {{"code", code}, {"message", message}}}};
}

// Bad UTF-8 in a message is replaced rather than thrown, so one odd string can't break a reply.
string to_line(const json& response) {
    return response.dump(-1, ' ', false, json::error_handler_t::replace);
}

} // namespace

optional<string> handle_rpc(string_view request, const RpcMethods& methods) {
    const json message = json::parse(request, nullptr, /*allow_exceptions=*/false);
    if (message.is_discarded()) {
        return to_line(error_response(nullptr, kRpcParseError, "parse error"));
    }
    if (!is_request(message)) {
        const json id = message.is_object() ? message.value("id", json()) : json();
        return to_line(error_response(is_valid_id(id) ? id : json(), kRpcInvalidRequest,
                                      "invalid request"));
    }

    const json id = message.value("id", json());
    const bool is_notification = !message.contains("id");
    const auto reply = [&](const json& response) -> optional<string> {
        if (is_notification) {
            return nullopt;
        }
        return to_line(response);
    };

    const auto method = methods.find(message.at("method").get_ref<const string&>());
    if (method == methods.end()) {
        return reply(error_response(id, kRpcMethodNotFound, "method not found"));
    }
    try {
        const json result = method->second(message.value("params", json::object()));
        return reply({{"jsonrpc", "2.0"}, {"id", id}, {"result", result}});
    } catch (const InvalidParams& error) {
        return reply(error_response(id, kRpcInvalidParams, error.what()));
    } catch (const exception& error) {
        return reply(error_response(id, kRpcServerError, error.what()));
    }
}

} // namespace classcaption
