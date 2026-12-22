<p align="center">
  <img src="docs/assets/portfolio-mark.svg" width="96" height="96" alt="Arcglass Engine">
</p>

<h1 align="center">Arcglass Engine</h1>

<p align="center"><strong>C++20 · Direct3D 12 · HLSL · Lua · Win32 · CMake</strong></p>
<p align="center">
  <a href="https://github.com/Mr444-dev/ArcglassEngine/actions/workflows/ci.yml"><img src="https://github.com/Mr444-dev/ArcglassEngine/actions/workflows/ci.yml/badge.svg?branch=main" alt="Windows build and CTest"></a>
  <a href="LICENSE"><img src="https://img.shields.io/badge/license-all_rights_reserved-254256" alt="All rights reserved"></a>
</p>

Arcglass is a Windows game engine prototype with a programmable 3D editor, a standalone game sample and a browser companion. In **Solstice**, you can take apart a rendered frame, move a telescope assembly and measure what changes on the GPU.

[![Solstice observatory in Arcglass Studio. Open the full Frame Lab recording.](docs/screenshots/studio-demo.gif)](docs/videos/frame-lab.mp4)

<p align="center">
  <a href="docs/videos/frame-lab.mp4"><strong>Watch Frame Lab</strong></a> ·
  <a href="docs/videos/studio-tools.mp4"><strong>Watch the editor</strong></a> ·
  <a href="https://portfolio.michaelrusinek.workers.dev/demos/arcglass-engine/"><strong>Try the browser demo</strong></a>
</p>

<p align="center">
  <a href="#arcglass-studio">Studio</a> ·
  <a href="#classic-editor-and-runtime">Classic editor</a> ·
  <a href="#architecture">Architecture</a> ·
  <a href="#performance">Performance</a> ·
  <a href="#build-and-test">Build and test</a> ·
  <a href="#code-tour">Code tour</a>
</p>

## Arcglass Studio

The observatory contains **210 mesh parts**. A [Lua script](editor/studio/Orbit.lua) turns the tracking rings and pulses the lens light. A compute shader advances 640 embers. The telescope is editable glTF geometry. The mountains, aurora and lake are a procedural backdrop.

**Try it in two minutes.** Launch Studio with `run_editor.bat`. Drag to hold the camera, then press **F6**. Watch the copper bezel and its shadow as you move through the five views.

| View | What to look for |
| :--- | :--- |
| 01 · Base color | The copper bezel keeps its tint when lighting disappears. |
| 02 · Surface normals | The barrel changes color around its circumference as the surface direction changes. |
| 03 · Sun and shadow | The deck shows where the key light is occluded. |
| 04 · Material response | Reflections, roughness and emission give the lens and housing distinct finishes. |
| 05 · Final composite | The compute simulation resumes and depth testing hides embers behind the telescope. |

These are diagnostic views of a forward renderer. They share draw calls and switch shader outputs. The profiler measures a different set of boundaries.

[Full scene](docs/screenshots/studio.png) · [Normals view](docs/screenshots/studio-lab.png) · [Studio guide](docs/STUDIO.md)

### Editing, scripting and animation

[![Studio changes the dock material, shows the running Lua script and GPU profiler, then blends two motion clips on Flex.](docs/screenshots/studio-tools.gif)](docs/videos/studio-tools.mp4)

