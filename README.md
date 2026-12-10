# Aeria Advanced Display for OBS Studio

[![Version](https://img.shields.io/badge/version-0.4.0-white.svg)](https://github.com/aeriacreative/obs-aeria-advanceddisplay)
[![OBS Studio](https://img.shields.io/badge/OBS%20Studio-31%20%7C%2032%20%7C%2033%2B-green.svg)](https://obsproject.com)
[![Platform](https://img.shields.io/badge/platform-Windows%20x64-lightgrey.svg)]()
[![License: GPL v2](https://img.shields.io/badge/License-GPL%20v2-orange.svg)](LICENSE)
[![Buy Me A Coffee](https://img.shields.io/badge/Buy%20Me%20A%20Coffee-Donate-yellow.svg?logo=buy-me-a-coffee)](https://buymeacoffee.com/aeriacreative)
[![Creator](https://img.shields.io/badge/Created%20by-Aeria%20Creative-00d2ff.svg)](https://linktr.ee/aeriacreative)

**Aeria Advanced Display** is an OBS Studio plugin for building layered **Virtual Canvases**, slicing them into multiple output regions (**Frames**), and mapping each region to a display or projector with **homography warping**, **mesh subdivision**, **frame masking**, and **output masking**. It is built for live streaming, esports, podcast production, installations, and projection-mapping workflows that usually require a separate application.

The workflow provides an **Advanced Output**-style pipeline fully integrated with OBS: the final result is a regular OBS source named `Advanced Display - <canvas name>`, the main OBS canvas is never modified, and projectors are opened through the OBS API.

Developed with pride by [**Aeria Creative**](https://linktr.ee/aeriacreative).

---

<div align="center">
  <img src="assets/aeria-advanceddisplay-hero.png" alt="Aeria Advanced Display v0.4.0 in OBS Studio" width="900" />
  <p><em>Aeria Advanced Display v0.4.0 — three perspective-warped Frames with mesh subdivision and output masking inside OBS Studio</em></p>
</div>

---

## At a Glance

Mental model of the terms used by the plugin:

- **Virtual Canvas** ≈ the main composition workspace.
- **Canvas Sources** ≈ layers/clips.
- **Frame** ≈ output slice/screen layout.
- **Input transform + crop** ≈ layer position and size.
- **Homography/mesh** ≈ warp/keystone.
- **ProjectorManager** ≈ output mapping to monitors.

The plugin **does not change the main OBS canvas resolution**. All composition happens inside the plugin's own Virtual Canvas.

---

## Key Features

### Virtual Canvas & Canvas Sources
- Create, delete, duplicate, and copy-paste multiple **Virtual Canvases**, each with its own resolution (default `1920x1080`).
- Size presets: `1920x1080`, `1280x720`, `2560x1440`, `3840x2160`, `3840x1080`, `5760x1080`, and `Custom` (`100`–`16384` px).
- Source types: **Frame**, **Program Out**, **Scene**, **another Virtual Canvas** (Input/Output feed), **OBS Source**, **TestCard**, and **Output Masking (MSK)**.
- Every source has an input transform (`x`, `y`, `width`, `height`, crop, rotation, flip, opacity), **visible/locked** state, and an output transform for Frames.
- Layer order is consistent: the topmost source in the list is rendered on top in Canvas Input, Canvas Output, and projectors.

### Warping & Mesh Subdivision
- **Transform**: move, scale, and rotate the output bounding box.
- **Edit Point**: drag the four corner points (corner pin) or the mesh grid points.
- **Homography**: with subdivision `1x1`, the plugin solves a `3x3` matrix from the four corners and inverts it; `homography_warp.effect` maps each output pixel back to input UV.
- **Mesh**: subdivision `2`–`32` uses `grid_points` and `mesh_warp.effect`, with each cell split into `6x6` micro-segments for smooth bending.
- **Reset Perspective** and **Reset Subdivision** restore the default geometry without changing the subdivision count.

### Frame Masking
- **Per-Frame** masking that stays attached to the transform: `Mask Left/Top/Right/Bottom`, `Feather`, and `Invert Mask`.
- Computed directly in the warp shader, so the mask always follows Frame rotation, flip, and subdivision.
- **Alt + drag** on a Frame edge handle adjusts the mask like a crop.
- The masked area is also dimmed in the **Canvas Input** tab as a preview.

### Output Masking (MSK)
- An **Output Masking** source that only cuts the **Canvas Output**; Canvas Input is unaffected.
- **Rectangle** and **Circle** shapes, with **Invert** and **Feather** per mask.
- Multiple masks are combined by intersection (coverage multiplication).
- Polygon points can be moved freely, even outside the transform box. Double-click near a Rectangle edge to add a point; right-click a point to open **Delete Point** (minimum 3 points).
- Automatic naming per shape: `Mask Rect 1`, `Mask Rect 2`, `Mask Circle 1`, and so on.

### TestCard (Test Pattern Generator)
- **Per-Frame** test pattern generator: checkerboard, crosshair, center circle, and labels (`NAME`, `SIZE`, `X/Y`).
- Each Frame's color is deterministic from `(seed, Frame id)`; the **Auto Color** button assigns a fresh random palette.
- The pattern follows the Sources layer order and is warped in Canvas Output/projectors.
- **Motion Test**: a white gradient band sweeping diagonally, either across the whole canvas or per Frame.

### Projector
- **Start Output Projector** opens a fullscreen projector on the monitor selected for each canvas.
- **Start Window Projector** opens a windowed projector.
- Changing the monitor while a projector is active closes the old projector and opens the new one.
- The `window_projector_open` flag is saved and automatically restored on OBS startup.
- **Tools** menu:
  - **Advanced Display** — opens the editor.
  - **Start Advanced Display** — opens all fullscreen projectors whose monitor is `>= 0`.
  - **Stop Advanced Display** — closes all projectors tracked by the plugin.

### Complete Undo / Redo (v0.4.0)
- Every state change is recorded: input transform, crop, rotation, flip, opacity, frame masking, output transform, corner pin, subdivision, mesh points, output masking, TestCard, Canvas Feed, canvas size, and projector.
- Consecutive edits of the same control (typing a value or dragging a slider) are merged into a single history entry so the history does not flood.
- One undo step reverts exactly one change — it no longer skips a snapshot.
- Preview zoom/pan is preserved and synchronized immediately after undo/redo.

### UI / UX
- A Qt6 editor that follows the active OBS theme.
- List drag-and-drop was removed in v0.4.0; ordering uses the **Up/Down** buttons and the **Order → Move Up/Move Down** menu.
- **Canvas Settings**, **Sources Settings**, **Export/Import Config**, and **Save & Close** panels.
- Full shortcut set for undo/redo, copy/paste, reset, fit, center, and nudge.

---

## Installation

Download the packages from the [**Releases**](https://github.com/aeriacreative/obs-aeria-advanceddisplay/releases) page. Close OBS Studio before installing the plugin.

### Option A — Windows Installer (.exe, recommended)
A guided installer that places the plugin in the modern ProgramData layout and embeds the Aeria Creative icon.

1. Download `aeria-advanceddisplay-v0.4.0-windows-x64-installer.exe`.
2. Run the installer (it requests administrator rights) and click **Install Plugin**.
3. The installer writes to `C:\ProgramData\obs-studio\plugins\aeria-advanceddisplay`. Use **Browse...** to choose another plugins folder if needed.
4. Close OBS Studio first if it is running, then launch it after installation.

### Option B — ProgramData ZIP (OBS 33+)
This modern layout keeps the plugin safe across OBS updates.

1. Download `aeria-advanceddisplay-v0.4.0-programdata-x64.zip`.
2. Extract the `aeria-advanceddisplay` folder into:
   ```text
   C:\ProgramData\obs-studio\plugins\
   ```
   *(Press `Win + R`, paste `%ProgramData%\obs-studio\plugins`, then press Enter. Create the `plugins` folder if it does not exist.)*
3. The final structure:
   ```text
   C:\ProgramData\obs-studio\plugins\
   └─ aeria-advanceddisplay\
      ├─ aeria-advanceddisplay.dll
      └─ data\
         ├─ locale\en-US.ini
         └─ shaders\*.effect
   ```
4. Launch OBS Studio.

### Option C — Windows x64 ZIP (portable / older OBS)
For portable installs or OBS versions that use the legacy layout.

1. Download `aeria-advanceddisplay-v0.4.0-windows-x64.zip`.
2. Extract the contents directly into your OBS Studio root folder (e.g. `C:\Program Files\obs-studio\` or a portable folder):
   ```text
   obs-studio\
   ├─ obs-plugins\64bit\aeria-advanceddisplay.dll
   └─ data\obs-plugins\aeria-advanceddisplay\
      ├─ locale\en-US.ini
      └─ shaders\*.effect
   ```
3. Launch OBS Studio.

### Verification
- Open **Tools** and confirm that **Advanced Display**, **Start Advanced Display**, and **Stop Advanced Display** are present.
- The OBS log should show:
  ```text
  Loading aeria-advanceddisplay v0.4.0 by Aeria Creative
  Plugin aeria-advanceddisplay loaded successfully.
  ```

---

## Quick Start

1. Open **Tools → Advanced Display**.
2. Click **+** on **Virtual Canvas** to create a canvas. If no canvas exists yet, the viewport shows `No Virtual Canvas — Click '+' to create one`.
3. Set the resolution in the **Canvas Settings** panel.
4. Click **+** on **Canvas Sources**:
   - add Program Out / Scene / Source as an input;
   - add a Frame as an output region;
   - add Output Masking if needed.
5. In the **Canvas Input** tab, adjust the source position, size, rotation, crop, flip, and masking.
6. In the **Canvas Output** tab:
   - choose **Edit Point** to drag corners/grid points;
   - choose **Transform** to change the Frame bounding box;
   - raise **Sub X / Sub Y** for curved mapping.
7. Select a monitor under **Output Projector**, then click **Start Output Projector** or **Start Window Projector**.
8. Click **Save & Close**. The config is saved automatically.
9. For the next show, use **Tools → Start Advanced Display**.

Additional behavior:
- **Cancel** restores the model from the JSON snapshot taken when the editor was opened.
- **Save & Close**, `closeEvent`, `hideEvent`, scene-collection cleanup, exit, and unload release the editor preview refcount.
- Changing the OBS theme repolishes the widgets and refreshes the viewport overlay colors.

---

## Editor Shortcuts

| Shortcut | Action |
|---|---|
| `Ctrl+Z` / `Ctrl+Y`, `Ctrl+Shift+Z` | Undo / Redo |
| `Ctrl+C`, `Ctrl+V`, `Ctrl+D` | Copy, Paste, Duplicate source |
| `Ctrl+R` | Reset transform |
| `Ctrl+F` | Fit to screen |
| `Ctrl+E` | Center in canvas |
| `Delete` / `Backspace` | Delete selection |
| Arrow keys | Nudge 1 px |
| `Shift` + arrow | Nudge 10 px |
| `Space` + drag / Hand button | Pan canvas |
| `Esc` | Cancel drag / clear selection |
| `Ctrl` while dragging | Temporarily disable snapping |

---

## Building from Source

### Prerequisites
- Windows 10/11 64-bit
- Visual Studio 2022 with **Desktop development with C++** (MSVC v143)
- CMake `3.28`–`3.30`
- PowerShell 5.1+
- OBS sources `31.1.1`, Prebuilt obs-deps `2025-07-11`, and Qt6 `2025-07-11` (downloaded automatically by the CMake preset)

### Build Steps
```powershell
git clone https://github.com/aeriacreative/obs-aeria-advanceddisplay.git
cd obs-aeria-advanceddisplay
powershell -NoProfile -ExecutionPolicy Bypass -File .\build_and_install.ps1
```

The script will:
1. Run `cmake --preset windows-x64`.
2. Build `RelWithDebInfo` with MSVC.
3. Install the plugin into the detected portable OBS folder (or the folder passed via `-ObsDir`).
4. Create the release artifacts in `dist/`:
   - `aeria-advanceddisplay-v0.4.0-windows-x64.zip`
   - `aeria-advanceddisplay-v0.4.0-programdata-x64.zip`
   - `aeria-advanceddisplay-v0.4.0-windows-x64-installer.exe` (built with `csc.exe`, using `installer\Installer.cs`, `installer\app.manifest`, and the root `icon.png`)

Optional parameters:
```powershell
.\build_and_install.ps1 -ObsDir "D:\OBS-Studio" -Version "0.4.0"
```

### Manual Install Paths
Modern/OBS 33+ layout:
```text
<obs-root>\plugins\aeria-advanceddisplay\aeria-advanceddisplay.dll
<obs-root>\plugins\aeria-advanceddisplay\data\locale\
<obs-root>\plugins\aeria-advanceddisplay\data\shaders\
```

Legacy layout:
```text
<obs-root>\obs-plugins\64bit\aeria-advanceddisplay.dll
<obs-root>\data\obs-plugins\aeria-advanceddisplay\
```

---

## Project Structure

```text
aeria-advanceddisplay/
├─ assets/                      # Documentation images (hero)
├─ cmake/                       # OBS plugin build scripts
├─ data/
│  ├─ locale/en-US.ini          # Menu/title strings
│  └─ shaders/
│     ├─ homography_warp.effect # 4-corner warp
│     ├─ mesh_warp.effect       # Subdivision mesh warp
│     └─ output_mask.effect     # Output masking
├─ src/
│  ├─ core/
│  │  ├─ display-model.*        # Singleton model + undo/redo + signals
│  │  ├─ display-serializer.*   # JSON <-> structs
│  │  └─ display-types.hpp      # Data types & transforms
│  ├─ frontend/
│  │  ├─ advanced-display-window.cpp
│  │  ├─ interactive-viewport.* # obs_display + GPU overlay
│  │  ├─ canvas-list-widget.*
│  │  ├─ sources-list-widget.*
│  │  ├─ canvas-settings-panel.*
│  │  ├─ sources-settings-panel.*
│  │  └─ style-constants.hpp
│  ├─ render/
│  │  ├─ canvas-source-obs.*    # Internal OBS source
│  │  ├─ homography-solver.*    # Homography matrix solver
│  │  ├─ projector-manager.*    # Open/close projectors
│  │  └─ video-feed-capture.*   # Preview source refcount
│  ├─ plugin-main.*             # Entry point, Tools menu, config
│  └─ plugin-macros.h           # Metadata & version
├─ installer/                   # Windows installer (.exe) source
│  ├─ Installer.cs              # WinForms install wizard
│  └─ app.manifest              # Administrator manifest
├─ icon.png                     # Installer/plugin icon
├─ build_and_install.ps1        # Build, install, packaging
├─ buildspec.json               # OBS build specification
├─ CMakeLists.txt
├─ LICENSE                      # GNU General Public License v2.0
└─ README.md
```

---

## Configuration

Config is stored via `obs_module_config_path("config.json")` and written with `obs_data_save_json_safe(..., "tmp", "bak")`. Schema summary:

```jsonc
{
  "active_canvas_id": "canvas_1",
  "snapping_enabled": true,
  "snap_distance": 10.0,
  "canvases": [
    {
      "id": "canvas_1",
      "name": "Main Canvas",
      "width": 1920,
      "height": 1080,
      "projector_monitor": -1,
      "window_projector_open": false,
      "sources": [
        {
          "id": "source_1",
          "name": "Program Out",
          "type": 1,
          "visible": true,
          "locked": false,
          "input": {
            "x": 0, "y": 0, "width": 1920, "height": 1080,
            "crop_left": 0, "crop_top": 0,
            "crop_right": 0, "crop_bottom": 0,
            "rotation": 0, "flip_h": false, "flip_v": false,
            "opacity": 1.0
          },
          "output": {
            "pos_x": 0, "pos_y": 0,
            "width": 1920, "height": 1080,
            "scale_x": 1, "scale_y": 1,
            "rotation": 0, "flip_h": false, "flip_v": false,
            "subdivision_x": 1, "subdivision_y": 1,
            "corners": [
              { "x": 0, "y": 0 },
              { "x": 1920, "y": 0 },
              { "x": 1920, "y": 1080 },
              { "x": 0, "y": 1080 }
            ],
            "grid_points": []
          }
        }
      ]
    }
  ]
}
```

Schema notes:
- `testcard` is only written/read for sources of type `5`.
- `output_mask` is only used by sources of type `6`.
- `subdivision` is a legacy field; rendering uses `subdivision_x` and `subdivision_y`.
- `grid_points` contains `(subdivision_x + 1) * (subdivision_y + 1)` points.
- If `canvases` is empty, the serializer returns a default config with an empty `canvases` array.

---

## Architecture & Render Pipeline

```text
OBS frontend
   |
   +-- plugin-main.cpp ---------------- lifecycle, Tools menu, config.json
          |
          +-- DisplayModel (singleton) - source of truth + undo/redo + signals
          |       |
          |       +-- DisplaySerializer - JSON <-> structs
          |
          +-- CanvasSourceObs ---------- OBS source "aeria_advanceddisplay_canvas_source"
          |       |
          |       +-- RenderCanvasWithTexRender()
          |       +-- HomographySolver / mesh shader / TestCard
          |       +-- cycle guards + showing/active refcount
          |
          +-- ProjectorManager --------- open projectors from the canvas source
          +-- VideoFeedCapture --------- source refcount for the editor preview

Qt editor (AdvancedDisplayWindow)
   |
   +-- CanvasListWidget / SourcesListWidget
   +-- CanvasSettingsPanel / SourcesSettingsPanel
   +-- InteractiveViewport ------------ obs_display + GPU overlay, not CPU readback
```

Render pipeline:
1. `CanvasSourceVideoRender` takes a canvas snapshot and installs the cycle guard.
2. `RenderCanvasWithTexRender` creates an offscreen render target.
3. The input zone is rendered into the composite texture. Crop uses a temporary crop texture per depth; rotation/flip uses OBS matrices.
4. The Frame zone takes UV from `input.x/y/width/height`. When a Frame has masking, the warp shader computes the alpha mask from `mask_rect`, `mask_feather`, and `mask_invert`:
   - subdivision `1x1` → inverse homography + `homography_warp.effect`;
   - subdivision `>1` → grid mesh + `mesh_warp.effect`;
   - no Frame → composite is drawn full-size.
5. **Output Masking** renders the Frame-zone composite into a temporary texrender, builds the coverage mask, then `output_mask.effect` multiplies `image` by `mask.r`. Only the **Canvas Output** path applies this mask.
6. `InteractiveViewport` displays the Input/Output tabs along with borders, selection boxes, handles, pins, grids, snap guides, marquee, and labels via `obs_display` on the graphics thread.

Recursive render safeguards:
- `kMaxRenderDepth = 8`
- thread-local sets for canvas IDs, OBS sources, texrenders, and contexts
- `DoesObsSourceContainBlockedCanvas` traverses the graph to detect cycles
- cycle warnings are logged once per owner/target pair

---

## Changelog

### v0.4.0 — Complete undo/redo & list drag-and-drop removed
- **List drag-and-drop removed**: Virtual Canvas, the Frame/MSK zone, and the Canvas Sources input zone are plain lists again. Ordering uses the **Up/Down** buttons and **Order → Move Up/Move Down**.
- **Undo/redo fixed**: an undo step no longer skips a snapshot, so one undo reverts exactly one change.
- **Input transforms recorded**: position, size, crop, rotation, flip, opacity, and Frame masking via spinboxes/buttons.
- **Output recorded**: corner pin, position/size/scale/rotation, output flip, and Reset Perspective.
- **Subdivision & mesh recorded**: Sub X/Y changes, Reset Subdivision, and mesh/corner point drags in the viewport.
- **Masking recorded**: shape/feather/invert, Frame masking, mask point drag, add point, delete point, and Reset Mask.
- **TestCard & Canvas Feed recorded**.
- **Preview no longer jumps after undo**: zoom/pan is preserved and synchronized immediately.

<details>
<summary><strong>Previous versions (v0.2.9 – v0.3.9)</strong></summary>

### v0.3.9 — Repeatable list drag-and-drop
- Drag starts manually from `mouseMoveEvent`, no longer depending on `QAbstractItemView` internal state.
- Row identity is captured when the drag starts.
- The list is not rebuilt during a drag; view state is cleaned up after the drop.

### v0.3.8 — Drag-and-drop and mask point fixes
- Drag-and-drop no longer removes items.
- Mask points can leave the transform box, including added Rectangle points.

### v0.3.7 — MSK naming, point editing, and drag-and-drop
- Label renamed to **Output Masking**; shapes limited to **Rectangle** and **Circle**.
- Sequential mask naming per shape (`Mask Rect 1`, `Mask Circle 1`, etc.).
- MSK is always selectable; polygon points are free; right-click point deletion (minimum 3 points).
- Drag-and-drop added; subdivision uses the same homography as the 1x1 render.

### v0.3.6 — MSK refinements
- MSK moved to the upper zone alongside Frames.
- Leaner panel; Freeform points can be added by double-clicking.

### v0.3.5 — Output Masking (MSK)
- Output-only masking with Rectangle/Circle/Freeform shapes (Freeform removed in v0.3.7).
- Invert, feather, inter-mask intersection, per-step undo, and `output_mask` serialization.

### v0.3.4 — Frame Masking refinements
- Masking undo/redo with a ±600 ms burst window.
- Masking preview in Canvas Input and a Feather slider.

### v0.3.3 — Frame Masking
- `Mask Left/Top/Right/Bottom`, `Feather`, and `Invert Mask` fields per Frame.
- Mask computed directly in the warp shader; **Alt + drag** interaction.

### v0.3.2 — Canvas Output fix
- The `Canvas Output` feed is no longer blank; the output composite is rendered directly into a plugin texture.
- Crop/rotation/flip are consistent across both feeds; recursion protection remains.

### v0.3.1 — TestCard
- TestCard becomes a per-Frame test pattern generator (checkerboard, crosshair, circle, label).
- Auto Color, 2nd Color, checker size, and Motion Test gradient sweep.
- Virtual Canvas as a source with Input/Output Canvas Feed options.
- Full English UI.

### v0.3.0 — T3–T9 fixes
- Consistent z-order, normalized grid, window projector restored on startup.
- Main label localization, recursive mutex + locked getters.
- Cancel truly reverts changes; portable build script.
- Frame locked during Edit Point; **Reset Subdivision** button.

### v0.2.9
- Safe config with no canvas (no `canvases[0]` access).
- `ProjectorManager` closes tracked projectors on Stop.
- Program Out/Scene/OBS Source crop renders correctly in Canvas Input.

</details>

---

## Limitations

- Stop Projector only closes projectors opened/tracked by the plugin; projectors opened manually from OBS are not claimed.
- TestCard draws the pattern inside each Frame's input rect; Frames with overlapping input rects will overwrite each other's patterns.
- Localization covers main menu/button/panel labels; some panel labels are still hard-coded.
- The model uses a recursive mutex and locked lookup getters; getters returning raw pointers still leave some post-call usage unlocked.
- The official build currently targets Windows x64.

---

## License

This project is licensed under the **GNU General Public License v2.0 (GPL-2.0)** — see the [LICENSE](LICENSE) file for the full text.

This license is compatible with the Open Broadcaster Software (OBS Studio) licensing terms.

---

## Support & Community

If **Aeria Advanced Display** helps your production workflow, support for ongoing development is greatly appreciated:

<div align="center">
  <a href="https://buymeacoffee.com/aeriacreative" target="_blank">
    <img src="https://cdn.buymeacoffee.com/buttons/v2/default-yellow.png" alt="Buy Me A Coffee" width="200" />
  </a>
</div>

- ☕ **Buy Me a Coffee:** [buymeacoffee.com/aeriacreative](https://buymeacoffee.com/aeriacreative)
- 🔗 **Linktree & Socials:** [linktr.ee/aeriacreative](https://linktr.ee/aeriacreative)
- ✉️ **Contact:** aeriacreative@gmail.com
- 🐞 **Issues:** [github.com/aeriacreative/obs-aeria-advanceddisplay/issues](https://github.com/aeriacreative/obs-aeria-advanceddisplay/issues)
