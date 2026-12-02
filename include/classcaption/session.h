#pragma once

#include "classcaption/audio_source.h"
#include "classcaption/config.h"
#include "classcaption/pipeline.h"
#include "classcaption/rpc.h"

#include <filesystem>
#include <memory>
#include <span>
#include <string>

namespace classcaption {

// The microphone, or config.input played as config.realtime_input says.
std::unique_ptr<AudioSource> open_source(const Config& config);

// The caption engine behind `classcaption serve`. The models load once, then each start() runs a
// new session on a worker thread until stop() or the end of the input. Every method is called
// from the one control thread.
class LiveSession {
  public:
    struct Status {
        bool running = false;
        int step_ms = 0;
        int delay_ms = 0;
        int words = 0;       // final words so far this session
        std::string caption; // the newest line: its final words, then the draft
    };

    explicit LiveSession(Config config);
    ~LiveSession();
    LiveSession(const LiveSession&) = delete;
    LiveSession& operator=(const LiveSession&) = delete;
    LiveSession(LiveSession&&) = delete;
    LiveSession& operator=(LiveSession&&) = delete;

    // Captions `input`, or config.input when it is empty (the microphone when both are). Throws if
    // a session is already running or the input can't be opened.
    void start(const std::filesystem::path& input);
    // Ends the running session, if any, once its captions are saved.
    void stop();

    [[nodiscard]] Status status() const;
    [[nodiscard]] LiveSettings settings() const { return live_settings(config_); }
    // Applies `--key value` arguments to the live settings, including a running session's.
    // Throws ConfigError, changing nothing, when one is bad.
    void change_settings(std::span<const std::string> args);

  private:
    // What one session owns: its files, sinks, audio source and worker thread.
    struct Run;

    Config config_;
    Pipeline pipeline_;
    std::unique_ptr<Run> run_; // the current or last session
};

// The control socket's methods, all acting on `session`: session.start, session.stop, status,
// settings.get and settings.set.
RpcMethods control_methods(LiveSession& session);

} // namespace classcaption
