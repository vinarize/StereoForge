# StereoForge

Real-time 2D-to-3D for any PC game on a glasses-free 3D display such as the Samsung Odyssey 3D.
It works with AMD, Intel and NVIDIA graphics cards.

```
game window --> StereoForge (AI depth + 3D views + eye-tracked weave, all on the GPU) --> Odyssey 3D
```

- **Captures the game window directly on the GPU.** StereoForge never takes focus, so your
  controller, keyboard and mouse keep going to the game.
- **AI depth (Depth Anything V2)** runs on the GPU through DirectML, in its own thread, so the
  picture never waits for it.
- **Depth edges follow the picture's edges.** An edge-aware filter keeps depth from bleeding
  into the background, which is what causes halos around characters.
- **Correct occlusion.** Each eye is drawn by searching along the line of sight, so near
  objects cover what's behind them. Simple shifting tears and stretches outlines instead.
- **Steady depth.** The depth range and depth map are smoothed over time, with a reset on scene cuts.
- **Does the eye-tracked weaving itself.** StereoForge drives the Leia SR runtime that the
  Odyssey 3D Hub installed, so nothing else needs to be running. If that ever fails, choose
  **3D output > Stereo Loom** in the tray menu (or `output = stereoloom` in the settings) and the
  3D goes to Stereo Loom through the Katanga shared texture instead.

## 1. One-time setup (no compiler needed)

1. (Only for the Stereo Loom output) download `StereoLoom.exe` from
   https://github.com/Stereopticon-Org/StereoLoom/releases/latest
2. Unzip this folder somewhere simple, for example `C:\StereoForge`.
3. Double-click **`get_files.bat`**. It downloads ONNX Runtime 1.22 with DirectML and the
   depth model (about 150 MB) into the folder. You only need to do this once.

`StereoForge.exe` is already built. If Windows SmartScreen warns about it ("unknown publisher"),
choose **More info > Run anyway**. It isn't signed because it's a personal build.

## 2. Playing in 3D

1. Turn **Windows HDR off** (Settings > System > Display), because the 3D modes don't work with HDR.
2. Turn off other 3D converters: Oku3D, the Odyssey 3D Hub's conversion, and ReShade/SuperDepth3D.
3. Built-in output (the default): nothing to start. Close Stereo Loom if it's open.
   For the Stereo Loom output instead: start Stereo Loom and set **Stereo 3D Input** to **Katanga**.
4. Start **Phantom Blade Zero** in **borderless / windowed fullscreen**, not exclusive fullscreen.
5. Run **`StereoForge.exe`**. It appears in the tray, by the clock.
   3D starts by itself when it sees a window with "Phantom Blade" in its title.
   For any other game, click on the game and press **Ctrl+Alt+3**.

The first run takes a minute or so to prepare the depth model. Until it's ready, the picture stays 2D.

## Exact 3D from the game's own depth (ReShade add-on)

AI depth is a guess from the flat picture. A 3D game already knows the exact depth of every
pixel, and the StereoForge add-on for ReShade hands that to StereoForge. The 3D is then rock
steady, edges are clean, and the AI model rests, so the game runs faster. StereoForge switches
to it by itself whenever it's there, and back to AI depth when it isn't (other windows, videos,
games whose depth can't be read).

1. Install **ReShade "with full add-on support"** (https://reshade.me, the second download button)
   into the game: pick the game's main exe (in its `Binaries\Win64` folder, the one ending in `-Shipping.exe`) and
   **DirectX 12**. When it asks for effects, you can skip them all.
2. Copy `reshade\StereoForgeDepth.addon64` next to that exe (beside ReShade's `dxgi.dll`).
3. Copy `reshade\StereoForgeDepth.fx` into the game's `reshade-shaders\Shaders` folder
   (make the folder if it isn't there).
4. Start the game, press **Home** for ReShade's menu, and on the **Home** tab tick
   **StereoForgeDepth**. Turn off any other depth effects such as SuperDepth3D.
   On the **Add-ons** tab, check that **StereoForge game depth** is ticked.
5. Start StereoForge as usual. It shows "Using the game's own depth" when it connects.

Check with **Ctrl+Alt+D** (depth view): near things should be white, far things dark.
- All white or all black, or inverted: in ReShade's settings, under Global preprocessor
  definitions, set `RESHADE_DEPTH_INPUT_IS_REVERSED` to 1 (or 0 if it was 1), then reload.
- Upside down: set `RESHADE_DEPTH_INPUT_IS_UPSIDE_DOWN` to 1.
- Flickering or empty: on ReShade's Add-ons tab, open **Generic Depth** and try another depth
  buffer in the list, or tick "Copy depth buffer before clear operations".
- **Ctrl+Alt+PgUp / PgDn** spreads the depth more toward things up close or the distance.

## Hotkeys (they work while the game has focus)

| Keys | What it does |
|---|---|
| Ctrl+Alt+3 | 3D on for the window in front, or off |
| Ctrl+Alt+Up / Down | more / less depth |
| Ctrl+Alt+Right / Left | more / less pop-out (screen plane further back / forward) |
| Ctrl+Alt+S | swap eyes (if depth looks inside-out) |
| Ctrl+Alt+D | show the depth map (white = near) |
| Ctrl+Alt+Q | quit StereoForge |

You can also click the tray icon for a menu: start/stop, settings, log and quit.

## Settings

Tray menu > **Open settings file**, edit, save, then tray menu > **Reload settings**.

- `strength`: overall depth. 0.008 means each eye shifts up to 0.8% of the width.
- `convergence`: where the screen sits in the scene. Lower values pop more out of the screen.
- `depth_width`: depth model input width. 518 is the model's own size. Try 392 for speed
  or 700 for finer depth (it must be a multiple of 14).
- `temporal`: higher is steadier, lower follows fast motion better.
- `edge_sigma`: smaller makes sharper depth edges.
- `steps`: more steps give cleaner outlines but run slower.
- `render_scale`: 0.5 halves each eye's resolution if you need more speed.
- `window_title`: part of the game window's title, used for auto-start.

## If something is wrong

- **Tray menu > Open log.** It shows the GPU chosen, frame rate and depth-model time, plus any errors.
- **Nothing in 3D, and Stereo Loom shows nothing:** check that its input is Katanga and that
  StereoForge's tooltip says "3D on".
- **Depth looks inside-out:** press Ctrl+Alt+S.
- **Eye strain:** lower the depth (Ctrl+Alt+Down) or raise `convergence` with Ctrl+Alt+Left.
- **Low frame rate:** set `render_scale = 0.75` or `depth_width = 392`.
- **Wrong graphics card:** set `gpu_index` to the number the log shows for your card.

## Honest limits

- The depth is an AI estimate from a single picture. It's very good, but it isn't the game's
  true depth. HUD elements may get odd depth.
- The 3D image trails the game by roughly one frame, and depth trails by a frame or two more.

## Building it yourself (optional)

The source is in `source\`. With Visual Studio (Desktop development with C++), double-click
`source\build.bat`. The included exe was built with MinGW-w64 using `source\build_mingw.sh`.

## Credits

Depth Anything V2 (Apache 2.0); ONNX Runtime and DirectML (MIT); Stereo Loom (MIT) by effcol and
contributors, which does the weaving.
