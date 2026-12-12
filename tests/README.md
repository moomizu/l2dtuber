# Tests (Linux, headless)

These run the real plugin inside a headless OBS (OpenGL via Mesa + Xvfb) and save screenshots.

- `harness.cpp` – loads the plugin into libobs, shows a source with given settings, saves frames (`.pam`).
  Env: `CLICK_SNAPSHOT=<frame>` presses the VTS button, `DUMP_STATUS=1`, `DUMP_SETTINGS=1`,
  `L2D_TEST_CURSOR=x,y` fakes the mouse, `L2D_DEBUG_INPUTS=1` logs mouth/blink/look values.
- `mock_vts.py` – a fake VTube Studio API server (auth, current model, expressions, parameters).
- `vowel_test.cpp` – checks the A/I/U/E/O detector on synthetic voices.
- `bench.cpp` – CPU cost of one model update.
- `pam.py` / `sheet.py` – turn captures into PNGs / contact sheets.

Build: `g++ -std=c++17 -I/usr/include/obs harness.cpp -lobs -o harness` (needs `libobs-dev`, `xvfb`).
