# OBS Live2D VT

A lightweight OBS plugin that shows your Live2D VTuber model as a normal OBS source. It's built for streaming from a handheld PC (like a Legion Go) while a game is running.

- 🎤 **Mouth moves with your mic**, including A / I / U / E / O mouth shapes
- 👀 **Automatic blinking and breathing**
- 💤 **Idle animation**: plays the model's VTS idle animation after a while with no mouse movement and no talking, and glides smoothly in and out of it
- 🖱️ **Head and eyes follow your mouse cursor**
- 🎨 **Uses your VTube Studio setup**: toggles, outfit pieces and colour edits. You never edit anything inside OBS.
- 🪶 **Light**: about 0.1–1 ms of CPU per update, idle animation included. It runs at 30 fps by default. While the source is hidden it does nothing at all: no mic listening, no animation and no drawing. Everything starts again the moment it's shown.
- 🚫 No face tracking (on purpose)

---

## Install (Windows)

1. Get **obs-live2d-vt-ProgramFiles.zip**. It's on the `builds` branch of this repo, or ask Claude to send it.
2. Close OBS.
3. Open the zip. Inside is one `obs-studio` folder. Copy it, then paste it into `C:\Program Files\`. Windows merges it with your existing OBS folder (nothing of OBS's gets replaced). Click **Continue** if it asks for admin permission. You should end up with:
   - `C:\Program Files\obs-studio\obs-plugins\64bit\obs-live2d-vt.dll`
   - `C:\Program Files\obs-studio\data\obs-plugins\obs-live2d-vt\live2d.effect`
4. Open OBS.

To uninstall, delete those two things (the `.dll`/`.pdb` files and the `obs-live2d-vt` data folder).

## Set it up

1. In OBS, click **+** under Sources and choose **Live2D VTuber**.
2. Under **Model**, pick your model's `.model3.json` file. It's in VTube Studio's model folder, usually:
   `C:\Program Files (x86)\Steam\steamapps\common\VTube Studio\VTube Studio_Data\StreamingAssets\Live2DModels\<your model>\`
   Use that same folder, not a copy, so the plugin can see the settings VTS saves there.
3. Under **Microphone**, pick your mic (usually `Mic/Aux`).
4. Move and resize the model like any other OBS source. Use crop (Alt + drag) to show only the upper body.

## Bring your look over from VTube Studio

You do all customising in **VTube Studio**, never in OBS.

**Colour edits** (VTS model settings tab → **Customize Model** → **Customize multiply/screen color for ArtMeshes**) are read straight from the model folder. They update by themselves, even while OBS is open. This covers colours saved with the model. Colours switched on with an "ArtMesh Color Preset" hotkey aren't picked up.

**Toggles / outfit pieces / custom parts** need one button press:

1. In VTS, open **Settings**, find the **VTube Studio Plugins** section and turn on **"Start API (allow plugins)"**. You only do this once.
2. Load the same model in VTS and set it up exactly how you want it to look.
3. In OBS, open the Live2D VTuber source's settings and click **"Copy my look from VTube Studio"**.
4. The first time, VTS asks whether to allow "OBS Live2D VT" → click **Allow**.
5. You'll see ✅ in the settings window. **You can close VTS now.** OBS remembers the look, even after a restart.

Changed your look in VTS? Click the button again. **"Forget copied look"** undoes it.

### How it works (and why it works with any customisable model)

Every customisable model is built differently. Some use toggles, some use sliders, some use hotkeys that fire expressions. The plugin doesn't try to understand any of that. It **copies the end result** VTS shows: which expressions are switched on, and the value of every model setting. Anything that moves on its own is left out of the copy so it keeps moving: head angles, eyes, mouth, blinking, breathing, physics like hair sway, and whatever the idle animation moves. The plugin animates those itself.

It also uses each model's **own VTS movement settings** (the "parameter" list in VTS). The mouth, eyes and head move the way you tuned them in VTS, including the ranges and smoothing.

There's no camera, so the plugin picks a sensible resting eye openness for each model. With face tracking, relaxed eyes are well below 100% "eye open", and many models use the top of that range for wide or startled eyes. So the plugin rests the eyes at the highest level where the model still looks normal, based on its VTS settings, and blinks from there.

## Settings explained

| Setting | What it does |
|---|---|
| VTube Studio API port | Only change it if VTS shows a different port next to "Start API". |
| Microphone | Which audio source moves the mouth. |
| Mic sensitivity (dB boost) | Raise it if your mouth barely opens. Lower it if it's always open. |
| Ignore sounds quieter than (dB) | Raise it (e.g. −40) if keyboard or fan noise makes your mouth twitch. |
| Vowel mouth shapes (A I U E O) | Guesses A/I/U/E/O from your voice. Turn it off for a simple open/close mouth. |
| Follow mouse cursor (%) | How far the head and eyes turn toward your mouse. 0 = off. |
| Follow smoothness (%) | Higher = slower, floatier movement. |
| Mirror eyes | Tick this if the eyes look the opposite way to the mouse (some models are rigged mirrored). |
| Idle animation | Plays the idle animation set for the model in VTS (or the model's own "Idle" motion if VTS has none). |
| Idle after (seconds) | How long with no mouse movement and no talking before the idle animation glides in. 0 = always idle. Moving the mouse or talking glides it back out. |
| Automatic blinking | Random blinks every 2–6 seconds. |
| Automatic breathing | Gentle breathing movement. |
| Animation frame rate | 30 is plenty. Use 24 or 15 if your game needs every bit of power. |
| Render height (pixels) | How sharp the model is. Lower it (e.g. 720) to save GPU. |
| Clipping mask quality | Low/Medium is fine for most models. Try High if eye or mouth edges look rough. |

## Troubleshooting

- **Extra arms / parts showing**: some models (like VTS's Hiyori) use their idle animation to hide spare parts. Those parts always follow the idle animation, even with the Idle animation setting off, so make sure the model has an idle animation set in VTS.

- **"VTube Studio isn't answering"**: VTS isn't open, or "Start API" is off in VTS settings. Also check the port: VTS shows the port it's actually using in brackets next to "Start API". It's usually 8001, but VTS moves to 8002 if 8001 is busy. Put the same number in **VTube Studio API port** in OBS.
- **"VTube Studio has a different model loaded"**: load the same model in VTS that you picked in OBS.
- **Toggle files missing**: the OBS log (Help → Log Files) lists which `.exp3.json` files it couldn't find in the model folder.
- **Nothing shows**: check you picked the `.model3.json` (not `.vtube.json` or `.moc3`).

---

## Live2D licence note

This plugin uses Live2D's Cubism SDK. The Cubism Core is © Live2D Inc. under the Live2D Proprietary Software License, and the Cubism Framework is under the Live2D Open Software License. **None of Live2D's files are stored in this repo.** They're downloaded automatically during the build. This is fine for personal use. If you ever want to share or sell the plugin publicly, read Live2D's licence terms first: <https://www.live2d.com/en/sdk/license/>.

The plugin's own code is GPL-2.0 (like OBS itself).

## For developers

- Plain CMake project based on the official OBS plugin template. Live2D Framework 5-r.5 and Core are fetched by `cmake/live2d.cmake`. To use your own copies, pass `-DCUBISM_FRAMEWORK_DIR` / `-DCUBISM_CORE_DIR`.
- Drawing is done with OBS's own graphics API (`src/l2d-renderer.cpp` + `data/live2d.effect`), so it works on Direct3D 11 and OpenGL and doesn't fight OBS for GPU state.
- `src/vts-config.cpp` reads `.vtube.json`. `src/vts-api.cpp` + `src/mini-ws.cpp` take the snapshot over VTS's local WebSocket API. `src/lipsync.cpp` does loudness and vowel detection (LPC formants).
- GitHub Actions builds the Windows x64 zip on every push to `main` and saves the latest zips (OBS's own plugin-folder layout and the Program Files layout) on the `builds` branch. Push a tag like `0.1.0` to also attach it to a Release.
- `tests/` has the headless test setup (real libobs + Mesa), a fake VTube Studio API server, and the vowel/CPU benchmarks.
