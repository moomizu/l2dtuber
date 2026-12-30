# L2DTuber

A lightweight Live2D VTuber source for OBS Studio. Your model shows up as a normal OBS source, with no second app and no window capture. It's built for handheld PCs and low-end PCs, so it can run while a game is going.

- 🎤 **Mouth moves with your mic**, including A / I / U / E / O mouth shapes
- 👀 **Automatic blinking and breathing**
- 💤 **Idle animation**: plays the model's VTS idle animation after a while with no mouse movement and no talking, and glides smoothly in and out of it
- 🖱️ **Head and eyes follow your mouse cursor**
- 🎨 **Uses your VTube Studio setup**: toggles, outfit pieces and colour edits
- 🪶 **Light**: about 0.1–1 ms of CPU per update. It runs at 30 fps by default, and does nothing at all while the source is hidden.
- 📷 No camera or face tracking needed

---

## Install (Windows)

1. Get **l2dtuber-ProgramFiles.zip**.
2. Close OBS.
3. Open the zip. Inside is one `obs-studio` folder. Copy it, then paste it into `C:\Program Files\`. Windows merges it with your existing OBS folder. Click **Continue** if it asks for admin permission. You should end up with:
   - `C:\Program Files\obs-studio\obs-plugins\64bit\l2dtuber.dll`
   - `C:\Program Files\obs-studio\data\obs-plugins\l2dtuber\live2d.effect`
4. Open OBS.

To uninstall, delete those two things (the `.dll`/`.pdb` files and the `l2dtuber` data folder).

## Set it up

1. In OBS, click **+** under Sources and choose **L2DTuber**.
2. **First time only:** the source shows a message asking for Live2D Cubism Core. Open the source's properties, read Live2D's licences (buttons at the top), then click **"I agree. Download Live2D Cubism Core"**. It downloads Live2D's official SDK (27 MB) from Live2D's website and keeps the one file it needs. No restart needed.
3. Under **Model**, pick your model's `.model3.json` file. It's in VTube Studio's model folder, usually:
   `C:\Program Files (x86)\Steam\steamapps\common\VTube Studio\VTube Studio_Data\StreamingAssets\Live2DModels\<your model>\`
   Pick it from there so the plugin can read the settings VTS saves next to the model.
4. Under **Microphone**, pick your mic (usually `Mic/Aux`).
5. Move and resize the model like any other OBS source. Use crop (Alt + drag) to show only the upper body.

## Bring your look over from VTube Studio

Customise your model in VTube Studio as usual. The plugin picks it up like this:

**Colour edits** (VTS model settings tab → **Customize Model** → **Customize multiply/screen color for ArtMeshes**) are read straight from the model folder. They update by themselves, even while OBS is open.

**Toggles / outfit pieces / custom parts** need one button press:

1. In VTS, open **Settings**, find the **VTube Studio Plugins** section and turn on **"Start API (allow plugins)"**. You only do this once.
2. Load the same model in VTS and set it up exactly how you want it to look.
3. In OBS, open the L2DTuber source's properties and click **"Copy my look from VTube Studio"**.
4. The first time, VTS asks whether to allow "L2DTuber" → click **Allow**.
5. You'll see ✅ in the properties window. **You can close VTS now.** OBS remembers the look, even after a restart.

Changed your look in VTS? Click the button again. **"Forget copied look"** undoes it.

### How it works (and why it works with any customisable model)

Every customisable model is built differently. Some use toggles, some use sliders, some use hotkeys that fire expressions. The plugin **copies the end result** VTS shows: which expressions are switched on, and the value of every model setting. Anything that moves on its own is left out of the copy so it keeps moving: head angles, eyes, mouth, blinking, breathing, physics like hair sway, and whatever the idle animation moves. The plugin animates those itself.

It also uses each model's **own VTS movement settings** (the "parameter" list in VTS). The mouth, eyes and head move the way you tuned them in VTS, including the ranges and smoothing.

Eyes rest at the model's normal open level, so wide or startled eye expressions don't get stuck on.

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
| Animation frame rate | 30 is plenty. Use 24 or 15 on a low-end PC or when a game needs every bit of power. |
| Render height (pixels) | How sharp the model is. Lower it (e.g. 720) to save GPU. |
| Clipping mask quality | Low is fastest and fine for most models. Try High if eye or mouth edges look rough. |

**On a low-end PC:** frame rate 15–24, render height 720, mask quality Low.

## Troubleshooting

- **"L2DTuber needs Live2D Cubism Core"**: do step 2 of Set it up. If the download fails, check your internet connection and try again.
- **Extra arms / parts showing**: some models (like VTS's Hiyori) use their idle animation to hide spare parts. Those parts always follow the idle animation, even with the Idle animation setting off, so make sure the model has an idle animation set in VTS.
- **"VTube Studio isn't answering"**: VTS isn't open, or "Start API" is off in VTS settings. Also check the port: VTS shows the port it's actually using in brackets next to "Start API". It's usually 8001, but VTS moves to 8002 if 8001 is busy. Put the same number in **VTube Studio API port** in OBS.
- **"VTube Studio has a different model loaded"**: load the same model in VTS that you picked in OBS.
- **Toggle files missing**: the OBS log (Help → Log Files) lists which `.exp3.json` files it couldn't find in the model folder.
- **Nothing shows**: check you picked the `.model3.json` (not `.vtube.json` or `.moc3`).

---

## Live2D

L2DTuber is not made by or affiliated with Live2D Inc. or the OBS Project.

The plugin doesn't include Live2D Cubism Core (© Live2D Inc., Live2D Proprietary Software License). You download it from Live2D's official website inside OBS, and agree to Live2D's licence yourself when you do. The plugin does include Live2D's Cubism Framework, which is under the Live2D Open Software License. Live2D's licences: <https://www.live2d.com/en/sdk/license/>

L2DTuber's own code is GPL-2.0 (like OBS itself).

## For developers

- Plain CMake project based on the official OBS plugin template. `cmake/live2d.cmake` fetches Live2D's Cubism Framework 5-r.5 and the Cubism Core header from Live2D's official SDK zip. To use your own copies, pass `-DCUBISM_FRAMEWORK_DIR` / `-DCUBISM_CORE_DIR`.
- Cubism Core is loaded at runtime: `src/core-loader.cpp` opens the downloaded library, and `src/core-shim.cpp` (generated from Live2D's header by `tools/gen-core-shim.py`) forwards each Core function to it. CI checks the shim still matches the official header. `src/core-download.cpp` does the in-OBS download (pinned URL + SHA-256).
- Drawing is done with OBS's own graphics API (`src/l2d-renderer.cpp` + `data/live2d.effect`), so it works on Direct3D 11 and OpenGL and doesn't fight OBS for GPU state.
- `src/vts-config.cpp` reads `.vtube.json`. `src/vts-api.cpp` + `src/mini-ws.cpp` take the snapshot over VTS's local WebSocket API. `src/lipsync.cpp` does loudness and vowel detection (LPC formants).
- GitHub Actions builds the Windows x64 zip on every push to `main` and saves the latest zips (OBS's own plugin-folder layout and the Program Files layout) on the `builds` branch. Push a tag like `0.1.0` to also attach it to a Release.
- `tests/` has the headless test setup (real libobs + Mesa), a fake VTube Studio API server, and the vowel/CPU benchmarks.
