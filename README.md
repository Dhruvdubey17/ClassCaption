# ClassCaption

[![CI](https://github.com/Dhruvdubey17/ClassCaption/actions/workflows/ci.yml/badge.svg)](https://github.com/Dhruvdubey17/ClassCaption/actions/workflows/ci.yml)

Live lecture captions that run entirely on a Mac, with Wi-Fi off, for students who are hard of hearing or still building their English.

![Captions appearing live: grey words are drafts that may still change, white words are final](docs/demo.gif)

The demo plays the 11-second clip that ships with whisper.cpp through the live pipeline at real-time speed, on the Neural Engine. Each line shows in grey first and turns white once two passes agree on it.

Slides: a 12-slide walkthrough of the problem, the pipeline, and the measured results is [on Google Slides](https://docs.google.com/presentation/d/1cfprAGBF7sUVt_HOfBUW-dhP32LrOrrt-qYLu8251Xs/edit?usp=sharing).

## How to run

Needs an Apple Silicon Mac, Homebrew, and about 3 GB for models.

```
brew install cmake llvm
git clone --recurse-submodules https://github.com/Dhruvdubey17/ClassCaption.git
cd ClassCaption
scripts/fetch_models.sh all
cmake -S . -B build-release -DCMAKE_BUILD_TYPE=Release
cmake --build build-release --parallel
build-release/classcaption
```

That opens the caption window and listens to the microphone. macOS asks for microphone access the first time. Close the window or press Ctrl+C to stop.

Each session writes two files to `lectures/`: `lecture-<date>-<time>.vtt` with the live captions and `.wav` with the recording. After class, a slower and more accurate pass makes a clean transcript next to the recording:

```
build-release/classcaption finalize lectures/lecture-2026-11-17-0905.wav
```

The `.vtt` files open in any video player or text editor.

### Settings

Copy `config.example.ini` to `config.ini` and edit it, or pass any setting as a flag, for example `--backend metal` or `--save_audio false`. Flags win over the file. The main ones:

| Setting | Default | What it does |
|---|---|---|
| `backend` | `coreml` | `coreml` runs Whisper's encoder on the Neural Engine, `metal` runs everything on the GPU, `cpu` on the CPU only |
| `live_model` | large-v3-turbo q5_0 | Model for live captions |
| `final_model` | large-v3 q5_0 | Model for the after-class pass |
| `save_audio` | `true` | Set to `false` where recording is not allowed. Captions are still saved |
| `show_window` | `true` | Set to `false` for captions in the terminal only |
| `input` | microphone | A 16 kHz mono WAV file to caption instead |

In the window, `A-` and `A+` (or Cmd - and Cmd +) change the text size, and there is a dark or light high-contrast theme and an always-on-top switch. Words that may still change are grey. Scrolling up to reread stops the auto-scroll until you scroll back to the bottom.

## Results

Measured on an Apple M3 with 8 GB of memory. Every number comes from `scripts/bench.py` and is traceable to a file in `bench/results/`, which also records the macOS version and the commit it ran on.

### Accuracy

Word error rate on three talks from the TED-LIUM 3 test set, after Whisper's English text normalizer on both the reference and the captions. Lower is better.

| Pass | Model | Backend | WER |
|---|---|---|---|
| Live | ggml-large-v3-turbo-q5_0.bin | coreml | 10.4% |
| After class | ggml-large-v3-q5_0.bin | metal | 2.6% |

3 TED talks, 19.1 minutes. Source: `bench/results/accuracy.json`.

The after-class pass makes about a quarter of the live pass's errors, which is why the recording is kept for it. Accuracy does not depend on how fast the machine is: the recording is fed as fast as captioning keeps up, and each pass is triggered by the amount of audio, not the clock.

### Speech to caption delay

Time from the end of each spoken word in the audio to the moment it reached the screen, with a talk played through the full pipeline in real time on the Neural Engine, plugged in, Low Power Mode off. "First shown" is when the word first appears, in grey; "final" is when it stops changing.

| Speech to caption | Median | p95 |
|---|---|---|
| First shown (draft) | 0.89 s | 1.67 s |
| Final | 2.01 s | 4.15 s |

793 words, 5.7 minutes played in real time. Source: `bench/results/latency.json`.

### Speed and energy

Live captioning (a pass every second of audio) on the same 10-minute talk with each backend, fed as fast as it keeps up, model load included. Energy is CPU, GPU and Neural Engine power from `powermetrics` during each run, minus the idle draw measured just before. Plugged in, Low Power Mode off. Lower is better. To keep up with a lecture, a backend needs less than 60 seconds per audio minute.

| Backend | Seconds per audio minute | Joules per audio minute, above idle |
|---|---|---|
| coreml (Neural Engine) | 34.5 | 188 |
| metal (GPU) | 81.6 | 560 |
| cpu | 206.0 | 2040 |

ggml-large-v3-turbo-q5_0.bin, first 600 s of the AimeeMullins talk. Sources: `bench/results/speed.json`, `bench/results/energy.json`.

The Neural Engine is about 6 times faster than the CPU and uses about a tenth of the energy. It is also the only backend here fast enough for live captions on continuous speech. A first run was discarded because Low Power Mode was on for part of it.

## How it works

```
microphone ──> ring buffer ──> Silero VAD ──> utterance ──> Whisper ──> stabilizer ──> window
 (audio thread)  (lock-free)     (32 ms frames)  (cut at       (every       (two passes    .vtt file
                                                  pauses)       second)      must agree)    terminal
```

1. The microphone callback copies audio into a lock-free single-producer ring buffer. It never locks or allocates, so it cannot stall.
2. The inference thread scores each 32 ms frame with Silero VAD. A speech gate with hysteresis decides when someone is talking; a pause of about half a second ends an utterance. Silence never reaches Whisper.
3. About once a second, Whisper re-transcribes the whole utterance so far. Utterances are cut at 25 s because Whisper sees at most 30 s at once.
4. The stabilizer compares each pass with the previous one. Words both passes agree on become final and never change; the rest is a grey draft. This is LocalAgreement-2 from the whisper_streaming work.
5. Final words go to the window, to the `.vtt` file (flushed after every cue), and to the terminal.

Source layout: `include/classcaption/` has one header per stage, `src/` the implementations, `src/window/` the caption window, `tests/` mirrors `src/`.

## Embedded Linux

The same code builds for ARM64 Linux without the window and runs on an emulated board. Buildroot builds the image, and QEMU boots it.

- Board, slow setup: QEMU `virt`, Cortex-A53, 2 cores, 2 GB, plain emulation (TCG, no hardware acceleration), run by `scripts/run_qemu.sh` inside the Buildroot container.
- Board, fast setup: the same image on QEMU 11.1.4 on the Mac (Apple M3) with hardware acceleration (`-accel hvf -cpu host`), 4 cores, 2 GB. The guest runs on the M3's own cores, not a Cortex-A53. The load test ran on this setup.
- Neither setup is real ARM board hardware.
- Buildroot 2026.02.3, defconfig `embedded/configs/classcaption_qemu_aarch64_defconfig`, with `embedded/` as the `BR2_EXTERNAL` tree. Linux 6.18.7, glibc, gcc 14.3.
- Model: `ggml-tiny.en.bin` on the `cpu` backend. large-v3-turbo is far too heavy for this board. The image's config is `/usr/share/classcaption/config.ini`: high-pass filter at 100 Hz and the step controller on.

### Build and boot

Buildroot needs Linux. On a Mac, run it in a Debian container and keep the Buildroot output on a Docker volume, since Buildroot wants a case-sensitive filesystem and a bind mount from macOS is slow. The first build takes an hour or more. `build.sh` builds from the committed tree, so commit a change before rebuilding.

```
scripts/fetch_models.sh            # tiny.en and the Silero model go into the image
uv run scripts/bench.py fetch      # optional: a 5.7-minute talk goes in as lecture.wav
embedded/build.sh <work-dir>       # downloads Buildroot 2026.02.3 and builds into <work-dir>/output
scripts/run_qemu.sh <work-dir>/output          # boot, log in as root, guest port 8080 forwarded
scripts/run_qemu.sh <work-dir>/output smoke    # caption jfk.wav, call status, print SMOKE TEST PASSED
```

The fast setup boots the same `Image` and a copy of `rootfs.ext4` with Homebrew's QEMU on an Apple Silicon Mac:

```
qemu-system-aarch64 -M virt -accel hvf -cpu host -smp 4 -m 2048 -nographic \
  -kernel Image -append "rootwait root=/dev/vda console=ttyAMA0" \
  -drive file=rootfs.ext4,if=none,format=raw,id=hd0 -device virtio-blk-device,drive=hd0 \
  -netdev user,id=eth0,hostfwd=tcp::8090-:8080 -device virtio-net-device,netdev=eth0
```

Buildroot cross-compiles the CMake project with its own aarch64 toolchain. The same toolchain builds it outside Buildroot too:

```
cmake -S . -B build-arm64 -DCMAKE_TOOLCHAIN_FILE=<work-dir>/output/host/share/buildroot/toolchainfile.cmake \
  -DCMAKE_BUILD_TYPE=Release -DCLASSCAPTION_WINDOW=OFF -DCLASSCAPTION_COREML=OFF \
  -DGGML_NATIVE=OFF -DGGML_OPENMP=OFF -DBUILD_SHARED_LIBS=OFF
cmake --build build-arm64 --target classcaption --parallel
```

### Status page

`classcaption serve` takes JSON-RPC 2.0 calls (`session.start`, `session.stop`, `status`, `settings.get`, `settings.set`) on a Unix socket. `tools/status_bridge.py` serves `web/status.html` and passes its calls on to the socket. On the board:

```
classcaption serve --config /usr/share/classcaption/config.ini &
python3 /usr/share/classcaption/tools/status_bridge.py --socket /run/classcaption.sock --host 0.0.0.0 --port 8080 &
```

Then open http://localhost:8080 on the Mac, or call it directly:

```
curl -H 'Content-Type: application/json' \
  -d '{"jsonrpc":"2.0","id":1,"method":"session.start","params":{"input":"/usr/share/classcaption/jfk.wav"}}' \
  http://localhost:8080/rpc
```

The bridge has no authentication, so it listens on 127.0.0.1 unless `--host` says otherwise. On the board it has to listen on 0.0.0.0 for QEMU's port forward to reach it.

### Step controller

With `adaptive_step = true`, a PI controller resizes `step_ms` (the audio between passes) after every pass to hold the processing delay near `target_delay_ms`. That delay is wall time since the start minus the audio captioned so far. It only means something with file input played in real time: the file source waits when the buffer is full, but the microphone drops audio past 30 s, and then the delay reads low. `step_ms` stays between 500 and 3000 ms. The defaults are `target_delay_ms = 2000`, `kp = 0.3` and `ki = 0.1`, starting from `step_ms = 1000`.

### Results on the board

Slow setup (TCG):

| Measurement | Result |
|---|---|
| Smoke test (caption jfk.wav, status over the socket) | passes |
| Start, status and stop over RPC from the Mac with `curl` | work; stop returns 502 through the bridge (below) |
| Time per Whisper pass, tiny.en | 149 to 162 s |
| jfk.wav (11 s), fed as fast as it keeps up | 774 s |

Under TCG the board is about 70 times slower than real time. A pass takes longer than the controller's largest step, so with real-time audio the delay grows for the whole run, controller on or off. The load test ran on the fast setup instead.

`session.stop` waits for the pass in progress. At about 150 s a pass, that is longer than the bridge's 60 s socket timeout, so the page gets a 502 even though the session stops.

### Load test on the fast setup

Four runs of `lecture.wav` (RobertGupta, 5.7 min) played in real time with the image's config (tiny.en, 100 Hz filter), changing only `adaptive_step`. In two of them `stress-ng --cpu 4 --cpu-load 25` starts 120 s in and runs to the end. Word delay is the same measure as the Mac's caption delay above: from the end of each word in the audio to when it first reached the screen.

| Controller | Load at 120 s | Word delay p50 / p95, before 120 s | after 120 s |
|---|---|---|---|
| off (`step_ms` 1000) | none | 2.01 s / 5.00 s | 1.13 s / 2.39 s |
| off (`step_ms` 1000) | `stress-ng` | 1.66 s / 7.68 s | 34.31 s / 59.07 s |
| on | none | 2.33 s / 3.64 s | 2.24 s / 3.53 s |
| on | `stress-ng` | 2.26 s / 3.54 s | 2.63 s / 4.92 s |

Sources: `bench/results/delay-r1-off-noload.json`, `delay-r2-off-load.json`, `delay-r3-on-noload.json` and `delay-r4-on-load.json`, from `uv run scripts/bench.py delay <events> 120`.

![Word delay and step_ms over time with the controller off and on, stress-ng starting at 120 s](docs/pi_load_test.png)

With the fixed step, the load pushed the median pass from 720 ms to 1229 ms, longer than the 1000 ms step, so the backlog grew for the rest of the run and reached 62 s. With the controller on, `step_ms` went from a median of 753 ms before the load to 1574 ms after it (highest 2905 ms, never at the 3000 ms limit), and the backlog stayed under 4.8 s. Without load, the fixed step also had short spikes: its p95 before 120 s was 5.00 s and 7.68 s in the two runs, against 3.64 s and 3.54 s with the controller.

What this does not show:

- Each case ran once.
- The load is synthetic. It raised the median pass 1.7 times in the run with the controller off and 1.9 times with it on. In a 90 s calibration run with the fixed step, one full `stress-ng --cpu 1` worker gave a median pass of 4335 ms, against 674 ms without load, which is longer than the 3000 ms limit. The controller was not run at that load.
- Background macOS processes used up to 79% of one host core at times during the runs, sampled every 10 s.

### High-pass filter and hum

This ran on the Mac (M3, large-v3-turbo on coreml), not on the board. Each noise ran twice, with `highpass_hz` 0 (off) and 100. On the noise alone the benchmark counts the speech segments Silero VAD opened and the caption words Whisper wrote. For WER the noise is looped under the RobertGupta talk from TED-LIUM.

Two kinds of noise:

- Synthetic: a 60 Hz tone with harmonics at 120, 180 and 240 Hz, plus white noise, 5 minutes at 16 kHz.
- Public recordings from the [DEMAND](https://doi.org/10.5281/zenodo.1227121) noise dataset (Thiemann, Ito and Vincent, 2013): a washroom with a front-loading washer running (DWASHING), a kitchen during food preparation (DKITCHEN), a small office with people using computers (OOFFICE) and a passenger car (TCAR). Channel 1 of DEMAND's 16-microphone array, the 16 kHz files, 5 minutes each. These recordings were not made with this project's microphone. A fifth environment, a city bus (TBUS), was dropped before its runs because Whisper wrote two fluent sentences on it with the filter off, which points to people talking.

Each DEMAND clip ran at two levels, both fixed before any run: as recorded, and scaled to the same RMS as the synthetic hum (-27.7 dBFS). The scaled office clip clips 1329 of 4.8 million samples and the scaled kitchen clip 4.

| Noise | Level | Speech segments on 5 min of noise, off / on | Caption words on the noise, off / on | WER, noise under the talk, off / on |
|---|---|---|---|---|
| Synthetic hum | as made | 0 / 0 | not measured | 8.78% / 7.87% |
| DEMAND washer | as recorded | 0 / 0 | 0 / 0 | 7.98% / 8.32% |
| DEMAND kitchen | as recorded | 0 / 0 | 0 / 0 | 7.75% / 7.41% |
| DEMAND office | as recorded | 0 / 0 | 0 / 0 | 8.89% / 8.32% |
| DEMAND car | as recorded | 0 / 0 | 0 / 0 | 8.10% / 9.24% |
| DEMAND washer | same RMS | 0 / 0 | 0 / 0 | 7.75% / 8.55% |
| DEMAND kitchen | same RMS | 0 / 1 | 0 / 2 | 9.35% / 7.41% |
| DEMAND office | same RMS | 1 / 1 | 2 / 1 | 8.55% / 7.98% |
| DEMAND car | same RMS | 0 / 0 | 0 / 0 | 9.01% / 8.44% |

Sources: `bench/results/hum.json` and `bench/results/hum-demand-*.json` (`-rms` is the same-RMS level). The two words were "Thank you." each time. The one word with the filter on for the office clip is a lone ".".

Between 85% and 99.8% of each DEMAND clip's energy is below 100 Hz, yet Silero VAD opened only one segment across the eight runs with the filter off. So on this noise the filter had almost no false captions to stop, and it did not reduce them: the eight runs wrote 2 words with the filter off and 3 with it on. WER was lower with the filter in 5 of 8 runs and higher in 3, by -1.94 to +1.14 points. Each case ran once.

### Not done

- No real ARM board. Everything ran under QEMU.
- QEMU has no microphone. The board captions WAV files only.

## Design decisions

### Whisper through whisper.cpp, not NVIDIA Parakeet

Parakeet streams natively and is fast on the Neural Engine, but its working Neural Engine ports are Swift libraries. whisper.cpp is C++, has a proven Core ML path, and Whisper large-v3-turbo is MIT licensed.

### Two models

Live captions use large-v3-turbo (q5_0, 574 MB) for speed. The after-class pass uses large-v3 (q5_0, 1.1 GB), which is slower and more accurate, on the saved recording.

### Core ML only for the encoder

whisper.cpp runs the encoder through Core ML on the Neural Engine and the decoder on Metal. whisper.cpp v1.9.5 has no runtime switch to turn Core ML off, so the `metal` and `cpu` backends load the model through a stream, which leaves whisper.cpp without a file path to find the encoder. The `coreml` backend refuses to start if the encoder is missing, instead of falling back to the CPU without saying so.

### Re-transcribe and stabilize, instead of captioning fixed chunks

Fixed 2 to 3 second chunks cut words at the chunk edges and give Whisper little context. Re-transcribing the utterance gives it context; the stabilizer keeps final text from flickering. Whisper's word timings drift a few hundred ms between passes, so final words are tracked by time and by text.

### Rejected: Qt and native Cocoa for the window

Qt is large for one window and adds a licensing question. Native Cocoa would mean Objective-C in a C++ project. Dear ImGui with GLFW is small, C++, and runs on Windows too. It redraws at most 30 times a second to save battery.

### The after-class pass reuses the live path

The first version gave Whisper the whole recording at once. On two of the three test talks it got stuck repeating one sentence, 97 and 88 times, and WER on those talks went to 43% and 119%. Skipping silence moved the loop from one talk to the other instead of removing it. The after-class pass now runs the same utterance-by-utterance pipeline as live captions, with the larger model and one pass per utterance, and the repeats are gone.

### Crash safety

The `.vtt` is flushed after every cue and the `.wav` header is rewritten after every append, so a crash or a closed laptop keeps everything up to that moment. The after-class pass never overwrites a `.final.vtt`, which may have been corrected by hand.

### One config struct

Every tunable lives in `Config`, read from `config.ini` with flags on top. Changing model or backend is a config edit, never a code change. whisper.cpp is used in only two files, `src/whisper_transcriber.cpp` and `src/whisper_vad.cpp`.

## Limitations

- The caption window is macOS only. Linux builds without it (see Embedded Linux). There is no Windows build.
- English only in practice. `language` can be changed, but nothing else has been tested.
- The caption window draws its own text, so screen readers cannot read it. The `.vtt` file can be read with any screen reader.
- No speaker labels and no translation.
- If a speaker repeats a word right where a caption is finalized ("the the"), the repeat is dropped. That check is what stops timing drift from duplicating words.
- On the M3 tested, only the Neural Engine keeps up live with the default model and a 1 s step. The GPU and CPU fallbacks fall behind on continuous speech, and once 30 s of audio is waiting the microphone starts dropping samples. A larger `step_ms` or a smaller model is the workaround.
- The first launch on a Mac is slow while macOS compiles the Core ML encoder for the Neural Engine. Later launches reuse it.
- Only the live model has a Core ML encoder downloaded, so the after-class pass runs on the GPU.
- With `save_audio = false` there is no recording, so there is no after-class pass.
- There is no signed, ready-to-run download yet. It has to be built from source.
- Accuracy is measured on TED talks, which are cleaner than a classroom recording.
- The caption window is checked by hand. Everything behind it is covered by unit tests.

## Development

`scripts/check.sh` builds, runs the tests, and runs clang-format and clang-tidy; CI runs the same script on the CPU path, then the tests again under ThreadSanitizer. Tests that need a microphone or the full-size models are skipped by default:

```
build/classcaption_tests --no-skip -tc="the microphone*"
build/classcaption_tests --no-skip -tc="the live model*"
```

Benchmarks: `uv run scripts/bench.py fetch`, then `accuracy`, `latency`, and `scripts/measure_power.sh` for speed and energy (needs sudo).

## Data and credits

Accuracy and latency use talks from the TED-LIUM release 3 test set (CC BY-NC-ND 3.0), through the `distil-whisper/tedlium-long-form` copy on Hugging Face. The audio is downloaded locally and never committed. The test clip `jfk.wav` ships with whisper.cpp.

The hum benchmark uses noise from DEMAND by Joachim Thiemann, Nobutaka Ito and Emmanuel Vincent ([Zenodo record 1227121](https://doi.org/10.5281/zenodo.1227121)). Its documentation gives the license as CC BY-SA 3.0 and the Zenodo page as CC BY 4.0. Only the measurements are committed, not the audio.

Built on [whisper.cpp](https://github.com/ggml-org/whisper.cpp), [miniaudio](https://github.com/mackron/miniaudio), [Dear ImGui](https://github.com/ocornut/imgui), [GLFW](https://github.com/glfw/glfw) and [doctest](https://github.com/doctest/doctest).
