#include "classcaption/config.h"

#include <doctest.h>
#include <fstream>
#include <sstream>

using namespace std;
using namespace classcaption;

TEST_CASE("defaults run the live model on the Neural Engine") {
    const Config config;
    CHECK(config.backend == Backend::coreml);
    CHECK(config.live_model == "models/ggml-large-v3-turbo-q5_0.bin");
    CHECK(config.save_audio);
}

TEST_CASE("config text sets values and skips comments and blank lines") {
    const Config config = parse_config(R"(
        # switch to the GPU
        backend = metal

        live_model = models/ggml-medium.en.bin
        vad_threshold = 0.6
        step_ms = 750
        save_audio = false
    )");
    CHECK(config.backend == Backend::metal);
    CHECK(config.live_model == "models/ggml-medium.en.bin");
    CHECK(config.vad_threshold == doctest::Approx(0.6));
    CHECK(config.step_ms == 750);
    CHECK_FALSE(config.save_audio);
}

TEST_CASE("command line overrides win over the config file") {
    const Config from_file = parse_config("backend = metal\nstep_ms = 750\n");
    const vector<string> args = {"--backend", "cpu", "--step_ms=500"};
    const Config config = apply_args(from_file, args);
    CHECK(config.backend == Backend::cpu);
    CHECK(config.step_ms == 500);
}

TEST_CASE("mistakes fail with a message that names the problem") {
    CHECK_THROWS_WITH_AS(parse_config("bakend = cpu"), "line 1: unknown setting 'bakend'",
                         ConfigError);
    CHECK_THROWS_WITH_AS(parse_config("\nbackend = gpu"),
                         "line 2: backend must be coreml, metal or cpu", ConfigError);
    CHECK_THROWS_WITH_AS(parse_config("step_ms = fast"), "line 1: step_ms must be a whole number",
                         ConfigError);
    CHECK_THROWS_WITH_AS(parse_config("step_ms = 0"), "line 1: step_ms must be above 0",
                         ConfigError);
    CHECK_THROWS_WITH_AS(parse_config("vad_threshold = 1.5"),
                         "line 1: vad_threshold must be between 0 and 1", ConfigError);
    CHECK_THROWS_WITH_AS(parse_config("save_audio = maybe"),
                         "line 1: save_audio must be true or false", ConfigError);
    CHECK_THROWS_WITH_AS(parse_config("backend"), "line 1: expected key = value", ConfigError);
    CHECK_THROWS_WITH_AS(apply_args(Config{}, vector<string>{"--backend"}),
                         "--backend needs a value", ConfigError);
}

TEST_CASE("the high-pass filter is off by default and takes a cutoff below 8 kHz") {
    CHECK(Config{}.highpass_hz == 0);
    CHECK(parse_config("highpass_hz = 100").highpass_hz == 100);
    CHECK_THROWS_WITH_AS(parse_config("highpass_hz = -5"),
                         "line 1: highpass_hz must be 0 (off) or a cutoff below 8000",
                         ConfigError);
    CHECK_THROWS_WITH_AS(parse_config("highpass_hz = 8000"),
                         "line 1: highpass_hz must be 0 (off) or a cutoff below 8000",
                         ConfigError);
}

TEST_CASE("the adaptive step is off by default and its controller is tunable") {
    const Config defaults;
    CHECK_FALSE(defaults.adaptive_step);
    const Config config = parse_config(R"(
        adaptive_step = true
        target_delay_ms = 3000
        kp = 0.4
        ki = 0.05
    )");
    CHECK(config.adaptive_step);
    CHECK(config.target_delay_ms == 3000);
    CHECK(config.kp == doctest::Approx(0.4));
    CHECK(config.ki == doctest::Approx(0.05));
    CHECK_THROWS_WITH_AS(parse_config("kp = 2"), "line 1: kp must be between 0 and 1",
                         ConfigError);
}