[Watch the 15 second recording](docs/videos/studio-tools.mp4) · [Reproduce both recordings](docs/STUDIO.md#reproduction)

* **Hierarchy** · Expand Dock → Bearing → Rotator. Move Primary barrel with **W** and watch its lens and retaining rings follow. Drag a part onto a different parent or drop it on Scene root to detach. **Ctrl+Z** reverses the edit.
* **F2 · Assets** · Load Flex.glb and drag Blend between two motion clips. The [fixture generator](scripts/flex.py) defines the weights and keys.
* **F3 · Lua** · In Solstice, change the frequency in `Orbit.lua` and press Run. Stop restores the authored transforms.
* **F4 · Surface graph** · Toggle the tint input and change roughness. The graph exposes three predefined routes into a GGX material.
* **F5 · Profiler** · Toggle shadows, reset the sample window and compare medians. Export the trace to inspect individual frames.

## Classic editor and runtime

![Meridian Observatory in the classic Windows editor](docs/screenshots/meridian.png)

**EngineEditor.exe** renders the Meridian observatory with analytic primitives in HLSL. Hold the right mouse button and use WASD to move. The shells are editable geometry. The distant planet, rings and ridges are shader effects. **GameRuntime.exe** opens Crystal Seeker, a separate gameplay sample.

### Why a cube cast a round shadow

The camera ray hit a box while the shadow ray hit a sphere. I moved both intersection paths into [the same HLSL routine](shaders/editor/EditorUI.hlsl) and closed the cylinder ends. The captures also differ in ambient lighting, so the comparison shows a visual correction only.

| Earlier viewport | Geometry matched shadows |
| :---: | :---: |
| ![Earlier viewport](docs/screenshots/viewport-before.png) | ![Updated viewport](docs/screenshots/viewport-after.png) |

[Rendering decisions](docs/RENDERING_PREVIEW.md) · [Frame pacing](docs/FRAME_PACING.md)

## Try the layout editor in a browser

[![Seven object layout with a transform inspector](docs/interactive-preview.jpg)](https://portfolio.michaelrusinek.workers.dev/demos/arcglass-engine/)

**[Compose a scene](https://portfolio.michaelrusinek.workers.dev/demos/arcglass-engine/)** · [Case study](https://portfolio.michaelrusinek.workers.dev/work/arcglass-engine/) · [Browser source](demo/)

Select the central sphere, change its height and export `Observatory.arcscene`. Open the file with **Ctrl+O** in the classic Windows editor. To try the browser version locally, run `python -m http.server 8000 --directory demo` and open `http://localhost:8000`.

| Application | Scene format | Scope |
| --- | --- | --- |
| Browser companion | `.arcscene` | Seven fixed objects with editable transforms |
| Classic editor | `.arcscene` | Up to eight entities |
| Arcglass Studio | `.agscene` | Meshes, materials, parent links, animation and effects |

## Architecture

I separated scene data from presentation so that a camera change, an edit to a material and a new animation pose can be inspected independently. Studio records five passes on one Direct3D 12 queue.

~~~mermaid
flowchart LR
    S[Particle simulation] --> E[Ember draw]
    D[Shadow atlas] --> B[Sky and lake]
    D --> G[Opaque geometry]
    B --> G
    G --> E
~~~

The arrows describe dependencies within a frame. The [engine architecture](ARCHITECTURE.md) covers the wider build graph, including world, assets, platform services and the rendering interface.

## Performance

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

## Build and test

On Windows x64, install Visual Studio C++ Build Tools with the Windows SDK, CMake 3.28 or newer, and Ninja. Use a Direct3D 12 capable GPU. From a checkout of this branch, run the following in PowerShell.

```powershell
.\run_editor.bat
```

The launcher configures the MSVC preset, builds the Studio target incrementally and opens Solstice. The executable and its assets live together in `build/arcglass-msvc-release/bin`. Keep the shader, Lua script, font and GLB files next to the executable.

For the full editor, runtime and native test suite, use an x64 Visual Studio developer shell with the Windows SDK shader compiler (`fxc.exe`) available.

~~~powershell
cmake --preset windows-msvc-release
cmake --build --preset windows-msvc-release --parallel
ctest --test-dir build/arcglass-msvc-release -C RelWithDebInfo --output-on-failure
~~~

<details>
<summary>Studio checks and GPU capture</summary>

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

</details>

## Code tour

| Question | Entry point |
| :--- | :--- |
| How are draw dependencies and timestamps recorded? | [PassGraph and Renderer](editor/studio/Studio.cpp) |
| How do particles bounce, shadows filter and materials respond to light? | [HLSL graphics and compute shaders](editor/studio/Studio.hlsl) |
| How are glTF vertices, weights and clips imported? | [Scene importer](editor/studio/Scene.cpp) |
| How are cycles rejected and scene files replaced safely? | [Parent validation](editor/studio/Scene.h) and [snapshot reader and writer](editor/studio/Project.cpp) |
| What can a script change each frame? | [Lua host and execution limits](editor/studio/Script.h) |
| How is the application mark built? | [One generator for the SVG and nine Windows icon sizes](scripts/generate_app_icon.py) |

## Design decisions and limitations

Studio is a graphics and tooling prototype. Five callbacks record work on one direct queue. CPU pose data remains available for picking, and normals still follow the first baked clip during blending. Particle collision uses a floor plane. The alpine backdrop has no traversable terrain.

## Author and license

**Michael (Michał) Rusinek** · [GitHub](https://github.com/Mr444-dev) · [Portfolio](https://portfolio.michaelrusinek.workers.dev/)

Original work is [all rights reserved](LICENSE). Third party libraries, fonts and assets retain their respective licenses.
