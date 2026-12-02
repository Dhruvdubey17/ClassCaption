#!/usr/bin/env bash
# Copies what the board needs at run time from this repo into the image: the small models, test
# audio, and the status page with its bridge. $1 is the target root filesystem.
set -euo pipefail

repo="$(cd "$BR2_EXTERNAL_CLASSCAPTION_PATH/.." && pwd)"
share="$1/usr/share/classcaption"
mkdir -p "$share/models" "$share/tools" "$share/web"

for model in ggml-tiny.en.bin ggml-silero-v6.2.0.bin; do
    if [[ ! -f "$repo/models/$model" ]]; then
        echo "missing models/$model. Run scripts/fetch_models.sh first." >&2
        exit 1
    fi
    cp "$repo/models/$model" "$share/models/"
done
cp "$repo/third_party/whisper.cpp/samples/jfk.wav" "$share/"
# A full talk for the load test, when bench/data has been fetched (uv run scripts/bench.py fetch).
lecture="$repo/bench/data/tedlium/RobertGupta.wav"
if [[ -f "$lecture" ]]; then
    cp "$lecture" "$share/lecture.wav"
fi
cp "$repo/tools/status_bridge.py" "$share/tools/"
cp "$repo/web/status.html" "$share/web/"
