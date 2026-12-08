# Demo video tooling

These scripts produce `build/video/truedraw_demo.mp4`, the hackathon demo video. The MP4 is not committed. All footage
is recorded from a running QNX 8.0 target: build the clean demo image with `make demo-image`, boot it with `make boot`,
then run `python3 tools/bridge.py`.

| Step | Script | What it does |
|---|---|---|
| Console takes | `capture.mjs` + `takes/*.json` | Playwright opens a visible Chromium on the laptop GPU (WSLg: `GALLIUM_DRIVER=d3d12`; software GL gave 1–2 fps in 3D). Each take resets the cell and the loop window, then drives the console. Frames come from the browser's screencast with their real timestamps, plus a screenshot heartbeat while the page is idle. Output: `build/video/cap/<take>/` |
| Terminal takes | `rec_cmd.py`, `rec_file.py` | Record a real command (`make qnx-proof`, the F4 attack, `make judge`) or the QEMU serial log with timestamps. Output: `build/video/raw/*.jsonl` |
| Voice | `tts.py`, `vo_script.json` | Kokoro-82M (Apache-2.0), voice `af_heart`, generated locally. The Yoruba names are given as phonemes |
| Caption timing | `words.py` | faster-whisper `small.en` gives word times, and its transcript is checked against the script |
| Music | `music.py` | An original ambient pad, synthesised. No samples |
| Edit | `edl.py`, `compose.py` | The edit decision list, and the compositor (crops with constant slow motion, the terminal renderer, cards, captions, cross-fades) |
| Audio | `mix.py` | Places the voice, ducks the pad under it, then normalises loudness in two passes (-16 LUFS, -1.5 dBTP) |
| All | `make_video.sh` | Voice, then picture in 4 parallel parts, then mix and mux |

Review helpers: `sheet.py` makes a contact sheet of a take, `grid.py` overlays a pixel grid for choosing crops, and
`montage.py` tiles stills. `compose.py edl.py x.mp4 --still <t> out.jpg` renders single frames of the final edit.

Rules kept in the edit:

- Loop-timing figures are shown only from the 2D-only take `t10`. 3D takes are framed so the loop panel is not visible.
- Lines that name third-party products (emulated firmware and devices) are left out of the boot log.
- Cuts in time are labelled: the 52 s language-model wait and the time-lapsed judge run.
