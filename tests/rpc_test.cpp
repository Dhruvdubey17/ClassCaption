#include "classcaption/rpc.h"

#include <doctest.h>
#include <nlohmann/json.hpp>
#include <optional>
#include <stdexcept>
#include <string>

using namespace std;
using namespace classcaption;
using json = nlohmann::json;

namespace {

RpcMethods test_methods() {
    return {
        {"add",
         [](const json& params) {
             if (!params.contains("a") || !params.contains("b")) {
                 throw InvalidParams("add needs a and b");
             }
             return json(params["a"].get<int>() + params["b"].get<int>());
         }},
        {"ping", [](const json& /*params*/) { return json("pong"); }},
        {"fail", [](const json& /*params*/) -> json { throw runtime_error("already running"); }},
    };
}

json reply_to(const string& request) {
    const optional<string> reply = handle_rpc(request, test_methods());
    REQUIRE(reply.has_value());
    return json::parse(reply.value_or(""));
}

int rpc_error_code(const json& reply) {
    return reply.at("error").at("code").get<int>();
}

} // namespace

TEST_CASE("a call gets its result back under the same id") {
    const json reply =
        reply_to(R"({"jsonrpc":"2.0","id":7,"method":"add","params":{"a":2,"b":3}})");
    CHECK(reply == json{{"jsonrpc", "2.0"}, {"id", 7}, {"result", 5}});
}

TEST_CASE("params are optional") {
    CHECK(reply_to(R"({"jsonrpc":"2.0","id":"x","method":"ping"})").at("result") == "pong");
}

TEST_CASE("text that is not JSON is a parse error") {
    const json reply = reply_to("{not json");
    CHECK(rpc_error_code(reply) == kRpcParseError);
    CHECK(reply.at("id").is_null());
}

TEST_CASE("JSON that is not a JSON-RPC 2.0 request is an invalid request") {
    CHECK(rpc_error_code(reply_to("[1, 2]")) == kRpcInvalidRequest);
    CHECK(rpc_error_code(reply_to(R"({"jsonrpc":"1.0","id":1,"method":"ping"})")) ==
          kRpcInvalidRequest);
    CHECK(rpc_error_code(reply_to(R"({"jsonrpc":"2.0","id":1})")) == kRpcInvalidRequest);
    CHECK(rpc_error_code(reply_to(R"({"jsonrpc":"2.0","id":1,"method":4})")) == kRpcInvalidRequest);
    CHECK(rpc_error_code(reply_to(R"({"jsonrpc":"2.0","id":1,"method":"ping","params":3})")) ==
          kRpcInvalidRequest);
    CHECK(rpc_error_code(reply_to(R"({"jsonrpc":"2.0","id":[1],"method":"ping"})")) ==
          kRpcInvalidRequest);
}

TEST_CASE("an unknown method is method not found") {
    const json reply = reply_to(R"({"jsonrpc":"2.0","id":1,"method":"sesion.start"})");
    CHECK(rpc_error_code(reply) == kRpcMethodNotFound);
    CHECK(reply.at("id") == 1);
}

TEST_CASE("bad params are invalid params, with the method's message") {
    const json reply = reply_to(R"({"jsonrpc":"2.0","id":1,"method":"add","params":{"a":1}})");
    CHECK(rpc_error_code(reply) == kRpcInvalidParams);
    CHECK(reply.at("error").at("message") == "add needs a and b");
}

TEST_CASE("a method that fails is a server error, with its message") {
    const json reply = reply_to(R"({"jsonrpc":"2.0","id":1,"method":"fail"})");
    CHECK(rpc_error_code(reply) == kRpcServerError);
    CHECK(reply.at("error").at("message") == "already running");
}

TEST_CASE("a notification runs but gets no reply") {
    CHECK_FALSE(handle_rpc(R"({"jsonrpc":"2.0","method":"ping"})", test_methods()).has_value());
}
