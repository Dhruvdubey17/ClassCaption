#include "classcaption/session.h"

#include "classcaption/caption_log.h"
#include "classcaption/event_log_sink.h"
#include "classcaption/file_source.h"
#include "classcaption/mic_source.h"
#include "classcaption/session_files.h"
#include "classcaption/vtt_sink.h"
#include "classcaption/wav.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <exception>
#include <format>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string_view>
#include <thread>
#include <vector>

using namespace std;
using json = nlohmann::json;

namespace classcaption {

unique_ptr<AudioSource> open_source(const Config& config) {
    if (config.input.empty()) {
        return make_unique<MicSource>();
    }
    return make_unique<FileSource>(config.input, config.realtime_input
                                                     ? FileSource::Pace::real_time
                                                     : FileSource::Pace::as_fast_as_possible);
}

struct LiveSession::Run {
    explicit Run(const Config& config)
        : files(session_files(config.output_dir, local_now())), captions(files.captions),
          source(open_source(config)) {
        if (config.save_audio) {
            recording.emplace(files.audio);
        }
        if (!config.event_log.empty()) {
            event_log.emplace(config.event_log);
        }
    }

    SessionFiles files;
    VttSink captions;
    CaptionLog log;
    optional<WavWriter> recording;
    optional<EventLogSink> event_log;
    unique_ptr<AudioSource> source;
    atomic<bool> stop{false};
    atomic<bool> finished{false};
    thread worker;
};

LiveSession::LiveSession(Config config) : config_(std::move(config)), pipeline_(config_, {}) {}

LiveSession::~LiveSession() {
    stop();
}

void LiveSession::start(const filesystem::path& input) {
    if (run_ && !run_->finished) {
        throw runtime_error("a session is already running");
    }
    stop(); // joins a session that ended on its own

    Config session_config = config_;
    if (!input.empty()) {
        session_config.input = input;
    }
    filesystem::create_directories(session_config.output_dir);
    run_ = make_unique<Run>(session_config);
    Run& run = *run_;
    vector<CaptionSink*> sinks = {&run.captions, &run.log};
    if (run.event_log) {
        sinks.push_back(&*run.event_log);
        run.event_log->mark_start();
    }
    pipeline_.set_sinks(sinks);

    run.worker = thread([this, &run] {
        try {
            pipeline_.run(*run.source, run.stop, run.recording ? &*run.recording : nullptr);
        } catch (const exception& error) {
            cerr << "classcaption: " << error.what() << '\n';
        }
        run.finished = true;
    });
}

void LiveSession::stop() {
    if (run_ && run_->worker.joinable()) {
        run_->stop = true;
        run_->worker.join();
    }
}

LiveSession::Status LiveSession::status() const {
    Status status;
    status.step_ms = config_.step_ms;
    if (!run_) {
        return status;
    }
    const CaptionLog::Snapshot snapshot = run_->log.snapshot();
    status.running = !run_->finished;
    status.words = snapshot.final_words;
    if (snapshot.last_pass) {
        status.step_ms = static_cast<int>(snapshot.last_pass->step.count());
        status.delay_ms = static_cast<int>(snapshot.last_pass->delay.count());
    }
    if (!snapshot.lines.empty()) {
        status.caption = snapshot.lines.back();
    }
    if (!snapshot.draft.empty()) {
        status.caption += (status.caption.empty() ? "" : " ") + snapshot.draft;
    }
    return status;
}

void LiveSession::change_settings(span<const string> args) {
    config_ = apply_args(config_, args);
    pipeline_.change_settings(live_settings(config_));
}

namespace {

// The settings settings.set accepts. Everything else needs a restart.
constexpr array<string_view, 4> kLiveSettingNames = {"vad_threshold", "highpass_hz",
                                                     "adaptive_step", "target_delay_ms"};

json to_json(const LiveSession::Status& status) {
    return {{"running", status.running},
            {"step_ms", status.step_ms},
            {"delay_ms", status.delay_ms},
            {"words", status.words},
            {"caption", status.caption}};
}

json to_json(const LiveSettings& settings) {
    return {{"vad_threshold", settings.vad_threshold},
            {"highpass_hz", settings.highpass_hz},
            {"adaptive_step", settings.adaptive_step},
            {"target_delay_ms", settings.target_delay_ms}};
}

// settings.set params as `--key value` arguments, so the config parser checks every value the
// same way it checks the config file.
vector<string> setting_args(const json& params) {
    if (!params.is_object()) {
        throw InvalidParams("params must be an object of settings");
    }
    vector<string> args;
    for (const auto& [key, value] : params.items()) {
        if (ranges::find(kLiveSettingNames, key) == kLiveSettingNames.end()) {
            throw InvalidParams(format("'{}' is not a setting that can change while serving", key));
        }
        if (!value.is_number() && !value.is_boolean()) {
            throw InvalidParams(format("{} must be a number or true or false", key));
        }
        args.push_back("--" + key);
        args.push_back(value.dump());
    }
    return args;
}

filesystem::path input_param(const json& params) {
    const json input = params.is_object() ? params.value("input", json("")) : json("");
    if (!input.is_string()) {
        throw InvalidParams("input must be the path of a 16 kHz mono WAV file");
    }
    return input.get<string>();
}

} // namespace

RpcMethods control_methods(LiveSession& session) {
    return {
        {"session.start",
         [&session](const json& params) {
             session.start(input_param(params));
             return to_json(session.status());
         }},
        {"session.stop",
         [&session](const json& /*params*/) {
             session.stop();
             return to_json(session.status());
         }},
        {"status", [&session](const json& /*params*/) { return to_json(session.status()); }},
        {"settings.get",
         [&session](const json& /*params*/) { return to_json(session.settings()); }},
        {"settings.set",
         [&session](const json& params) {
             try {
                 session.change_settings(setting_args(params));
             } catch (const ConfigError& error) {
                 throw InvalidParams(error.what());
             }
             return to_json(session.settings());
         }},
    };
}

} // namespace classcaption
