# Roughen Edges + Rounded Corners for DaVinci Resolve (OpenFX)

This is an OpenFX plug-in for DaVinci Resolve. It recreates **Roughen Edges** from After Effects and
Premiere Pro. It adds **controllable rounded corners** and a **textured outer border**. Every control is in the
**Edit page Inspector**, so you never have to open Fusion.

The plug-in adds two entries under **Effects → OpenFX → Stylize**. Both entries have the same controls. Only
their defaults differ:

| Effect | Default look | Use it for |
|---|---|---|
| **Rounded Corners** | Clean edge, 50 px corner radius | Picture-in-picture, rounded frames, cards |
| **Roughen Edges** | After Effects defaults (Roughen, Border 8) | Torn paper, grunge and stylised edges |

## Install

Resolve loads OpenFX plug-ins from these folders:

| OS | Folder |
|---|---|
| macOS | `/Library/OFX/Plugins/` |
| Windows | `C:\Program Files\Common Files\OFX\Plugins\` |
| Linux | `/usr/OFX/Plugins/` |

Copy the whole `RoughenEdges.ofx.bundle` folder into the folder for your system, then restart Resolve. A
**Linux** build is included ready-made in `prebuilt/Linux/`. **Mac and Windows** need to be compiled once. There
are two ways to do it:

### Option A: let GitHub build it (no tools to install)
1. Create a new GitHub repository and upload the contents of this folder, including the hidden `.github` folder.
2. Open the **Actions** tab. The "Build OFX bundle" workflow runs by itself for macOS, Windows and Linux.
3. Download the `RoughenEdges-macOS` or `RoughenEdges-Windows` artifact and unzip it. Copy
   `RoughenEdges.ofx.bundle` into the plug-in folder above.
4. **macOS only:** files downloaded from the web are quarantined, so clear the flag once:
   `sudo xattr -dr com.apple.quarantine /Library/OFX/Plugins/RoughenEdges.ofx.bundle`

### Option B: build on your own machine
- **macOS:** install the Xcode Command Line Tools (`xcode-select --install`) and CMake (`brew install cmake`).
  Then run `scripts/build_mac.sh`. This builds a universal Apple Silicon + Intel binary and installs it.
- **Windows:** install Visual Studio 2022, or its Build Tools, with "Desktop development with C++". Then, from an
  Administrator *x64 Native Tools Command Prompt*, run `scripts\build_windows.bat`.
- **Anywhere:** `cmake -S . -B build && cmake --build build --config Release` produces
  `build/RoughenEdges.ofx.bundle`.

The build needs nothing beyond a C++17 compiler, because the OpenFX headers are already in `third_party/`.

## Use (Edit page)

1. Drag **Rounded Corners** or **Roughen Edges** from *Effects → OpenFX → Stylize* onto a clip.
2. Select the clip and open **Inspector → Effects**. The controls are in four groups.

**Shape & Corners**
- **Shape**: *Rounded Rectangle* is a box set by Width, Height and Position. At 100% it is the whole frame.
  *Clip Alpha* uses the clip's own alpha, for titles, keyed shots or clips that already carry alpha, and rounds
  every convex corner of it.
- **Corner Radius**: in pixels at full resolution. A large value gives a pill shape.
- **Corner Style**: *Circular* gives classic arcs. *Smooth* gives superellipse ("squircle") corners.
- **Width / Height / Position X / Y**: size and place the rectangle, in % of the frame. Use these to crop and
  round in one step.
- **Independent Corners**: sets **Top Left / Top Right / Bottom Left / Bottom Right** radii separately.

**Roughen Edges** (the After Effects / Premiere control set)
- **Edge Type**: None, Roughen, Roughen Color, Cut, Spiky, Rusty, Rusty Color, Photocopy, Photocopy Color.
- **Edge Color**, **Border**, **Edge Sharpness**, **Fractal Influence**, **Scale**, **Stretch Width or Height**,
  **Offset (Turbulence) X/Y**, **Complexity**, **Evolution**, **Cycle Evolution**, **Cycle (in Revolutions)** and
  **Random Seed** do the same jobs as in After Effects.
- **Evolution Speed** (extra): animates Evolution in degrees per second, so you don't need keyframes.

**Outer Border**
- **Enable Outer Border**, **Width**, **Color** and **Opacity**.
- **Position**: *Outside* grows the border outward from the edge. *Center* straddles the edge. *Inside* eats into
  the picture.
- **Texture**: *Match Edge* makes the border copy the rough edge. *Smooth* keeps a clean rounded outer side, which
  fills in the roughness. *Extra Rough* adds the border's own roughness, set by **Extra Roughness**.
- The border always follows the corner radius. Its outer corners are concentric with the shape's corners.

**Output**
- **Feather** softens the edge.
- **Invert** keeps the outside of the shape instead of the inside. The outer border is not drawn while Invert is
  on.
- **Background**: *Transparent* lets the tracks below show through. *Solid Color* fills the cut-away area.
- **Alpha Output**: *Premultiplied* is the default. Switch to *Straight* only if you see fringes on the edge.
- **View**: set it to *Matte* to check the alpha.

Every numeric control can be keyframed with the diamond button in the Inspector.

### Tips for Resolve
- **Rounded picture-in-picture:** put the clip on V2 and add *Rounded Corners*. Then shrink and position it with
  the normal Inspector **Transform**. If the corners follow the clip when you scale it, you are done. If they stay
  at frame size, leave Transform at 100% and set the size and position with the plug-in's own **Width, Height and
  Position** controls instead.
- **Outer Border on a full-frame clip:** set Position to *Inside* or *Center*. With *Outside*, the border lands
  beyond the edge of the frame and can't be seen. When the rectangle is smaller than 100%, *Outside* works fine.
- If the area outside the shape shows black instead of the track below, set **Background** to *Solid Color*.
  Use a colour that matches your design.

## Notes and limits
- Rendering runs on the CPU and uses all cores. Rounded Rectangle mode costs roughly 20–60 ms per 4K frame on a
  modern machine. Clip Alpha mode costs more, because it builds a distance field on every frame.
- The edge types are close recreations of the Adobe looks, not pixel-identical copies. Adobe's exact algorithm is
  not public.
- Distances (Corner Radius, Border, Width, Feather) are in full-resolution pixels. The plug-in scales them for
  proxies and render-scale previews, so the look stays the same.

## Project layout
```
src/RoughenCore.*            rendering (shape distance field, fractal noise, edge types, outer border)
src/RoughenEdgesPlugin.cpp   OpenFX C-API glue: parameters, render, regions of interest, clip preferences
third_party/openfx/include   OpenFX 1.4 headers (BSD-3, The Open Effects Association)
tests/render_test.cpp        renders test frames without a host
tests/mini_host.cpp          tiny OpenFX host that loads the built .ofx and exercises every action (Linux/macOS)
.github/workflows/build.yml  builds macOS (universal), Windows and Linux bundles
```
