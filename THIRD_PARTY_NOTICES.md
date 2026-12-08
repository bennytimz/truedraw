# Third-party notices

TrueDraw is licensed under Apache-2.0 (`LICENSE`). This file lists the third-party material that the repository
**contains or ships**, with its licence. Licence texts for the JavaScript packages are copied verbatim from the installed
packages (`console/node_modules/<package>/LICENSE`). The font licence files are also next to the fonts.

## Summary

| Component | Version | Where | How it is used | Licence |
|---|---|---|---|---|
| Atkinson Hyperlegible Next | 2020-2024 release | `console/public/fonts/ahn-400.woff2`, `ahn-700.woff2` | UI typeface, self-hosted (WOFF2) | SIL Open Font License 1.1 (`console/public/fonts/OFL-atkinson-hyperlegible-next.txt`) |
| Atkinson Hyperlegible Mono | 2020-2024 release | `console/public/fonts/ahm-400.woff2`, `ahm-600.woff2` | typeface for measured numbers, self-hosted (WOFF2) | SIL Open Font License 1.1 (`console/public/fonts/OFL-atkinson-hyperlegible-mono.txt`) |
| three | 0.170.0 | npm dependency, bundled into `console/dist` by `npm run build` | 3D twin (Cell screen, 3D view) | MIT |
| react | 18.3.1 | npm dependency, bundled into `console/dist` by `npm run build` | console UI | MIT |
| react-dom | 18.3.1 | npm dependency, bundled into `console/dist` by `npm run build` | console UI | MIT |
| scheduler | 0.23.2 | npm dependency, bundled into `console/dist` by `npm run build` | dependency of react-dom | MIT |
| QR Code generator structure (Project Nayuki) | n/a | acknowledged in `tools/qr.py` | `tools/qr.py` is our own encoder written from ISO/IEC 18004; it follows the structure of Nayuki's MIT-licensed reference generator, so that notice is included below as a precaution. No Nayuki source file is in the repository | MIT |

**Not shipped:**
- **Build-time only:** loose-envify 1.4.0 and js-tokens 4.0.0 (MIT; transitive dependencies of react, not in the bundle), Vite, TypeScript, `@types/*` (type definitions).
- **Not in the repository:** QNX SDP 8.0 components. Each judge builds the QNX image locally under their own QNX licence (including `slm`, copied from the SDP into the image), and **no built image is distributed**. QEMU is used as an installed host tool and is not redistributed.
- **Python tools:** they use only the Python standard library.
- **Language model:** the optional drafter calls a hosted language-model API over HTTPS with the user's own key (`.env.local`, not in the repository). No model, SDK or client library is included.

## Demo video (`tools/video/`): voice, music and tools

The demo video (`build/video/truedraw_demo.mp4`, not in the repository) is produced by the scripts in `tools/video/`.
None of the components below is in the repository or in the console; they are installed locally (`build/video/venv`,
`tools/video/node_modules`) only to make the video.

| Component | Version | How it is used | Licence |
|---|---|---|---|
| **Kokoro-82M** text-to-speech model (hexgrad), ONNX export `kokoro-v1.0.onnx` and `voices-v1.0.bin` | v1.0 | the voice-over: one voice (`af_heart`), generated locally on the laptop by `tools/video/tts.py` | Apache-2.0 (model card of hexgrad/Kokoro-82M) |
| kokoro-onnx (thewh1teagle) | 0.6.1 | Python runtime for the Kokoro model | MIT |
| eSpeak NG, via espeakng-loader and phonemizer-fork | 0.2.4 (loader) | turns the script into phonemes for Kokoro; a separate program called at build time, not distributed | GPL-3.0 (eSpeak NG); its output is not covered |
| ONNX Runtime | 1.32.0 | runs the voice model | MIT |
| faster-whisper with the `small.en` Whisper model | 1.2.1 | checks the voice-over's pronunciation and times the burned-in captions; nothing it produces is shown except caption timing | MIT (library and model) |
| playwright-core | 1.49.1 | drives the console in a browser to record the footage (`tools/video/capture.mjs`) | Apache-2.0 |
| FFmpeg | system package | encodes and mixes the video | LGPL/GPL (system tool, not distributed) |

- **Music:** the ambient pad is original, synthesised from sine partials and filtered noise by `tools/video/music.py`. No
  samples, loops or downloaded music are used.
- **Typeface in the video:** Atkinson Hyperlegible Next and Mono (OFL 1.1, below), converted from the console's WOFF2 files.

## Atkinson Hyperlegible Next and Atkinson Hyperlegible Mono — SIL Open Font License 1.1

The full licence texts, with each family's copyright notice, are in `console/public/fonts/OFL-atkinson-hyperlegible-next.txt`
and `console/public/fonts/OFL-atkinson-hyperlegible-mono.txt` (served next to the fonts and copied into `console/dist/fonts/`).
Copyright 2020-2024 The Atkinson Hyperlegible Next Project Authors (https://github.com/googlefonts/atkinson-hyperlegible-next).
Copyright 2020-2024 The Atkinson Hyperlegible Mono Project Authors (https://github.com/googlefonts/atkinson-hyperlegible-next-mono).
No Reserved Font Name is declared. The fonts are not sold, and they are distributed only as part of this software.

## three 0.170.0 — MIT

```
The MIT License

Copyright © 2010-2024 three.js authors

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in
all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
THE SOFTWARE.
```

## react 18.3.1 — MIT

```
MIT License

Copyright (c) Facebook, Inc. and its affiliates.

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```

## react-dom 18.3.1 — MIT

```
MIT License

Copyright (c) Facebook, Inc. and its affiliates.

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```

## scheduler 0.23.2 — MIT

```
MIT License

Copyright (c) Facebook, Inc. and its affiliates.

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```

## QR Code generator library (Project Nayuki) — MIT (acknowledged in `tools/qr.py`)

```
Copyright (c) Project Nayuki. (MIT License)
https://www.nayuki.io/page/qr-code-generator-library

Permission is hereby granted, free of charge, to any person obtaining a copy of
this software and associated documentation files (the "Software"), to deal in
the Software without restriction, including without limitation the rights to
use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of
the Software, and to permit persons to whom the Software is furnished to do so,
subject to the following conditions:
- The above copyright notice and this permission notice shall be included in
  all copies or substantial portions of the Software.
- The Software is provided "as is", without warranty of any kind, express or
  implied, including but not limited to the warranties of merchantability,
  fitness for a particular purpose and noninfringement. In no event shall the
  authors or copyright holders be liable for any claim, damages or other
  liability, whether in an action of contract, tort or otherwise, arising from,
  out of or in connection with the Software or the use or other dealings in the
  Software.
```
