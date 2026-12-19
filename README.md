# BlockSmith 3D

Free, beginner-friendly 3D design and CAD software for 3D printing. A small, fast,
native Windows app: build models from simple shapes, cut holes, set exact sizes in
millimetres, and export STL for your slicer.

**[Download for Windows](https://github.com/jiiin/BlockSmith/releases/latest/download/BlockSmith-Setup.exe)** ·
[Website](https://jiiin.github.io/BlockSmith/) · [Report a problem](https://github.com/jiiin/BlockSmith/issues)

![BlockSmith 3D](docs/img/app.png)

BlockSmith is free and open source (GPL-3.0). The installer is about 2 MB, installs
for your Windows account only (no administrator rights), and keeps itself up to
date: when a new release is out, an **Update** button appears in the toolbar.
It uses no CPU or GPU while idle and works fully offline; the only network
request is the update check to GitHub, which runs only if you agree to it and can
be changed under **Help**.

If BlockSmith is useful to you, please consider a donation (**Help > Donate**, or
the heart button in the toolbar).

## How to use

The first time BlockSmith starts, a short tutorial card shows the basics: the mouse buttons, adding shapes, drawing your own shape, Group / Ungroup and Split into parts. Skip it any time; replay it from **Help > Show tutorial**.
1. Drag a shape from the left panel onto the workplane (or click it to add it).
2. Drag shapes to move them. Use the handles to raise, rotate or resize, or type
   exact millimetres in the right panel.
3. Switch a shape to **Hole**, select it together with a solid, and press
   **Group** (Ctrl+G) to cut it. **Ungroup** splits the group back apart.
4. Choose **File > Export STL** (Ctrl+E). If shapes are selected, only those are exported.

| Mouse | |
|---|---|
| Left-drag shape | move on the workplane (snaps to grid) |
| Alt + drag | copy and move |
| Left-drag empty | box select |
| Right-drag | orbit |
| Middle-drag / Shift+Right-drag | pan |
| Wheel | zoom toward the cursor |

| Keys | |
|---|---|
| Arrows, Ctrl+Up/Down | nudge, raise/lower (Shift = 10x) |
| H, D, F | hole toggle, drop to workplane, fit view |
| Ctrl+D | duplicate; move the copy, press again to repeat the step |
| Ctrl+G / Ctrl+Shift+G | group / ungroup |
| Ctrl+Z / Ctrl+Y | undo / redo |

Shapes: box, cylinder, sphere, cone, pyramid, roof, wedge, tube, torus,
half sphere, star, heart, polygon, and 3D text in Windows fonts. You can also
import STL or OBJ files, or drop them on the window.

Designs save as `.bsm` files. Your work is also saved automatically and
restored on the next start.

## Building
Needs Visual Studio 2022 (C++ workload) and git. Run `.\build.ps1`: it builds
`dist\BlockSmith.exe` (runs as is, no install needed) and `dist\BlockSmith-Setup.exe`.
Libraries: Dear ImGui, ImGuizmo, Manifold (CSG), Clipper2, stb (see THIRD_PARTY_NOTICES.txt).

## Making a release
1. Change the version in `src/version.h` (the five version lines).
2. Run `.\release.ps1`. It does a clean build, runs the self-test and puts
   `BlockSmith-Setup.exe` and `BlockSmith.exe` in `release\`.
3. On GitHub, create a release with the tag `v1.2.3` (matching the version), write
   what changed (shown to users in the update window) and attach both files.
   Keep the name `BlockSmith-Setup.exe`: the website's download button and the
   in-app updater look for it.

The installer (`src/setup/setup.cpp`) installs to `%LOCALAPPDATA%\Programs\BlockSmith 3D`,
adds Start menu / desktop shortcuts and the `.bsm` file type, and registers an
uninstaller in Settings > Apps. Options: `/silent`, `/uninstall [/quiet]`.

## Website
The website is `docs/index.html`, served by GitHub Pages (Settings > Pages >
Deploy from branch `main`, folder `/docs`). Put your donation link in
`DONATE_URL` near the bottom of that file, and in `BS_DONATE_URL` in `src/version.h`.
Preview it locally with `python -m http.server 8765 --directory docs`.

Self-test: `BlockSmith.exe --selftest <folder>` checks shapes, holes,
grouping, save/load and STL export, then writes `selftest.txt`.

## Editing on the shape

| Handle | What it does |
|---|---|
| White corner squares | Resize width + depth (opposite corner stays put). With **Keep proportions** ticked in the right panel, every handle scales all three sizes together; hold Shift to do the opposite for one drag. |
| Small black side squares | Resize one side only |
| White square on top | Height |
| Black cone above the shape | Lift / lower |
| Curved arrows | Rotate. While dragging, two rings appear: on the outer ring it snaps to 15°, 30°, 45°…; move the mouse to the inner ring for 1° steps. Alt = free. |
| Numbers on the dimension lines | Click and type an exact width, depth, height or elevation |

## Toolbar tools

- **Hide** (Ctrl+H), **Show all** (Ctrl+Shift+H) and **Lock** (Ctrl+L), also in the Edit menu. Locked shapes can't be moved or edited.
- **Group ▾** — "keep each color" makes a multicolor group.
- **Draw** (also at the top of the left panel) — make your own shape on the workplane: **Freehand** (hold the button and draw), **Points** (click corners for straight sides) or **Curve** (click points; a smooth curve runs through them). Close the outline (end where you started, or click the first point) for a solid shape; leave it open and it becomes a wall of the line thickness set in the right panel. The drawing becomes a normal shape: drag its top square to make it taller, resize it, make it a hole, group it, or save it to your library. Backspace removes the last point, Esc cancels.
- **Split into parts** — cuts a shape into basic shapes, e.g. an imported table into a box for its top and one for each leg, or a flat T plate into two boxes. Pieces that don't touch always come apart; a single solid piece is sliced at its inside corners, along the faces that run into them, choosing the slices that clear the most corners. Each part becomes a basic shape (box, cylinder, cone, sphere, half sphere, wedge, roof, pyramid) in any orientation; a part with holes becomes a small group of the shape plus its holes (ungroup it to edit them); parts that match nothing stay custom pieces. Different from **Ungroup**, which only undoes a group you made.
- **Align** (L) — select 2+ shapes; dots appear on each axis at min / center / max. Hover shows a preview, click aligns. Click one of the selected shapes first to align everything to it.
- **Snap to surface / Overlap** (switch at the top of the right panel, or C) — in Snap mode a shape dragged over another one sits flat against its top or side; in Overlap mode it passes into it. A label by the cursor shows which mode is active.
- **Measure** (T) — click a first point, then a second; a line appears with its length in mm. Make as many measurements as you like; they stay until you click Measure again to turn the tool off. The pointer snaps to corners (square), edge midpoints (triangle), edges and faces (circle), with a label saying which. Esc cancels a half-made measurement.
- **Ruler** (R) — click to place. It has X, Y and Z axes with mm ticks and numbers, and shows editable X, Y and Z distances from the ruler to the selection (Z to its bottom and to its top). Drag the round dot to move the ruler (it snaps to corners, edges and faces, or slides on the grid at its height); drag the blue arrow, or click its Z number, to raise or lower it.
- **Notes** (N) — click to pin a note; saved with the design. **View > Show notes** hides or shows them.

## Workplane

With nothing selected, the right panel sets the workplane size (presets from 150 x 150 to 300 x 300 mm, or type any size). The mm markings along the front and left edges can be turned on or off there or under **View**.

## Shapes library (left panel)

Pick a category from the drop-down at the top, or type in the search box to search everything.

- **Built-in:** Basic Shapes (25 shapes + 5 holes), Letters & Numbers, Screws & Bolts and Nuts & Washers (real printable ISO threads, M3–M12 and 1/4"-20), Hardware (threaded and clearance holes, countersunk holes, nut traps, standoffs, magnet and bearing holes, gears), Design Starters (tray, box + lid, cup, bowl, plant pot, pencil holder, keychain tag, name plate, phone stand, dice...), Fun & Things.
- **Your Creations:** your own folders, stored in `%LOCALAPPDATA%\BlockSmith\Library`.
  - **+ New folder...** in the drop-down.
  - **Import...** copies STL / OBJ / BlockSmith files into the folder.
  - **Save selected** (also in the right panel and the File menu) keeps the selected shapes as one reusable part.
  - The **...** button renames, opens in Explorer or deletes the folder (to the Recycle Bin).
- **Favorites:** right-click any shape, then Add to Favorites. Right-click your own shapes to rename or delete them.

## Threads

The **Threaded Rod** shape (and every bolt, screw and nut in the library) has a real helical thread.
The pitch is stored in mm, so making a bolt longer keeps the thread correct; change it in the right panel under *Pitch*.
Nuts and *Threaded hole* parts are cut 0.4 mm oversize so printed bolts and nuts screw together.

## Privacy and code signing

BlockSmith collects nothing. It only goes online to check for updates, and only if you agree when installing or on first start. See the [privacy policy](https://jiiin.github.io/BlockSmith/privacy.html).

[Code signing policy](https://jiiin.github.io/BlockSmith/code-signing.html): free code signing provided by [SignPath.io](https://about.signpath.io), certificate by [SignPath Foundation](https://signpath.org).
