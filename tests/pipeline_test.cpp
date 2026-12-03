#include "classcaption/file_source.h"
#include "classcaption/pipeline.h"
#include "classcaption/wav.h"
#include "fixtures.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <doctest.h>
#include <string>
#include <thread>
#include <vector>

using namespace std;
using namespace classcaption;

namespace {

Config test_config() {
    Config config;
    config.backend = Backend::cpu;
    config.live_model = fixtures::kTinyModel;
    config.vad_model = fixtures::kVadModel;
    return config;
}

class MemorySink final : public CaptionSink {
  public:
    void on_final(span<const Word> words) override {
        finals.insert(finals.end(), words.begin(), words.end());
    }
    void on_draft(span<const Word> words) override { drafts_seen += words.empty() ? 0 : 1; }
    void on_pause() override { ++pauses; }
    void on_pass(const PassStats& stats) override { passes.push_back(stats); }

    [[nodiscard]] string normalized_text() const {
        string text;
        for (const Word& word : finals) {
            text += ' ';
            for (const char c : word.text) {
                if (isalpha(static_cast<unsigned char>(c)) != 0) {
                    text += static_cast<char>(tolower(static_cast<unsigned char>(c)));
                }
            }
        }
        return text;
    }

    vector<Word> finals;
    int drafts_seen = 0;
    int pauses = 0;
    vector<PassStats> passes;
};

size_t count_of(const string& text, const string& phrase) {
    size_t count = 0;
    for (auto at = text.find(phrase); at != string::npos; at = text.find(phrase, at + 1)) {
        ++count;
    }
    return count;
}

} // namespace

