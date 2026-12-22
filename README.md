<p align="center">
  <img src="docs/assets/portfolio-mark.svg" width="82" height="82" alt="Arcglass mark">
</p>
<h1 align="center">Arcglass Engine</h1>
<p align="center">A programmable observatory for exploring a Direct3D 12 frame.</p>
<p align="center">
  <a href="#run-studio">Run Studio</a> &nbsp; / &nbsp;
  <a href="#inspect-a-frame">Frame Lab</a> &nbsp; / &nbsp;
  <a href="#where-the-frame-time-goes">GPU trace</a> &nbsp; / &nbsp;
  <a href="docs/STUDIO.md">Studio guide</a>
</p>

![Solstice running in Arcglass Studio. The camera orbits the telescope as Frame Lab separates color, normals, light and the final composite.](docs/screenshots/studio-demo.gif)

I built Arcglass to answer a question I often have when working on a renderer. **Which part of the frame changed, and what did it cost?** Studio lets me hold the camera still, inspect a surface, change a light or material and compare the GPU timings in the same scene.

Solstice, the opening scene, has 210 mesh parts and 640 simulated embers. A [Lua script](editor/studio/Orbit.lua) animates the tracking rings and lens light. The mountains, aurora and lake are procedural background shading. The telescope is editable glTF geometry.

## Run Studio

On Windows x64, install Visual Studio C++ Build Tools with the Windows SDK, CMake 3.28 or newer, and Ninja. Use a Direct3D 12 capable GPU. From a checkout of this branch, run the following in PowerShell.

```powershell
.\run_editor.bat
```

The launcher configures the MSVC preset, builds the Studio target incrementally and opens Solstice. The executable and its assets live together in `build/arcglass-msvc-release/bin`. Keep the shader, Lua script, font and GLB files next to the executable.

For a quick look without a Windows build, open the [full scene screenshot](docs/screenshots/studio.png) or the [Frame Lab capture](docs/screenshots/studio-lab.png). The separate [browser layout example](demo/) edits the classic scene format.

## Inspect a frame

**Press F6** and drag the viewport to hold the camera. Step through the views with the arrow keys. Watch the front of the telescope and the shadow on the deck.

| View | What to look for |
| :--- | :--- |
| 01 · Base color | The copper bezel keeps its tint when lighting disappears. |
| 02 · Surface normals | The barrel changes color around its circumference as the surface direction changes. |
| 03 · Sun and shadow | The deck shows where the key light is occluded. |
| 04 · Material response | Reflections, roughness and emission give the lens and housing distinct finishes. |
| 05 · Final composite | The compute simulation resumes and depth testing hides embers behind the telescope. |

These are diagnostic views of a forward renderer. They share draw calls and switch shader outputs. The profiler measures a different set of boundaries.

### Change the scene

* **Hierarchy** · Expand Dock → Bearing → Rotator. Move Primary barrel with **W** and watch its lens and retaining rings follow. Drag a part onto a different parent or drop it on Scene root to detach. **Ctrl+Z** reverses the edit.
* **F2 · Assets** · Load Flex.glb and drag Blend between two motion clips. The [fixture generator](scripts/flex.py) defines the weights and keys.
* **F3 · Lua** · In Solstice, change the frequency in `Orbit.lua` and press Run. Stop restores the authored transforms.
* **F4 · Surface graph** · Toggle the tint input and change roughness. The graph exposes three predefined routes into a GGX material.
* **F5 · Profiler** · Toggle shadows, reset the sample window and compare medians. Export the trace to inspect individual frames.

## Where the frame time goes

[300 recorded frames](docs/measurements/solstice.csv) after 60 warmup frames on a GTX 1660 SUPER and Core i3 13100F. The 1440 × 900 Studio window used synchronized presentation, the animated camera, both shadow cascades and the procedural sky.

| Interval | Median | p95 |
| :--- | ---: | ---: |
| Scene GPU | 2.156 ms | 2.864 ms |
| Sky and lake | 1.211 ms | 1.556 ms |
| Shadow atlas | 0.532 ms | 0.545 ms |
| Geometry | 0.433 ms | 0.745 ms |
| Full frame interval | 16.662 ms | 17.999 ms |

The sky and lake were the most expensive GPU interval in this capture. My next experiment would render the background at half resolution and compare the ridge silhouette and water reflections at a fixed camera pose.

The scene timer excludes ImGui, presentation and CPU waits. A fence serializes frames for timestamp readback. The [measurement guide](docs/STUDIO.md#gpu-measurements) describes the scope and reproduction commands.

## Follow the code

| Question | Entry point |
| :--- | :--- |
| How are draw dependencies and timestamps recorded? | [PassGraph and Renderer](editor/studio/Studio.cpp) |
| How do particles bounce, shadows filter and materials respond to light? | [HLSL graphics and compute shaders](editor/studio/Studio.hlsl) |
| How are glTF vertices, weights and clips imported? | [Scene importer](editor/studio/Scene.cpp) |
| How are cycles rejected and scene files replaced safely? | [Parent validation](editor/studio/Scene.h) and [snapshot reader and writer](editor/studio/Project.cpp) |
| What can a script change each frame? | [Lua host and execution limits](editor/studio/Script.h) |
| How is the application mark built? | [One generator for the SVG and nine Windows icon sizes](scripts/generate_app_icon.py) |

### Scope and tradeoffs

Studio is a graphics and tooling prototype. Five callbacks record work on one direct queue. CPU pose data remains available for picking, and normals still follow the first baked clip during blending. Particle collision uses a floor plane. The alpine backdrop has no traversable terrain.

The [classic editor and runtime](docs/RENDERING_PREVIEW.md) use a separate eight slot scene format. Studio saves versioned `.agscene` snapshots. See the [architecture overview](ARCHITECTURE.md) for the wider engine.

## Reproduce the checks

After building Studio, run these commands from its output directory.

```powershell
Set-Location .\build\arcglass-msvc-release\bin
.\ArcglassStudio.exe --verify-tree
.\ArcglassStudio.exe --verify-ui
.\ArcglassStudio.exe --verify-lua
.\ArcglassStudio.exe --verify-studio Solstice.glb
.\ArcglassStudio.exe --capture-tour
```

The checks exercise hierarchy propagation, cyclic input rejection, selected editing operations, Lua limits and scene round trips. The capture writes a new `solstice.csv` in the working directory. [Windows CI](.github/workflows/ci.yml) builds the project and runs CTest. The interactive Studio checks require a graphics device.

---

**Michael (Michał) Rusinek** · [GitHub](https://github.com/Mr444-dev) · [Portfolio](https://portfolio.michaelrusinek.workers.dev/)

Original work is [all rights reserved](LICENSE). Third party libraries, fonts and assets retain their respective licenses.
