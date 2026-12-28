# StereoForge

Real-time 2D-to-3D for any PC game on a glasses-free 3D display such as the Samsung Odyssey 3D,
and a TV-style picture, translation and karaoke overlay for ordinary 2D monitors.
It works with AMD, Intel and NVIDIA graphics cards.

```
game window --> StereoForge (AI depth + 3D views + eye-tracked weave, all on the GPU) --> Odyssey 3D
```

- **Captures the game window directly on the GPU.** StereoForge never takes focus, so your
  controller, keyboard and mouse keep going to the game.
- **AI depth (ZipDepth HD, one small model for every preset and mode)** runs on the GPU through DirectML, in
  its own thread, so the picture never waits for it. The model is warmed up when StereoForge
  starts, so the first game doesn't stall.
- **Or the game's own exact depth**, through the StereoForge ReShade add-on (DirectX 11, 12 and Vulkan).
- **Borderless add-on** for games with no borderless mode (Crysis Warhead and other older games).
- **Per-game settings**, matched by the game's program name.
- **Depth edges follow the picture's edges.** An edge-aware filter keeps depth from bleeding
  into the background, which is what causes halos around characters.
- **Correct occlusion.** Each eye is drawn by searching along the line of sight, so near
  objects cover what's behind them. Simple shifting tears and stretches outlines instead.
- **Steady depth.** The depth range and depth map are smoothed over time, with a reset on scene cuts.
- **Does the eye-tracked weaving itself.** StereoForge drives the Leia SR runtime that the
  Odyssey 3D Hub installed, so nothing else needs to be running. If that ever fails, choose
  **3D output > Stereo Loom** in the tray menu (or `output = stereoloom` in the settings) and the
  3D goes to Stereo Loom through the Katanga shared texture instead.

## 2D mode (ordinary monitors)

