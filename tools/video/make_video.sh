#!/bin/bash
# Assemble the TrueDraw demo video from captured material (see tools/video/README.md for how the takes are recorded).
#   tools/video/make_video.sh            -> build/video/truedraw_demo.mp4
# Needs build/video/venv (kokoro-onnx, soundfile, numpy, pillow, faster-whisper, fonttools) and the Kokoro model files
# in build/video/models. Steps: voice-over -> caption timing -> pad -> picture (4 parallel parts) -> mix -> mux.
set -euo pipefail
cd "$(dirname "$0")/../.."
V=build/video; PY=$V/venv/bin/python
mkdir -p $V/parts $V/audio
if [ "${SKIP_VO:-0}" != 1 ]; then
    $PY tools/video/tts.py tools/video/vo_script.json $V/vo
    $PY tools/video/words.py $V/vo
fi
[ -f $V/audio/pad.wav ] || $PY tools/video/music.py $V/audio/pad.wav 180
TOTAL=$($PY -c "import sys; sys.path.insert(0,'tools/video'); import edl; print(edl.TOTAL)")
N=${PARTS:-4}
pids=()
for i in $(seq 0 $((N-1))); do
    a=$($PY -c "print(round($TOTAL*$i/$N*30)/30)"); b=$($PY -c "print(round($TOTAL*($i+1)/$N*30)/30)")
    (cd tools/video && ../../$PY compose.py edl.py ../../$V/parts/p$i.mp4 --from $a --to $b > ../../$V/parts/p$i.log 2>&1) &
    pids+=($!)
done
for p in "${pids[@]}"; do wait $p; done
: > $V/parts/list.txt; for i in $(seq 0 $((N-1))); do echo "file 'p$i.mp4'" >> $V/parts/list.txt; done
ffmpeg -y -loglevel error -f concat -safe 0 -i $V/parts/list.txt -c copy $V/parts/picture.mp4
(cd tools/video && ../../$PY mix.py edl.py ../../$V/audio/mix.wav)
ffmpeg -y -loglevel error -i $V/parts/picture.mp4 -i $V/audio/mix.wav -map 0:v -map 1:a -c:v copy -c:a aac -b:a 192k -ar 48000 \
    -movflags +faststart -shortest $V/truedraw_demo.mp4
ffprobe -v error -show_entries format=duration -of default=nw=1 $V/truedraw_demo.mp4
