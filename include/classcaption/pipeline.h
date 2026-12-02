#pragma once

#include "classcaption/audio_source.h"
#include "classcaption/biquad.h"
#include "classcaption/caption_sink.h"
#include "classcaption/config.h"
#include "classcaption/pi_controller.h"
#include "classcaption/speech_gate.h"
#include "classcaption/stabilizer.h"
#include "classcaption/transcriber.h"
#include "classcaption/vad.h"
#include "classcaption/wav.h"

#include <atomic>
#include <chrono>
#include <cstddef>
#include <mutex>
#include <optional>
#include <span>
#include <vector>

namespace classcaption {

// Audio in, captions out. Speech is cut into utterances at pauses; each utterance is
// re-transcribed every config.step_ms of new audio and stabilized, so sinks get a fresh draft on
// every pass and final words once two passes agree. With config.adaptive_step on, the step grows
// or shrinks after each pass to hold the delay near config.target_delay_ms.
class Pipeline {
  public:
    Pipeline(Config config, std::vector<CaptionSink*> sinks);

    // Runs on the calling thread until the source has finished and all its audio is captioned, or
    // until `stop` is set. Every sample is also appended to `recording` when one is given. Each
    // run is a new session: nothing carries over from the one before.
    void run(AudioSource& source, const std::atomic<bool>& stop, WavWriter* recording = nullptr);

    // Replaces the sinks for the next run. Only call it between runs.
    void set_sinks(std::vector<CaptionSink*> sinks) { sinks_ = std::move(sinks); }

    // Safe to call from any thread. A running session picks the change up before its next chunk
    // of audio; otherwise the next run starts with it.
    void change_settings(const LiveSettings& settings);

  private:
    // Clears everything left from an earlier run.
    void start_fresh();
    void apply_settings_change();
    void on_frame(std::span<const float> frame, bool is_speech);
    void transcribe_pass();
    // Times the pass that just ran, resizes the step if adaptive, and tells the sinks.
    void finish_pass(std::chrono::steady_clock::time_point pass_started);
    void end_utterance();
    [[nodiscard]] std::vector<Word> in_lecture_time(std::vector<Word> words) const;

    Config config_;
    HighPassBiquad highpass_;
    Vad vad_;
    Transcriber transcriber_;
    SpeechGate gate_;
    PiController step_controller_;
    Stabilizer stabilizer_;
    std::vector<CaptionSink*> sinks_;

    std::vector<float> unscored_;  // audio waiting for its VAD score
    std::vector<float> pre_roll_;  // the most recent non-speech audio
    std::vector<float> utterance_; // audio of the utterance in progress
    std::size_t scored_samples_ = 0;
    std::size_t utterance_start_ = 0;
    std::size_t samples_at_last_pass_ = 0;
    std::size_t step_samples_ = 0;                  // new audio that triggers the next pass
    std::chrono::steady_clock::time_point started_; // when the audio began arriving

    std::mutex settings_mutex_;
    std::optional<LiveSettings> settings_change_; // guarded by settings_mutex_
};

} // namespace classcaption
