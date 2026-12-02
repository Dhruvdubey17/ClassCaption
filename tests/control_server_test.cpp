#include "classcaption/control_server.h"
#include "classcaption/session.h"
#include "fixtures.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <doctest.h>
#include <fstream>
#include <iterator>
#include <nlohmann/json.hpp>
#include <stdexcept>
#include <string>
#include <sys/socket.h>
#include <sys/un.h>
#include <thread>
#include <unistd.h>

using namespace std;
using namespace classcaption;
using json = nlohmann::json;

namespace {

Config test_config() {
    Config config;
    config.backend = Backend::cpu;
    config.live_model = fixtures::kTinyModel;
    config.vad_model = fixtures::kVadModel;
    config.output_dir = fixtures::temp_path("control_lectures");
    config.save_audio = false;
    return config;
}

// A control client: one connection, one JSON line out and one back per call.
class Client {
  public:
    explicit Client(const filesystem::path& socket_path) : fd_(socket(AF_UNIX, SOCK_STREAM, 0)) {
        sockaddr_un address{};
        address.sun_family = AF_UNIX;
        ranges::copy(socket_path.string(), begin(address.sun_path));
        // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): the sockets API
        if (connect(fd_, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) != 0) {
            close(fd_);
            throw runtime_error("could not connect to the control socket");
        }
    }
    ~Client() { close(fd_); }
    Client(const Client&) = delete;
    Client& operator=(const Client&) = delete;
    Client(Client&&) = delete;
    Client& operator=(Client&&) = delete;

    [[nodiscard]] json send_line(const string& line) const {
        const string request = line + '\n';
        REQUIRE(send(fd_, request.data(), request.size(), 0) == static_cast<ssize_t>(request.size()));
        string reply;
        array<char, 1> byte{};
        while (recv(fd_, byte.data(), 1, 0) == 1 && byte[0] != '\n') {
            reply += byte[0];
        }
        return json::parse(reply);
    }

    json call(const string& method, const json& params = json::object()) {
        const json reply = send_line(
            json{{"jsonrpc", "2.0"}, {"id", ++last_id_}, {"method", method}, {"params", params}}
                .dump());
        REQUIRE(reply.at("id") == last_id_);
        return reply;
    }

  private:
    int fd_;
    int last_id_ = 0;
};

} // namespace

TEST_CASE("the control socket starts, reports on and stops a live session") {
    const auto socket_path = fixtures::temp_path("control.sock");
    LiveSession session(test_config());
    atomic<bool> stop{false};
    {
        ControlServer server(socket_path, control_methods(session));
        thread serving([&] { server.serve(stop); });

        CHECK((filesystem::status(socket_path).permissions() & filesystem::perms::all) ==
              (filesystem::perms::owner_read | filesystem::perms::owner_write));
        {
            Client client(socket_path);
            const json idle = client.call("status").at("result");
            CHECK(idle.at("running") == false);
            CHECK(idle.at("step_ms") == 1000);

            const json settings = client.call("settings.set", {{"highpass_hz", 100}}).at("result");
            CHECK(settings.at("highpass_hz") == 100);
            CHECK(client.call("settings.get").at("result").at("highpass_hz") == 100);

            const json bad = client.call("settings.set", {{"highpass_hz", 9000}});
            CHECK(bad.at("error").at("code") == kRpcInvalidParams);
            CHECK(client.call("settings.set", {{"live_model", "x.bin"}})
                      .at("error")
                      .at("code") == kRpcInvalidParams);

            const json started =
                client.call("session.start", {{"input", fixtures::kJfkWav.string()}});
            CHECK(started.at("result").at("running") == true);
            CHECK(client.call("session.start").at("error").at("code") == kRpcServerError);

            const json stopped = client.call("session.stop").at("result");
            CHECK(stopped.at("running") == false);

            CHECK(client.send_line("{not json").at("error").at("code") == kRpcParseError);
        }
        stop = true;
        serving.join();
    }
    CHECK_FALSE(filesystem::exists(socket_path));
}

TEST_CASE("a session that runs to the end of its input reports its captions") {
    Config config = test_config();
    config.realtime_input = false;
    config.event_log = fixtures::temp_path("session_events.tsv");
    LiveSession session(config);
    session.start(fixtures::kJfkWav);
    for (int i = 0; i < 600 && session.status().running; ++i) {
        this_thread::sleep_for(50ms);
    }
    const LiveSession::Status status = session.status();
    CHECK_FALSE(status.running);
    CHECK(status.words >= 20);
    CHECK(status.delay_ms != 0);
    CHECK_FALSE(status.caption.empty());

    ifstream events(config.event_log);
    string text((istreambuf_iterator<char>(events)), istreambuf_iterator<char>());
    CHECK(text.find("\tpass\t") != string::npos);
}