TEST_CASE("the example config file matches the defaults") {
    ifstream file(string(CLASSCAPTION_SOURCE_DIR) + "/config.example.ini");
    REQUIRE(file);
    stringstream text;
    text << file.rdbuf();
    const Config parsed = parse_config(text.str());
    const Config defaults;
    CHECK(parsed.backend == defaults.backend);
    CHECK(parsed.live_model == defaults.live_model);
    CHECK(parsed.final_model == defaults.final_model);
    CHECK(parsed.final_backend == defaults.final_backend);
    CHECK(parsed.vad_model == defaults.vad_model);
    CHECK(parsed.language == defaults.language);
    CHECK(parsed.vad_threshold == doctest::Approx(defaults.vad_threshold));
    CHECK(parsed.step_ms == defaults.step_ms);
    CHECK(parsed.highpass_hz == defaults.highpass_hz);
    CHECK(parsed.adaptive_step == defaults.adaptive_step);
    CHECK(parsed.target_delay_ms == defaults.target_delay_ms);
    CHECK(parsed.kp == doctest::Approx(defaults.kp));
    CHECK(parsed.ki == doctest::Approx(defaults.ki));
    CHECK(parsed.control_socket == defaults.control_socket);
    CHECK(parsed.output_dir == defaults.output_dir);
    CHECK(parsed.save_audio == defaults.save_audio);
    CHECK(parsed.show_window == defaults.show_window);
    CHECK(parsed.realtime_input == defaults.realtime_input);
}

TEST_CASE("input names a recording to caption; empty means the microphone") {
    CHECK(Config{}.input.empty());
    const vector<string> args = {"--input", "lecture.wav"};
    CHECK(apply_args(Config{}, args).input == "lecture.wav");
}

TEST_CASE("--config is taken out of the arguments before the rest are applied") {
    const vector<string> args = {"--backend", "cpu", "--config", "my.ini", "--step_ms=500"};
    const auto [config_file, rest] = take_config_flag(args);
    CHECK(config_file == "my.ini");
    CHECK(rest == vector<string>{"--backend", "cpu", "--step_ms=500"});

    const auto [inline_file, inline_rest] = take_config_flag(vector<string>{"--config=a.ini"});
    CHECK(inline_file == "a.ini");
    CHECK(inline_rest.empty());

    const auto [no_file, all] = take_config_flag(vector<string>{"--backend", "cpu"});
    CHECK_FALSE(no_file.has_value());
    CHECK(all.size() == 2);

    CHECK_THROWS_WITH_AS(take_config_flag(vector<string>{"--config"}), "--config needs a value",
                         ConfigError);
}

TEST_CASE("the caption window is on by default and can be turned off") {
    CHECK(Config{}.show_window);
    CHECK_FALSE(parse_config("show_window = false").show_window);
}

TEST_CASE("the after-class pass runs on the GPU unless told otherwise") {
    CHECK(Config{}.final_backend == Backend::metal);
    CHECK(parse_config("final_backend = cpu").final_backend == Backend::cpu);
}

TEST_CASE("measurement settings are off by default") {
    const Config config;
    CHECK(config.event_log.empty());
    CHECK(config.realtime_input);
    const Config fast = parse_config("realtime_input = false\nevent_log = events.tsv");
    CHECK_FALSE(fast.realtime_input);
    CHECK(fast.event_log == "events.tsv");
}

TEST_CASE("saving window frames is off unless a folder is given") {
    CHECK(Config{}.frames_dir.empty());
    CHECK(parse_config("frames_dir = docs/frames").frames_dir == "docs/frames");
}

TEST_CASE("live settings are the ones a running session can change") {
    Config config;
    config.vad_threshold = 0.7F;
    config.highpass_hz = 100;
    config.adaptive_step = true;
    config.target_delay_ms = 1500;
    const LiveSettings live = live_settings(config);
    CHECK(live.vad_threshold == doctest::Approx(0.7));
    CHECK(live.highpass_hz == 100);
    CHECK(live.adaptive_step);
    CHECK(live.target_delay_ms == 1500);
}