StereoForge works on any monitor. With no glasses-free 3D monitor (no Leia 3D runtime installed),
it starts in **2D mode** and loads nothing 3D. Press **Ctrl+Alt+3** on a game or video window, and
**Ctrl+Alt+N** for the TV menu (the tray menu's **TV menu > Open at** goes straight to a page).
Nothing needs downloading first. On a 3D monitor, **Ctrl+Alt+2** switches between 2D and 3D.

| What | Where | Needs |
|---|---|---|
| Picture: brightness, contrast, colour, tint, sharpness, colour temperature, gamma, black level, noise reduction, picture modes | TV menu PICTURE and ADVANCED pages; `pic_*` settings | nothing |
| Picture looks: Clean, Anime, Film, Game sharp, Retro TV (picture + analogue filter in one) | TV menu PICTURE > Look; tray Picture extras > Picture look | nothing |
| Analogue filter: NTSC, PAL or SECAM, colour signal (RGB to VHS), scanlines, strength | Ctrl+Alt+F; TV menu ANALOGUE page; `analog_*` settings | nothing |
| Volume, mute, balance, the game's own volume | TV menu SOUND page | nothing |
| Bass, treble, clear voice, surround width, loudness | TV menu SOUND and SOUND+ pages; `snd_*` settings | Equalizer APO (free); SOUND+ > Sound processor installs it. Without it the values show NO APO and do nothing |
| Live translation of Japanese and Korean games | Ctrl+Alt+L, Ctrl+Alt+J, Ctrl+Alt+K, Ctrl+Alt+R; TV menu TRANSLATE page; `tr_*` settings (see *Live translation*) | the screen reader (31 MB, downloaded the first time); Google (no key), the offline translator (340 MB) or your Microsoft key |
| Karaoke: mic with echo, timed lyrics, music volume | TV menu KARAOKE page; tray TV menu > Karaoke; `karaoke_*` settings (see *Karaoke*) | lrclib.net for online lyrics, or your own `.lrc` files in `lyrics\` |

The picture settings and filters are set once and stay put; they don't react to the picture, so
they can't pump on scene cuts.

## 1. One-time setup (no compiler needed)

1. Unzip the release zip somewhere simple, for example `C:\StereoForge`, and run `StereoForge.exe`.
   Everything it needs is in the zip: ONNX Runtime and DirectML, the shaders, and the depth model
   (ZipDepth HD, used by every preset and by both Game and Video mode).
2. Anything extra is downloaded from inside StereoForge, in the background, and checked (size and
   SHA-256) before it's used: the translation reader (the first time you turn translation on),
   Tools > **Download 3D extra: soft hair edges**, and Tools > **Download every 3D extra** (adds
   real-world depth).
3. (Only for the optional Stereo Loom output) download `StereoLoom.exe` from
   https://github.com/Stereopticon-Org/StereoLoom/releases/latest

`StereoForge.exe` is already built. If Windows SmartScreen warns about it ("unknown publisher"),
choose **More info > Run anyway**. It isn't signed because it's a personal build.

## 2. Playing in 3D

1. Turn **Windows HDR off** (Settings > System > Display, or Win+Alt+B), because the 3D modes don't
   work with HDR. StereoForge warns you when 3D starts if it's on.
2. Turn off other 3D converters: Oku3D, the Odyssey 3D Hub's conversion, and ReShade/SuperDepth3D.
3. Built-in output (the default): nothing to start. Close Stereo Loom if it's open.
   For the Stereo Loom output instead: start Stereo Loom and set **Stereo 3D Input** to **Katanga**.
4. Start your game (or video player) in **borderless / windowed fullscreen**, not exclusive fullscreen.
5. Run **`StereoForge.exe`**. It appears in the tray, by the clock.
   Click on the game and press **Ctrl+Alt+3** to start 3D. To have 3D start by itself for a game,
   set `window_title` in the settings to part of its window title or its program name. If several windows could be the
   game (a launcher, a crash reporter), the tray menu's **Start 3D on...** lets you choose.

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

## Games with no borderless mode (ReShade add-on)

StereoForge needs the game in a window that fills the screen. Some older games only offer exclusive
fullscreen or a window with a title bar (Crysis Warhead, for one). The borderless add-on fixes that:
it turns fullscreen into a window, takes the title bar and border away, makes the window cover the
screen it's on, and keeps it that way. It also refuses Alt+Enter's switch to fullscreen, and keeps the
mouse inside the game while it's in front.

**Never use ReShade in games with anti-cheat** (online shooters and the like). Single-player games
like Crysis Warhead are fine.

1. Install **ReShade "with full add-on support"** into the game's folder, the one with the game's exe
   (Crysis Warhead: `Bin64`), choosing the game's graphics API (Crysis Warhead: Direct3D 10/11/12,
   or Direct3D 9 if you start it with `-dx9`).
2. Copy `reshade\StereoForgeBorderless.addon64` next to the exe. For a 32-bit game (and 32-bit
   ReShade), copy `StereoForgeBorderless.addon32` instead.
3. In the game, set its resolution to your monitor's (3840 x 2160 on the Odyssey 3D) so nothing gets
   stretched. Crysis Warhead: its in-game options may not list 3840 x 2160, so add
   `r_Width = 3840` and `r_Height = 2160` to `system.cfg` in the game's main folder (make it if it isn't there).
4. Start the game. ReShade's Add-ons tab lists **StereoForge borderless**.

Settings (optional), in the game's `ReShade.ini`:

```
[StereoForgeBorderless]
Enabled=1           ; 0 turns it off
ClipCursor=1        ; keep the mouse inside the game while it's in front
ForceResolution=0   ; 1 makes the game draw at the monitor's resolution (use when the game can't be set to it)
```

The game-depth add-on above works alongside it in the same game.

## Collecting training frames (for improving the depth model)

Tray menu > Tools > **Collect training frames**, or **Ctrl+Alt+C** (two tones = on, one = off). While it's on and 3D is running, StereoForge saves the
game's or video's picture every 3 seconds (`collect_every`) into `training\<game>\` next to the exe,
as JPEGs up to 1920 wide. Near-duplicates (menus, standing still, a paused video) are left out. Where
the game's own depth is live (the ReShade depth add-on), it's saved too as `..._gamedepth.png`
(16-bit, brighter = nearer). The copying happens on the graphics card and the saving on a thread of its
own, so games don't hitch. The stats window shows how many have been saved.

About an hour and a half of normal play gives 2,000 frames, roughly 1–2 GB. Variety helps the most:
several games, videos with people, hair and thin objects. It saves whatever window 3D is on, so switch
it off for anything private, and keep the frames to yourself (they're for training your own model,
not for sharing). Tools > Open the training frames folder shows them.

```
collect_frames = false
collect_every = 3.0       ; seconds between frames (0.5 to 60)
```

## Hotkeys (they work while the game has focus)

| Keys | What it does |
|---|---|
| Ctrl+Alt+3 | Start or stop on the window in front: 3D, or 2D when 2D mode is on (Ctrl+Alt+2) |
| Ctrl+Alt+Up / Down | more / less depth |
| Ctrl+Alt+Right / Left | more / less pop-out (screen plane further back / forward) |
| Ctrl+Alt+S | swap eyes (if depth looks inside-out) |
| Ctrl+Alt+D | show the depth map (white = near) |
| Ctrl+Alt+A | 3D sliders window |
| Ctrl+Alt+I | stats window |
| Ctrl+Alt+P | save this frame: the 3D picture and depth map as PNGs (tray > Open the saved frames folder) |
| Ctrl+Alt+T | 3D test pattern, no game needed |
| Ctrl+Alt+B | A/B compare: your dominance setting vs an even 50/50 split (one tone = yours, two = 50/50; not saved) |
| Ctrl+Alt+M | Depth follows movement (motion compensation) on/off (two tones = on, one = off) |
| Ctrl+Alt+G | Fill gaps behind objects on/off (two tones = on, one = off) |
| Ctrl+Alt+F | Analogue filter on/off with its last settings (Picture extras > Analogue filter: NTSC, PAL or SECAM, the colour signal, scanlines, strength). The same in both eyes (two tones = on) |
| Ctrl+Alt+N | TV menu on/off: a retro Japanese TV-style on-screen menu, worked like a TV remote (no numpad needed): Up/Down choose, Left/Right change, PgUp/PgDn or Tab page, Enter switch, Esc or Backspace close. See-through and always on top; while it's open it takes only those keys (never with Ctrl or Alt held) |
| Ctrl+Alt+L | Live translation on/off (see *Live translation* below) |
| Ctrl+Alt+J | Learning mode on/off: furigana and romaji (Japanese) or romaja (Korean) with each translation |
| Ctrl+Alt+K | Word breakdown: the words on screen one by one, with readings and meanings, as TV menu pages |
| Ctrl+Alt+R | Translate just one area: drag a box round it (Esc or right-click cancels; again for the whole screen) |
| Ctrl+Alt+2 | 2D mode on/off: no 3D and no depth model, the lens in 2D (built-in output) for full sharpness; the TV picture settings and analogue filter still apply (one tone = 2D, two = 3D) |
| Ctrl+Alt+C | Collect training frames on/off (two tones = on, one = off) |
| Ctrl+Alt+V | Show only the shifted eye, flat, for tuning (two tones = on, one = off) |
| Ctrl+Alt+PgUp / PgDn | game depth: more depth up close / in the distance |
| Ctrl+Alt+Q | quit StereoForge |

You can also click the tray icon for a menu: sliders, stats, start/stop 3D and the mode at the top, then
submenus: **Picture extras** (soft hair edges, close-up depth, real-world depth, steadier edges, depth
follows movement, gap fill), **Depth** (model, updates, presets, flat HUD boxes, depth view), **Eyes**,
**Output** (built-in or Stereo Loom, eye tracking, side-by-side input), **Games** (this game's settings,
games with their own settings, game depth, hotkeys) and **Tools** (test pattern, saved frames, settings
file, log).
If a game with strict anti-cheat objects to the keyboard hook, untick **Hotkeys work in every game**
(or give that game its own settings with `keyboard_hook = false`).

## Per-game settings

While 3D is on a game, tray menu > **Remember these settings for this game (game.exe)**. From then on:

- 3D starts on that game by itself, found by its program name (so a browser or chat window with
  the game's name in its title is never picked by mistake).
- Its depth, pop-out, model, quality, game-depth settings and side-by-side choice are its own.
  Any change you make while it's on (hotkeys, sliders, tray menu) is saved for that game only.
- Untick the same item to go back to the main settings.

Tray menu > **Games with their own settings** lists them all: turn auto-start on or off for each,
export one to a small file to share or back up, or forget one. **Import a game's settings...** at the
bottom of that menu adds settings someone else exported (it asks before replacing settings a game
already has; values outside the allowed range are limited like any others).

They're kept at the end of the settings file as `[game: program.exe]` sections, which you can edit too.
`window_title` also accepts program names (`doomthedarkages.exe`).

## Presets and the stats window

- Tray menu > **Quality / speed preset**: Quality, Balanced or Performance set the eye resolution
  and search steps in one go (for this game only, if it has its own settings). All three use the same
  depth model, ZipDepth HD, at up to 30 depth updates a second: Quality searches most finely, Balanced
  is the default, and Performance draws the eyes at 75% resolution for the most speed.
- **Ctrl+Alt+I** opens a small stats window: frame rate, depth updates and model time, StereoForge's
  time per frame, the weave rate, and what's in use. With a second monitor it opens there, because
  flat text on the Odyssey's 3D lens is hard to read.

## Test pattern, saved frames and HUD boxes

- **Ctrl+Alt+T** shows a 3D test pattern on the screen the mouse is on: a blue square behind the
  screen, green at it, red in front, and an L that only your left eye should see (R for the right).
  If the letters are the wrong way round, swap eyes (Ctrl+Alt+S). Depth changes show at once.
  Press **Ctrl+Alt+T again** for the 3D test scene: made-up shapes (squares at three depths, a thin pole,
  a ball, a striped background) sent through StereoForge's real 3D engine with your settings, so you
  can judge edges, gaps and sharpening on known shapes. A third press ends it.
- If StereoForge ever crashes, it writes `StereoForge_crash.dmp` next to the log, with the details a
  developer needs to find the cause. Attach it (and the log) when you report it.
- If a game gives no picture at all in fullscreen, StereoForge says so: exclusive fullscreen can't be
  captured by Windows, so switch the game to borderless (or windowed) fullscreen.
- **Ctrl+Alt+P** saves what StereoForge is showing (the side-by-side picture, the depth map, and the
  original picture as `_src.png`) in the `captures` folder. Handy for showing a problem.

### Bench mode (for testing changes)

`StereoForge.exe --bench <picture or folder> <output folder>` runs saved pictures through the real 3D
engine and writes both eyes, with no game or 3D monitor needed. It reads `<name>_src.png` (saved with
every capture) or any PNG/JPEG, and uses the capture's saved depth beside it, so a capture's frame
comes out the same. Options: `--frames N`, `--mode video|game|keep`, `--set key=value` (any setting,
any number of times), `--shaders <folder>`, `--ini <file>`, `--cpu` (models on the CPU),
`--full-eyes`, `--model-depth` (the model's own depth), `--dump` (the in-between steps as
`_x_*.png`), `--depth16` (only the depth map, as a 16-bit `_depth16.png`), `--gap-model <file>`
(another AI gap fill model from the models folder). It never changes your settings file. It also runs under Wine with a software renderer,
which is how changes are tested without a graphics card.
- Tray menu > **Keep HUD boxes flat**: ready-made boxes (crosshair, corners) that stay at the screen
  instead of taking on odd depth. Your own go in `flat_rects`. The depth view shows them in blue.

## Game depth setup check

With 3D on a game, tray menu > **Check this game's game-depth (ReShade) setup...** shows whether
ReShade and StereoForge's two files are in the game's folder, and offers to copy the missing files in.
It won't for games with anti-cheat.

## Comfort and image quality

- **AI gap fill** (tray menu > Picture extras, beta, off by default; needs `models\gapnet.bin`): when a near
  object (a head, an arm, a guitar) shifts sideways in the 3D eye, it uncovers a strip of background the flat
  picture never showed. Normally that strip is made by stretching what's beside it, which smears the object's
  colour into it and looks blurry. With this on, the strip is first filled from the background side only, then
  a small trained network redraws it (grass, wall, sky continued instead of streaks). It runs on the graphics
  card every frame, only near the gaps, in the eye(s) carrying most of the 3D. It was trained on gameplay and
  video frames, so it's a best guess at what's hidden, not the real thing. (`ai_gap_fill`)
- **Automatic pop-out** (tray menu > Picture extras, on in game and video mode; AI depth only): finds the main subject
  and keeps it the same small way out of the screen in every shot. Without it, a close-up's face comes out
  about four times as far as a person in a wider shot, which shows more ghosting and is harder on the eyes.
  The screen depth glides (about a second for a big change), ignores small wobbles and jumps only at scene
  cuts. The **pop-out slider** then sets how far the subject comes out (at the default, the same as a typical
  shot without auto). Something big and near cut off by the side of the picture is kept from popping out far,
  but never by pushing the subject more than a touch behind the screen. The stats window shows "(auto)" next
  to the pop-out. Not used with the game's own depth, which is already true to scale. (`auto_convergence`)
- **Dominant eye** (tray menu, **left** by default): your dominant eye stays closest to the original picture (game or
  video) and the other eye takes most of the 3D shift (all of it at `dominance = 1`). Fewer warped edges for the eye you rely on most. (To find it:
  point at something far away with both eyes open, then shut one eye; if your finger stays on it,
  the open eye is dominant.)
- **The other eye's quality** with a dominant eye: the sliders' **Dominant eye: the other eye's share** splits the
  3D between the eyes (`dominance`: 1 = all to the other eye, 0.75 = a quarter stays with the dominant eye,
  so the other eye is cleaner; 0.8 by default). The eye carrying more of the shift gets more search steps and edge
  refinement automatically.
- **A/B compare** (Ctrl+Alt+B): switches between your dominance setting and an even split while you
  play. Look at a character's outline or the gun while you press it; that's where the difference shows.
  The stats window (Ctrl+Alt+I) shows which one is on.
- **Cleaner other eye** (tray menu > Quality / speed preset): one click sets 80% of the 3D on the other eye,
  stronger sharpening and more search steps, without changing the model.
- The shifted eye uses depth at its full resolution, and both eyes average the game pixels each output
  pixel covers (each eye is half the screen's width on the Odyssey), so fine detail doesn't shimmer.
- **Show only the shifted eye** (tray menu > Dominant eye): both eyes show the shifted eye, flat, so you can
  judge it while moving the sliders.
- **Modes** (tray menu, `mode`): which extras are on.
  - **Game mode**: fastest. Close-up depth, soft hair edges and real-world depth off; steadier edges and
    motion compensation and automatic pop-out on; the depth model at most 30 times a second (motion compensation keeps depth on
    moving things in between).
  - **Video mode**: best picture. All of those on (automatic pop-out too), and the depth model as often as it can.
  - **Auto mode** (default): video mode for browsers and video players (Chrome, Edge, Firefox, Opera, Brave,
    Vivaldi, VLC, MPC-HC/BE, mpv, PotPlayer, Kodi and others), game mode for everything else, chosen each
    time 3D starts.
  - **Custom**: what you get once you switch one of those extras yourself; they stay as you set them.
- **Real-world depth** (tray menu > Real-world depth, `real_depth`, off by default; AI depth only): the
  fast depth models only know "nearer or farther", so every scene gets the same amount of depth, and a
  close-up that really spans a few centimetres ends up as deep as a whole landscape. With this on, a metric
  depth model (Depth Anything 3 Metric Large, about 730 MB, downloaded from the tray menu and checked by
  SHA-256) looks at the picture every 1.5 seconds (`real_depth_every`) and at every scene cut, and measures
  how deep the scene really is. Deep scenes keep the strength slider's full depth; really shallow ones get
  less, in proportion. `roundness` (slider, default 35%) sets where that starts: higher keeps more scenes at
  full depth (100% = a scaled copy of the real scene with your eye spacing, `ipd_mm`, default 63). It never
  adds depth past the slider's: steepening the depth around the screen tears soft edges like ears and hair.
  This doesn't depend on how far you sit (leaning in or back scales the scene and its depth together), so
  no head tracking is needed. Each calibration costs the graphics card about 50 milliseconds; the stats
  window shows when it last fitted, how well, and how much of the slider's depth the scene gets. The
  screen's width comes from Windows (`screen_width_mm` to set it yourself).
- **Soft hair edges** (tray menu, `soft_edges`, off by default; AI depth only; people only): each pixel
  has one depth, so a strand of hair (partly hair, partly the background seen through it) moves as one
  piece and drags its old background colour along, a grainy fringe around hair in the shifted eye. A
  matting model (MODNet, 26 MB, Apache-2.0, downloaded from the tray menu and checked by SHA-256) finds
  how much of each pixel is a person. The person's soft rim (hair) moves with them, by how much of it is
  the person, on both sides (left at the background's depth it stays behind, detached). On the side where
  an eye sees the person move over the background, its background part is also swapped for the
  background really behind it there; on the other side what's behind it was hidden behind the person. It runs on every third depth map (`soft_every`), and is moved
  with the picture in between. If `models\modnet_fp16.onnx` is there (a half-precision copy: the same
  mattes, 99.8% the same outlines in tests, and much less graphics time on most cards) it's used instead. It does nothing for animal fur, and is weaker on small, far-off
  figures.
  It also keeps thin parts of people at the person's depth: the depth model fades a finger (a few of its
  pixels wide) toward the background, more toward the tip, so in the shifted eye fingers bent. Where the
  matte says it's the person and there's background close on both sides, it takes the depth of the
  person right next to it (a hand in front of a face leaves the face alone).
  And where something thin stands in front of a person (a mic stand in front of an arm), the depth model
  can put the strip of arm beside it back toward the wall, so in the shifted eye the arm bent at the stand.
  Such a strip now takes the depth of the same-coloured part of the person close by (the rest of the arm),
  only ever bringing it forward, and ignoring things far nearer than it (the stand itself).
  The soft rim of a person takes the person's depth where it levels off just inside the rim, not the
  nearest thing close by: a mic in front of a shoulder used to give the shoulder's edge the mic's depth,
  so it moved with the mic and the shoulder looked stepped.
- **GPU timers** (stats window, and the log every few seconds): how much of the graphics card's time
  StereoForge takes, and where it goes: each stage of the frame (shrinking the picture for the depth
  model, bringing the depth in with motion compensation, fitting it to the picture's edges, growing and
  smoothing edges, background memory, drawing both eyes), the Leia weave, and the depth models (the main
  one, close-up depth, real-world depth). The frame stages are measured on the GPU with Direct3D
  timestamps; the models by how long each run takes. When a game keeps the card busy too, its work can
  run in between, so under heavy load the figures are an upper bound.
- **Sharper close-up depth** (tray menu, `crop_pass`, off by default; AI depth only): the depth model
  runs a second time on a crop around the nearest subject (`crop_size`, default half the picture's width
  and height), so ears, fingers and hair get about twice the depth detail. The crop follows what stands
  out from the background (with room above it for the head), glides instead of jumping, and is fitted to
  the main depth map and blended in with a soft border; with motion compensation it moves with the
  picture the same way. A crop that doesn't agree with the main depth is skipped. It costs a second run
  of the depth model: `crop_every = 2` (default) runs it on every second depth map, half again the depth
  model's graphics time; 1 runs it on every one, double. With ZipDepth HD that's about 2.5 or 5 ms of GPU
  time per depth map.
- **Gap filling** (tray menu > Fill gaps behind objects, `gap_fill`, off by default): the gaps that open up
  behind objects are filled from the background's own texture instead of stretching the object's edge
  across them. It can help on big gaps over plain, even backgrounds, but where the depth model's edges are
  soft, people are close together or the background is busy it pastes in fragments, so stretching (off)
  usually looks more natural. Try it per video.
- **Sharpen the shifted eye** (`shift_sharpen`, 40% by default): undoes the slight softness of resampling.
  How soft a pixel gets depends on where its colour came from between the game's pixels: right on one,
  not at all; halfway between two, the most. So each pixel is sharpened by exactly that much, in either
  eye: no halos where nothing was blurred, and both eyes equally crisp. (Tested against an ideal resample:
  about half the error of a fixed sharpen, and a fifth of the halos.)
  It skips the filled-in gaps behind objects, so their edges never get dark outlines.
  It sharpens brightness only (`sharpen_luma = true`), so it never adds colour fringes at edges; set
  it to `false` to sharpen each colour channel.
- **Steadier edges** (tray menu, `steady_edges`, on by default; AI depth only): the depth model's edges
  wobble a little from frame to frame even when nothing moves, and the shifted eye shows that as
  shimmering outlines. Each pixel is compared with where it was last frame, following the picture's
  motion: if it's the same thing and its depth only changed a little, it follows the new depth slowly;
  real changes (movement, a bigger depth change, a scene cut) go straight through. In tests it calmed
  70 to 80% of typical edge shimmer without making moving edges lag, even where the motion was missed.
- **Edge smooth** (`edge_smooth`, 0.5 by default, 0 to 4): the depth model has only a few hundred rows, so
  outlines wobble slightly from row to row, which the shifted eye shows as jagged, scalloped edges (long
  hair is where you'd notice). This smooths the depth up and down a little, never sideways.
- **Edge grow** (`edge_grow`, 1.4 by default, 0 to 4): AI depth's edges sit a few pixels inside the picture's,
  so an object's outermost pixels would be left behind as a thin copy of its outline beside the gap.
  Growing near edges sideways makes the outline move with the object. It's measured in the depth model's
  own pixels (with ZipDepth HD, about 3 screen pixels). Raise it if you still see outlines, lower it if a sliver of background
  seems stuck to things.
- **Edge refinement**: each shifted pixel's position is found to well under a pixel on object outlines
  (the search halves the gap 4 times, then finishes with 2 false-position steps; 2+2 on a dominant eye),
  so silhouettes stay steady.
- **Edge fade** (sliders, `edge_fade`): a "floating window" that fades each eye's outer edge, so
  things popping out at the sides aren't cut off by a border behind them.
- **Depth spread** (sliders, `depth_curve`, 1 by default, 0.4 to 2.5): left of the middle lifts the far scenery
  so it gets more of the 3D, and the jump up to the gun or other close-ups gets smaller, so there's less for the
  shifted eye to make up around their outlines. Good for shooters, where the gun otherwise takes most of the depth.
  Right of the middle pushes the scenery back. With real-world depth on, that sets the depth's shape instead and
  this slider has no effect.
- **HUD depth** (sliders, `hud_depth`): puts the flat HUD a little in front of the screen instead of at it.
- **Ghosting reduction** (sliders, `ghost_reduction`): lifts pure black and softens the brightest
  highlights, so less of one eye's picture shows faintly in the other.
- **Depth follows movement** (tray menu, `motion_comp`, on by default): AI depth takes a little time per
  frame, so each depth map was made from a frame or two ago. StereoForge measures how each 16 x 16 block of
  the picture moved since then and moves the depth with it, so it stays on moving people instead of
  trailing behind. No added delay, so it works in games too. Where nothing matches well (a scene cut,
  something new appearing) the depth stays where it was. Not used with the game's own depth (already exact).
- **Top-and-bottom 3D**: for games and videos that are already 3D in top-and-bottom form, tick the tray
  menu's "...that 3D is top-and-bottom" along with the side-by-side item (`sbs_layout = tab`).

## Saving power

- When the 3D steps aside (another window in front) or the game is minimised, StereoForge stops
  its 3D work until you're back in the game.
- After `idle_unload_minutes` (10) with 3D off, the depth model is unloaded to free graphics memory;
  it's loaded and warmed up again when 3D next starts.
- Games with anti-cheat (Easy Anti-Cheat, BattlEye, EA Javelin, Vanguard, FACEIT) are spotted, and the
  keyboard hook is left off while they're on.

## Live translation (Japanese and Korean games)

Made for games that only came out in Japanese (or Korean), played in an emulator or on the PC:
the text on screen is read on this PC and its English appears under it, kept in place as you
move through menus. Turn it on with **Ctrl+Alt+L**; the TV menu's **TRANSLATE** page has the rest.

- **Reading the screen.** PaddleOCR runs on the CPU (downloaded once from the TRANSLATE page's
  **Status**, about 31 MB). **Reader upgrade** adds PP-OCRv6 (better on game menus) and the Korean
  reader; with it, a Korean screen is read as Korean by itself, and a Japanese one as Japanese.
  New text is read twice before it's translated (so a misread or a flicker isn't sent anywhere),
  and pressing a controller button reads the screen half a second later.
- **Reading efficiently.** The screen is read only when the picture has changed (a small thumbnail
  is compared each frame) and at most about twice a second, and text already translated is never
  sent again: translations are kept in `models\translate\translations.txt`.
- **Just the text box** (per game). **Ctrl+Alt+R** and drag a box round a game's dialogue box: only
  that part is read from then on, and it's kept for that game (`tr_region`) if it has its own settings.
- **Names that stay the same.** `models\translate\glossary.txt` is yours to edit: one name or term per
  line, the game's text, a Tab, then the English (`ジーク<Tab>Siegfried`). Lines under a `[program.exe]`
  line are for that game only. Text that is exactly a term uses it without asking a translator; terms
  inside longer text are put in in English first. (Text translated before you added a term keeps its old
  translation until you delete its line in `translations.txt`.)
- **Captions keep clear** of the game's HUD boxes (`flat_rects`) and of any boxes in `tr_avoid` (same
  format: prompts, a crosshair).
- **Translating.** **Translator**: GOOGLE (Google Translate's free web translator: no key, but
  unofficial and limited at times; StereoForge waits and tries again when it says "too many
  requests"), OFFLINE (Opus-MT on this PC, Japanese or Korean to English: no limits, nothing sent,
  simpler English; about 340 MB from **Offline translator**), or MICROSOFT (Microsoft Translator
  with your own key from Azure's free tier, 2 million characters a month; **Microsoft key** stores
  the key from the clipboard, encrypted for your Windows account). On Google, the offline
  translator steps in while Google is limiting requests. Translations are kept in
  `models\translate\translations.txt`, so text seen before needs no request.
- **Learning Japanese (or Korean).** Learning mode (Ctrl+Alt+J) puts furigana over the game's
  kanji and romaji with each translation (MeCab with IPADIC, and JMdict for meanings), or romaja
  under Korean. Word breakdown (Ctrl+Alt+K) lists the words on screen with readings and meanings.

Only the text being translated is sent to Google or Microsoft, never the picture (and nothing at all
with OFFLINE); StereoForge says so once, the first time translation starts with an online translator.

**Limits:** reading takes about 0.2 to 1 second per screen on the CPU, so captions follow a moment
behind. Translations are into English only (English songs can go into Japanese in karaoke). Vertical
text and the game's own furigana aren't read; stylised and pixel fonts often are (`tr_pixel_fonts`), but
not always.

## Karaoke (TV menu, KARAOKE page)

For sing-along videos in a browser (YouTube and the like):

- **Mic** through your speakers or headphones, with **Mic volume** and **Echo** (off, room,
  karaoke, hall), and **Music volume** for the browser's own sound.
- **Lyrics from: ON SCREEN** reads a lyric video's own lyrics (or YouTube's captions) like live
  translation does. **ONLINE + FILES** shows timed lyrics for the song Windows' media controls say is
  playing: your own `.lrc` files in the `lyrics` folder first, then LRCLIB (lrclib.net, free and
  community-made; only the song's name and artist are sent). **Lyrics version** switches between
  everyone's timings for the song, and **Lyrics timing** moves them earlier or later.
- **Song language** (Japanese or English), **Translation** and **Readings** (furigana and romaji, or
  romaja for Korean lines).
- **Remember songs**: the mic, echo, music volume and lyrics timing are kept for each song
  (`karaoke_songs.txt`; its columns are described in `lyrics\README.txt`).
- Song names are tidied before they're looked up: "Official Video", "M/V", "Lyrics", "feat. ...",
  bracketed tags and the browser's own words are dropped, and LRCLIB's results and your own files are
  ranked by how close their name, artist and length are. When nothing is found, StereoForge says where
  your own `.lrc` file can go.

**Limits:** the song is found from Windows' media controls and the window title, so a video titled
unusually (a cover, a medley) may find the wrong song or none: **Lyrics version** and your own `.lrc`
files are the way round it.

StereoForge never includes lyrics: they come from the video itself, your own files, or LRCLIB at the
time the song plays.

## Settings

Tray menu > **Open settings file**. StereoForge notices when you save the file and uses it at
once (tray menu > **Reload settings** does the same by hand). Settings it doesn't know are kept.

- `strength`: overall depth. 0.008 means each eye shifts up to 0.8% of the width.
- `convergence`: where the screen sits in the scene. Lower values pop more out of the screen.
- `depth_model`: `auto` (ZipDepth HD, the only model in the release) or the path of your own .onnx
  model. Depth Anything 3 and V2 and plain ZipDepth were removed in v59o; settings that still name
  them use ZipDepth HD. `depth_width`, `depth_square`, `depth_norm` and `depth_output` apply only to
  your own model; `v3_size` is unused.
- `temporal`: higher is steadier, lower follows fast motion better. AI depth smoothing is
  motion- and colour-aware: where the depth or the picture itself changes, the new depth goes straight
  through, so moving things don't trail.
- `edge_sigma`: smaller makes sharper depth edges.
- `steps`: more steps give cleaner outlines but run slower.
- `render_scale`: 0.5 halves each eye's resolution if you need more speed.
- `window_title`: part of the game window's title or the program name, used for auto-start.
- `gun_pop`: close-up pop-out. With game depth it brings the gun in your hands out; with AI depth,
  the nearest things (`near_range` sets how much counts as near).
- `flat_bottom`, `flat_top`: AI depth only. Keeps a band along the bottom or top flat at the
  screen, for subtitles and HUD (0.12 = 12% of the height).
- `sr_path`: the folder with Leia's `SimulatedRealityCore.dll`, if the Odyssey 3D Hub put it
  somewhere unusual (StereoForge searches the usual places and logs where it looked).
- The sliders window (Ctrl+Alt+A) also has the speed settings: eye resolution, AI depth updates a
  second, and search steps.
- `sr_latency`: built-in output. How many refreshes ahead the eye tracking predicts: 1 is
  snappiest, 2 is Leia's usual, 3 is smoothest at low frame rates (also in the tray's 3D output menu).

## If something is wrong

- **If StereoForge freezes:** a watchdog notices when it stops responding for 5 seconds and writes
  `FREEZE:` lines in the log (what it was doing, and the chain of calls it's stuck in) plus
  `StereoForge_freeze.dmp` next to it. Send those along so the freeze can be fixed. If it recovers, the
  log says how long it was stuck.
- **Tray menu > Open log.** It shows the GPU chosen, frame rate and depth-model time, plus any errors.
- **Smoothness of the 3D:** with the built-in weave, a `Pacing` line every 10 seconds says how many screen
  refreshes were woven, how many of those came in the middle of making a new frame, how many refreshes were
  missed, and how many refreshes each game frame stayed on screen (at 55 fps on a 165 Hz screen, ideally
  3 each). Since v56c the weave no longer waits for a new frame to be finished: if a refresh comes due
  while StereoForge is working on a frame, it weaves the last finished picture right then.
- **Nothing in 3D, and Stereo Loom shows nothing:** check that its input is Katanga and that
  StereoForge's tooltip says "3D on".
- **Depth looks inside-out:** press Ctrl+Alt+S.
- **Eye strain:** lower the depth (Ctrl+Alt+Down) or raise `convergence` with Ctrl+Alt+Left.
- **Low frame rate:** choose the **Performance** preset, or set `render_scale = 0.75` or `depth_max_rate = 15`.
- **The graphics driver reset** (a game crashed the driver, a driver update): StereoForge starts its
  graphics again and turns the 3D back on by itself.
- **Wrong graphics card:** set `gpu_index` to the number the log shows for your card.

## Honest limits

- The depth is an AI estimate from a single picture. It's very good, but it isn't the game's
  true depth. HUD elements may get odd depth (use `flat_bottom`, or the game's own depth).
- The built-in output calls parts of Leia's SR runtime that Leia doesn't document (the same ones
  its own SDK uses). A future Leia update could change them; the log records the runtime's
  version, and **3D output > Stereo Loom** is the fallback if that happens.
- The 3D image trails the game by roughly one frame, and depth trails by a frame or two more.
- Real-world depth trusts the metric model, which is often 10 to 20% off (more on stylised game
  graphics, and video doesn't say what lens it was filmed with). It's smoothed over time, and
  `roundness` is the manual trim. A scene the metric model clearly misreads is skipped (logged).

## Building it yourself (optional)

The source is in `src\` and `shaders\` (the shaders are compiled when StereoForge starts, so
`shaders\stereo.hlsl` must stay next to the exe). With Visual Studio (Desktop development with C++),
run `build.bat`, or use `CMakeLists.txt`. The release exe is built with MinGW-w64 using `build_mingw.sh`.
The ReShade add-ons' source and build script are in `reshade\`.
A self-built exe also needs ONNX Runtime, DirectML and ZipDepth HD beside it: `get_files.bat` downloads
them (checked by size and SHA-256, and Microsoft's signature on the DLLs). It's for building from source
only; the release zip already has these files.

## Supporting StereoForge

StereoForge is free. If you'd like to support it, tray menu > **Donate (PayPal)...** opens
[paypal.me/vinarize](https://paypal.me/vinarize) in your browser.

## Licence

StereoForge is under the MIT licence (see `LICENSE`).

## Credits

- ZipDepth HD (University of Bologna, ECCV 2026; in the release zip): MIT.
- Downloaded when asked for: Depth Anything 3 Metric Large (real-world depth) and MODNet (soft hair
  edges): Apache 2.0.

Live translation and karaoke (downloaded by StereoForge itself when you ask, each file checked by
SHA-256; none included):

  its own permissive licence. JMdict (EDRDG): CC BY-SA 4.0.
- Google Translate (unofficial free web translator), Microsoft Translator (your own key) and LRCLIB
  (lrclib.net): online services under their own terms.

Also: ONNX Runtime and DirectML (MIT); Leia SR runtime (installed by the Odyssey 3D Hub, not
included); ReShade (BSD 3-clause) for the add-on; Stereo Loom (MIT) by effcol and contributors,
for the optional Stereo Loom output.


Also: ONNX Runtime and DirectML (MIT); Leia SR runtime (installed by the Odyssey 3D Hub, not
included); ReShade (BSD 3-clause) for the add-on; Stereo Loom (MIT) by effcol and contributors,
for the optional Stereo Loom output.
