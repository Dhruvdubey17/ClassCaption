#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace classcaption {

enum class Backend : std::uint8_t { coreml, metal, cpu };

// Every tunable lives here, so switching model or backend is a config edit, never a code change.
// Fields are grouped by meaning, not packed by size: there is one Config per run.
struct Config { // NOLINT(clang-analyzer-optin.performance.Padding)
    Backend backend = Backend::coreml;
    std::filesystem::path live_model = "models/ggml-large-v3-turbo-q5_0.bin";
    std::filesystem::path final_model = "models/ggml-large-v3-q5_0.bin";
    // Only the live model has a Core ML encoder downloaded, so the after-class pass uses the GPU.
    Backend final_backend = Backend::metal;
    std::filesystem::path vad_model = "models/ggml-silero-v6.2.0.bin";
    std::string language = "en";
    float vad_threshold = 0.5F;
    int step_ms = 1000;
    // Cutoff of the high-pass filter ahead of voice detection, so fan and room hum don't open
    // speech. Whisper hears the filtered audio too. 0 turns it off.
    int highpass_hz = 0;
    // When on, a PI controller resizes step_ms after every pass to hold the processing delay near
    // target_delay_ms, so slower hardware takes bigger, rarer passes instead of falling behind.
    // step_ms is then where it starts.
    bool adaptive_step = false;
    int target_delay_ms = 2000;
    float kp = 0.3F;
    float ki = 0.1F;
    std::filesystem::path output_dir = "lectures";
    bool save_audio = true;
    bool show_window = true;
    // A WAV file to caption instead of the microphone, played at real-time speed.
    std::filesystem::path input;
    // false feeds `input` as fast as captioning keeps up. Captions come out the same, because
    // passes are triggered by the amount of audio, not the clock. Used for accuracy runs.
    bool realtime_input = true;
    // When set, logs when each word appeared on screen, for measuring caption delay.
    std::filesystem::path event_log;
    // When set, the window saves a frame every 200 ms into this folder and closes itself once the
    // audio has ended. Used to make the README screenshot and demo.
    std::filesystem::path frames_dir;
    // Where `classcaption serve` listens for JSON-RPC commands.
    std::filesystem::path control_socket = "classcaption.sock";
};

// The settings a running session can change between passes, through the control socket.
struct LiveSettings {
    float vad_threshold = 0.0F;
    int highpass_hz = 0;
    bool adaptive_step = false;
    int target_delay_ms = 0;
};

LiveSettings live_settings(const Config& config);

class ConfigError : public std::runtime_error {
  public:
    using std::runtime_error::runtime_error;
};

// Reads `key = value` lines on top of the defaults. `#` starts a comment line.
Config parse_config(std::string_view text);

// Applies `--key value` or `--key=value` arguments on top of an existing config.
Config apply_args(Config config, std::span<const std::string> args);

// Removes `--config <file>` or `--config=<file>` from args. The config file must be read before
// the other flags are applied on top of it.
std::pair<std::optional<std::filesystem::path>, std::vector<std::string>>
take_config_flag(std::span<const std::string> args);

} // namespace classcaption