TEST_CASE("a recording becomes final captions, each word once, in lecture time") {
    MemorySink sink;
    Pipeline pipeline(test_config(), {&sink});
    FileSource source(fixtures::kJfkWav, FileSource::Pace::as_fast_as_possible);
    const atomic<bool> stop{false};
    pipeline.run(source, stop);

    const string text = sink.normalized_text();
    CHECK(count_of(text, "ask not what your country can do for you") == 1);
    CHECK(count_of(text, "fellow americans") == 1);
    CHECK(sink.pauses >= 1);
    CHECK(sink.drafts_seen >= 1);
    REQUIRE_FALSE(sink.finals.empty());
    CHECK(sink.finals.back().end <= 11'500ms);
    CHECK(ranges::is_sorted(sink.finals, {}, &Word::start));
}

TEST_CASE("the recording on disk holds every sample that was captioned") {
    const auto path = fixtures::temp_path("pipeline_recording.wav");
    MemorySink sink;
    Pipeline pipeline(test_config(), {&sink});
    FileSource source(fixtures::kJfkWav, FileSource::Pace::as_fast_as_possible);
    const atomic<bool> stop{false};
    {
        WavWriter recording(path);
        pipeline.run(source, stop, &recording);
    }
    CHECK(read_wav(path).size() == read_wav(fixtures::kJfkWav).size());
}

TEST_CASE("setting stop ends a live run promptly") {
    MemorySink sink;
    Pipeline pipeline(test_config(), {&sink});
    FileSource source(fixtures::kJfkWav, FileSource::Pace::real_time);
    atomic<bool> stop{false};

    const auto started = chrono::steady_clock::now();
    thread stopper([&stop] {
        this_thread::sleep_for(300ms);
        stop = true;
    });
    pipeline.run(source, stop);
    stopper.join();
    CHECK(chrono::steady_clock::now() - started < 5s);
}

TEST_CASE("the high-pass filter cleans what is captioned but not what is recorded") {
    const auto path = fixtures::temp_path("pipeline_highpass_recording.wav");
    Config config = test_config();
    config.highpass_hz = 100;
    MemorySink sink;
    Pipeline pipeline(config, {&sink});
    FileSource source(fixtures::kJfkWav, FileSource::Pace::as_fast_as_possible);
    const atomic<bool> stop{false};
    {
        WavWriter recording(path);
        pipeline.run(source, stop, &recording);
    }
    CHECK(count_of(sink.normalized_text(), "ask not what your country can do for you") == 1);

    const vector<float> recorded = read_wav(path);
    const vector<float> original = read_wav(fixtures::kJfkWav);
    REQUIRE(recorded.size() == original.size());
    float largest_change = 0.0F;
    for (size_t i = 0; i < recorded.size(); ++i) {
        largest_change = max(largest_change, abs(recorded[i] - original[i]));
    }
    // Writing 16-bit audio back rounds each sample by at most a step or two, never more.
    CHECK(largest_change < 1e-4F);
}

TEST_CASE("every pass reports its step, how long it took and the delay behind the audio") {
    MemorySink sink;
    Pipeline pipeline(test_config(), {&sink});
    FileSource source(fixtures::kJfkWav, FileSource::Pace::as_fast_as_possible);
    const atomic<bool> stop{false};
    const auto started = chrono::steady_clock::now();
    pipeline.run(source, stop);
    const auto run_time = chrono::steady_clock::now() - started;

    REQUIRE(sink.passes.size() >= 3);
    for (const PassStats& pass : sink.passes) {
        CHECK(pass.step == 1'000ms);
        CHECK(pass.pass > 0ms);
        // The delay is wall time minus audio time, so it lies between minus the audio's length
        // (all of it captioned at once) and the whole run (nothing captioned yet).
        CHECK(pass.delay <= run_time);
        CHECK(pass.delay > -12s);
    }
}

TEST_CASE("the adaptive step shortens while captioning runs ahead of the audio") {
    Config config = test_config();
    config.adaptive_step = true;
    // An 11 s recording can't fall a minute behind, so on any machine the delay stays under target.
    config.target_delay_ms = 60'000;
    MemorySink sink;
    Pipeline pipeline(config, {&sink});
    FileSource source(fixtures::kJfkWav, FileSource::Pace::as_fast_as_possible);
    const atomic<bool> stop{false};
    pipeline.run(source, stop);

    REQUIRE(sink.passes.size() >= 3);
    CHECK(sink.passes.front().step == 1'000ms);
    CHECK(sink.passes.back().step < 1'000ms);
    for (const PassStats& pass : sink.passes) {
        CHECK(pass.step >= 500ms);
    }
}

TEST_CASE("each run starts a fresh session, so a second run captions the whole file again") {
    MemorySink first;
    MemorySink second;
    Pipeline pipeline(test_config(), {&first});
    const atomic<bool> stop{false};
    FileSource first_source(fixtures::kJfkWav, FileSource::Pace::as_fast_as_possible);
    pipeline.run(first_source, stop);

    pipeline.set_sinks({&second});
    FileSource second_source(fixtures::kJfkWav, FileSource::Pace::as_fast_as_possible);
    pipeline.run(second_source, stop);

    REQUIRE_FALSE(second.finals.empty());
    // Not an exact match: pass boundaries follow how much audio each read returns, so a slow
    // machine can settle on a different word.
    const string kept_phrase = "ask what you can do for your country";
    CHECK(first.normalized_text().find(kept_phrase) != string::npos);
    CHECK(second.normalized_text().find(kept_phrase) != string::npos);
    // Lecture time starts again at zero.
    CHECK(second.finals.front().start == first.finals.front().start);
}

TEST_CASE("a settings change reaches the next run") {
    MemorySink sink;
    Pipeline pipeline(test_config(), {&sink});
    LiveSettings settings = live_settings(test_config());
    // Silero never scores a frame at full certainty, so nothing counts as speech.
    settings.vad_threshold = 1.0F;
    pipeline.change_settings(settings);

    FileSource source(fixtures::kJfkWav, FileSource::Pace::as_fast_as_possible);
    const atomic<bool> stop{false};
    pipeline.run(source, stop);
    CHECK(sink.finals.empty());
}

TEST_CASE("settings can change from another thread while a run is going") {
    MemorySink sink;
    Pipeline pipeline(test_config(), {&sink});
    FileSource source(fixtures::kJfkWav, FileSource::Pace::as_fast_as_possible);
    atomic<bool> stop{false};
    atomic<bool> done{false};
    thread changer([&] {
        LiveSettings settings = live_settings(test_config());
        for (int i = 0; !done; ++i) {
            settings.highpass_hz = i % 2 == 0 ? 100 : 0;
            pipeline.change_settings(settings);
            this_thread::sleep_for(5ms);
        }
    });
    pipeline.run(source, stop);
    done = true;
    changer.join();
    CHECK(count_of(sink.normalized_text(), "ask not what your country can do for you") == 1);
}
