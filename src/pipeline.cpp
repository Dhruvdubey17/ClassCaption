#include "classcaption/pipeline.h"

#include "classcaption/ring_buffer.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <iostream>
#include <thread>

using namespace std;

namespace classcaption {
namespace {

// 30 s of audio: room for inference to fall behind briefly without the microphone dropping audio.
constexpr size_t kRingSamples = static_cast<size_t>(kSampleRate) * 30;
// Silero reacts a little after a word starts, so keep this much audio from before the trigger.
constexpr size_t kPreRollSamples = kVadFrameSamples * 6;
// A pause longer than this (16 frames of 32 ms) ends an utterance.
constexpr int kPauseFrames = 16;
// Whisper sees at most 30 s at once; cut long unbroken speech before it gets there.
constexpr size_t kMaxUtteranceSamples = static_cast<size_t>(kSampleRate) * 25;
// Limits for the adaptive step. A word turns final once two passes agree, so passes further apart
// than 3 s would leave words in draft too long.
constexpr int kMinStepMs = 500;
constexpr int kMaxStepMs = 3000;

chrono::milliseconds samples_to_ms(size_t samples) {
    return chrono::milliseconds(static_cast<int64_t>(samples) * 1000 / kSampleRate);
}

size_t ms_to_samples(int ms) {
    return static_cast<size_t>(ms) * kSampleRate / 1000;
}

PiController::Settings step_controller_settings(const Config& config) {
    return {.base = static_cast<double>(config.step_ms),
            .kp = config.kp,
            .ki = config.ki,
            .min = kMinStepMs,
            .max = kMaxStepMs};
}

} // namespace

Pipeline::Pipeline(Config config, vector<CaptionSink*> sinks)
    : config_(std::move(config)), highpass_(config_.highpass_hz, kSampleRate), vad_(config_),
      transcriber_(config_, config_.live_model), gate_(config_.vad_threshold, kPauseFrames),
      step_controller_(step_controller_settings(config_)), sinks_(std::move(sinks)) {}

void Pipeline::change_settings(const LiveSettings& settings) {
    const scoped_lock lock(settings_mutex_);
    settings_change_ = settings;
}

void Pipeline::run(AudioSource& source, const atomic<bool>& stop, WavWriter* recording) {
    start_fresh();
    RingBuffer ring(kRingSamples);
    source.start(ring);
    started_ = chrono::steady_clock::now();
    step_samples_ = ms_to_samples(config_.step_ms);
    vector<float> chunk(static_cast<size_t>(kSampleRate) / 10);

    while (!stop) {
        apply_settings_change();
        const size_t count = ring.pop(chunk);
        if (count == 0) {
            if (source.finished() && ring.size() == 0) {
                break;
            }
            this_thread::sleep_for(10ms);
            continue;
        }
        const span<float> audio = span(chunk).first(count);
        if (recording != nullptr) {
            recording->append(audio);
        }
        // After the recording, so the saved audio stays exactly what the microphone heard.
        highpass_.process(audio);

        unscored_.insert(unscored_.end(), audio.begin(), audio.end());
        for (const float probability : vad_.process(audio)) {
            const auto frame = span(unscored_).first(kVadFrameSamples);
            on_frame(frame, gate_.update(probability));
            unscored_.erase(unscored_.begin(),
                            unscored_.begin() + static_cast<ptrdiff_t>(kVadFrameSamples));
        }

        if (!utterance_.empty() && utterance_.size() - samples_at_last_pass_ >= step_samples_) {
            transcribe_pass();
        }
    }
    source.stop();
    end_utterance();
}

void Pipeline::start_fresh() {
    apply_settings_change();
    highpass_ = HighPassBiquad(config_.highpass_hz, kSampleRate);
    vad_.reset();
    gate_ = SpeechGate(config_.vad_threshold, kPauseFrames);
    stabilizer_ = Stabilizer();
    step_controller_ = PiController(step_controller_settings(config_));
    unscored_.clear();
    pre_roll_.clear();
    utterance_.clear();
    scored_samples_ = 0;
    utterance_start_ = 0;
    samples_at_last_pass_ = 0;
}

void Pipeline::apply_settings_change() {
    optional<LiveSettings> change;
    {
        const scoped_lock lock(settings_mutex_);
        change.swap(settings_change_);
    }
    if (!change) {
        return;
    }
    // Rebuild only what changed, so a new target delay doesn't cut the utterance in progress.
    if (change->vad_threshold != config_.vad_threshold) {
        config_.vad_threshold = change->vad_threshold;
        gate_ = SpeechGate(config_.vad_threshold, kPauseFrames);
    }
    if (change->highpass_hz != config_.highpass_hz) {
        config_.highpass_hz = change->highpass_hz;
        highpass_ = HighPassBiquad(config_.highpass_hz, kSampleRate);
    }
    config_.adaptive_step = change->adaptive_step;
    config_.target_delay_ms = change->target_delay_ms;
}

void Pipeline::on_frame(span<const float> frame, bool is_speech) {
    scored_samples_ += frame.size();
    if (!is_speech) {
        if (!utterance_.empty()) {
            end_utterance();
        }
        pre_roll_.insert(pre_roll_.end(), frame.begin(), frame.end());
        if (pre_roll_.size() > kPreRollSamples) {
            pre_roll_.erase(pre_roll_.begin(),
                            pre_roll_.end() - static_cast<ptrdiff_t>(kPreRollSamples));
        }
        return;
    }

    if (utterance_.empty()) {
        utterance_.swap(pre_roll_);
        utterance_start_ = scored_samples_ - frame.size() - utterance_.size();
    }
    utterance_.insert(utterance_.end(), frame.begin(), frame.end());
    if (utterance_.size() >= kMaxUtteranceSamples) {
        end_utterance();
    }
}

void Pipeline::transcribe_pass() {
    samples_at_last_pass_ = utterance_.size();
    const auto pass_started = chrono::steady_clock::now();
    vector<Word> hypothesis;
    try {
        hypothesis = transcriber_.transcribe(utterance_);
    } catch (const TranscriberError& error) {
        // One failed pass loses a second of drafts, not the lecture: report it and carry on.
        cerr << "classcaption: " << error.what() << '\n';
        return;
    }
    const Stabilizer::Update update = stabilizer_.update(hypothesis);
    const vector<Word> finalized = in_lecture_time(update.finalized);
    const vector<Word> draft = in_lecture_time(update.draft);
    for (CaptionSink* sink : sinks_) {
        if (!finalized.empty()) {
            sink->on_final(finalized);
        }
        sink->on_draft(draft);
    }
    finish_pass(pass_started);
}

void Pipeline::finish_pass(chrono::steady_clock::time_point pass_started) {
    const auto now = chrono::steady_clock::now();
    // Under real-time input the audio arrives on the wall clock, so wall time minus the audio
    // captioned so far is how far captioning trails the speaker.
    const PassStats stats{
        .step = samples_to_ms(step_samples_),
        .pass = chrono::duration_cast<chrono::milliseconds>(now - pass_started),
        .delay = chrono::duration_cast<chrono::milliseconds>(now - started_) -
                 samples_to_ms(scored_samples_),
    };
    if (config_.adaptive_step) {
        const auto error = static_cast<double>(stats.delay.count() - config_.target_delay_ms);
        step_samples_ = ms_to_samples(static_cast<int>(lround(step_controller_.update(error))));
    }
    for (CaptionSink* sink : sinks_) {
        sink->on_pass(stats);
    }
}

void Pipeline::end_utterance() {
    if (utterance_.empty()) {
        return;
    }
    if (samples_at_last_pass_ < utterance_.size()) {
        transcribe_pass();
    }
    const vector<Word> rest = in_lecture_time(stabilizer_.finish_utterance());
    for (CaptionSink* sink : sinks_) {
        if (!rest.empty()) {
            sink->on_final(rest);
        }
        sink->on_draft({});
        sink->on_pause();
    }
    utterance_.clear();
    samples_at_last_pass_ = 0;
}

vector<Word> Pipeline::in_lecture_time(vector<Word> words) const {
    const chrono::milliseconds offset = samples_to_ms(utterance_start_);
    for (Word& word : words) {
        word.start += offset;
        word.end += offset;
    }
    return words;
}

} // namespace classcaption
