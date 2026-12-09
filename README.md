# PhotoCreator

News Post Studio as a free Windows desktop app. The interface and features are the same as the
[web editor](https://github.com/temofutkaradze/news-post-system); automatic masking runs in native C++.

## Install (Windows 10/11, 64-bit)

1. Open **Releases** and download `PhotoCreator-windows-x64.zip`. If there is no release yet, open
   **Actions**, pick the newest successful run and download the artifact with the same name.
2. Extract it to any folder.
3. Run `PhotoCreator\PhotoCreator.exe`.

The program is not code-signed (certificates cost money), so Windows SmartScreen may warn on first
start: **More info → Run anyway**. It uses Microsoft Edge WebView2, which is already part of Windows 11
and most Windows 10 installations.

The first automatic mask downloads the model once (Compact about 44 MB, Detailed about 88 MB). After
that it works offline. Photos never leave your computer.

## What is faster

Measured on a 2-core Linux cloud machine with a 1280×1280 photo. Your computer will differ.

| Step | Web editor method | PhotoCreator |
|---|---|---|
| Mask, Compact | 8.7 s | 1.9 s |
| Mask, Detailed | 11.2 s | 2.0 s |
| Redraw after one brush dab | 8.8 ms | 0.2 ms |
| Keep person | 60 ms | 22 ms |

- "Web editor method" for masks is the same models in ONNX Runtime WebAssembly on one thread, run in
  Node, not in a browser tab. The C++ masks differ from it by at most 1 level out of 255.
- The brush and Keep person gains come from better JavaScript, not C++: sending the mask to native code
  and back would cost more than it saves.
- Masking needs about 1–1.2 GB of free memory.

## Graphics card option

Under **Processing on** you can choose **Graphics card (GPU)**. It is off by default; the processor is
used unless you switch it on (the choice is remembered). The graphics card runs the same model through
Microsoft DirectML, so the mask has the same quality (tiny rounding differences are possible).

- If the graphics card cannot be used (no suitable adapter, unsupported model operation, an invalid
  result), the app repeats the work on the processor automatically and the status line says so.
- It helps most in **Detailed** mode. **Compact** uses an 8-bit quantised model, which DirectML supports
  only partly, so it may be no faster there.
- Not measured on real hardware yet: the build machine has no graphics card. An old integrated GPU
  (for example Intel HD 520) may be slower than the processor. Try both and keep whichever is faster.

## How it is built

| Part | Technology |
|---|---|
| Window and interface | C++ host with Microsoft Edge WebView2, `ui/` (HTML, CSS, JavaScript) |
| Masking | C++, ONNX Runtime 1.22 (CPU, optional DirectML GPU), ISNet |
| Build | CMake, GitHub Actions |

`src/app.cpp` serves the interface to the window and answers `/api/segment`. `src/engine.cpp` runs the
model. Nothing listens on a network port.

## Build and test

GitHub Actions builds every push to `main`. Creating a tag such as `v0.1.0` (for example on the
Releases page) adds the built zip to that release.

Locally you need Visual Studio 2022 Build Tools, CMake, the ONNX Runtime Windows x64 release and the
WebView2 NuGet package:

```powershell
cmake -S . -B build -A x64 -DORT_DIR=C:\path\onnxruntime-win-x64-1.22.0 -DWEBVIEW2_DIR=C:\path\webview2
cmake --build build --config Release
ctest --test-dir build -C Release
```

Interface tests: `npm test`, and with Playwright installed `node tests/ui/browser.mjs`.

## Not included yet

- GPU acceleration (DirectML).
- Phone app: use the web editor on phones.
- The Telegram/n8n bot stays in the original repository.

## License

AGPL-3.0-or-later, the same as the web editor. See [LICENSE](LICENSE) and
[third-party notices](ui/licenses/NOTICES.md).
